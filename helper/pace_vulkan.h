/* pace_helper_vk.exe, part 1: the Vulkan device, its queues and the game's pictures and fences on it. Included by pace_helper.cpp
   when it is built with PACE_VULKAN. Copyright (c) 2026 Venix.
   Upscaling, frame generation and presenting are Vulkan's. Direct3D 12 only stays to open what the game shares: a fence can be
   looked at, waited for and signalled by the processor through it as in the other helper, and it tells when the graphics card is lost. */
#pragma once

#define VK_ALL(X) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties2) X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkGetPhysicalDeviceFeatures2) \
    X(vkEnumerateDeviceExtensionProperties) X(vkGetPhysicalDeviceMemoryProperties) X(vkCreateDevice) X(vkDestroyDevice) X(vkDestroyInstance) X(vkGetDeviceProcAddr) X(vkGetDeviceQueue) \
    X(vkCreateWin32SurfaceKHR) X(vkGetPhysicalDeviceWin32PresentationSupportKHR) X(vkDestroySurfaceKHR) X(vkGetPhysicalDeviceSurfaceSupportKHR) X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) X(vkGetPhysicalDeviceSurfaceFormatsKHR) \
    X(vkGetPhysicalDeviceSurfacePresentModesKHR) X(vkCreateSwapchainKHR) X(vkDestroySwapchainKHR) X(vkGetSwapchainImagesKHR) X(vkAcquireNextImageKHR) X(vkQueuePresentKHR) \
    X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) X(vkBindImageMemory) X(vkCreateImageView) X(vkDestroyImageView) \
    X(vkGetMemoryWin32HandlePropertiesKHR) X(vkImportSemaphoreWin32HandleKHR) X(vkCreateSemaphore) X(vkDestroySemaphore) X(vkCreateCommandPool) X(vkDestroyCommandPool) \
    X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkCmdPipelineBarrier) X(vkCmdCopyImage) X(vkQueueSubmit) X(vkQueueWaitIdle) \
    X(vkCreateQueryPool) X(vkDestroyQueryPool) X(vkCmdResetQueryPool) X(vkCmdWriteTimestamp) X(vkGetQueryPoolResults)
#define X(f) static PFN_##f f;
VK_ALL(X)
#undef X

static VkInstance instance;
static VkPhysicalDevice physical;
static VkDevice vk;
static VkDeviceContext vk_context;         /* the same three, for AMD's DLLs */
static VkQueryPool up_pool;
static VkSemaphore v_scene, v_final, v_upscaled, v_read;   /* the game's fences */
enum { Q_PRESENT, Q_UPSCALE, Q_ASYNC, Q_SHOW, Q_ACQUIRE, Q_COUNT };   /* the last three are only for AMD's swapchain */
static VkQueueInfoFFXAPI queues[Q_COUNT];

struct Picture { VkImage image; VkImageCreateInfo info; VkDeviceMemory memory; VkImageView view; };
static Picture v_t_final, v_t_scene, v_t_depth, v_t_motion, v_t_reactive, v_t_up[2], v_hudless[2];
static const VkImageLayout GENERAL = VK_IMAGE_LAYOUT_GENERAL;

static void must_vk(VkResult r, const char *what)
{
    if (r >= 0) return;
    if (r == VK_ERROR_DEVICE_LOST) die(LINK_DEVICE_LOST, "%s: Vulkan error %d", what, r);
    must(device ? device->GetDeviceRemovedReason() : S_OK, what);
    die(LINK_FAILED, "%s: Vulkan error %d", what, r);
}

/* ------------------------------------------------------------------ the device */

static bool pick_queues(VkQueueFamilyProperties *q, uint32_t n, uint32_t *taken, uint32_t *place)
{
    static const VkQueueFlags WANT[Q_COUNT] = {VK_QUEUE_GRAPHICS_BIT, VK_QUEUE_GRAPHICS_BIT, VK_QUEUE_COMPUTE_BIT, VK_QUEUE_TRANSFER_BIT, 0};
    for (int k = 0; k < Q_COUNT; k++) {
        int best = -1;
        for (uint32_t i = 0; i < n && best < 0; i++) {
            VkQueueFlags has = q[i].queueFlags;
            if (has & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) has |= VK_QUEUE_TRANSFER_BIT;
            if ((has & WANT[k]) != WANT[k] || taken[i] >= q[i].queueCount) continue;
            if (k == Q_ASYNC && has & VK_QUEUE_GRAPHICS_BIT) continue;
            if (k == Q_UPSCALE && i != queues[Q_PRESENT].familyIndex) continue;   /* the pictures pass between them without a change of owner */
            if (k == Q_SHOW && !vkGetPhysicalDeviceWin32PresentationSupportKHR(physical, i)) continue;
            best = (int)i;
        }
        if (best < 0) return false;
        queues[k].familyIndex = (uint32_t)best;
        place[k] = taken[best]++;
    }
    return true;
}

