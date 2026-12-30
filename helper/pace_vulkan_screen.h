/* pace_helper_vk.exe, part 2: the swapchain in the game's window, with AMD's frame generation or without, and a frame's way there.
   Included by pace_helper.cpp when it is built with PACE_VULKAN. Copyright (c) 2026 Venix. */
#pragma once

static VkSurfaceKHR surface;
static VkImage back[8];
static VkSemaphore drawn[8];               /* one for each of back */
static uint32_t plain_presents;
static bool chain_vsync, chain_stale;
static ffxQueryDescSwapchainReplacementFunctionsVK amd;   /* what AMD's swapchain wants called in place of Vulkan's own */

static uint64_t present_count() { return fg_swapchain ? amd.pOutGetLastPresentCountFFXAPI(chain) : plain_presents; }

/* The size the window has now. False: none, there is nothing to draw on (minimised). */
static bool window_there(VkSurfaceCapabilitiesKHR &c)
{
    must_vk(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface, &c), "read the window's size");
    if (!c.currentExtent.width || !c.currentExtent.height) return false;
    if (c.currentExtent.width != out_w || c.currentExtent.height != out_h)
        die(LINK_FAILED, "the window is %ux%u, the picture %ux%u: Vulkan does not stretch", c.currentExtent.width, c.currentExtent.height, out_w, out_h);
    return true;
}

static VkSwapchainCreateInfoKHR chain_info(const VkSurfaceCapabilitiesKHR &c, bool vsync)
{
    VkPresentModeKHR modes[16], mode = VK_PRESENT_MODE_FIFO_KHR;
    uint32_t n = 16;
    must_vk(vkGetPhysicalDeviceSurfacePresentModesKHR(physical, surface, &n, modes), "read the present modes");
    if (!vsync) for (uint32_t i = 0; i < n; i++) if (modes[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) mode = modes[i];
    if (!vsync && mode == VK_PRESENT_MODE_FIFO_KHR) say("the driver cannot present without V-Sync");
    VkSwapchainCreateInfoKHR d = {};
    d.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    d.surface = surface;
    d.minImageCount = std::max(2u, c.minImageCount);
    d.imageFormat = VK_FORMAT_R8G8B8A8_UNORM;
    d.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    d.imageExtent = {out_w, out_h};
    d.imageArrayLayers = 1;
    d.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    d.preTransform = c.currentTransform;
    d.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    d.presentMode = mode;
    d.clipped = VK_TRUE;
    return d;
}

static void take_images()
{
    uint32_t n = 8;
    must_vk((fg_swapchain ? amd.pOutGetSwapchainImagesKHR : vkGetSwapchainImagesKHR)(vk, chain, &n, back), "vkGetSwapchainImagesKHR");
    VkSemaphoreCreateInfo c = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, nullptr, 0};
    for (uint32_t i = 0; i < n; i++) if (!drawn[i]) must_vk(vkCreateSemaphore(vk, &c, nullptr, &drawn[i]), "vkCreateSemaphore");
}

static void presents_done()   /* and what they waited for */
{
    if (fg_swapchain) {
        ffxDispatchDescFrameGenerationSwapChainWaitForPresentsVK w = {};
        w.header.type = FFX_API_DISPATCH_DESC_TYPE_FGSWAPCHAIN_WAIT_FOR_PRESENTS_VK;
        ffx.Dispatch(&fg_swapchain, &w.header);
    }
    vkQueueWaitIdle(pr.queue);
}

static void tune_pacing()   /* as in the other helper, see there */
{
    FfxApiSwapchainFramePacingTuning t = {0.1f, 0.6f, true, 2, true};
    ffxConfigureDescFrameGenerationSwapChainKeyValueVK k = {{FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_KEYVALUE_VK, nullptr},
                                                            FFX_API_CONFIGURE_FG_SWAPCHAIN_KEY_FRAMEPACINGTUNING, 0, &t};
    if (ffx.Configure(&fg_swapchain, &k.header) != FFX_API_RETURN_OK) say("the pacing threads keep spinning: tuning refused");
}

