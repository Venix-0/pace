// The game's device, window and Present (included by pace_core.c). Copyright (c) 2026 Venix.
// The game asks Windows for a device and a swapchain through its import table; those entries lead here. The helper needs the
// game's window for its own picture, so it starts first and the game's swapchain gets a hidden window of the same size. From then
// on Present hands the frame to the helper. When that ends, the game's frames reach the window through a swapchain of ours.
#pragma once

static unsigned g_presents_inside, g_own_frames;
static HRESULT(STDMETHODCALLTYPE *dxgi_present)(IDXGISwapChain *, UINT, UINT);
static HRESULT(STDMETHODCALLTYPE *dxgi_make_chain)(IDXGIFactory *, IUnknown *, DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **);
#define ENTRY(vt, type, name) (&(vt)[offsetof(type##Vtbl, name) / sizeof(void *)])

// ---- Our own calls go to DXGI itself. What stood in the table when it was patched may be another mod's (an overlay's), and one
// that patches after us leads back here
static HRESULT(STDMETHODCALLTYPE *g_present_dxgi)(IDXGISwapChain *, UINT, UINT);
static HRESULT(STDMETHODCALLTYPE *g_create_dxgi)(IDXGIFactory *, IUnknown *, DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **);
static void *dxgi_clean(void **vt, void **at, const char *name) {
    char who[MAX_PATH];
    if (module_of(*at) == module_of(vt)) return *at;
    void *own = pfg_system_entry(vt, (size_t)(at - vt));
    module_name(module_of(*at), who);
    g_log("Pace: %s was already hooked by %s - Pace's own calls go %s", name, who, own ? "past it" : "through it");
    return own ? own : *at;
}