#include "pace_xess.h"

/* AMD's DLL gets its Vulkan functions from here. For each of its two parts it asks for descriptors for 8000 sets of 512 of every kind:
   500 MB of video memory, twice. It uses at most 10,120 of a kind (FSR 4 frame generation) and takes them all when it starts, so with
   too few it would fail there and Classic take over. 16 for a set are 12 times what it needs, in 16 MB */
static PFN_vkCreateDescriptorPool amd_pool;
static VKAPI_ATTR VkResult VKAPI_CALL small_pool(VkDevice d, const VkDescriptorPoolCreateInfo *i, const VkAllocationCallbacks *a, VkDescriptorPool *out)
{
    VkDescriptorPoolSize kind[16];
    VkDescriptorPoolCreateInfo less = *i;
    if (i->maxSets < 1000 || i->poolSizeCount > 16) return amd_pool(d, i, a, out);
    for (uint32_t k = 0; k < i->poolSizeCount; k++) {
        kind[k] = i->pPoolSizes[k];
        kind[k].descriptorCount = std::min(kind[k].descriptorCount, i->maxSets * 16);
    }
    less.pPoolSizes = kind;
    return amd_pool(d, &less, a, out);
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL amd_function(VkDevice d, const char *name)
{
    PFN_vkVoidFunction f = vkGetDeviceProcAddr(d, name);
    if (!f || strcmp(name, "vkCreateDescriptorPool")) return f;
    amd_pool = (PFN_vkCreateDescriptorPool)f;
    return (PFN_vkVoidFunction)small_pool;
}

static void open_vulkan()
{
    /* other programs' layers (overlays, recorders) are not for this process: Steam's would come in through the game's environment */
    SetEnvironmentVariableW(L"VK_LOADER_LAYERS_DISABLE", L"~implicit~");
    HMODULE dll = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    must_win(dll, "load vulkan-1.dll");
    auto get = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(dll, "vkGetInstanceProcAddr");
    auto make = get ? (PFN_vkCreateInstance)get(nullptr, "vkCreateInstance") : nullptr;
    if (!make) die(LINK_FAILED, "vulkan-1.dll lacks functions");
    if (link_->want_upscaler == LINK_XESS) xess_load();

    std::vector<const char *> ext = {"VK_KHR_surface", "VK_KHR_win32_surface", "VK_KHR_get_surface_capabilities2"};
    auto add = [&](const char *name) { for (const char *e : ext) if (!strcmp(e, name)) return; ext.push_back(name); };
    uint32_t n = 0, api = VK_API_VERSION_1_3;
    const char *const *more = nullptr;
    if (xe.VKCreateContext && xe_ok(xe.VKGetRequiredInstanceExtensions(&n, &more, &api), "list the instance's extensions")) for (uint32_t i = 0; i < n; i++) add(more[i]);
    VkApplicationInfo app = {};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "Pace";
    app.apiVersion = std::max(api, VK_API_VERSION_1_3);
    VkInstanceCreateInfo ic = {};
    ic.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ic.pApplicationInfo = &app;
    ic.enabledExtensionCount = (uint32_t)ext.size();
    ic.ppEnabledExtensionNames = ext.data();
    must_vk(make(&ic, nullptr, &instance), "vkCreateInstance");
#define X(f) f = (PFN_##f)get(instance, #f); if (!f) die(LINK_FAILED, "Vulkan lacks " #f);
    VK_ALL(X)
#undef X

    /* the graphics card the game is on */
    VkPhysicalDevice all[16];
    VkPhysicalDeviceIDProperties id;
    VkPhysicalDeviceProperties2 p;
    const LUID luid = {link_->adapter_lo, link_->adapter_hi};
    n = 16;
    must_vk(vkEnumeratePhysicalDevices(instance, &n, all), "vkEnumeratePhysicalDevices");
    for (uint32_t i = 0; i < n && !physical; i++) {
        id = {};
        id.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
        p = {};
        p.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        p.pNext = &id;
        vkGetPhysicalDeviceProperties2(all[i], &p);
        if (id.deviceLUIDValid && !memcmp(id.deviceLUID, &luid, sizeof luid)) physical = all[i];
    }
    if (!physical) die(LINK_FAILED, "Vulkan does not know the game's graphics card");
    uint32_t v = p.properties.apiVersion;
    say("Vulkan %u.%u.%u on %s", VK_API_VERSION_MAJOR(v), VK_API_VERSION_MINOR(v), VK_API_VERSION_PATCH(v), p.properties.deviceName);
    if (v < VK_API_VERSION_1_3) die(LINK_FAILED, "Vulkan 1.3 is needed");
    up_ts_freq = (uint64_t)(1e9 / p.properties.limits.timestampPeriod);

    VkQueueFamilyProperties fam[16];
    uint32_t taken[16] = {}, place[Q_COUNT];
    n = 16;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &n, fam);
    /* XeSS sets itself up on a family's first queue and waits for it, in the middle of a frame: ours may be waiting for that frame */
    if (xe.VKCreateContext) for (uint32_t i = 0; i < n; i++) taken[i] = fam[i].queueCount > 1;
    if (!pick_queues(fam, n, taken, place)) die(LINK_FAILED, "this graphics card has too few Vulkan queues");

    /* everything it can: what AMD's DLLs use depends on their version */
    n = 0;
    vkEnumerateDeviceExtensionProperties(physical, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> have(n);
    vkEnumerateDeviceExtensionProperties(physical, nullptr, &n, have.data());
    ext.clear();
    auto has = [&](const char *name) { for (auto &e : have) if (!strcmp(e.extensionName, name)) return true; return false; };
    for (const char *e : {"VK_KHR_swapchain", "VK_KHR_external_memory_win32", "VK_KHR_external_semaphore_win32"}) {
        if (!has(e)) die(LINK_FAILED, "the driver lacks %s", e);
        ext.push_back(e);
    }
    for (const char *e : {"VK_EXT_hdr_metadata", "VK_AMD_buffer_marker", "VK_EXT_full_screen_exclusive", "VK_EXT_memory_budget"}) if (has(e)) ext.push_back(e);
    VkPhysicalDeviceFeatures2 f2 = {};
    VkPhysicalDeviceVulkan11Features f11 = {};
    VkPhysicalDeviceVulkan12Features f12 = {};
    VkPhysicalDeviceVulkan13Features f13 = {};
    VkPhysicalDeviceCooperativeMatrixFeaturesKHR matrix = {};
    VkPhysicalDeviceShaderFloat8FeaturesEXT float8 = {};
    VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR derivatives = {};
    VkPhysicalDeviceCoherentMemoryFeaturesAMD coherent = {};
    VkPhysicalDevicePresentIdFeaturesKHR present_id = {};
    VkPhysicalDevicePresentWaitFeaturesKHR present_wait = {};
    f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    f11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
    f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    f2.pNext = &f11;
    f11.pNext = &f12;
    f12.pNext = &f13;
    void **end = &f13.pNext;
    auto feature = [&](const char *name, auto &s, VkStructureType type) {
        if (!has(name)) return;
        ext.push_back(name);
        s.sType = type;
        *end = &s;
        end = &s.pNext;
    };
    feature("VK_KHR_cooperative_matrix", matrix, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR);
    feature("VK_EXT_shader_float8", float8, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT8_FEATURES_EXT);
    feature("VK_KHR_compute_shader_derivatives", derivatives, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR);
    feature("VK_AMD_device_coherent_memory", coherent, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COHERENT_MEMORY_FEATURES_AMD);
    feature("VK_KHR_present_id", present_id, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR);
    feature("VK_KHR_present_wait", present_wait, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR);
    vkGetPhysicalDeviceFeatures2(physical, &f2);
    f2.features.robustBufferAccess = 0;
    if (!f12.timelineSemaphore) die(LINK_FAILED, "the driver lacks timeline semaphores");
    void *chain = &f2;
    if (xe.VKCreateContext) {
        n = 0;
        if (!xe_ok(xe.VKGetRequiredDeviceExtensions(instance, physical, &n, &more), "list the device's extensions")
            || !xe_ok(xe.VKGetRequiredDeviceFeatures(instance, physical, &chain), "list the device's features")) xe.VKCreateContext = nullptr;
        else for (uint32_t i = 0; i < n; i++) add(more[i]);
    }
    std::vector<VkDeviceQueueCreateInfo> qi;
    float urgent[16][Q_COUNT + 1];         /* all but the presenting, as in the other helper */
    for (auto &f : urgent) for (float &u : f) u = 1;
    urgent[queues[Q_PRESENT].familyIndex][place[Q_PRESENT]] = .5f;
    for (uint32_t i = 0; i < 16; i++) if (taken[i]) {
        VkDeviceQueueCreateInfo q = {};
        q.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        q.queueFamilyIndex = i;
        q.queueCount = taken[i];
        q.pQueuePriorities = urgent[i];
        qi.push_back(q);
    }
    VkDeviceCreateInfo dc = {};
    dc.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dc.pNext = chain;
    dc.queueCreateInfoCount = (uint32_t)qi.size();
    dc.pQueueCreateInfos = qi.data();
    dc.enabledExtensionCount = (uint32_t)ext.size();
    dc.ppEnabledExtensionNames = ext.data();
    must_vk(vkCreateDevice(physical, &dc, nullptr, &vk), "vkCreateDevice");
    vk_context = {vk, physical, amd_function};
    for (int k = 0; k < Q_COUNT; k++) vkGetDeviceQueue(vk, queues[k].familyIndex, place[k], &queues[k].queue);
}

/* ------------------------------------------------------------------ pictures and fences */

static uint32_t memory_type(uint32_t bits)
{
    VkPhysicalDeviceMemoryProperties m;
    vkGetPhysicalDeviceMemoryProperties(physical, &m);
    for (uint32_t i = 0; i < m.memoryTypeCount; i++)
        if (bits >> i & 1 && m.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) return i;
    die(LINK_FAILED, "no Vulkan memory for a picture");
}

/* shared: the game's, made by Direct3D 11; null: one of our own, in no layout yet */
static Picture make_picture(VkFormat format, uint32_t w, uint32_t h, VkImageUsageFlags usage, HANDLE shared, const char *what)
{
    Picture t = {};
    const VkExternalMemoryHandleTypeFlagBits type = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT;
    VkExternalMemoryImageCreateInfo e = {VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, nullptr, type};
    t.info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    t.info.pNext = shared ? &e : nullptr;
    t.info.imageType = VK_IMAGE_TYPE_2D;
    t.info.format = format;
    t.info.extent = {w, h, 1};
    t.info.mipLevels = t.info.arrayLayers = 1;
    t.info.samples = VK_SAMPLE_COUNT_1_BIT;
    t.info.usage = usage;
    must_vk(vkCreateImage(vk, &t.info, nullptr, &t.image), what);
    t.info.pNext = nullptr;
    VkMemoryRequirements need;
    vkGetImageMemoryRequirements(vk, t.image, &need);
    VkMemoryDedicatedAllocateInfo own = {VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, nullptr, t.image, VK_NULL_HANDLE};
    VkImportMemoryWin32HandleInfoKHR in = {VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR, &own, type, shared, nullptr};
    if (shared) {
        VkMemoryWin32HandlePropertiesKHR can = {VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR, nullptr, 0};
        must_vk(vkGetMemoryWin32HandlePropertiesKHR(vk, type, shared, &can), what);
        if (can.memoryTypeBits & need.memoryTypeBits) need.memoryTypeBits &= can.memoryTypeBits;
    }
    VkMemoryAllocateInfo a = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, shared ? (void *)&in : &own, need.size, memory_type(need.memoryTypeBits)};
    must_vk(vkAllocateMemory(vk, &a, nullptr, &t.memory), what);
    must_vk(vkBindImageMemory(vk, t.image, t.memory, 0), what);
    if (!(usage & (VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT))) return t;
    VkImageViewCreateInfo v = {};
    v.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    v.image = t.image;
    v.viewType = VK_IMAGE_VIEW_TYPE_2D;
    v.format = format;
    v.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    must_vk(vkCreateImageView(vk, &v, nullptr, &t.view), what);
    return t;
}

