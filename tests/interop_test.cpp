/* Phase 0 of Pace-DXR: can two processes share pictures and fences when the game's Direct3D 11 is another one than Microsoft's?
   Copyright (c) 2026 Venix

   interop_test.exe          the game's side: takes the d3d11.dll that lies beside it (DXVK's, or none: Windows' own) and starts itself
                             again as the helper, which always takes Windows' own Direct3D 12
   interop_test.exe on12     the same with the game's device made by D3D11On12CreateDevice
   interop_test.exe [on12] vk   a helper with Vulkan instead of Direct3D 12
   interop_test.exe bridge   with DXVK's d3d11.dll: a picture of Direct3D 12 opened by Vulkan calls on DXVK's own device, and what copies
                             through the processor's memory would cost at 3440x1440
   Not part of build.bat: needs the Vulkan headers (github.com/KhronosGroup/Vulkan-Headers, include\ on the compiler's path).
   A handle that was given out proves nothing: PASS needs the right pixels both ways, and a wait that was queued before the signal. */
#define WIDL_EXPLICIT_AGGREGATE_RETURNS
#define NOMINMAX
#include <windows.h>
#define VK_USE_PLATFORM_WIN32_KHR
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <d3d11_4.h>
#include <d3d11on12.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <cmath>
#include <cstdio>
#include <cstring>

enum { W = 640, H = 360, KINDS = 4 };
static const struct { DXGI_FORMAT f; const char *name; UINT bytes; } KIND[KINDS] = {   /* what pace_link.h shares */
    {DXGI_FORMAT_R8G8B8A8_UNORM, "R8G8B8A8_UNORM", 4}, {DXGI_FORMAT_R32_FLOAT, "R32_FLOAT", 4}, {DXGI_FORMAT_R16G16_FLOAT, "R16G16_FLOAT", 4}, {DXGI_FORMAT_R8_UNORM, "R8_UNORM", 1}};
enum { ASK_OPEN_TEX, ASK_READ, ASK_WRITE, ASK_MAKE_TEX, ASK_OPEN_FENCE, ASK_MAKE_FENCE, ASK_SIGNAL, ASK_REACHED, ASK_WAIT_THEN_SIGNAL, ASK_END };
enum { BY_11, BY_12, BY_WINDOWS_11, BY_OLD_HANDLE };   /* who made the picture */
#define ANSWER 4000   /* ms */
struct Talk {              /* one question at a time */
    HANDLE ask, done, other;   /* as the helper has them; other: the game's process */
    int what, kind, maker, vulkan;
    HANDLE handle, handle2; wchar_t name[80];
    UINT64 value, value2;
    HRESULT hr;
    unsigned pixel;
};
static int fails;
static void row(const char *what, bool ok, const char *more = "") { printf("  %-4s  %s%s%s\n", ok ? "PASS" : "FAIL", what, *more ? ": " : "", more); fflush(stdout); if (!ok) fails++; }
static const char *hex(HRESULT hr) { static char t[4][24]; static int n; char *p = t[n++ & 3]; snprintf(p, 24, "0x%08lx", (unsigned long)hr); return p; }
static void system_dll(const wchar_t *name, wchar_t *path) { GetSystemDirectoryW(path, MAX_PATH - 20); lstrcatW(path, L"\\"); lstrcatW(path, name); }
static double ms() { LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f); return (double)t.QuadPart * 1000 / (double)f.QuadPart; }

/* ------------------------------------------------------------------ Direct3D 12: the helper's side */
static ID3D12Device *d12; static ID3D12CommandQueue *queue; static ID3D12CommandAllocator *alloc; static ID3D12GraphicsCommandList *list;
static ID3D12Fence *own; static UINT64 own_at; static ID3D12Resource *back, *up;
static void barrier(ID3D12Resource *r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b)
{
    D3D12_RESOURCE_BARRIER x = {};
    x.Transition.pResource = r; x.Transition.Subresource = 0; x.Transition.StateBefore = a; x.Transition.StateAfter = b;
    list->ResourceBarrier(1, &x);
}
static HRESULT open12()
{
    wchar_t p[MAX_PATH];
    system_dll(L"d3d12.dll", p); HMODULE m = LoadLibraryW(p);
    system_dll(L"dxgi.dll", p); HMODULE g = LoadLibraryW(p);
    auto make = (decltype(&D3D12CreateDevice))(void *)GetProcAddress(m, "D3D12CreateDevice");
    auto fac = (decltype(&CreateDXGIFactory2))(void *)GetProcAddress(g, "CreateDXGIFactory2");
    IDXGIFactory4 *f = nullptr; IDXGIAdapter1 *a = nullptr;
    HRESULT hr = make && fac ? fac(0, IID_PPV_ARGS(&f)) : E_FAIL;
    if (SUCCEEDED(hr)) hr = f->EnumAdapters1(0, &a);
    if (SUCCEEDED(hr)) hr = make(a, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&d12));
    D3D12_COMMAND_QUEUE_DESC q = {};
    if (SUCCEEDED(hr)) hr = d12->CreateCommandQueue(&q, IID_PPV_ARGS(&queue));
    if (SUCCEEDED(hr)) hr = d12->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc));
    if (SUCCEEDED(hr)) hr = d12->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, nullptr, IID_PPV_ARGS(&list));
    if (SUCCEEDED(hr)) list->Close();
    if (SUCCEEDED(hr)) hr = d12->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&own));
    for (int i = 0; i < 2 && SUCCEEDED(hr); i++) {
        D3D12_HEAP_PROPERTIES h = {i ? D3D12_HEAP_TYPE_UPLOAD : D3D12_HEAP_TYPE_READBACK, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 0, 0};
        D3D12_RESOURCE_DESC d = {};
        d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = (UINT64)4096 * H; d.Height = d.DepthOrArraySize = d.MipLevels = 1; d.SampleDesc.Count = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        hr = d12->CreateCommittedResource(&h, D3D12_HEAP_FLAG_NONE, &d, i ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(i ? &up : &back));
    }
    return hr;
}
static HRESULT make_tex12(int kind, ID3D12Resource **t, HANDLE *h)
{
    D3D12_HEAP_PROPERTIES heap = {D3D12_HEAP_TYPE_DEFAULT, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 0, 0};
    D3D12_RESOURCE_DESC d = {};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = W; d.Height = H; d.DepthOrArraySize = d.MipLevels = 1; d.Format = KIND[kind].f; d.SampleDesc.Count = 1;
    d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS | D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
    HRESULT hr = d12->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_SHARED, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(t));
    return SUCCEEDED(hr) ? d12->CreateSharedHandle(*t, nullptr, GENERIC_ALL, nullptr, h) : hr;
}
/* the texture's middle pixel, or a whole texture of one value; every pixel is looked at: -1 if they differ */
static HRESULT copy12(ID3D12Resource *t, int kind, bool write, unsigned &pixel)
{
    D3D12_TEXTURE_COPY_LOCATION a = {}, b = {};
    a.pResource = t; a.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    b.pResource = write ? up : back; b.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    b.PlacedFootprint.Footprint = {KIND[kind].f, W, H, 1, 4096};
    unsigned char *m = nullptr;
    if (write) {
        up->Map(0, nullptr, (void **)&m);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) memcpy(m + y * 4096 + x * KIND[kind].bytes, &pixel, KIND[kind].bytes);
        up->Unmap(0, nullptr);
    }
    D3D12_RESOURCE_STATES s = write ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_COPY_SOURCE;
    alloc->Reset(); list->Reset(alloc, nullptr);
    barrier(t, D3D12_RESOURCE_STATE_COMMON, s);
    list->CopyTextureRegion(write ? &a : &b, 0, 0, 0, write ? &b : &a, nullptr);
    barrier(t, s, D3D12_RESOURCE_STATE_COMMON);
    HRESULT hr = list->Close();
    if (FAILED(hr)) return hr;
    ID3D12CommandList *l[] = {list};
    queue->ExecuteCommandLists(1, l); queue->Signal(own, ++own_at);
    for (double t0 = ms(); own->GetCompletedValue() < own_at; Sleep(0)) if (ms() - t0 > 2000) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    if (FAILED(hr = d12->GetDeviceRemovedReason()) || write) return hr;
    back->Map(0, nullptr, (void **)&m);
    pixel = 0; memcpy(&pixel, m + H / 2 * 4096 + W / 2 * KIND[kind].bytes, KIND[kind].bytes);
    int other = 0;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) other += memcmp(m + y * 4096 + x * KIND[kind].bytes, &pixel, KIND[kind].bytes) != 0;
    if (other) { printf("        (%d of %d pixels differ from the middle one)\n", other, W * H); pixel = 0xDEADBEEF; }
    back->Unmap(0, nullptr);
    return S_OK;
}
static int talk_quiet;