// ---- Full screen. On the hidden window it would cover the screen with a picture nobody draws: the game stays windowed and is
// told what it wants to hear
static IDXGISwapChain *g_own_chain;   // the game's, on the hidden window
static BOOL g_full_wanted;
static HRESULT(STDMETHODCALLTYPE *dxgi_set_full)(IDXGISwapChain *, BOOL, IDXGIOutput *);
static HRESULT(STDMETHODCALLTYPE *dxgi_get_full)(IDXGISwapChain *, BOOL *, IDXGIOutput **);
static HRESULT(STDMETHODCALLTYPE *dxgi_gamma_caps)(IDXGIOutput *, DXGI_GAMMA_CONTROL_CAPABILITIES *);
static HRESULT(STDMETHODCALLTYPE *dxgi_gamma_set)(IDXGIOutput *, const DXGI_GAMMA_CONTROL *);
static HRESULT(STDMETHODCALLTYPE *dxgi_gamma_get)(IDXGIOutput *, DXGI_GAMMA_CONTROL *);
// A game in full screen sets its monitor's gamma, which DXGI refuses to a window. Arma asked every frame and wrote an error into its
// .rpt each time (147,561 in one evening). Where DXGI refuses, it gets a straight line, and setting one does nothing
static HRESULT STDMETHODCALLTYPE on_gamma_caps(IDXGIOutput *o, DXGI_GAMMA_CONTROL_CAPABILITIES *c) {
    HRESULT hr = dxgi_gamma_caps(o, c);
    if (SUCCEEDED(hr) || !c) return hr;
    *c = (DXGI_GAMMA_CONTROL_CAPABILITIES){.MaxConvertedValue = 1, .NumGammaControlPoints = 256};
    for (int i = 0; i < 256; i++) c->ControlPointPositions[i] = (float)i / 255;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE on_gamma_set(IDXGIOutput *o, const DXGI_GAMMA_CONTROL *g) { dxgi_gamma_set(o, g); return S_OK; }
static HRESULT STDMETHODCALLTYPE on_gamma_get(IDXGIOutput *o, DXGI_GAMMA_CONTROL *g) {
    HRESULT hr = dxgi_gamma_get(o, g);
    if (SUCCEEDED(hr) || !g) return hr;
    *g = (DXGI_GAMMA_CONTROL){.Scale = {1, 1, 1}};
    for (int i = 0; i < 1025; i++) g->GammaCurve[i].Red = g->GammaCurve[i].Green = g->GammaCurve[i].Blue = fminf(1, (float)i / 255);
    return S_OK;
}
static IDXGIOutput *monitor(IDXGISwapChain *sc) {   // to be released. The game asks every frame: looked up again now and then
    static IDXGIOutput *o; static IDXGISwapChain *of; static unsigned age;
    if (!o || of != sc || ++age >= 600) {
        if (o) IDXGIOutput_Release(o);
        if (FAILED(IDXGISwapChain_GetContainingOutput(sc, &o))) o = NULL;
        of = sc; age = 0;
        if (o && !dxgi_gamma_caps) {   // all monitors share one table
            void **vt = *(void ***)o, **caps = ENTRY(vt, IDXGIOutput, GetGammaControlCapabilities), **set = ENTRY(vt, IDXGIOutput, SetGammaControl), **get = ENTRY(vt, IDXGIOutput, GetGammaControl);
            dxgi_gamma_caps = *caps; dxgi_gamma_set = *set; dxgi_gamma_get = *get;
            entry_set(set, (void *)on_gamma_set); entry_set(get, (void *)on_gamma_get); entry_set(caps, (void *)on_gamma_caps);
        }
    }
    if (o) IDXGIOutput_AddRef(o);
    return o;
}
static HRESULT STDMETHODCALLTYPE on_set_full(IDXGISwapChain *sc, BOOL on, IDXGIOutput *where) {
    if (sc != g_own_chain) return dxgi_set_full(sc, on, where);
    if (on != g_full_wanted) g_log("Pace: full screen %s by the game; its window stays as it is", on ? "wanted" : "left");
    g_full_wanted = on;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE on_get_full(IDXGISwapChain *sc, BOOL *on, IDXGIOutput **where) {
    if (sc != g_own_chain) return dxgi_get_full(sc, on, where);
    if (on) *on = g_full_wanted;
    if (where) *where = g_full_wanted ? monitor(sc) : NULL;
    return S_OK;
}

// ---- Present
static void pace_off(void) { pfg_stop(); g_running = 2; report_save("Pace turned off"); }   // until the game restarts
static void frame_end(void) {   // whoever showed the frame: the next one starts
    static ULONGLONG told;
    g_frame++;
    bb_learn();
    me_frame();
    cu_frame();
    mo_frame();
    g_on_camera = 0;
    if (!dxgi_gamma_caps && g_chain && g_running == 1 && g_frame % 60 == 1) { IDXGIOutput *o = monitor(g_chain); if (o) IDXGIOutput_Release(o); }   // the game may have it from elsewhere
    calls_hook();
    ULONGLONG now = GetTickCount64();
    if (now - told < 30000) return;
    if (told) g_log("Pace %s: frame %u, %u handed over, %u with the scene, %u without a camera, %u with a weapon, %u pacing timeouts; render size %ux%u, the game's changes of it undone %u; %u shown without the helper",
                    g_running == 1 ? "on" : g_running ? "off" : "not started", g_frame, pfg_frames_made(), g_scenes, g_no_camera, g_wp_frames, pfg_late_frames(), g_render_w, g_render_h, arma_kept(), g_own_frames);
    told = now;
}
static int hand_over(ID3D11Resource *bb) {   // 0: the bridge is off now
    DXGI_SWAP_CHAIN_DESC d;
    if (FAILED(IDXGISwapChain_GetDesc(g_chain, &d))) return 1;
    // shortcut: another size ends Pace until the game restarts; everything here is made for one size
    if (d.BufferDesc.Width != g_out_w || d.BufferDesc.Height != g_out_h || (!pfg_running() && !pfg_helper_lost())) {
        g_log("Pace: back buffer %ux%u (was %ux%u), helper %s - off until the game restarts", d.BufferDesc.Width, d.BufferDesc.Height, g_out_w, g_out_h, pfg_running() ? "running" : "gone");
        pace_off();
        return 0;
    }
    menu_show(bb);
    pfg_hand_over(bb);
    if (pfg_helper_lost()) {   // it crashed, hung or lost the graphics card
        static int lost;
        if (++lost > 3) { g_log("Pace: the helper failed again and again - off until the game restarts"); pace_off(); }
        else { if (lost > 1) dlss_drop(); g_log("Pace: a new helper takes over (%d of 3)", lost); g_restart = 1; }
    }
    if (pfg_outgrown()) { g_log("Pace: %ux%u is more than the helper made room for: a new one", g_render_w, g_render_h); g_restart = 1; }
    if (g_restart && g_running == 1) helper_switch();
    if (g_running != 1) return 0;
    size_frame();
    auto_scale();
    if (g_fsr_on) {   // the next frame's
        pfg_next_jitter(&g_jx, &g_jy);
        if (!g_camjit) g_jx = g_jy = 0;
        pfg_use_jitter(g_jx, g_jy);   // as the picture carries it
    }
    return 1;
}
static HRESULT game_present(IDXGISwapChain *sc, UINT sync, UINT flags) {
    if (sc != g_chain) return dxgi_present(sc, sync, flags);
    g_present_thread = GetCurrentThreadId();
    ID3D11Resource *bb = g_running ? backbuffer() : NULL;
    int shown = bb && g_running == 1 && hand_over(bb);
    IDXGISwapChain *own = NULL;
    if (bb && !shown && g_running == 2 && sc == g_own_chain) own = pfg_plain_frame(bb, g_create_dxgi);
    if (bb) ID3D11Resource_Release(bb);
    frame_end();
    if (shown || (sc == g_own_chain && !own)) return S_OK;
    if (!own) return dxgi_present(sc, sync, flags);
    if (!g_own_frames++) g_log("Pace: the game's frames go to its window without the helper");
    return g_present_dxgi(own, sync, flags);
}
// An overlay's hook can lead back here from inside a Present, round and round until the stack is full: the inner one goes to DXGI
static HRESULT STDMETHODCALLTYPE on_present(IDXGISwapChain *sc, UINT sync, UINT flags) {
    if (g_in_present) {
        char who[MAX_PATH];
        if (!g_presents_inside++) { module_name(module_of(__builtin_return_address(0)), who); g_log("Pace: Present called inside a Present by %s - it goes straight to DXGI", who); }
        if (g_in_present > 2) return S_OK;   // the overlay sits inside DXGI's own Present too: its other door, once, then no more
        IDXGISwapChain1 *one = NULL;
        HRESULT hr = S_OK;
        g_in_present++;
        if (g_in_present == 2) { if (g_present_dxgi) hr = g_present_dxgi(sc, sync, flags); }
        else if (SUCCEEDED(IDXGISwapChain_QueryInterface(sc, &iid_swapchain1, (void **)&one))) {
            hr = IDXGISwapChain1_Present1(one, sync, flags, &(DXGI_PRESENT_PARAMETERS){0});
            IDXGISwapChain1_Release(one);
        }
        g_in_present--;
        return hr;
    }
    g_in_present = 1;
    HRESULT hr = game_present(sc, sync, flags);
    g_in_present = 0;
    return hr;
}

// ---- The swapchain
static HWND own_window(UINT w, UINT h) {
    WNDCLASSW c = {.lpfnWndProc = DefWindowProcW, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"pfg_hidden"};
    RegisterClassW(&c);   // fails when it is there already
    return CreateWindowExW(0, c.lpszClassName, L"", WS_POPUP, 0, 0, (int)w, (int)h, NULL, NULL, c.hInstance, NULL);
}
static void take_context(ID3D11Device *dev) {   // the game's device; keeps a reference
    if (dev == g_dev) return;
    if (g_ctx) ID3D11DeviceContext_Release(g_ctx);
    if (g_dev) ID3D11Device_Release(g_dev);
    g_dev = dev;
    ID3D11Device_AddRef(dev);
    ID3D11Device_GetImmediateContext(dev, &g_ctx);
    calls_hook();
}
static void chain_take(IDXGISwapChain *sc) {
    g_chain = sc;   // the newest is the game's
    bb_learn();
    void **vt = *(void ***)sc;
    // All swapchains share one table, and each entry is patched once: patched again over another mod's it would call itself
    if (!dxgi_present) {
        void **at = ENTRY(vt, IDXGISwapChain, Present);
        g_present_dxgi = dxgi_clean(vt, at, "Present");
        dxgi_present = *at;
        entry_set(at, (void *)on_present);
    }
    if (sc == g_own_chain && !dxgi_set_full) {
        void **set = ENTRY(vt, IDXGISwapChain, SetFullscreenState), **get = ENTRY(vt, IDXGISwapChain, GetFullscreenState);
        dxgi_set_full = *set; dxgi_get_full = *get;
        entry_set(set, (void *)on_set_full); entry_set(get, (void *)on_get_full);
    }
}
static int bridge_on(IUnknown *dev, HWND window, UINT w, UINT h, DXGI_FORMAT format) {
    ID3D11Device *d = NULL;
    if (SUCCEEDED(IUnknown_QueryInterface(dev, &iid_device, (void **)&d))) { take_context(d); ID3D11Device_Release(d); }
    g_out_w = g_render_w = w; g_out_h = g_render_h = h;
    wchar_t helper[MAX_PATH];
    setup_first(window, w, h);
    room_send(0, 0);
    mod_file(g_exe, helper);
    while (!g_ctx || !pfg_start(g_dev, g_ctx, window, w, h, format, helper, g_dir, (uint32_t)g_fg, g_log)) if (!g_ctx || !dlss_drop()) { report_save("Pace could not start"); return 0; }
    wp_init();
    mo_init();
    if (g_wp_ok || g_mo_ok) pfg_set_passes(mo_pass);
    g_window = window;
    g_running = 1;
    choices_send();   // Arma is asked for its render size once the first frame is out
    g_log("Pace: on");
    g_log("F11 menu: %s", menu_start(format) ? "ready" : "NOT available");
    return 1;
}
static HRESULT STDMETHODCALLTYPE on_make_chain(IDXGIFactory *f, IUnknown *dev, DXGI_SWAP_CHAIN_DESC *d, IDXGISwapChain **out) {
    if (!d || !dev || !out) return dxgi_make_chain(f, dev, d, out);
    if (g_running && d->OutputWindow != g_window && IsWindow(g_window)) {
        g_log("Pace: a swapchain for another window (%ux%u) - left alone", d->BufferDesc.Width, d->BufferDesc.Height);
        return dxgi_make_chain(f, dev, d, out);
    }
    RECT r = {0};
    GetClientRect(d->OutputWindow, &r);
    UINT w = d->BufferDesc.Width ? d->BufferDesc.Width : (UINT)r.right, h = d->BufferDesc.Height ? d->BufferDesc.Height : (UINT)r.bottom;
    if (g_running == 1) {   // shortcut: as in hand_over
        g_log("Pace: the game makes a new swapchain (%ux%u) - off until the game restarts", w, h);
        pace_off();
    }
    DXGI_SWAP_CHAIN_DESC ours = *d;
    HWND hid = w && h && (g_running == 2 ? g_window == d->OutputWindow : g_ready) ? own_window(w, h) : NULL;
    if (hid && !g_running && !bridge_on(dev, d->OutputWindow, w, h, d->BufferDesc.Format)) {
        g_running = 2;
        DestroyWindow(hid);
        hid = NULL;
    }
    pfg_plain_close();   // it belongs to the swapchain before
    g_own_chain = NULL;
    HRESULT hr = E_FAIL;
    if (hid) {
        ours.OutputWindow = hid; ours.BufferDesc.Width = w; ours.BufferDesc.Height = h; ours.Windowed = TRUE;
        g_full_wanted = !d->Windowed;
        hr = dxgi_make_chain(f, dev, &ours, out);
        if (FAILED(hr)) { g_log("Pace: no swapchain on the hidden window (0x%08lx) - off", (unsigned long)hr); if (g_running == 1) pace_off(); DestroyWindow(hid); hid = NULL; }
    }
    if (!hid) hr = dxgi_make_chain(f, dev, d, out);
    g_log("Pace: the game's swapchain %ux%u, format %u, %u buffers, %s%s -> 0x%08lx", w, h, d->BufferDesc.Format, d->BufferCount, d->Windowed ? "windowed" : "full screen",
          hid ? " (on a hidden window)" : "", (unsigned long)hr);
    if (FAILED(hr) || !*out) return hr;
    if (hid) g_own_chain = *out;
    chain_take(*out);
    return hr;
}

// ---- The game's imports
typedef HRESULT(WINAPI *dxgi_factory_fn)(REFIID, void **);
typedef HRESULT(WINAPI *device_fn)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT, ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
typedef HRESULT(WINAPI *device_chain_fn)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT, const DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **, ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
static dxgi_factory_fn dxgi_factory;
static device_fn d3d_device;
static device_chain_fn d3d_device_and_chain;
static HRESULT WINAPI on_factory(REFIID id, void **out) {
    HRESULT hr = dxgi_factory(id, out);
    if (FAILED(hr) || !out || !*out || dxgi_make_chain) return hr;
    void **vt = *(void ***)*out, **at = ENTRY(vt, IDXGIFactory, CreateSwapChain);
    g_create_dxgi = dxgi_clean(vt, at, "CreateSwapChain");
    dxgi_make_chain = *at;
    entry_set(at, (void *)on_make_chain);
    return hr;
}
static void device_made(ID3D11Device **dev, HRESULT hr) {
    if (FAILED(hr) || !dev || !*dev) { if (FAILED(hr)) g_log("Pace: a Direct3D device could not be made (0x%08lx)", (unsigned long)hr); return; }
    device_hooks(*dev);
    if (!g_ctx) take_context(*dev);   // the first; one made later is a video's or an overlay's, until a swapchain says otherwise
}
static HRESULT WINAPI on_device(IDXGIAdapter *a, D3D_DRIVER_TYPE type, HMODULE sw, UINT flags, const D3D_FEATURE_LEVEL *fl, UINT nfl, UINT sdk, ID3D11Device **dev, D3D_FEATURE_LEVEL *got, ID3D11DeviceContext **ctx) {
    HRESULT hr = d3d_device(a, type, sw, flags, fl, nfl, sdk, dev, got, ctx);
    device_made(dev, hr);
    return hr;
}
static HRESULT WINAPI on_device_and_chain(IDXGIAdapter *a, D3D_DRIVER_TYPE type, HMODULE sw, UINT flags, const D3D_FEATURE_LEVEL *fl, UINT nfl, UINT sdk, const DXGI_SWAP_CHAIN_DESC *d, IDXGISwapChain **sc,
                                 ID3D11Device **dev, D3D_FEATURE_LEVEL *got, ID3D11DeviceContext **ctx) {
    HRESULT hr = d3d_device_and_chain(a, type, sw, flags, fl, nfl, sdk, d, sc, dev, got, ctx);
    device_made(dev, hr);
    if (SUCCEEDED(hr) && sc && *sc && g_chain != *sc && !g_running) chain_take(*sc);   // when it did not come through on_make_chain
    return hr;
}
static void *hook_import(HMODULE game, const char *dll, const char *name, void *ours) {   // what was there; NULL: the game does not import it
    char *base = (char *)game;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    DWORD at = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(base + at); at && d->Name; d++) {
        if (_stricmp(base + d->Name, dll) || !d->OriginalFirstThunk) continue;
        const IMAGE_THUNK_DATA *names = (const IMAGE_THUNK_DATA *)(base + d->OriginalFirstThunk);
        void **entry = (void **)(base + d->FirstThunk);
        for (; names->u1.AddressOfData; names++, entry++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal) || strcmp(((IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData))->Name, name)) continue;
            void *was = *entry;
            if (was) entry_set(entry, ours);
            return was && *entry == ours ? was : NULL;
        }
    }
    return NULL;
}