static void drop_picture(Picture &t)
{
    if (t.view) vkDestroyImageView(vk, t.view, nullptr);
    if (t.image) vkDestroyImage(vk, t.image, nullptr);
    if (t.memory) vkFreeMemory(vk, t.memory, nullptr);
    t = {};
}

/* All pictures stay in the general layout but for the moment XeSS reads them. */
static FfxApiResource for_ffx(const Picture &t)
{
    if (!t.image) return {};
    return ffxApiGetResourceVK((void *)t.image, ffxApiGetImageResourceDescriptionVK(t.image, t.info, 0), FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
}

static HANDLE shared_handle(const wchar_t *suffix, const char *what)
{
    HANDLE h = nullptr;
    must(device->OpenSharedHandleByName((prefix + suffix).c_str(), GENERIC_ALL, &h), what);
    return h;
}

static VkSemaphore import_fence(const wchar_t *suffix, const char *what)
{
    HANDLE h = shared_handle(suffix, what);
    VkSemaphore s;
    VkSemaphoreTypeCreateInfo type = {VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO, nullptr, VK_SEMAPHORE_TYPE_TIMELINE, 0};
    VkSemaphoreCreateInfo c = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &type, 0};
    must_vk(vkCreateSemaphore(vk, &c, nullptr, &s), what);
    VkImportSemaphoreWin32HandleInfoKHR in = {VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_WIN32_HANDLE_INFO_KHR, nullptr, s, 0, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_D3D12_FENCE_BIT, h, nullptr};
    must_vk(vkImportSemaphoreWin32HandleKHR(vk, &in), what);
    CloseHandle(h);
    return s;
}

