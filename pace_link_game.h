// The game side of pace_link.h: makes the shared objects, starts pace_helper.exe or pace_helper_vk.exe, watches over it and replaces it.
// Copyright (c) 2026 Venix. Included by pace_bridge.c, which owns the pictures and calls these around each frame.
#include "pace_link.h"

enum { F_SCENE, F_FINAL, F_UPSCALED, F_READ, F_COUNT };
static const wchar_t *const LINK_FENCE[F_COUNT] = {LINK_F_SCENE, LINK_F_FINAL, LINK_F_UPSCALED, LINK_F_READ};
static ID3D11Fence *g_f[F_COUNT];
static HANDLE g_f_h[F_COUNT], g_link_map, g_ev_scene, g_ev_final, g_ev_presented, g_helper, g_job, g_watcher, g_watch_end;
static Link *g_link;
static wchar_t g_prefix[48], g_classic_exe[MAX_PATH], g_vulkan_exe[MAX_PATH], g_log_dir[MAX_PATH];   // g_vulkan_exe: empty when not wanted
static int g_vulkan;           // the helper that runs or is being started is the one with Vulkan
static volatile LONG g_lost;   // the helper ended or hung on its own; its fences are released

static HANDLE link_event(const wchar_t *what, int *taken) {
    wchar_t n[80];
    _snwprintf(n, 80, L"%ls%ls", g_prefix, what);
    HANDLE h = CreateEventW(NULL, FALSE, FALSE, n);
    *taken |= GetLastError() == ERROR_ALREADY_EXISTS;
    return h;
}
static ID3D11Texture2D *link_texture(const wchar_t *what, DXGI_FORMAT f, UINT bind, HANDLE *h) {   // output size; its name lasts until h is closed
    wchar_t name[80];
    _snwprintf(name, 80, L"%ls%ls", g_prefix, what);
    D3D11_TEXTURE2D_DESC d = {g_w, g_h, 1, 1, f, {1, 0}, D3D11_USAGE_DEFAULT, bind | D3D11_BIND_SHADER_RESOURCE, 0,
                              D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE};
    ID3D11Texture2D *t = NULL;
    IDXGIResource1 *r = NULL;
    HRESULT hr = ID3D11Device_CreateTexture2D(g_dev, &d, NULL, &t);
    if (SUCCEEDED(hr)) hr = ID3D11Texture2D_QueryInterface(t, &IID_IDXGIResource1, (void **)&r);
    if (SUCCEEDED(hr)) hr = IDXGIResource1_CreateSharedHandle(r, NULL, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, name, h);
    if (r) IDXGIResource1_Release(r);
    if (SUCCEEDED(hr)) return t;
    g_log("Pace: shared texture %ls not made (0x%08lx)", what, hr);
    if (t) ID3D11Texture2D_Release(t);
    return NULL;
}
// New fences for every helper: Windows completes a fence for good when a device that opened it is lost, and
// link_release does the same on purpose.
static int link_fences(uint32_t frame) {
    ID3D11Device5 *d = NULL;
    HRESULT hr = ID3D11Device_QueryInterface(g_dev, &IID_ID3D11Device5, (void **)&d);
    for (int i = 0; i < F_COUNT && SUCCEEDED(hr); i++) {
        wchar_t name[80];
        _snwprintf(name, 80, L"%ls%ls", g_prefix, LINK_FENCE[i]);
        if (g_f[i]) ID3D11Fence_Release(g_f[i]);
        if (g_f_h[i]) CloseHandle(g_f_h[i]);
        g_f[i] = NULL; g_f_h[i] = NULL;
        hr = ID3D11Device5_CreateFence(d, frame, D3D11_FENCE_FLAG_SHARED, &IID_ID3D11Fence, (void **)&g_f[i]);
        if (SUCCEEDED(hr)) hr = ID3D11Fence_CreateSharedHandle(g_f[i], NULL, GENERIC_ALL, name, &g_f_h[i]);
    }
    if (d) ID3D11Device5_Release(d);
    if (FAILED(hr)) g_log("Pace: shared fences not made (0x%08lx)", hr);
    return SUCCEEDED(hr);
}
// Ends every wait of the game's GPU for a helper that is gone. Direct3D 11 cannot signal a fence from the CPU, 12 can.
static void link_release(void) {
    HMODULE m = LoadLibraryExA("d3d12.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    PFN_D3D12_CREATE_DEVICE create = m ? (PFN_D3D12_CREATE_DEVICE)(void *)GetProcAddress(m, "D3D12CreateDevice") : NULL;
    IDXGIDevice *xd = NULL; IDXGIAdapter *ad = NULL; ID3D12Device *d = NULL;
    HRESULT hr = create ? ID3D11Device_QueryInterface(g_dev, &IID_IDXGIDevice, (void **)&xd) : E_FAIL;
    if (SUCCEEDED(hr)) hr = IDXGIDevice_GetAdapter(xd, &ad);
    if (SUCCEEDED(hr)) hr = create((IUnknown *)ad, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&d);
    for (int i = F_UPSCALED; i <= F_READ && SUCCEEDED(hr); i++) {
        ID3D12Fence *f = NULL;
        hr = ID3D12Device_OpenSharedHandle(d, g_f_h[i], &IID_ID3D12Fence, (void **)&f);
        if (SUCCEEDED(hr)) { hr = ID3D12Fence_Signal(f, 1ull << 62); ID3D12Fence_Release(f); }
    }
    if (d) ID3D12Device_Release(d);
    if (ad) IDXGIAdapter_Release(ad);
    if (xd) IDXGIDevice_Release(xd);
    if (FAILED(hr)) g_log("Pace: the helper's fences could not be released (0x%08lx)", hr);
}
static void link_kill(void) {   // and wait for its end: a dying helper must not signal a fence after link_release has
    TerminateProcess(g_helper, 1);
    WaitForSingleObject(g_helper, 1000);
}
// While a helper runs. Work it was given and has not finished for 3 s, although the game's GPU has done its part, is a
// hang; a slow frame of the game's own is not.
static DWORD WINAPI link_watch(void *arg) {
    (void)arg;
    HANDLE w[2] = {g_watch_end, g_helper};
    uint64_t up0 = 0;
    uint32_t pr0 = 0;
    int stuck = 0;
    DWORD r;
    while ((r = WaitForMultipleObjects(2, w, FALSE, 250)) == WAIT_TIMEOUT && g_link->state == LINK_READY && stuck < 12) {
        uint64_t up = ID3D11Fence_GetCompletedValue(g_f[F_UPSCALED]);
        uint32_t pr = __atomic_load_n(&g_link->presented, __ATOMIC_ACQUIRE);
        int owes = ID3D11Fence_GetCompletedValue(g_f[F_SCENE]) > up || ID3D11Fence_GetCompletedValue(g_f[F_FINAL]) > pr;
        stuck = owes && up == up0 && pr == pr0 ? stuck + 1 : 0;
        up0 = up; pr0 = pr;
    }
    if (r == WAIT_OBJECT_0) return 0;
    g_log("Pace: the helper %s at frame %u", stuck >= 12 ? "hangs" : g_link->state == LINK_DEVICE_LOST ? "lost the GPU" : "ended", pr0);
    if (WaitForSingleObject(g_helper, stuck >= 12 ? 0 : 1000) == WAIT_TIMEOUT) link_kill();
    link_release();
    InterlockedExchange(&g_lost, 1);
    SetEvent(g_ev_presented);
    return 0;
}
static void link_end_helper(void) {   // stops the helper (if it still runs) and its watcher; nothing waits for it afterwards
    if (!g_helper) return;
    SetEvent(g_watch_end);
    if (g_watcher) { WaitForSingleObject(g_watcher, 10000); CloseHandle(g_watcher); g_watcher = NULL; }
    __atomic_store_n(&g_link->quit, 1, __ATOMIC_RELEASE);
    SetEvent(g_ev_scene);
    SetEvent(g_ev_final);
    if (WaitForSingleObject(g_helper, 4000) == WAIT_TIMEOUT) link_kill();
    if (!g_lost) link_release();   // it may have quit with the last frame half done
    CloseHandle(g_helper);
    CloseHandle(g_job);
    g_helper = g_job = NULL;
}
static uint64_t link_idle_used; static ULONGLONG link_idle_from;
static int link_idle(void) {   // a starting helper has done next to nothing for 5 s: it is stuck. Building shaders takes long too, but it is work
    FILETIME a, b, k, u;
    if (!GetProcessTimes(g_helper, &a, &b, &k, &u)) return 0;
    uint64_t n = ((uint64_t)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((uint64_t)u.dwHighDateTime << 32 | u.dwLowDateTime);   // 100 ns
    ULONGLONG t = GetTickCount64();
    if (n > link_idle_used + 1000000) { link_idle_used = n; link_idle_from = t; }
    return t - link_idle_from > 5000;
}
static const char *link_log(void) { return g_vulkan ? "pfg_helper_vk.log" : "pfg_helper.log"; }
static int link_run_helper(uint32_t frame) {   // up to 30 s: the first start on a new driver builds AMD's shaders
    g_link->quit = 0; g_link->state = LINK_STARTING; g_link->max_generate = 0;
    g_link->first_frame = g_link->scene_ready = g_link->final_ready = g_link->presented = frame;
    ResetEvent(g_watch_end); ResetEvent(g_ev_scene); ResetEvent(g_ev_final); ResetEvent(g_ev_presented);
    g_lost = 0;
    if (!link_fences(frame)) return 0;
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {0};
    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;   // it never outlives the game
    wchar_t cmd[3 * MAX_PATH];
    if (_snwprintf(cmd, 3 * MAX_PATH, L"\"%ls\" \"%ls\" \"%ls\"", g_vulkan ? g_vulkan_exe : g_classic_exe, g_prefix, g_log_dir) <= 0) return 0;
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        g_log("Pace: helper not started (%lu)", GetLastError());
        return 0;
    }
    g_job = CreateJobObjectW(NULL, NULL);
    SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &li, sizeof li);
    AssignProcessToJobObject(g_job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    g_helper = pi.hProcess;
    ULONGLONG t0 = GetTickCount64();
    int idle = 0;   // only asked of the one with Vulkan, which has Classic to fall back on
    link_idle_from = t0; link_idle_used = 0;
    while (g_link->state == LINK_STARTING && GetTickCount64() - t0 < 30000 && !idle && WaitForSingleObject(g_helper, 5) == WAIT_TIMEOUT) idle = g_vulkan && link_idle();
    unsigned ms = (unsigned)(GetTickCount64() - t0);
    if (g_link->state != LINK_READY) {
        g_log("Pace: the helper did not get ready in %u ms%s (see %s)", ms, idle ? ", it does nothing" : "", link_log());
        if (idle) link_kill();   // it would not listen
        link_end_helper();
        return 0;
    }
    if (g_link->generate > g_link->max_generate) g_link->generate = g_link->max_generate;
    static const char *const UP[] = {"FSR", "XeSS"};
    static const char *const GEN[] = {"AMD", "XeSS"}, INSTEAD[] = " (the chosen one cannot run)";
    unsigned most = g_link->max_generate, gen = min(g_link->generator, 1u);
    g_log("Pace: %s ready in %u ms, upscaling by %s%s, frame generation by %s%s, up to %ux", g_vulkan ? "helper with Vulkan" : "helper", ms, UP[min(g_link->upscaler, 1u)], g_link->upscaler != g_link->want_upscaler ? INSTEAD : "",
          g_link->want_generator == LINK_GEN_NONE ? "nothing, it is off" : !most ? "nothing" : most >= 6 ? "NoExcuse" : GEN[gen], g_link->want_generator != LINK_GEN_NONE && g_link->generator != g_link->want_generator ? INSTEAD : "", min(most, 5u) + 1);
    g_watcher = CreateThread(NULL, 0, link_watch, NULL, 0, NULL);
    return g_watcher != NULL;
}
static int link_open(const DXGI_ADAPTER_DESC *ad, DXGI_FORMAT fmt, const wchar_t *exe, const wchar_t *log_dir) {   // the map and the events
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    _snwprintf(g_prefix, 48, L"Local\\pace_%lu_%llx", (unsigned long)GetCurrentProcessId(), (unsigned long long)q.QuadPart);
    wchar_t n[80];
    int taken = 0;   // an object of that name made by another program would be read and written by us
    _snwprintf(n, 80, L"%ls%ls", g_prefix, LINK_MAP);
    g_link_map = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(Link), n);
    taken |= GetLastError() == ERROR_ALREADY_EXISTS;
    g_ev_scene = link_event(LINK_EV_SCENE, &taken);
    g_ev_final = link_event(LINK_EV_FINAL, &taken);
    g_ev_presented = link_event(LINK_EV_PRESENTED, &taken);
    g_watch_end = CreateEventW(NULL, TRUE, FALSE, NULL);
    Link *l = g_link_map && !taken ? MapViewOfFile(g_link_map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Link)) : NULL;
    if (!l || !g_ev_scene || !g_ev_final || !g_ev_presented || !g_watch_end) { g_log("Pace: the link to the helper could not be made (%lu)", GetLastError()); return 0; }
    l->magic = LINK_MAGIC; l->version = LINK_VERSION; l->game_pid = GetCurrentProcessId();
    l->width = g_w; l->height = g_h; l->format = fmt;
    l->adapter_lo = ad->AdapterLuid.LowPart; l->adapter_hi = ad->AdapterLuid.HighPart;
    l->window = (uint64_t)(UINT_PTR)g_game_window;
    l->vsync = 1;
    g_link = l;
    lstrcpynW(g_classic_exe, exe, MAX_PATH);
    lstrcpynW(g_log_dir, log_dir, MAX_PATH);
    return 1;
}
static void link_close(void) {   // everything but the pictures; the helper has ended
    for (int i = 0; i < F_COUNT; i++) {
        if (g_f[i]) ID3D11Fence_Release(g_f[i]);
        if (g_f_h[i]) CloseHandle(g_f_h[i]);
        g_f[i] = NULL; g_f_h[i] = NULL;
    }
    HANDLE *h[] = {&g_link_map, &g_ev_scene, &g_ev_final, &g_ev_presented, &g_watch_end};
    if (g_link) UnmapViewOfFile(g_link);
    g_link = NULL;
    for (size_t i = 0; i < sizeof h / sizeof *h; i++) {
        if (*h[i]) CloseHandle(*h[i]);
        *h[i] = NULL;
    }
}
// the game's main thread, at the end of Present: until the frame before this one is on its way to the screen
static int link_wait_presented(uint32_t count) {
    ULONGLONG t0 = GetTickCount64();
    while (__atomic_load_n(&g_link->presented, __ATOMIC_ACQUIRE) < count && !g_lost) {
        ULONGLONG t = GetTickCount64() - t0;
        if (t >= 250) return 0;
        WaitForSingleObject(g_ev_presented, (DWORD)(250 - t));
    }
    return 1;
}