/* AMD's swapchain for Vulkan gives its events names ("PresentEvent", "PacerEvent"...), so all programs with one share them: they
   take each other's wake-ups and stop for good (tests/link_test.cpp, scenario 9). The one for Direct3D 12 does not. Here its DLL
   gets them without a name. */
static HANDLE WINAPI nameless_event(SECURITY_ATTRIBUTES *a, BOOL manual, BOOL set, const wchar_t *) { return CreateEventW(a, manual, set, nullptr); }

static bool own_events()
{
    uint8_t *base = (uint8_t *)GetModuleHandleW(L"amd_fidelityfx_framegeneration_vk.dll");
    if (!base) return false;
    auto nt = (IMAGE_NT_HEADERS64 *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    auto from = (IMAGE_IMPORT_DESCRIPTOR *)(base + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for (; from->Name; from++) {
        if (!from->OriginalFirstThunk) continue;
        auto name = (IMAGE_THUNK_DATA64 *)(base + from->OriginalFirstThunk);
        auto entry = (void **)(base + from->FirstThunk);
        for (; name->u1.AddressOfData; name++, entry++) {
            if (IMAGE_SNAP_BY_ORDINAL64(name->u1.Ordinal) || strcmp(((IMAGE_IMPORT_BY_NAME *)(base + name->u1.AddressOfData))->Name, "CreateEventW")) continue;
            DWORD old;
            if (!VirtualProtect(entry, sizeof *entry, PAGE_READWRITE, &old)) return false;
            *entry = (void *)nameless_event;
            VirtualProtect(entry, sizeof *entry, old, &old);
            return true;
        }
    }
    return false;
}

static bool make_amd_swapchain(const VkSwapchainCreateInfoKHR &d)
{
    static ffxCreateContextDescFrameGenerationSwapChainVersionVK sv = {{FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_VK, nullptr}, FFX_FRAMEGENERATION_SWAPCHAIN_VK_VERSION};
    static ffxCreateContextDescFrameGenerationSwapChainVK s = {};
#ifdef PACE_TEST_FSR31                     /* as on an older card */
    uint64_t n = 16, ids[16];
    const char *names[16];
    ffxQueryDescGetVersions q = {{FFX_API_QUERY_DESC_TYPE_GET_VERSIONS, nullptr}, FFX_API_CREATE_CONTEXT_DESC_TYPE_FGSWAPCHAIN_VK, ffx_device, &n, ids, names};
    static ffxOverrideVersion older = {{FFX_API_DESC_TYPE_OVERRIDE_VERSION, nullptr}, 0};
    if (ffx.Query(nullptr, &q.header) == FFX_API_RETURN_OK) for (uint64_t i = 0; i < n; i++) if (!strncmp(names[i], "3.1", 3)) older.versionId = ids[i];
    sv.header.pNext = &older.header;
#endif
    if (!own_events()) say("AMD's swapchain keeps its named events: another program that has one can stop it");
    s.header = {FFX_API_CREATE_CONTEXT_DESC_TYPE_FGSWAPCHAIN_VK, &sv.header};
    s.physicalDevice = physical;
    s.device = vk;
    s.swapchain = &chain;
    s.createInfo = d;
    s.gameQueue = queues[Q_PRESENT];
    s.asyncComputeQueue = queues[Q_ASYNC];
    s.presentQueue = queues[Q_SHOW];
    s.imageAcquireQueue = queues[Q_ACQUIRE];
    ffxReturnCode_t r = ffx.CreateContext(&fg_swapchain, &s.header, nullptr);
    amd.header.type = FFX_API_QUERY_DESC_TYPE_FGSWAPCHAIN_FUNCTIONS_VK;
    if (r == FFX_API_RETURN_OK) r = ffx.Query(&fg_swapchain, &amd.header);
    if (r != FFX_API_RETURN_OK) { say("AMD's swapchain: FFX error %u", r); return false; }
    tune_pacing();
    return true;
}

/* V-Sync is a property of the swapchain here, so another one is needed for it, and when the window has lost this one.
   AMD's waits for the whole graphics card there, so this comes after a frame is on its way and before the game hears of it: the
   next frame's upscaling, which may be waiting on the card already, then waits for nothing that is still to be submitted. */
static void remake_chain(bool vsync)
{
    VkSurfaceCapabilitiesKHR c;
    if (!window_there(c)) return;          /* again with the next frame */
    AcquireSRWLockExclusive(&queue_lock);
    presents_done();
    VkSwapchainCreateInfoKHR d = chain_info(c, vsync);
    VkSwapchainKHR old = chain;
    if (fg_swapchain) {                    /* AMD's keeps its handle, and that is the last argument */
        must_vk(amd.pOutCreateSwapchainFFXAPI(vk, &d, nullptr, &chain, (void *)old), "make the swapchain again");
        tune_pacing();
    } else {
        d.oldSwapchain = old;
        must_vk(vkCreateSwapchainKHR(vk, &d, nullptr, &chain), "make the swapchain again");
        vkDestroySwapchainKHR(vk, old, nullptr);
    }
    take_images();
    ReleaseSRWLockExclusive(&queue_lock);
    chain_vsync = vsync;
    chain_stale = false;
}

static bool amd_swapchain(const VkSwapchainCreateInfoKHR &d)
{
    static ffxCreateContextDescFrameGenerationVersion version = {{FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION, &backend.header}, FFX_FRAMEGENERATION_VERSION};
    static ffxCreateContextDescFrameGeneration g = {};
    g.header = {FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION, &version.header};
    g.displaySize = {out_w, out_h};
    g.maxRenderSize = render_room(FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION);
    g.backBufferFormat = FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
    ffxReturnCode_t r = ffx.CreateContext(&generator, &g.header, nullptr);
    if (r == FFX_API_RETURN_OK) {
        step("frame generation");
        r = make_amd_swapchain(d) ? FFX_API_RETURN_OK : FFX_API_RETURN_ERROR;
        if (r != FFX_API_RETURN_OK) ffx.DestroyContext(&generator, nullptr);
    }
    if (r != FFX_API_RETURN_OK) {
        say("no frame generation: FFX error %u", r);
        if (fg_swapchain) die(LINK_FAILED, "AMD's swapchain is there but cannot be used");
        generator = nullptr;
        return false;
    }
    max_generate = 1;
    say_version(&generator, "frame generation (AMD)");
    say_version(&fg_swapchain, "its swapchain");
    return true;
}

static void open_swapchain()
{
    VkWin32SurfaceCreateInfoKHR w = {VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR, nullptr, 0, GetModuleHandleW(nullptr), (HWND)(uintptr_t)link_->window};
    must_vk(vkCreateWin32SurfaceKHR(instance, &w, nullptr, &surface), "vkCreateWin32SurfaceKHR");
    VkBool32 can = VK_FALSE;
    must_vk(vkGetPhysicalDeviceSurfaceSupportKHR(physical, queues[Q_PRESENT].familyIndex, surface, &can), "vkGetPhysicalDeviceSurfaceSupportKHR");
    if (!can) die(LINK_FAILED, "Vulkan cannot present in this window");
    VkSurfaceFormatKHR f[64];
    uint32_t n = 64;
    bool rgba = false;
    must_vk(vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &n, f), "read the surface formats");
    for (uint32_t i = 0; i < n; i++) rgba |= f[i].format == VK_FORMAT_R8G8B8A8_UNORM && f[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    if (!rgba) die(LINK_FAILED, "the window takes no R8G8B8A8 picture");
    VkSurfaceCapabilitiesKHR c;
    if (!window_there(c)) die(LINK_FAILED, "the window has no size");
    chain_vsync = load(link_->vsync);
    VkSwapchainCreateInfoKHR d = chain_info(c, chain_vsync);
    store(link_->generator, LINK_GEN_AMD);
    if (link_->want_generator == LINK_GEN_XESS) say("XeSS frame generation has no Vulkan version, AMD's takes over");
    if (link_->want_generator == LINK_GEN_NONE || !amd_swapchain(d)) must_vk(vkCreateSwapchainKHR(vk, &d, nullptr, &chain), "vkCreateSwapchainKHR");
    take_images();
}

static void make_buffers()
{
    for (int i = 0; i < 2 && max_generate; i++) {
        v_hudless[i] = make_picture(VK_FORMAT_R8G8B8A8_UNORM, out_w, out_h, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, nullptr, "create the HUD-less picture");
        r_hudless[i] = for_ffx(v_hudless[i]);
    }
}

/* Vulkan has nothing like DXGI's frame statistics for AMD's swapchain, so the delay stays 0: not known. */
static void count_shown()
{
    static uint64_t last;
    uint64_t count = present_count();
    if (count < last) last = 0;            /* a swapchain made again counts from the start */
    store(link_->shown, link_->shown + (uint32_t)(count - last));
    last = count;
}

/* False: nothing can be shown now; quit is raised when it is time to stop. */
static bool acquire(Slot &s, uint32_t &at, bool &quit)
{
    static int lost;
    while (!chain_stale) {
        VkResult r = (fg_swapchain ? amd.pOutAcquireNextImageKHR : vkAcquireNextImageKHR)(vk, chain, 100000000, s.got, VK_NULL_HANDLE, &at);
        if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) { lost = 0; return true; }
        if (r == VK_ERROR_OUT_OF_DATE_KHR) {
            if (++lost > 3) die(LINK_FAILED, "the window refuses every swapchain");
            chain_stale = true;
        } else if (r != VK_TIMEOUT && r != VK_NOT_READY) must_vk(r, "vkAcquireNextImageKHR");
        else if (load(link_->quit) || WaitForSingleObject(stop_event, 0) == WAIT_OBJECT_0) { quit = true; return false; }
    }
    return false;
}

static void copy(VkCommandBuffer list, VkImage from, VkImage to, VkImageLayout to_layout)
{
    VkImageCopy c = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {out_w, out_h, 1}};
    vkCmdCopyImage(list, from, GENERAL, to, to_layout, 1, &c);
}