static Picture import_picture(const wchar_t *suffix, ID3D12Resource *opened, VkFormat format, VkImageUsageFlags usage, const char *what)
{
    if (!opened) return {};
    HANDLE h = shared_handle(suffix, what);
    D3D12_RESOURCE_DESC d = opened->GetDesc();
    Picture t = make_picture(format, (uint32_t)d.Width, d.Height, usage, h, what);
    CloseHandle(h);
    return t;
}

static void import_all()   /* what open_textures has opened and checked */
{
    const VkImageUsageFlags read = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    v_scene = import_fence(LINK_F_SCENE, "import the fence SCENE");
    v_final = import_fence(LINK_F_FINAL, "import the fence FINAL");
    v_upscaled = import_fence(LINK_F_UPSCALED, "import the fence UPSCALED");
    v_read = import_fence(LINK_F_READ, "import the fence READ");
    v_t_final = import_picture(LINK_T_FINAL, t_final, VK_FORMAT_R8G8B8A8_UNORM, read, "import the texture FINAL");
    v_t_scene = import_picture(LINK_T_SCENE, t_scene, VK_FORMAT_R8G8B8A8_UNORM, read, "import the texture SCENE");
    v_t_depth = import_picture(LINK_T_DEPTH, t_depth, VK_FORMAT_R32_SFLOAT, read, "import the texture DEPTH");
    v_t_motion = import_picture(LINK_T_MOTION, t_motion, VK_FORMAT_R16G16_SFLOAT, read, "import the texture MOTION");
    v_t_reactive = import_picture(LINK_T_REACTIVE, t_reactive, VK_FORMAT_R8_UNORM, read, "import the texture REACTIVE");
    v_t_up[0] = import_picture(LINK_T_UP0, t_up[0], VK_FORMAT_R8G8B8A8_UNORM, read | VK_IMAGE_USAGE_STORAGE_BIT, "import the texture UP0");
    v_t_up[1] = import_picture(LINK_T_UP1, t_up[1], VK_FORMAT_R8G8B8A8_UNORM, read | VK_IMAGE_USAGE_STORAGE_BIT, "import the texture UP1");
    r_scene = for_ffx(v_t_scene);
    r_depth = for_ffx(v_t_depth);
    r_motion = for_ffx(v_t_motion);
    r_reactive = for_ffx(v_t_reactive);
    for (int i = 0; i < 2; i++) r_up[i] = for_ffx(v_t_up[i]);
}