/* ------------------------------------------------------------------ Vulkan: another helper */
#define VK_ALL(X) X(vkCreateDevice) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceMemoryProperties) X(vkGetDeviceQueue) \
    X(vkCreateImage) X(vkGetImageMemoryRequirements) X(vkAllocateMemory) X(vkBindImageMemory) X(vkCreateBuffer) X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) X(vkMapMemory) \
    X(vkCreateCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkCmdPipelineBarrier) X(vkCmdCopyImageToBuffer) X(vkCmdCopyBufferToImage) X(vkCmdCopyImage) \
    X(vkQueueSubmit) X(vkQueueWaitIdle) X(vkCreateSemaphore) X(vkGetSemaphoreCounterValue) X(vkImportSemaphoreWin32HandleKHR) X(vkGetMemoryWin32HandlePropertiesKHR) \
    X(vkGetPhysicalDeviceExternalSemaphoreProperties) X(vkGetPhysicalDeviceImageFormatProperties2)
#define X(f) static PFN_##f f;
VK_ALL(X)
#undef X
static VkPhysicalDevice phys; static VkDevice vdev; static VkQueue vqueue; static VkCommandBuffer vcmd; static VkBuffer vbuf; static unsigned char *vmap;
static VkImage vimage; static VkSemaphore vfence[2];
static const VkFormat VKIND[KINDS] = {VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R32_SFLOAT, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R8_UNORM};
static HRESULT vr(VkResult r) { return r >= 0 ? S_OK : (HRESULT)(0xA0000000u | (unsigned)-(r) % 0x10000); }   /* 0xA000....: minus Vulkan's number */
static uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want)
{
    VkPhysicalDeviceMemoryProperties m; vkGetPhysicalDeviceMemoryProperties(phys, &m);
    for (uint32_t i = 0; i < m.memoryTypeCount; i++) if (bits >> i & 1 && (m.memoryTypes[i].propertyFlags & want) == want) return i;
    return 0;
}
static void vk_can()   /* what the driver says of itself */
{
    static const struct { VkExternalSemaphoreHandleTypeFlagBits t; const char *name; } S[] = {{VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_D3D12_FENCE_BIT, "D3D12 fence"}, {VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT, "opaque handle"}};
    for (auto &x : S) {
        VkSemaphoreTypeCreateInfo ty = {VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO, nullptr, VK_SEMAPHORE_TYPE_TIMELINE, 0};
        VkPhysicalDeviceExternalSemaphoreInfo i = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO, &ty, x.t};
        VkExternalSemaphoreProperties p = {VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES, nullptr, 0, 0, 0};
        vkGetPhysicalDeviceExternalSemaphoreProperties(phys, &i, &p);
        printf("        Vulkan driver, timeline semaphore as %s: %s, %s\n", x.name, p.externalSemaphoreFeatures & VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT ? "can be given out" : "cannot be given out",
               p.externalSemaphoreFeatures & VK_EXTERNAL_SEMAPHORE_FEATURE_IMPORTABLE_BIT ? "can be taken in" : "cannot be taken in");
    }
    static const struct { VkExternalMemoryHandleTypeFlagBits t; const char *name; } M[] = {{VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT, "D3D11 texture"}, {VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT, "D3D12 resource"}, {VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT, "opaque handle"}};
    for (auto &x : M) for (int k = 0; k < KINDS; k++) {
        VkPhysicalDeviceExternalImageFormatInfo e = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO, nullptr, x.t};
        VkPhysicalDeviceImageFormatInfo2 i = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2, &e, VKIND[k], VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                                              VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT, 0};
        VkExternalImageFormatProperties ep = {VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES, nullptr, {0, 0, 0}};
        VkImageFormatProperties2 p = {VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, &ep, {}};
        VkResult r = vkGetPhysicalDeviceImageFormatProperties2(phys, &i, &p);
        VkExternalMemoryFeatureFlags f = ep.externalMemoryProperties.externalMemoryFeatures;
        printf("        Vulkan driver, %s as %s: %s%s%s\n", KIND[k].name, x.name, r < 0 ? "not supported" : f & VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT ? "can be given out, " : "cannot be given out, ",
               r < 0 ? "" : f & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT ? "can be taken in" : "cannot be taken in", r >= 0 && f & VK_EXTERNAL_MEMORY_FEATURE_DEDICATED_ONLY_BIT ? ", dedicated" : "");
    }
}
static HRESULT tools_vk(uint32_t family)   /* a command buffer and memory both processors see */
{
    VkCommandPoolCreateInfo pc = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, family}; VkCommandPool pool;
    vkCreateCommandPool(vdev, &pc, nullptr, &pool);
    VkCommandBufferAllocateInfo ca = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    vkAllocateCommandBuffers(vdev, &ca, &vcmd);
    VkBufferCreateInfo bc = {}; bc.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO; bc.size = W * H * 4; bc.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    vkCreateBuffer(vdev, &bc, nullptr, &vbuf);
    VkMemoryRequirements mr; vkGetBufferMemoryRequirements(vdev, vbuf, &mr);
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, mr.size, memory_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
    VkDeviceMemory mem;
    VkResult r = vkAllocateMemory(vdev, &ma, nullptr, &mem);
    if (r) return vr(r);
    vkBindBufferMemory(vdev, vbuf, mem, 0);
    return vr(vkMapMemory(vdev, mem, 0, VK_WHOLE_SIZE, 0, (void **)&vmap));
}
static PFN_vkGetInstanceProcAddr find_vk()
{
    HMODULE m = LoadLibraryW(L"vulkan-1.dll");
    return m ? (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(m, "vkGetInstanceProcAddr") : nullptr;
}
static void functions_vk(VkInstance inst)
{
#define X(f) f = (PFN_##f)find_vk()(inst, #f);
    VK_ALL(X)
#undef X
}
static HRESULT open_vk()
{
    if (!find_vk()) return E_NOTIMPL;
    auto make = (PFN_vkCreateInstance)find_vk()(nullptr, "vkCreateInstance");
    VkApplicationInfo app = {}; app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO; app.apiVersion = VK_API_VERSION_1_2;
    VkInstanceCreateInfo ic = {}; ic.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO; ic.pApplicationInfo = &app;
    VkInstance inst;
    VkResult r = make(&ic, nullptr, &inst);
    if (r) return vr(r);
    functions_vk(inst);
    uint32_t n = 1;
    r = vkEnumeratePhysicalDevices(inst, &n, &phys);
    if (r < 0 || !n) return E_FAIL;
    static const char *const ext[] = {"VK_KHR_external_memory_win32", "VK_KHR_external_semaphore_win32"};
    float one = 1;
    VkDeviceQueueCreateInfo q = {}; q.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO; q.queueCount = 1; q.pQueuePriorities = &one;
    VkPhysicalDeviceVulkan12Features f = {}; f.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES; f.timelineSemaphore = VK_TRUE;
    VkDeviceCreateInfo dc = {}; dc.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO; dc.pNext = &f; dc.queueCreateInfoCount = 1; dc.pQueueCreateInfos = &q; dc.enabledExtensionCount = 2; dc.ppEnabledExtensionNames = ext;
    if ((r = vkCreateDevice(phys, &dc, nullptr, &vdev))) return vr(r);
    vkGetDeviceQueue(vdev, 0, 0, &vqueue);
    if (!talk_quiet) vk_can();
    return tools_vk(0);
}
static HRESULT open_tex_vk(HANDLE h, const wchar_t *name, int kind, int maker)
{
    VkExternalMemoryHandleTypeFlagBits type = maker == BY_12 ? VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT : VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT;
    VkExternalMemoryImageCreateInfo e = {VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, nullptr, (VkExternalMemoryHandleTypeFlags)type};
    VkImageCreateInfo i = {}; i.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO; i.pNext = &e; i.imageType = VK_IMAGE_TYPE_2D; i.format = VKIND[kind]; i.extent = {W, H, 1}; i.mipLevels = i.arrayLayers = 1;
    i.samples = VK_SAMPLE_COUNT_1_BIT; i.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    VkResult r = vkCreateImage(vdev, &i, nullptr, &vimage);
    if (r) return vr(r);
    VkMemoryRequirements mr; vkGetImageMemoryRequirements(vdev, vimage, &mr);
    uint32_t bits = mr.memoryTypeBits;
    if (h) { VkMemoryWin32HandlePropertiesKHR hp = {VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR, nullptr, 0}; if (!vkGetMemoryWin32HandlePropertiesKHR(vdev, type, h, &hp) && hp.memoryTypeBits & bits) bits &= hp.memoryTypeBits; }
    VkMemoryDedicatedAllocateInfo de = {VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, nullptr, vimage, VK_NULL_HANDLE};
    VkImportMemoryWin32HandleInfoKHR im = {VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR, &de, type, h, h ? nullptr : name};
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &im, mr.size, memory_type(bits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
    VkDeviceMemory mem;
    r = vkAllocateMemory(vdev, &ma, nullptr, &mem);
    return vr(r ? r : vkBindImageMemory(vdev, vimage, mem, 0));
}
static HRESULT copy_vk(int kind, bool write, unsigned &pixel)
{
    if (write) for (int i = 0; i < W * H; i++) memcpy(vmap + i * KIND[kind].bytes, &pixel, KIND[kind].bytes);
    VkCommandBufferBeginInfo b = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
    vkBeginCommandBuffer(vcmd, &b);
    VkImageMemoryBarrier x = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, 0, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_QUEUE_FAMILY_EXTERNAL, 0, vimage, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(vcmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &x);
    VkBufferImageCopy c = {0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {W, H, 1}};
    if (write) vkCmdCopyBufferToImage(vcmd, vbuf, vimage, VK_IMAGE_LAYOUT_GENERAL, 1, &c); else vkCmdCopyImageToBuffer(vcmd, vimage, VK_IMAGE_LAYOUT_GENERAL, vbuf, 1, &c);
    x.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT; x.dstAccessMask = 0; x.srcQueueFamilyIndex = 0; x.dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
    vkCmdPipelineBarrier(vcmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &x);
    vkEndCommandBuffer(vcmd);
    VkSubmitInfo s = {}; s.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO; s.commandBufferCount = 1; s.pCommandBuffers = &vcmd;
    VkResult r = vkQueueSubmit(vqueue, 1, &s, VK_NULL_HANDLE);
    if (!r) r = vkQueueWaitIdle(vqueue);
    if (r || write) return vr(r);
    pixel = 0; memcpy(&pixel, vmap + (H / 2 * W + W / 2) * KIND[kind].bytes, KIND[kind].bytes);
    int other = 0;
    for (int i = 0; i < W * H; i++) other += memcmp(vmap + i * KIND[kind].bytes, &pixel, KIND[kind].bytes) != 0;
    if (other) { printf("        (%d of %d pixels differ from the middle one)\n", other, W * H); pixel = 0xDEADBEEF; }
    return S_OK;
}
static HRESULT open_fence_vk(HANDLE h, const wchar_t *name, int i)
{
    VkSemaphoreTypeCreateInfo ty = {VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO, nullptr, VK_SEMAPHORE_TYPE_TIMELINE, 0};
    VkSemaphoreCreateInfo sc = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &ty, 0};
    VkResult r = vkCreateSemaphore(vdev, &sc, nullptr, &vfence[i]);
    VkImportSemaphoreWin32HandleInfoKHR im = {VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_WIN32_HANDLE_INFO_KHR, nullptr, vfence[i], 0, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_D3D12_FENCE_BIT, h, h ? nullptr : name};
    return vr(r ? r : vkImportSemaphoreWin32HandleKHR(vdev, &im));
}
static HRESULT submit_vk(int wait, UINT64 a, int signal, UINT64 b)   /* -1: none */
{
    VkTimelineSemaphoreSubmitInfo t = {}; t.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
    VkPipelineStageFlags st = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT; uint64_t va = a, vb = b;
    VkSubmitInfo s = {}; s.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO; s.pNext = &t; s.pWaitDstStageMask = &st;
    if (wait >= 0) { t.waitSemaphoreValueCount = s.waitSemaphoreCount = 1; t.pWaitSemaphoreValues = &va; s.pWaitSemaphores = &vfence[wait]; }
    if (signal >= 0) { t.signalSemaphoreValueCount = s.signalSemaphoreCount = 1; t.pSignalSemaphoreValues = &vb; s.pSignalSemaphores = &vfence[signal]; }
    return vr(vkQueueSubmit(vqueue, 1, &s, VK_NULL_HANDLE));
}
static UINT64 at_vk(int i) { uint64_t v = 0; vkGetSemaphoreCounterValue(vdev, vfence[i], &v); return v; }

/* a picture made by Windows' own Direct3D 11, whatever the game has; its handle is an NT one */
static HRESULT make_tex11(int kind, ID3D11Texture2D **t, HANDLE *h)
{
    static ID3D11Device *d;
    wchar_t p[MAX_PATH];
    system_dll(L"d3d11.dll", p);
    auto make = (PFN_D3D11_CREATE_DEVICE)(void *)GetProcAddress(LoadLibraryW(p), "D3D11CreateDevice");
    HRESULT hr = d ? S_OK : make(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &d, nullptr, nullptr);
    D3D11_TEXTURE2D_DESC td = {W, H, 1, 1, KIND[kind].f, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET, 0,
                               D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE};
    IDXGIResource1 *r = nullptr;
    if (SUCCEEDED(hr)) hr = d->CreateTexture2D(&td, nullptr, t);
    if (SUCCEEDED(hr)) hr = (*t)->QueryInterface(IID_PPV_ARGS(&r));
    if (SUCCEEDED(hr)) hr = r->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr, h);
    return hr;
}
static int helper(const wchar_t *map)
{
    HANDLE m = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, map);
    Talk *t = m ? (Talk *)MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, 0) : nullptr;
    if (!t) return 1;
    ID3D12Resource *tex = nullptr; ID3D12Fence *fence[2] = {}; ID3D11Texture2D *kept = nullptr;
    const bool vk = t->vulkan;
    talk_quiet = t->vulkan > 1;
    t->hr = open12();
    if (SUCCEEDED(t->hr) && vk) t->hr = open_vk();
    fflush(stdout);
    SetEvent(t->done);
    for (;;) {
        if (WaitForSingleObject(t->ask, 20000)) return 1;
        HANDLE h[2] = {t->handle, t->handle2};
        const wchar_t *name = *t->name ? t->name : nullptr;
        t->hr = S_OK;
        switch (t->what) {
        case ASK_OPEN_TEX:
            if (vk) { t->hr = open_tex_vk(name ? nullptr : h[0], name, t->kind, t->maker); break; }
            if (name) t->hr = d12->OpenSharedHandleByName(name, GENERIC_ALL, &h[0]);
            if (SUCCEEDED(t->hr)) t->hr = d12->OpenSharedHandle(h[0], IID_PPV_ARGS(&tex));
            break;
        case ASK_OPEN_FENCE:
            for (int i = 0; i < 2 && SUCCEEDED(t->hr); i++) t->hr = vk ? open_fence_vk(h[i], nullptr, i) : d12->OpenSharedHandle(h[i], IID_PPV_ARGS(&fence[i]));
            break;
        case ASK_MAKE_TEX:
            t->hr = t->maker == BY_WINDOWS_11 ? make_tex11(t->kind, &kept, h) : make_tex12(t->kind, &tex, h);
            if (SUCCEEDED(t->hr) && vk) t->hr = open_tex_vk(h[0], nullptr, t->kind, t->maker);
            else if (SUCCEEDED(t->hr) && t->maker == BY_WINDOWS_11) t->hr = d12->OpenSharedHandle(h[0], IID_PPV_ARGS(&tex));
            if (SUCCEEDED(t->hr) && !DuplicateHandle(GetCurrentProcess(), h[0], t->other, &t->handle, 0, FALSE, DUPLICATE_SAME_ACCESS)) t->hr = HRESULT_FROM_WIN32(GetLastError());
            break;
        case ASK_MAKE_FENCE:
            for (int i = 0; i < 2 && SUCCEEDED(t->hr); i++) {
                t->hr = d12->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&fence[i]));
                if (SUCCEEDED(t->hr)) t->hr = d12->CreateSharedHandle(fence[i], nullptr, GENERIC_ALL, nullptr, &h[i]);
                if (SUCCEEDED(t->hr) && vk) t->hr = open_fence_vk(h[i], nullptr, i);
                if (SUCCEEDED(t->hr)) DuplicateHandle(GetCurrentProcess(), h[i], t->other, i ? &t->handle2 : &t->handle, 0, FALSE, DUPLICATE_SAME_ACCESS);
            }
            break;
        case ASK_READ: case ASK_WRITE: t->hr = vk ? copy_vk(t->kind, t->what == ASK_WRITE, t->pixel) : tex ? copy12(tex, t->kind, t->what == ASK_WRITE, t->pixel) : E_POINTER; break;
        case ASK_SIGNAL: t->hr = vk ? submit_vk(-1, 0, 1, t->value) : queue->Signal(fence[1], t->value); break;
        case ASK_REACHED: {
            t->hr = S_FALSE;
            for (double t0 = ms(); t->hr != S_OK && ms() - t0 < 1000; Sleep(0)) if ((vk ? at_vk(0) : fence[0]->GetCompletedValue()) >= t->value) t->hr = S_OK;
            break; }
        case ASK_WAIT_THEN_SIGNAL:
            if (vk) { t->hr = submit_vk(0, t->value, 1, t->value2); break; }
            t->hr = queue->Wait(fence[0], t->value); if (SUCCEEDED(t->hr)) t->hr = queue->Signal(fence[1], t->value2);
            break;
        case ASK_END: SetEvent(t->done); ExitProcess(0);
        }
        fflush(stdout);
        SetEvent(t->done);
    }
}