static bool present(uint32_t n, const LinkFrame &f, History &h)
{
    static SteadyPace steady;
    double per_ms = (double)qpc_freq / 1000, came = (double)qpc() / per_ms;
    static uint64_t id;
    static bool was_on;
    static int64_t next_present;
    Settings set = read_settings();
    bool upscaled = f.flags & LINK_UPSCALE, quit = false;
    Slot *s = begin_list(pr, n, f_read);
    if (!s) return false;
    uint32_t at = 0;
    bool there = acquire(*s, at, quit);
    if (quit) return false;
    bool on = there && generator && set.generate && !(f.flags & LINK_NO_SCENE) && size_ok(f) && (upscaled || (f.render_w == out_w && f.render_h == out_h));

    VkCommandBuffer list = pr.list;
    const Picture *mine[] = {&v_t_final, &v_t_depth, &v_t_motion, upscaled ? &v_t_up[n & 1] : &v_t_scene};
    for (const Picture *t : mine) take(list, *t);
    if (there) {
        barrier(list, back[at], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        copy(list, v_t_final.image, back[at], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        barrier(list, back[at], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    }
    if (on) {
        VkImage hudless = v_hudless[++id & 1].image;
        barrier(list, hudless, VK_IMAGE_LAYOUT_UNDEFINED, GENERAL);
        copy(list, mine[3]->image, hudless, GENERAL);
        barrier(list, hudless, GENERAL, GENERAL);
        Camera cam = look(h, n, f, qpc());
        if (cam.reset) { fg_reset_id = id; pr.resets++; }
        if (!prepare_generation(list, id, f, cam) && pr.failures++ == 0) say("frame %u: frame generation refused its inputs", n);
    }
    for (const Picture *t : mine) give(list, *t);
    must_vk(vkEndCommandBuffer(list), "presenting command buffer");
    submit(pr, list, {{v_final, (uint64_t)n + 1}, {there ? s->got : VK_NULL_HANDLE, 0}}, {{v_read, (uint64_t)n + 1}, {there ? drawn[at] : VK_NULL_HANDLE, 0}}, "submit the presenting");
    s->value = (uint64_t)n + 1;

    if (there && (on || was_on) && !configure_generation(on, id, on ? r_hudless[id & 1] : FfxApiResource{}))
        if (pr.failures++ == 0) say("frame %u: frame generation refused its settings", n);
    if (there) was_on = on;

    uint32_t pictures = on ? set.generate + 1 : 1;
    double held = set.steady && on ? steady.hold(came) : 0;
    if (held > 0) sleep_until((int64_t)((came + held) * per_ms));
    if (set.limit_us) {
        int64_t period = (int64_t)set.limit_us * pictures * qpc_freq / 1000000, now = qpc();
        if (next_present - now > period) next_present = now;
        if (next_present > now) sleep_until(next_present);
        next_present = std::max(next_present, now) + period;
    }
    int64_t before = qpc();
    if (there) {
        VkPresentInfoKHR p = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, nullptr, 1, &drawn[at], 1, &chain, &at, nullptr};
        VkResult r = (fg_swapchain ? amd.pOutQueuePresentKHR : vkQueuePresentKHR)(pr.queue, &p);
        if (r == VK_ERROR_OUT_OF_DATE_KHR) chain_stale = true;
        else must_vk(r, "vkQueuePresentKHR");
        plain_presents++;
    }
    int64_t after = qpc();
    steady.last_shown = (double)before / per_ms;
    count_steps(before, held);
    present_us_sum += (after - before) * 1000000 / qpc_freq;
    count_shown();
    if (chain_stale || (set.vsync != 0) != chain_vsync) remake_chain(set.vsync);
    store(link_->presented, n + 1);
    SetEvent(ev_presented);
    pr.frames++;
    return true;
}

static void close_vulkan()   /* nothing is under way any more */
{
    if (generator) ffx.DestroyContext(&generator, nullptr);
    if (fg_swapchain) {
        ffx.DestroyContext(&fg_swapchain, nullptr);
        amd.pOutDestroySwapchainFFXAPI(vk, chain, nullptr, nullptr);
    } else if (chain) vkDestroySwapchainKHR(vk, chain, nullptr);
    if (upscaler) ffx.DestroyContext(&upscaler, nullptr);
    if (xess) xe.DestroyContext(xess);
    for (Picture *t : {&v_t_final, &v_t_scene, &v_t_depth, &v_t_motion, &v_t_reactive, &v_t_up[0], &v_t_up[1], &v_hudless[0], &v_hudless[1]}) drop_picture(*t);
    for (VkSemaphore s : {v_scene, v_final, v_upscaled, v_read}) vkDestroySemaphore(vk, s, nullptr);
    for (VkSemaphore s : drawn) if (s) vkDestroySemaphore(vk, s, nullptr);
    for (Worker *w : {&up, &pr}) {
        for (Slot &s : w->slot) vkDestroySemaphore(vk, s.got, nullptr);
        vkDestroyCommandPool(vk, w->pool, nullptr);
    }
    vkDestroyQueryPool(vk, up_pool, nullptr);
    vkDestroySurfaceKHR(instance, surface, nullptr);
    vkDestroyDevice(vk, nullptr);
    vkDestroyInstance(instance, nullptr);
}
