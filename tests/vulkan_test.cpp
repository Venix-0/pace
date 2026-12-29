// Phase 0 of Pace-DXR (0.5): a helper with Vulkan. Copyright (c) 2026 Venix.
// This program is the game (only its window, 60 frames a second in name) and starts itself again as the helper, which makes a Vulkan
// device, asks AMD's DLLs for Vulkan what they have for this graphics card, upscales, and generates and presents frames in the game's window.
//   vulkan_test.exe <folder with amd_fidelityfx_loader_vk.dll and the two beside it>
// Not part of build.bat: needs the Vulkan headers and AMD's (FidelityFX-SDK, Kits\FidelityFX, on the compiler's path). Neither is in this repository.
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#define VK_USE_PLATFORM_WIN32_KHR
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <api/include/vk/ffx_api_vk.h>
#include <upscalers/include/ffx_upscale.h>
#include <framegeneration/include/ffx_framegeneration.h>
#include <framegeneration/include/vk/ffx_api_framegeneration_vk.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
enum { OW = 2560, OH = 1440, RW = 1706, RH = 960 };
static double ms() { LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f); return t.QuadPart * 1000. / f.QuadPart; }
static int fails;
static bool row(const char *what, bool ok, const char *more = "") { printf("  %s  %s%s%s\n", ok ? "PASS" : "FAIL", what, *more ? ": " : "", more); fails += !ok; return ok; }
static const char *num(const char *f, double a, double b = 0, double c = 0) { static char t[4][200]; static int i; i = (i + 1) & 3; snprintf(t[i], 200, f, a, b, c); return t[i]; }
#define ALL(X) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkGetPhysicalDeviceFeatures2) X(vkEnumerateDeviceExtensionProperties) X(vkGetPhysicalDeviceMemoryProperties) \
    X(vkCreateDevice) X(vkGetDeviceProcAddr) X(vkGetDeviceQueue) X(vkCreateWin32SurfaceKHR) X(vkGetPhysicalDeviceSurfaceSupportKHR) X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) X(vkGetPhysicalDeviceSurfacePresentModesKHR) \
    X(vkCreateSwapchainKHR) X(vkCreateImage) X(vkGetImageMemoryRequirements) X(vkAllocateMemory) X(vkBindImageMemory) X(vkCreateBuffer) X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) X(vkMapMemory) \
    X(vkCreateCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkCmdPipelineBarrier) X(vkCmdClearColorImage) X(vkCmdCopyImage) X(vkCmdCopyImageToBuffer) X(vkCreateFence) X(vkWaitForFences) X(vkResetFences) \
    X(vkCreateSemaphore) X(vkQueueSubmit) X(vkQueueWaitIdle) X(vkDeviceWaitIdle) X(vkCreateQueryPool) X(vkCmdResetQueryPool) X(vkCmdWriteTimestamp) X(vkGetQueryPoolResults)