/* ------------------------------------------------------------------ Direct3D 11: the game's side */
static ID3D11Device *dev; static ID3D11Device5 *dev5; static ID3D11DeviceContext *ctx; static ID3D11DeviceContext4 *ctx4;
static Talk *talk; static HANDLE ask, done, child;
static bool start_helper();
static HRESULT say(int what);
static HRESULT say_(int what) { talk->what = what; SetEvent(ask); return WaitForSingleObject(done, ANSWER) ? HRESULT_FROM_WIN32(ERROR_TIMEOUT) : talk->hr; }
static HRESULT say(int what)   /* one that hangs is replaced, or every answer after it would be another question's */
{
    HRESULT hr = say_(what);
    if (hr != HRESULT_FROM_WIN32(ERROR_TIMEOUT)) return hr;
    printf("        (the helper hangs, another one is started)\n");
    TerminateProcess(child, 1); WaitForSingleObject(child, 2000);
    if (!start_helper()) { printf("no new helper\n"); exit(2); }
    return hr;
}
static bool gpu_done(ID3D11Query *q, double most) { BOOL b; for (double t = ms(); ctx->GetData(q, &b, sizeof b, 0) != S_OK; Sleep(0)) if (ms() - t > most) return false; return true; }
static void work()   /* something for the graphics card: a query or a signal with none before it may be answered without it */
{
    static ID3D11Texture2D *t[2];
    D3D11_TEXTURE2D_DESC d = {2048, 2048, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
    for (auto &x : t) if (!x) dev->CreateTexture2D(&d, nullptr, &x);
    ctx->CopyResource(t[0], t[1]);
}
static ID3D11Query *mark() { D3D11_QUERY_DESC d = {D3D11_QUERY_EVENT, 0}; ID3D11Query *q = nullptr; dev->CreateQuery(&d, &q); work(); if (q) ctx->End(q); ctx->Flush(); return q; }
static float half(float f) { return f; }
static void value_of(int kind, bool second, float c[4], unsigned &bits)   /* a colour and what it is in memory */
{
    float a = second ? .25f : .75f;
    c[0] = half(a); c[1] = second ? .5f : .25f; c[2] = second ? .75f : .5f; c[3] = 1;
    if (kind == 1) memcpy(&bits, &a, 4);
    else if (kind == 2) bits = second ? 0x38003400u : 0x34003A00u;          /* half floats: 0.5 0.25, 0.25 0.75 */
    else if (kind == 3) bits = second ? 64 : 191;
    else bits = second ? 0xFFBF8040u : 0xFF8040BFu;
}
static bool near_enough(int kind, unsigned a, unsigned b)
{
    if (kind == 1 || kind == 2) return a == b;
    for (int i = 0; i < (kind ? 1 : 4); i++) if (std::abs((int)(a >> 8 * i & 255) - (int)(b >> 8 * i & 255)) > 1) return false;
    return true;
}
static void pictures(ID3D11Texture2D *t, int kind, const char *who)   /* both have it open: pixels both ways */
{
    char line[160]; float c[4]; unsigned want, got = 0;
    value_of(kind, false, c, want);
    ID3D11RenderTargetView *rt = nullptr; ID3D11UnorderedAccessView *ua = nullptr;
    HRESULT hr = dev->CreateRenderTargetView(t, nullptr, &rt), hu = dev->CreateUnorderedAccessView(t, nullptr, &ua);
    if (rt) ctx->ClearRenderTargetView(rt, c); else if (ua) ctx->ClearUnorderedAccessViewFloat(ua, c);
    ID3D11Query *q = mark();
    bool ok = (rt || ua) && q && gpu_done(q, 2000);
    talk->kind = kind;
    HRESULT h2 = ok ? say(ASK_READ) : E_FAIL;
    got = talk->pixel;
    snprintf(line, sizeof line, "%s, %s: 11 writes, the helper reads", who, KIND[kind].name);
    char more[120]; snprintf(more, sizeof more, "%08x, %08x expected (%s, %s, %s)", got, want, hex(hr), hex(hu), hex(h2));
    row(line, ok && SUCCEEDED(h2) && near_enough(kind, got, want), more);
    value_of(kind, true, c, want);
    talk->pixel = want;
    h2 = say(ASK_WRITE);
    D3D11_TEXTURE2D_DESC d; t->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = d.MiscFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D *s = nullptr; D3D11_MAPPED_SUBRESOURCE m;
    hr = dev->CreateTexture2D(&d, nullptr, &s);
    got = 0;
    int other = -1;
    if (s) { ctx->CopyResource(s, t); hr = ctx->Map(s, 0, D3D11_MAP_READ, 0, &m); }
    if (s && SUCCEEDED(hr)) {
        memcpy(&got, (char *)m.pData + H / 2 * m.RowPitch + W / 2 * KIND[kind].bytes, KIND[kind].bytes);
        other = 0;
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) other += memcmp((char *)m.pData + y * m.RowPitch + x * KIND[kind].bytes, &got, KIND[kind].bytes) != 0;
        ctx->Unmap(s, 0);
    }
    snprintf(line, sizeof line, "%s, %s: the helper writes, 11 reads", who, KIND[kind].name);
    snprintf(more, sizeof more, "%08x, %08x expected, %d others (%s, %s)", got, want, other, hex(h2), hex(hr));
    row(line, SUCCEEDED(h2) && !other && near_enough(kind, got, want), more);
    if (s) s->Release();
    if (rt) rt->Release();
    if (ua) ua->Release();
    if (q) q->Release();
}
static HANDLE theirs(HANDLE h) { HANDLE o = nullptr; DuplicateHandle(GetCurrentProcess(), h, child, &o, 0, FALSE, DUPLICATE_SAME_ACCESS); return o; }
static void made_by_11(int kind)
{
    char line[160];
    D3D11_TEXTURE2D_DESC d = {W, H, 1, 1, KIND[kind].f, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET, 0,
                              D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE};
    ID3D11Texture2D *t = nullptr; IDXGIResource1 *r = nullptr; HANDLE h = nullptr; wchar_t name[80];
    _snwprintf(name, 80, L"Local\\pace_interop_%lu_%d", GetCurrentProcessId(), kind);
    HRESULT hr = dev->CreateTexture2D(&d, nullptr, &t), hn = E_FAIL, ho = E_FAIL;
    if (SUCCEEDED(hr)) hr = t->QueryInterface(IID_PPV_ARGS(&r));
    if (SUCCEEDED(hr)) hr = r->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, name, &h);
    if (SUCCEEDED(hr)) { talk->kind = kind; talk->maker = BY_11; lstrcpyW(talk->name, name); hn = say(ASK_OPEN_TEX); }
    snprintf(line, sizeof line, "11 makes, %s: the helper opens it by name", KIND[kind].name);
    row(line, SUCCEEDED(hr) && SUCCEEDED(hn), SUCCEEDED(hr) ? hex(hn) : hex(hr));
    if (SUCCEEDED(hr) && FAILED(hn)) {
        *talk->name = 0; talk->handle = theirs(h); ho = say(ASK_OPEN_TEX);
        snprintf(line, sizeof line, "11 makes, %s: the helper opens a copy of its handle", KIND[kind].name);
        row(line, SUCCEEDED(ho), hex(ho));
    }
    if (SUCCEEDED(hn) || SUCCEEDED(ho)) pictures(t, kind, "made by 11");
    *talk->name = 0;
    if (h) CloseHandle(h);
    if (r) r->Release();
    if (t) t->Release();
}
static void made_there(int kind, int maker, const char *who)
{
    char line[160];
    ID3D11Texture2D *t = nullptr;
    talk->kind = kind; talk->maker = maker;
    HRESULT hr = say(ASK_MAKE_TEX), ho = E_FAIL;
    if (SUCCEEDED(hr)) ho = dev5->OpenSharedResource1(talk->handle, IID_PPV_ARGS(&t));
    snprintf(line, sizeof line, "%s makes, %s: 11 opens it", who, KIND[kind].name);
    char more[80]; snprintf(more, sizeof more, FAILED(hr) ? "the helper could not make or open it, %s" : "%s", FAILED(hr) ? hex(hr) : hex(ho));
    row(line, SUCCEEDED(ho) && t, more);
    snprintf(line, sizeof line, "made by %s", who);
    if (t) { pictures(t, kind, line); t->Release(); }
    if (SUCCEEDED(hr)) CloseHandle(talk->handle);
}
static void old_handle(int kind)   /* the kind from before NT handles; Direct3D 12 takes it too */
{
    char line[160];
    D3D11_TEXTURE2D_DESC d = {W, H, 1, 1, KIND[kind].f, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET, 0, D3D11_RESOURCE_MISC_SHARED};
    ID3D11Texture2D *t = nullptr; IDXGIResource *r = nullptr; HANDLE h = nullptr;
    HRESULT hr = dev->CreateTexture2D(&d, nullptr, &t), ho = E_FAIL;
    if (SUCCEEDED(hr)) hr = t->QueryInterface(IID_PPV_ARGS(&r));
    if (SUCCEEDED(hr)) hr = r->GetSharedHandle(&h);
    if (SUCCEEDED(hr)) { talk->kind = kind; talk->maker = BY_OLD_HANDLE; talk->handle = h; ho = say(ASK_OPEN_TEX); }
    snprintf(line, sizeof line, "11 makes, %s: the helper opens its old-style handle", KIND[kind].name);
    row(line, SUCCEEDED(ho), SUCCEEDED(hr) ? hex(ho) : hex(hr));
    if (SUCCEEDED(ho)) pictures(t, kind, "old-style handle");
    if (r) r->Release();
    if (t) t->Release();
}
/* one fence for each direction, as pace_link.h has them: one that both sides signal stalls with Windows' own Direct3D 11 */
static void fence_works(ID3D11Fence *const f[2], const char *who)
{
    char line[160], more[80]; ID3D11Query *q;
    work();
    HRESULT hr = ctx4->Signal(f[0], 1);
    ctx->Flush();
    talk->value = 1;
    snprintf(line, sizeof line, "%s: 11 signals, the helper sees it", who);
    HRESULT h2 = say(ASK_REACHED);
    row(line, SUCCEEDED(hr) && h2 == S_OK, hex(hr));
    hr = ctx4->Wait(f[1], 2);                   /* queued before the signal exists */
    q = mark();
    bool held = !gpu_done(q, 100);
    talk->value = 2; h2 = say(ASK_SIGNAL);
    bool went = gpu_done(q, 1000);
    snprintf(line, sizeof line, "%s: 11's graphics card work waits for the helper's signal", who);
    row(line, SUCCEEDED(hr) && SUCCEEDED(h2) && held && went, held ? went ? "held, then went on" : "held for good" : "did not wait");
    if (q) q->Release();
    double sum = 0, most = 0; int late = 0;
    for (UINT64 n = 3; n < 103 && !late; n++) {
        talk->value = n; talk->value2 = n; h2 = say(ASK_WAIT_THEN_SIGNAL);
        bool early = f[1]->GetCompletedValue() >= n;
        work();
        double t0 = ms(), took;
        ctx4->Signal(f[0], n); ctx->Flush();
        while (f[1]->GetCompletedValue() < n && ms() - t0 < 1000) YieldProcessor();
        took = ms() - t0; sum += took;
        if (took > most) most = took;
        late += FAILED(h2) || early || took >= 1000;
    }
    snprintf(line, sizeof line, "%s: the helper's queue waits for 11's signal, 100 times", who);
    snprintf(more, sizeof more, "there and back %.2f ms, at most %.2f", sum / 100, most);
    row(line, !late, late ? "stalled" : more);
}
static void fences()
{
    ID3D11Fence *f[2] = {}; HANDLE h[2] = {};
    HRESULT hr = S_OK, ho = E_FAIL;
    for (int i = 0; i < 2 && SUCCEEDED(hr); i++) {
        hr = dev5->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&f[i]));
        if (SUCCEEDED(hr)) hr = f[i]->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &h[i]);
    }
    row("11 makes shared fences", SUCCEEDED(hr), hex(hr));
    if (SUCCEEDED(hr)) {
        talk->handle = theirs(h[0]); talk->handle2 = theirs(h[1]);
        ho = say(ASK_OPEN_FENCE);
        row("fences made by 11: the helper opens them", SUCCEEDED(ho), hex(ho));
        if (SUCCEEDED(ho)) fence_works(f, "fences made by 11");
    }
    f[0] = f[1] = nullptr;
    hr = say(ASK_MAKE_FENCE); ho = E_FAIL;
    if (SUCCEEDED(hr)) ho = dev5->OpenSharedFence(talk->handle, IID_PPV_ARGS(&f[0]));
    if (SUCCEEDED(ho)) ho = dev5->OpenSharedFence(talk->handle2, IID_PPV_ARGS(&f[1]));
    row("fences made by 12: 11 opens them", SUCCEEDED(ho) && f[1], SUCCEEDED(hr) ? hex(ho) : "the helper could not make or open them");
    if (f[1]) fence_works(f, "fences made by 12");
}
/* ---- DXVK's own Vulkan device, by the interface it has for that (src/dxgi/dxgi_interfaces.h, zlib licence: only its layout is used here) */
struct Interop : IUnknown {
    virtual void STDMETHODCALLTYPE GetVulkanHandles(VkInstance *, VkPhysicalDevice *, VkDevice *) = 0;
    virtual void STDMETHODCALLTYPE GetSubmissionQueue(VkQueue *, uint32_t *) = 0;
    virtual void STDMETHODCALLTYPE TransitionSurfaceLayout(IUnknown *, const VkImageSubresourceRange *, VkImageLayout, VkImageLayout) = 0;
    virtual void STDMETHODCALLTYPE FlushRenderingCommands() = 0;
    virtual void STDMETHODCALLTYPE LockSubmissionQueue() = 0;
    virtual void STDMETHODCALLTYPE ReleaseSubmissionQueue() = 0;
};
struct InteropSurface : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetDevice(Interop **) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetVulkanImageInfo(VkImage *, VkImageLayout *, VkImageCreateInfo *) = 0;
};
static const GUID INTEROP = {0xe2ef5fa5, 0xdc21, 0x4af7, {0x90, 0xc4, 0xf6, 0x7e, 0xf6, 0xa0, 0x93, 0x23}}, SURFACE = {0x5546cf8c, 0x77e7, 0x4341, {0xb0, 0x5d, 0x8d, 0x4d, 0x50, 0x00, 0xe7, 0x7d}};
static HRESULT bridge_copy(Interop *io, IUnknown *t, bool in, double *cpu)   /* between DXVK's picture and the one of Direct3D 12 */
{
    InteropSurface *s; VkImage image; VkImageLayout layout; VkImageCreateInfo ci = {}; ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    HRESULT hr = t->QueryInterface(SURFACE, (void **)&s);
    if (FAILED(hr) || FAILED(hr = s->GetVulkanImageInfo(&image, &layout, &ci))) return hr;
    VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    double t0 = ms();
    io->TransitionSurfaceLayout(s, &all, layout, VK_IMAGE_LAYOUT_GENERAL);
    io->FlushRenderingCommands();
    VkCommandBufferBeginInfo b = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
    vkBeginCommandBuffer(vcmd, &b);
    VkImageMemoryBarrier x = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, 0, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_QUEUE_FAMILY_EXTERNAL, 0, vimage, all};
    vkCmdPipelineBarrier(vcmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &x);
    VkImageCopy c = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {W, H, 1}};
    vkCmdCopyImage(vcmd, in ? vimage : image, VK_IMAGE_LAYOUT_GENERAL, in ? image : vimage, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
    x.srcAccessMask = x.dstAccessMask; x.dstAccessMask = 0; x.srcQueueFamilyIndex = 0; x.dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
    vkCmdPipelineBarrier(vcmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &x);
    vkEndCommandBuffer(vcmd);
    VkSubmitInfo si = {}; si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO; si.commandBufferCount = 1; si.pCommandBuffers = &vcmd;
    io->LockSubmissionQueue();
    VkResult r = vkQueueSubmit(vqueue, 1, &si, VK_NULL_HANDLE);
    *cpu += ms() - t0;
    if (!r) r = vkQueueWaitIdle(vqueue);
    io->ReleaseSubmissionQueue();
    io->TransitionSurfaceLayout(s, &all, VK_IMAGE_LAYOUT_GENERAL, layout);
    s->Release();
    return vr(r);
}
static ID3D11Texture2D *plain(UINT w, UINT h, DXGI_FORMAT f, bool staging)
{
    D3D11_TEXTURE2D_DESC d = {w, h, 1, 1, f, {1, 0}, staging ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT, staging ? 0u : D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS, staging ? D3D11_CPU_ACCESS_READ : 0u, 0};
    ID3D11Texture2D *t = nullptr;
    dev->CreateTexture2D(&d, nullptr, &t);
    return t;
}
static void bridge()
{
    Interop *io = nullptr; VkInstance inst; uint32_t family; char line[160], more[120];
    HRESULT hr = dev->QueryInterface(INTEROP, (void **)&io);
    row("the device has DXVK's Vulkan interface", SUCCEEDED(hr), hex(hr));
    if (FAILED(hr)) return;
    io->GetVulkanHandles(&inst, &phys, &vdev);
    functions_vk(inst);
    io->GetSubmissionQueue(&vqueue, &family);
    hr = tools_vk(family);
    row("commands of ours on DXVK's queue", SUCCEEDED(hr) && !family, hex(hr));
    for (int k = 0; k < KINDS && SUCCEEDED(hr); k++) {
        talk->kind = k; talk->maker = BY_12;
        HRESULT h1 = say(ASK_MAKE_TEX);
        if (SUCCEEDED(h1)) h1 = open_tex_vk(talk->handle, nullptr, k, BY_12);
        snprintf(line, sizeof line, "12 makes, %s: opened on DXVK's Vulkan device", KIND[k].name);
        row(line, SUCCEEDED(h1), hex(h1));
        if (FAILED(h1)) continue;
        ID3D11Texture2D *t = plain(W, H, KIND[k].f, false), *back11 = plain(W, H, KIND[k].f, true);
        ID3D11RenderTargetView *rt; dev->CreateRenderTargetView(t, nullptr, &rt);
        float c[4]; unsigned want, got; double cpu = 0;
        value_of(k, false, c, want);
        ctx->ClearRenderTargetView(rt, c);
        h1 = bridge_copy(io, t, false, &cpu);
        HRESULT h2 = say(ASK_READ);
        got = talk->pixel;
        snprintf(line, sizeof line, "bridge, %s: 11 writes, the helper reads", KIND[k].name);
        snprintf(more, sizeof more, "%08x, %08x expected (%s, %s)", got, want, hex(h1), hex(h2));
        row(line, SUCCEEDED(h1) && SUCCEEDED(h2) && near_enough(k, got, want), more);
        value_of(k, true, c, want);
        talk->pixel = want; h2 = say(ASK_WRITE);
        h1 = bridge_copy(io, t, true, &cpu);
        ctx->CopyResource(back11, t);
        D3D11_MAPPED_SUBRESOURCE m; got = 0;
        if (SUCCEEDED(ctx->Map(back11, 0, D3D11_MAP_READ, 0, &m))) { memcpy(&got, (char *)m.pData + H / 2 * m.RowPitch + W / 2 * KIND[k].bytes, KIND[k].bytes); ctx->Unmap(back11, 0); }
        snprintf(line, sizeof line, "bridge, %s: the helper writes, 11 reads", KIND[k].name);
        snprintf(more, sizeof more, "%08x, %08x expected (%s, %s)", got, want, hex(h1), hex(h2));
        row(line, SUCCEEDED(h1) && SUCCEEDED(h2) && near_enough(k, got, want), more);
        if (k + 1 < KINDS) continue;
        cpu = 0;
        for (int i = 0; i < 200; i++) { ctx->ClearRenderTargetView(rt, c); bridge_copy(io, t, false, &cpu); }
        printf("        one bridge copy takes %.3f ms of the game's thread (flush, record, submit)\n", cpu / 200);
    }
}
static void by_memory()   /* the ladder's first rung: only the game's half, out of the card and into plain memory */
{
    static const struct { const char *name; UINT w, h; } P[] = {{"the finished frame", 3440, 1440}, {"scene, depth and motion at Quality", 2292, 960}};
    for (int k = 0; k < 2; k++) {
        const int n = k ? 3 : 1;
        ID3D11Texture2D *a[3], *b[3]; double sum = 0, most = 0;
        size_t size = (size_t)P[k].w * P[k].h * 4;
        char *to = (char *)malloc(size);
        memset(to, 1, size);
        for (int i = 0; i < n; i++) { a[i] = plain(P[k].w, P[k].h, DXGI_FORMAT_R8G8B8A8_UNORM, false); b[i] = plain(P[k].w, P[k].h, DXGI_FORMAT_R8G8B8A8_UNORM, true); if (!a[i] || !b[i]) return; }
        for (int j = 0; j < 60; j++) {
            double t0 = ms();
            for (int i = 0; i < n; i++) ctx->CopyResource(b[i], a[i]);
            for (int i = 0; i < n; i++) {
                D3D11_MAPPED_SUBRESOURCE m;
                if (FAILED(ctx->Map(b[i], 0, D3D11_MAP_READ, 0, &m))) return;
                for (UINT y = 0; y < P[k].h; y++) memcpy(to + (size_t)y * P[k].w * 4, (char *)m.pData + (size_t)y * m.RowPitch, P[k].w * 4);
                ctx->Unmap(b[i], 0);
            }
            double t = ms() - t0;
            if (j >= 10) { sum += t; if (t > most) most = t; }
        }
        printf("        through the processor's memory, %s (%d x %ux%u, %.0f MB): %.2f ms, at most %.2f, one way\n", P[k].name, n, P[k].w, P[k].h, (double)size * n / 1e6, sum / 50, most);
        free(to);
    }
}
static wchar_t map_name[64];
static bool start_helper()
{
    wchar_t path[MAX_PATH], cmd[MAX_PATH + 100];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    _snwprintf(cmd, MAX_PATH + 100, L"\"%ls\" helper %ls", path, map_name);
    STARTUPINFOW si = {}; PROCESS_INFORMATION pi;
    si.cb = sizeof si;
    if (!CreateProcessW(path, cmd, nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, nullptr, &si, &pi)) return false;
    child = pi.hProcess;
    ask = CreateEventW(nullptr, FALSE, FALSE, nullptr); done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    talk->ask = theirs(ask); talk->done = theirs(done); talk->other = theirs(GetCurrentProcess());
    *talk->name = 0;
    ResumeThread(pi.hThread);
    return !WaitForSingleObject(done, 8000) && SUCCEEDED(talk->hr);
}
int wmain(int argc, wchar_t **argv)
{
    if (argc == 3 && !lstrcmpW(argv[1], L"helper")) return helper(argv[2]);
    bool on12 = argc > 1 && !lstrcmpW(argv[1], L"on12"), vk = argc > 1 && !lstrcmpW(argv[argc - 1], L"vk");
    HMODULE m = LoadLibraryW(L"d3d11.dll");
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(m, path, MAX_PATH);
    const wchar_t *sys = wcsstr(path, L"ystem32") || wcsstr(path, L"YSTEM32") ? L"Windows' own" : L"the one beside this program";
    HRESULT hr;
    if (on12) {
        hr = open12();
        IUnknown *q[] = {queue};
        auto make = (PFN_D3D11ON12_CREATE_DEVICE)(void *)GetProcAddress(m, "D3D11On12CreateDevice");
        if (SUCCEEDED(hr)) hr = make ? make(d12, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, q, 1, 0, &dev, &ctx, nullptr) : E_NOTIMPL;
    } else {
        auto make = (PFN_D3D11_CREATE_DEVICE)(void *)GetProcAddress(m, "D3D11CreateDevice");
        hr = make(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
    }
    printf("d3d11.dll: %ls%s, device %s\n", sys, on12 ? ", on Direct3D 12" : "", hex(hr));
    if (FAILED(hr)) return 2;
    HRESULT h5 = dev->QueryInterface(IID_PPV_ARGS(&dev5)), h4 = ctx->QueryInterface(IID_PPV_ARGS(&ctx4));
    row("ID3D11Device5 and ID3D11DeviceContext4", dev5 && ctx4, SUCCEEDED(h5) ? hex(h4) : hex(h5));
    if (!dev5 || !ctx4) return 1;
    _snwprintf(map_name, 64, L"Local\\pace_interop_%lu", GetCurrentProcessId());
    HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Talk), map_name);
    talk = (Talk *)MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    talk->vulkan = vk;
    printf("the helper has %s\n", vk ? "Vulkan" : "Direct3D 12"); fflush(stdout);
    if (!start_helper()) { printf("the helper did not start: %s\n", hex(talk->hr)); return 2; }
    if (vk) talk->vulkan = 2;
    if (argc > 1 && !lstrcmpW(argv[1], L"bridge")) { bridge(); by_memory(); say(ASK_END); printf("%d FAILED\n", fails); return fails != 0; }
    for (int i = 0; i < KINDS; i++) made_by_11(i);
    for (int i = 0; i < KINDS; i++) made_there(i, BY_12, "12");
    for (int i = 0; i < KINDS; i++) made_there(i, BY_WINDOWS_11, "Windows' own 11");
    if (!talk->vulkan) for (int i = 0; i < KINDS; i++) old_handle(i);
    fences();
    say(ASK_END);
    WaitForSingleObject(child, 2000);
    printf("%d FAILED\n", fails);
    return fails != 0;
}