/* ------------------------------------------------------------------ command buffers */

static void barrier(VkCommandBuffer list, VkImage image, VkImageLayout from, VkImageLayout to, uint32_t owner, uint32_t next)
{
    const VkAccessFlags any = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, any, any, from, to, owner, next, image, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(list, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}
static void barrier(VkCommandBuffer list, VkImage image, VkImageLayout from, VkImageLayout to) { barrier(list, image, from, to, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED); }
/* The game's pictures belong to its device in between. */
static void take(VkCommandBuffer list, const Picture &t) { if (t.image) barrier(list, t.image, GENERAL, GENERAL, VK_QUEUE_FAMILY_EXTERNAL, queues[Q_PRESENT].familyIndex); }
static void give(VkCommandBuffer list, const Picture &t) { if (t.image) barrier(list, t.image, GENERAL, GENERAL, queues[Q_PRESENT].familyIndex, VK_QUEUE_FAMILY_EXTERNAL); }

static SRWLOCK queue_lock = SRWLOCK_INIT;   /* exclusive: all queues are waited for */
struct Point { VkSemaphore fence; uint64_t value; };   /* value 0: not a fence but a plain semaphore, or left out when fence is null */

static void submit(Worker &w, VkCommandBuffer list, std::initializer_list<Point> wait, std::initializer_list<Point> then, const char *what)
{
    VkSemaphore ws[4], ss[4];
    uint64_t wv[4], sv[4];
    static const VkPipelineStageFlags stage[4] = {VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT};
    uint32_t nw = 0, ns = 0;
    for (const Point &p : wait) if (p.fence) { ws[nw] = p.fence; wv[nw++] = p.value; }
    for (const Point &p : then) if (p.fence) { ss[ns] = p.fence; sv[ns++] = p.value; }
    VkTimelineSemaphoreSubmitInfo t = {VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO, nullptr, nw, wv, ns, sv};
    VkSubmitInfo s = {VK_STRUCTURE_TYPE_SUBMIT_INFO, &t, nw, ws, stage, list ? 1u : 0u, &list, ns, ss};
    AcquireSRWLockShared(&queue_lock);
    VkResult r = vkQueueSubmit(w.queue, 1, &s, VK_NULL_HANDLE);
    ReleaseSRWLockShared(&queue_lock);
    must_vk(r, what);
}

static Slot *begin_list(Worker &w, uint32_t n, ID3D12Fence *fence)
{
    Slot &s = w.slot[n % SLOTS];
    uint32_t i = (uint32_t)(&s - w.slot);
    if (!wait_gpu(fence, s.value, w.fence_event)) return nullptr;
    if (&w == &up && s.value && s.timed) vkGetQueryPoolResults(vk, up_pool, 2 * i, 2, 16, &up_times[2 * i], 8, VK_QUERY_RESULT_64_BIT);
    s.timed = false;
    w.list = s.list;
    VkCommandBufferBeginInfo b = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
    must_vk(vkBeginCommandBuffer(w.list, &b), "vkBeginCommandBuffer");
    return &s;
}

static void make_worker(Worker &w, int queue)
{
    w.queue = queues[queue].queue;
    VkCommandPoolCreateInfo p = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, queues[queue].familyIndex};
    must_vk(vkCreateCommandPool(vk, &p, nullptr, &w.pool), "vkCreateCommandPool");
    VkCommandBufferAllocateInfo a = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, w.pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    VkSemaphoreCreateInfo c = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, nullptr, 0};
    for (Slot &s : w.slot) {
        must_vk(vkAllocateCommandBuffers(vk, &a, &s.list), "vkAllocateCommandBuffers");
        must_vk(vkCreateSemaphore(vk, &c, nullptr, &s.got), "vkCreateSemaphore");
    }
    w.fence_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    must_win(w.fence_event, "CreateEvent");
}

static void begin_upscaling(uint32_t i, uint32_t n)
{
    vkCmdResetQueryPool(up.list, up_pool, 2 * i, 2);
    for (const Picture *t : {&v_t_scene, &v_t_depth, &v_t_motion, &v_t_reactive, &v_t_up[n & 1]}) take(up.list, *t);
    vkCmdWriteTimestamp(up.list, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, up_pool, 2 * i);
}
static void end_upscaling(uint32_t i, uint32_t n)
{
    vkCmdWriteTimestamp(up.list, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, up_pool, 2 * i + 1);
    for (const Picture *t : {&v_t_scene, &v_t_depth, &v_t_motion, &v_t_reactive, &v_t_up[n & 1]}) give(up.list, *t);
    up.slot[i].timed = true;
}