#define X(f) static PFN_##f f;
ALL(X)
#undef X
static VkInstance inst; static VkPhysicalDevice phys; static VkDevice dev; static VkQueue q; static uint32_t fam; static VkPhysicalDeviceProperties prop;
static VkCommandBuffer cmd[3]; static VkFence fence[3];
struct Img { VkImage i; VkImageCreateInfo ci; };
static uint32_t memory(uint32_t bits, VkMemoryPropertyFlags want) { VkPhysicalDeviceMemoryProperties m; vkGetPhysicalDeviceMemoryProperties(phys, &m); for (uint32_t i = 0; i < m.memoryTypeCount; i++) if (bits >> i & 1 && (m.memoryTypes[i].propertyFlags & want) == want) return i; return 0; }
static Img image(VkFormat f, uint32_t w, uint32_t h) {
    Img r = {}; r.ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO; r.ci.imageType = VK_IMAGE_TYPE_2D; r.ci.format = f; r.ci.extent = {w, h, 1}; r.ci.mipLevels = r.ci.arrayLayers = 1; r.ci.samples = VK_SAMPLE_COUNT_1_BIT;
    r.ci.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    vkCreateImage(dev, &r.ci, nullptr, &r.i); VkMemoryRequirements m; vkGetImageMemoryRequirements(dev, r.i, &m);
    VkMemoryAllocateInfo a = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, m.size, memory(m.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)}; VkDeviceMemory mem; vkAllocateMemory(dev, &a, nullptr, &mem); vkBindImageMemory(dev, r.i, mem, 0); return r;
}
static void barrier(VkCommandBuffer c, VkImage i, VkImageLayout a, VkImageLayout b) {
    VkImageMemoryBarrier x = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, a, b, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, i, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &x);
}
static void begin(VkCommandBuffer c) { VkCommandBufferBeginInfo b = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr}; vkBeginCommandBuffer(c, &b); }
static VkResult submit(VkCommandBuffer c, VkSemaphore wait, VkSemaphore signal, VkFence f) {
    vkEndCommandBuffer(c); VkPipelineStageFlags st = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT; VkSubmitInfo s = {}; s.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO; s.commandBufferCount = 1; s.pCommandBuffers = &c; s.pWaitDstStageMask = &st;
    if (wait) { s.waitSemaphoreCount = 1; s.pWaitSemaphores = &wait; } if (signal) { s.signalSemaphoreCount = 1; s.pSignalSemaphores = &signal; }
    return vkQueueSubmit(q, 1, &s, f);
}
static const VkImageLayout GEN = VK_IMAGE_LAYOUT_GENERAL;
static FfxApiResource res(const Img &i, uint32_t state = FFX_API_RESOURCE_STATE_UNORDERED_ACCESS) { return ffxApiGetResourceVK((void *)i.i, ffxApiGetImageResourceDescriptionVK(i.i, i.ci, 0), state); }
// ---- AMD's API
static PfnFfxCreateContext make; static PfnFfxDestroyContext drop; static PfnFfxQuery ask; static PfnFfxConfigure set; static PfnFfxDispatch run; static VkDeviceContext vdc;
static std::string versions(uint64_t what) {
    ffxQueryDescGetVersions v = {}; v.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS; v.createDescType = what; v.device = &vdc; uint64_t n = 0; v.outputCount = &n; ask(nullptr, &v.header);
    std::vector<uint64_t> id(n); std::vector<const char *> name(n); v.versionIds = id.data(); v.versionNames = name.data(); if (n) ask(nullptr, &v.header);
    std::string s; for (uint64_t i = 0; i < n; i++) s += (i ? ", " : "") + std::string(name[i] ? name[i] : "?"); return s;
}
static std::string used(ffxContext *c) { ffxQueryGetProviderVersion v = {}; v.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION; return !ask(c, &v.header) && v.versionName ? v.versionName : "not told"; }
static void message(uint32_t type, const wchar_t *m) { static int n; if (n++ < 12) printf("        AMD (%u): %ls\n", type, m); }
static ffxReturnCode_t generate(ffxDispatchDescFrameGeneration *d, void *c) { return run((ffxContext *)c, &d->header); }

static bool device(HWND w, VkSurfaceKHR *surface, uint32_t fams[4], uint32_t idx[4]) {
    auto get = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(LoadLibraryW(L"vulkan-1.dll"), "vkGetInstanceProcAddr");
    static const char *const ie[] = {"VK_KHR_surface", "VK_KHR_win32_surface", "VK_KHR_get_surface_capabilities2"};
    VkApplicationInfo app = {}; app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO; app.apiVersion = VK_API_VERSION_1_3; VkInstanceCreateInfo ic = {}; ic.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO; ic.pApplicationInfo = &app; ic.enabledExtensionCount = 3; ic.ppEnabledExtensionNames = ie;
    if (((PFN_vkCreateInstance)get(nullptr, "vkCreateInstance"))(&ic, nullptr, &inst)) return false;
#define X(f) f = (PFN_##f)get(inst, #f);
    ALL(X)
#undef X
    uint32_t n = 1; vkEnumeratePhysicalDevices(inst, &n, &phys); vkGetPhysicalDeviceProperties(phys, &prop);
    printf("        Vulkan %u.%u.%u, %s\n", VK_API_VERSION_MAJOR(prop.apiVersion), VK_API_VERSION_MINOR(prop.apiVersion), VK_API_VERSION_PATCH(prop.apiVersion), prop.deviceName);
    VkWin32SurfaceCreateInfoKHR sc = {}; sc.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR; sc.hinstance = GetModuleHandleW(nullptr); sc.hwnd = w; VkResult r = vkCreateWin32SurfaceKHR(inst, &sc, nullptr, surface);
    if (!row("a surface on the other process' window", !r, num("%.0f", r))) return false;
    n = 16; VkQueueFamilyProperties qf[16]; vkGetPhysicalDeviceQueueFamilyProperties(phys, &n, qf); uint32_t taken[16] = {};
    static const VkQueueFlags WANT[4] = {VK_QUEUE_GRAPHICS_BIT, VK_QUEUE_COMPUTE_BIT, 0, 0};   // game, async, present, acquire
    for (uint32_t i = 0; i < n; i++) { VkBool32 can = 0; vkGetPhysicalDeviceSurfaceSupportKHR(phys, i, *surface, &can); printf("        queue family %u: %u queues, flags %x, %s\n", i, qf[i].queueCount, qf[i].queueFlags, can ? "can present" : "cannot present"); }
    for (int k = 0; k < 4; k++) {
        int best = -1;
        for (uint32_t i = 0; i < n; i++) {
            VkBool32 can = 0; vkGetPhysicalDeviceSurfaceSupportKHR(phys, i, *surface, &can);
            if ((qf[i].queueFlags & WANT[k]) != WANT[k] || taken[i] >= qf[i].queueCount || (k == 2 && (!can || !(qf[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT)))) || (k == 1 && qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT && taken[i])) continue;
            best = (int)i; break;
        }
        if (best < 0) { row("queues for game, async, present and acquire", false, num("no. %.0f missing", k)); return false; }
        fams[k] = (uint32_t)best; idx[k] = taken[best]++;
    }
    fam = fams[0];
    n = 0; vkEnumerateDeviceExtensionProperties(phys, nullptr, &n, nullptr); std::vector<VkExtensionProperties> have(n); vkEnumerateDeviceExtensionProperties(phys, nullptr, &n, have.data());
    auto has = [&](const char *e) { for (auto &h : have) if (!strcmp(h.extensionName, e)) return true; return false; };
    static VkPhysicalDeviceFeatures2 f2; static VkPhysicalDeviceVulkan11Features f11; static VkPhysicalDeviceVulkan12Features f12; static VkPhysicalDeviceVulkan13Features f13; static VkPhysicalDeviceCooperativeMatrixFeaturesKHR cm; static VkPhysicalDeviceShaderFloat8FeaturesEXT f8;
    static VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR csd; static VkPhysicalDeviceCoherentMemoryFeaturesAMD coh; static VkPhysicalDevicePresentIdFeaturesKHR pid; static VkPhysicalDevicePresentWaitFeaturesKHR pw;
    f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2; f11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES; f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES; f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    f2.pNext = &f11; f11.pNext = &f12; f12.pNext = &f13; void **end = &f13.pNext; std::vector<const char *> ext;
    auto feature = [&](const char *e, auto *s, VkStructureType t) { if (!has(e)) return; ext.push_back(e); s->sType = t; *end = s; end = &s->pNext; };
    feature("VK_KHR_cooperative_matrix", &cm, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR); feature("VK_EXT_shader_float8", &f8, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT8_FEATURES_EXT);
    feature("VK_KHR_compute_shader_derivatives", &csd, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR); feature("VK_AMD_device_coherent_memory", &coh, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COHERENT_MEMORY_FEATURES_AMD);
    feature("VK_KHR_present_id", &pid, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR); feature("VK_KHR_present_wait", &pw, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR);
    for (const char *e : {"VK_KHR_swapchain", "VK_EXT_hdr_metadata", "VK_AMD_buffer_marker", "VK_EXT_full_screen_exclusive", "VK_KHR_external_memory_win32", "VK_KHR_external_semaphore_win32", "VK_EXT_memory_budget"}) if (has(e)) ext.push_back(e);
    vkGetPhysicalDeviceFeatures2(phys, &f2); f2.features.robustBufferAccess = 0;
    printf("        cooperative matrix %s, float8 %s, VK_AMD_anti_lag %s\n", cm.cooperativeMatrix ? "yes" : "no", f8.shaderFloat8 ? "yes" : "no", has("VK_AMD_anti_lag") ? "yes" : "no");
    std::vector<VkDeviceQueueCreateInfo> qi; float one[8] = {1, 1, 1, 1, 1, 1, 1, 1}; for (uint32_t i = 0; i < 16; i++) if (taken[i]) { VkDeviceQueueCreateInfo a = {}; a.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO; a.queueFamilyIndex = i; a.queueCount = taken[i]; a.pQueuePriorities = one; qi.push_back(a); }
    VkDeviceCreateInfo dc = {}; dc.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO; dc.pNext = &f2; dc.queueCreateInfoCount = (uint32_t)qi.size(); dc.pQueueCreateInfos = qi.data(); dc.enabledExtensionCount = (uint32_t)ext.size(); dc.ppEnabledExtensionNames = ext.data();
    r = vkCreateDevice(phys, &dc, nullptr, &dev); if (!row("a Vulkan device", !r, num("%.0f", r))) return false;
    vkGetDeviceQueue(dev, fam, idx[0], &q); vdc = {dev, phys, vkGetDeviceProcAddr};
    VkCommandPoolCreateInfo pc = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, fam}; VkCommandPool pool; vkCreateCommandPool(dev, &pc, nullptr, &pool); VkCommandBufferAllocateInfo ca = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 3}; vkAllocateCommandBuffers(dev, &ca, cmd);
    VkFenceCreateInfo fc = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT}; for (auto &f : fence) vkCreateFence(dev, &fc, nullptr, &f);
    return true;
}
static int helper(HWND w, const wchar_t *folder) {
    VkSurfaceKHR surface; uint32_t fams[4], idx[4]; wchar_t p[MAX_PATH]; swprintf(p, MAX_PATH, L"%ls\\amd_fidelityfx_loader_vk.dll", folder);
    if (!device(w, &surface, fams, idx)) return 1;
    HMODULE m = LoadLibraryExW(p, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH); if (!row("AMD's loader for Vulkan", m != nullptr, num("%.0f", GetLastError()))) return 1;
    make = (PfnFfxCreateContext)(void *)GetProcAddress(m, "ffxCreateContext"); drop = (PfnFfxDestroyContext)(void *)GetProcAddress(m, "ffxDestroyContext"); ask = (PfnFfxQuery)(void *)GetProcAddress(m, "ffxQuery"); set = (PfnFfxConfigure)(void *)GetProcAddress(m, "ffxConfigure"); run = (PfnFfxDispatch)(void *)GetProcAddress(m, "ffxDispatch");
    std::string a = versions(FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE), b = versions(FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION), c = versions(FFX_API_CREATE_CONTEXT_DESC_TYPE_FGSWAPCHAIN_VK);
    row("upscalers for this graphics card", !a.empty(), a.c_str()); row("frame generation for this graphics card", !b.empty(), b.c_str()); row("swapchains for this graphics card", !c.empty(), c.c_str());
    // ---- the upscaler
    ffxCreateBackendVKDesc be = {}; be.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK; be.deviceContext = vdc;
    ffxCreateContextDescUpscale u = {}; u.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE; u.header.pNext = &be.header; u.flags = FFX_UPSCALE_ENABLE_AUTO_EXPOSURE; u.maxRenderSize = {RW, RH}; u.maxUpscaleSize = {OW, OH}; u.fpMessage = message;
    ffxContext up = nullptr, fg = nullptr, sw = nullptr; double t0 = ms(); ffxReturnCode_t r = make(&up, &u.header, nullptr);
    if (row("the upscaler is made", !r, num("code %.0f, %.0f ms", r, ms() - t0))) printf("        it is %s\n", used(&up).c_str());
    Img color = image(VK_FORMAT_R8G8B8A8_UNORM, RW, RH), depth = image(VK_FORMAT_R32_SFLOAT, RW, RH), mv = image(VK_FORMAT_R16G16_SFLOAT, RW, RH), out = image(VK_FORMAT_R8G8B8A8_UNORM, OW, OH);
    VkQueryPoolCreateInfo qp = {}; qp.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO; qp.queryType = VK_QUERY_TYPE_TIMESTAMP; qp.queryCount = 6; VkQueryPool pool; vkCreateQueryPool(dev, &qp, nullptr, &pool);
    auto world = [&](VkCommandBuffer c, int f) {   // a plain colour: the middle pixel is known
        VkImageSubresourceRange one = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}; VkClearColorValue k = {{.25f, .5f, .75f, 1}}, d = {{.5f, 0, 0, 0}}, z = {{0, 0, 0, 0}};
        for (auto i : {color.i, depth.i, mv.i, out.i}) barrier(c, i, f ? GEN : VK_IMAGE_LAYOUT_UNDEFINED, GEN);
        vkCmdClearColorImage(c, color.i, GEN, &k, 1, &one); vkCmdClearColorImage(c, depth.i, GEN, &d, 1, &one); vkCmdClearColorImage(c, mv.i, GEN, &z, 1, &one);
        for (auto i : {color.i, depth.i, mv.i}) barrier(c, i, GEN, GEN);
    };
    auto upscale = [&](VkCommandBuffer c, int f) {
        ffxDispatchDescUpscale d = {}; d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE; d.commandList = c; d.color = res(color); d.depth = res(depth); d.motionVectors = res(mv); d.output = res(out); d.motionVectorScale = {1, 1}; d.renderSize = {RW, RH}; d.upscaleSize = {OW, OH};
        d.jitterOffset = {(f * 7 % 16) / 16.f - .5f, (f * 5 % 16) / 16.f - .5f}; d.frameTimeDelta = 16.7f; d.preExposure = 1; d.reset = !f; d.cameraNear = .1f; d.cameraFar = 10000; d.cameraFovAngleVertical = 1; d.viewSpaceToMetersFactor = 1; return run(&up, &d.header);
    };
    if (!r) {
        std::vector<double> gpu; ffxReturnCode_t bad = 0;
        for (int f = 0; f < 120; f++) {
            vkResetFences(dev, 1, fence); begin(cmd[0]); vkCmdResetQueryPool(cmd[0], pool, 0, 2); world(cmd[0], f); vkCmdWriteTimestamp(cmd[0], VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, pool, 0); if (ffxReturnCode_t e = upscale(cmd[0], f)) bad = e;
            vkCmdWriteTimestamp(cmd[0], VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, pool, 1); submit(cmd[0], VK_NULL_HANDLE, VK_NULL_HANDLE, fence[0]); vkWaitForFences(dev, 1, fence, VK_TRUE, 3000000000ull);
            uint64_t t[2] = {}; vkGetQueryPoolResults(dev, pool, 0, 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT); if (f >= 20) gpu.push_back((double)(t[1] - t[0]) * prop.limits.timestampPeriod / 1e6);
        }
        std::sort(gpu.begin(), gpu.end());
        VkBufferCreateInfo bc = {}; bc.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO; bc.size = 4; bc.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT; VkBuffer bu; vkCreateBuffer(dev, &bc, nullptr, &bu); VkMemoryRequirements mr; vkGetBufferMemoryRequirements(dev, bu, &mr);
        VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, mr.size, memory(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)}; VkDeviceMemory me; vkAllocateMemory(dev, &ma, nullptr, &me); vkBindBufferMemory(dev, bu, me, 0); uint32_t *px; vkMapMemory(dev, me, 0, 4, 0, (void **)&px);
        begin(cmd[0]); barrier(cmd[0], out.i, GEN, GEN); VkBufferImageCopy ic = {0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {OW / 2, OH / 2, 0}, {1, 1, 1}}; vkCmdCopyImageToBuffer(cmd[0], out.i, GEN, bu, 1, &ic); submit(cmd[0], VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE); vkQueueWaitIdle(q);
        uint32_t v = *px; bool near_ = abs((int)(v & 255) - 64) < 6 && abs((int)(v >> 8 & 255) - 128) < 6 && abs((int)(v >> 16 & 255) - 191) < 6; char t[120]; snprintf(t, sizeof t, "middle pixel %08x, 40bf8040 or close expected but for its alpha, last error %u", v, bad); row("it upscales", near_ && !bad, t);
        printf("        1706x960 to 2560x1440: %.2f ms of the graphics card (middle of %zu)\n", gpu[gpu.size() / 2], gpu.size());
    }
    // ---- frame generation in the game's window
    VkSurfaceCapabilitiesKHR cap; vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys, surface, &cap);
    VkPresentModeKHR pm[8]; uint32_t npm = 8; vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &npm, pm); bool tear = false; for (uint32_t i = 0; i < npm; i++) tear |= pm[i] == VK_PRESENT_MODE_IMMEDIATE_KHR;
    VkSwapchainCreateInfoKHR ci = {}; ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR; ci.surface = surface; ci.minImageCount = 3; ci.imageFormat = VK_FORMAT_B8G8R8A8_UNORM; ci.imageExtent = cap.currentExtent; ci.imageArrayLayers = 1; ci.preTransform = cap.currentTransform; ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR; ci.clipped = VK_TRUE;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT; ci.presentMode = tear ? VK_PRESENT_MODE_IMMEDIATE_KHR : VK_PRESENT_MODE_FIFO_KHR;
    ffxCreateContextDescFrameGenerationSwapChainVersionVK sv = {}; sv.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_VK; sv.version = FFX_FRAMEGENERATION_SWAPCHAIN_VK_VERSION;
    VkSwapchainKHR chain = VK_NULL_HANDLE; ffxCreateContextDescFrameGenerationSwapChainVK sc = {}; sc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FGSWAPCHAIN_VK; sc.header.pNext = &sv.header; sc.physicalDevice = phys; sc.device = dev; sc.swapchain = &chain; sc.createInfo = ci;
    VkQueueInfoFFXAPI qs[4]; for (int i = 0; i < 4; i++) { vkGetDeviceQueue(dev, fams[i], idx[i], &qs[i].queue); qs[i].familyIndex = fams[i]; qs[i].submitFunc = nullptr; } sc.gameQueue = qs[0]; sc.asyncComputeQueue = qs[1]; sc.presentQueue = qs[2]; sc.imageAcquireQueue = qs[3];
    r = make(&sw, &sc.header, nullptr); if (!row("frame generation's swapchain in the other process' window", !r && chain, num("code %.0f, %.0f x %.0f", r, cap.currentExtent.width, cap.currentExtent.height))) return fails; printf("        it is %s\n", used(&sw).c_str());
    ffxQueryDescSwapchainReplacementFunctionsVK fn = {}; fn.header.type = FFX_API_QUERY_DESC_TYPE_FGSWAPCHAIN_FUNCTIONS_VK; r = ask(&sw, &fn.header); if (!row("its functions", !r && fn.pOutQueuePresentKHR, num("code %.0f", r))) return fails;
    ffxCreateContextDescFrameGeneration g = {}; g.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION; g.header.pNext = &be.header; g.displaySize = {cap.currentExtent.width, cap.currentExtent.height}; g.maxRenderSize = {RW, RH}; g.backBufferFormat = FFX_API_SURFACE_FORMAT_B8G8R8A8_UNORM;
    r = make(&fg, &g.header, nullptr); if (!row("frame generation is made", !r, num("code %.0f", r))) return fails; printf("        it is %s\n", used(&fg).c_str());
    uint32_t n = 8; VkImage bb[8]; fn.pOutGetSwapchainImagesKHR(dev, chain, &n, bb); VkSemaphore got[3], done[8]; VkSemaphoreCreateInfo se = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, nullptr, 0}; for (auto &s : got) vkCreateSemaphore(dev, &se, nullptr, &s); for (auto &s : done) vkCreateSemaphore(dev, &se, nullptr, &s);
    for (int gen = 0; gen < 2; gen++) {
        uint64_t before = 0; double start = 0, next = ms(), worst = 0; ffxReturnCode_t bad = 0; VkResult vb = VK_SUCCESS; const int N = 300;
        for (int f = 0; f < N; f++) {
            if (f == 60) { start = ms(); before = fn.pOutGetLastPresentCountFFXAPI(chain); }
            while (ms() < next) Sleep(0);
            next += 1000. / 60;
            int s = f % 3; double t1 = ms(); vkWaitForFences(dev, 1, &fence[s], VK_TRUE, 3000000000ull); vkResetFences(dev, 1, &fence[s]); uint32_t i = 0; VkResult e = fn.pOutAcquireNextImageKHR(dev, chain, 3000000000ull, got[s], VK_NULL_HANDLE, &i); if (e) vb = e; if (e < 0) break;
            uint64_t id = (uint64_t)(gen * N + f + 1); ffxConfigureDescFrameGeneration cf = {}; cf.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION; cf.swapChain = (void *)chain; cf.frameGenerationCallback = generate; cf.frameGenerationCallbackUserContext = &fg; cf.frameGenerationEnabled = gen; cf.frameID = id; cf.generationRect = {0, 0, (int32_t)cap.currentExtent.width, (int32_t)cap.currentExtent.height};
            if (ffxReturnCode_t x = set(&fg, &cf.header)) bad = x;
            begin(cmd[s]); world(cmd[s], f + gen + 1); if (up) upscale(cmd[s], f);
            ffxDispatchDescFrameGenerationPrepareV2 pr = {}; pr.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2; pr.frameID = id; pr.commandList = cmd[s]; pr.renderSize = {RW, RH}; pr.motionVectorScale = {1, 1}; pr.frameTimeDelta = 16.7f; pr.reset = !f; pr.cameraNear = .1f; pr.cameraFar = 10000; pr.cameraFovAngleVertical = 1; pr.viewSpaceToMetersFactor = 1; pr.depth = res(depth); pr.motionVectors = res(mv);
            pr.cameraUp[1] = pr.cameraRight[0] = pr.cameraForward[2] = 1; if (gen) if (ffxReturnCode_t x = run(&fg, &pr.header)) bad = x;
            barrier(cmd[s], out.i, GEN, GEN); barrier(cmd[s], bb[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL); VkImageCopy co = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {std::min<uint32_t>(OW, cap.currentExtent.width), std::min<uint32_t>(OH, cap.currentExtent.height), 1}};
            vkCmdCopyImage(cmd[s], out.i, GEN, bb[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &co); barrier(cmd[s], bb[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
            if (VkResult x = submit(cmd[s], got[s], done[i], fence[s])) vb = x;
            VkPresentInfoKHR pi = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, nullptr, 1, &done[i], 1, &chain, &i, nullptr}; e = fn.pOutQueuePresentKHR(q, &pi); if (e) vb = e; if (e < 0) break; worst = std::max(worst, ms() - t1);
        }
        double sec = (ms() - start) / 1000; uint64_t shown = fn.pOutGetLastPresentCountFFXAPI(chain) - before; char t[200];
        snprintf(t, sizeof t, "%.0f frames a second made, %.0f shown, longest frame of the helper %.1f ms, AMD's last error %u, Vulkan's %d", 240 / sec, (double)shown / sec, worst, bad, vb);
        row(gen ? "with frame generation" : "without frame generation", !bad && vb >= 0 && (gen ? shown > 440 : shown > 220 && shown < 260), t);
    }
    ffxDispatchDescFrameGenerationSwapChainWaitForPresentsVK wp = {}; wp.header.type = FFX_API_DISPATCH_DESC_TYPE_FGSWAPCHAIN_WAIT_FOR_PRESENTS_VK; run(&sw, &wp.header); vkDeviceWaitIdle(dev);
    ffxConfigureDescFrameGeneration cf = {}; cf.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION; cf.swapChain = (void *)chain; set(&fg, &cf.header); vkDeviceWaitIdle(dev); drop(&fg, nullptr); drop(&sw, nullptr); if (up) drop(&up, nullptr);
    row("everything is let go", true); return fails;
}
// The way back to today's helper: a Direct3D 12 swapchain where Vulkan has just presented
static int after(HWND w) {
    IDXGIFactory4 *f; ID3D12Device *d; ID3D12CommandQueue *c; IDXGISwapChain1 *s = nullptr; D3D12_COMMAND_QUEUE_DESC qd = {}; RECT r; GetClientRect(w, &r);
    HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&f)); if (SUCCEEDED(hr)) hr = D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&d)); if (SUCCEEDED(hr)) hr = d->CreateCommandQueue(&qd, IID_PPV_ARGS(&c));
    DXGI_SWAP_CHAIN_DESC1 sd = {}; sd.Width = (UINT)r.right; sd.Height = (UINT)r.bottom; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 3; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    if (SUCCEEDED(hr)) hr = f->CreateSwapChainForHwnd(c, w, &sd, nullptr, nullptr, &s);
    for (int i = 0; i < 30 && SUCCEEDED(hr); i++) hr = s->Present(1, 0);
    char t[40]; snprintf(t, sizeof t, "0x%08lx", (unsigned long)hr); row("then another process presents with Direct3D 12 in the game's window", hr == S_OK, t); return fails;
}
// A window of its own over the game's for each helper, as child_window in pace_bridge.c: Windows lets nobody else present in one that a
// process has presented in, not even after that process has ended (0x80070005, with Direct3D 12 as with Vulkan)
static bool child(const wchar_t *what, HWND game, const wchar_t *folder, DWORD kill_after, DWORD *code) {
    HWND w = CreateWindowExW(WS_EX_NOPARENTNOTIFY | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, L"vulkan_test", L"", WS_CHILD | WS_DISABLED | WS_VISIBLE, 0, 0, OW, OH, game, nullptr, GetModuleHandleW(nullptr), nullptr);
    wchar_t me[MAX_PATH], line[1200]; GetModuleFileNameW(nullptr, me, MAX_PATH); swprintf(line, 1200, L"\"%ls\" %ls %llu \"%ls\"", me, what, (unsigned long long)(UINT_PTR)w, folder);
    STARTUPINFOW si = {}; si.cb = sizeof si; si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE); si.hStdError = GetStdHandle(STD_ERROR_HANDLE); SetHandleInformation(si.hStdOutput, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT); PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(me, line, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) return false;
    double t0 = ms(); MSG m; while (MsgWaitForMultipleObjects(1, &pi.hProcess, FALSE, 100, QS_ALLINPUT) != WAIT_OBJECT_0) { while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m); if (ms() - t0 > kill_after) TerminateProcess(pi.hProcess, 99); }
    GetExitCodeProcess(pi.hProcess, code); DestroyWindow(w); return true;
}
static LRESULT CALLBACK proc(HWND a, UINT m, WPARAM b, LPARAM c) { return DefWindowProcW(a, m, b, c); }
int wmain(int argc, wchar_t **argv) {
    setvbuf(stdout, nullptr, _IONBF, 0); SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc == 4 && !lstrcmpW(argv[1], L"helper")) ExitProcess((UINT)helper((HWND)(UINT_PTR)_wcstoui64(argv[2], nullptr, 10), argv[3]));
    if (argc == 4 && !lstrcmpW(argv[1], L"after")) ExitProcess((UINT)after((HWND)(UINT_PTR)_wcstoui64(argv[2], nullptr, 10)));
    if (argc < 2) return 2;
    WNDCLASSW wc = {}; wc.lpfnWndProc = proc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"vulkan_test"; RegisterClassW(&wc);
    HWND w = CreateWindowExW(WS_EX_NOACTIVATE, wc.lpszClassName, L"vulkan_test", WS_POPUP | WS_VISIBLE, 0, 0, OW, OH, nullptr, nullptr, wc.hInstance, nullptr);
    DWORD code, back, cut, again;
    if (!child(L"helper", w, argv[1], 60000, &code) || !child(L"after", w, argv[1], 20000, &back)) return 2;
    puts("the same with the helper killed in the middle of its frames");
    if (!child(L"helper", w, argv[1], 7000, &cut) || !child(L"after", w, argv[1], 20000, &again)) return 2;
    printf("ended with %lu, %lu, killed %lu, %lu (0, 0, 99, 0: all passed)\n", code, back, cut, again); return code || back || cut != 99 || again;
}
