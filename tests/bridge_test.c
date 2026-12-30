// Plays the game against pace_bridge.c and a real pace_helper.exe: bridge_test.exe <folder with the helper and AMD's DLLs> [frames] [busy threads]
// Upscaling from half size, frame generation, then the helper killed, frozen and replaced. Needs a GPU; shows a small window.
// bridge_test.exe <folder> vk [cases]: the same game with pace_helper_vk.exe. Each case breaks one thing it needs, and the usual helper
// must be showing pictures afterwards. This program itself then plays a helper that ends at once or never gets ready
#define COBJMACROS
#include <windows.h>
#include <d3d11_4.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>

int pfg_start(ID3D11Device *, ID3D11DeviceContext *, HWND, UINT, UINT, DXGI_FORMAT, const wchar_t *, const wchar_t *, uint32_t, void (*)(const char *, ...));
int pfg_helper_lost(void), pfg_restart(void);
void pfg_take_scene_from(ID3D11Resource *, ID3D11Resource *, ID3D11Resource *, const float *), pfg_hand_over(ID3D11Resource *), pfg_stop(void);
void pfg_set_upscaling(int, UINT, UINT), pfg_next_jitter(float *, float *), pfg_set_vsync(int), pfg_set_generated(uint32_t), pfg_input_mark(void), pfg_set_shown_limit(uint32_t), pfg_set_base_cap(float);
void pfg_own_time(double *, double *, double *, unsigned *), pfg_queue_waits(unsigned *, unsigned *);
double pfg_input_latency_ms(void);
int pfg_running(void), pfg_vulkan(void);
void pfg_set_vulkan(const wchar_t *);
unsigned pfg_frames_shown(void), pfg_late_frames(void), pfg_most_generated(void);
unsigned pfg_mfg_marker(void) { return 0; }
void pace_engine_swap(void) {}

enum { W = 1280, H = 720 };
static ID3D11Device *dev; static ID3D11DeviceContext *ctx; static HWND wnd;
static ID3D11Texture2D *low, *bb, *depth, *back;
static ID3D11RenderTargetView *low_rtv, *bb_rtv; static ID3D11DepthStencilView *dsv;
static float vp[16];
static int fails;
static double t_max;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)
static void say(const char *f, ...) { va_list a; va_start(a, f); printf("  "); vprintf(f, a); printf("\n"); va_end(a); fflush(stdout); }
static double now(void) { LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f); return t.QuadPart * 1000.0 / f.QuadPart; }
static ID3D11Texture2D *tex(UINT w, UINT h, DXGI_FORMAT f, UINT bind, D3D11_USAGE u) {
    D3D11_TEXTURE2D_DESC d = {w, h, 1, 1, f, {1, 0}, u, bind, u == D3D11_USAGE_STAGING ? D3D11_CPU_ACCESS_READ : 0, 0};
    ID3D11Texture2D *t = NULL;
    ID3D11Device_CreateTexture2D(dev, &d, NULL, &t);
    return t;
}
static unsigned middle(void) {   // the back buffer's middle pixel
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)back, (ID3D11Resource *)bb);
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m))) return 0;
    unsigned v = *(unsigned *)((char *)m.pData + H / 2 * m.RowPitch + W / 2 * 4);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0);
    return v;
}
static double g_next;
static void frame(int scene, double fps) {   // one frame of a plain grey-blue world, at most fps
    MSG m;
    while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    while (now() < g_next) Sleep(0);
    g_next = now() + 1000 / fps;
    double t0 = now();
    pfg_input_mark();
    float jx, jy, c[4] = {0.25f, 0.5f, 0.75f, 1}, z[4] = {0, 0, 0, 1};
    pfg_next_jitter(&jx, &jy);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, bb_rtv, z);
    if (scene) {
        ID3D11DeviceContext_ClearRenderTargetView(ctx, low_rtv, c);
        ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 0.99f, 0);
        pfg_take_scene_from((ID3D11Resource *)low, (ID3D11Resource *)bb, (ID3D11Resource *)depth, vp);
    }
    pfg_hand_over((ID3D11Resource *)bb);
    if (now() - t0 > t_max) t_max = now() - t0;
}
static DWORD helper_pid(void);
#include <tlhelp32.h>
static DWORD helper_pid(void) {   // our own child only
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W e = {.dwSize = sizeof e};
    DWORD id = 0;
    for (BOOL ok = Process32FirstW(s, &e); ok; ok = Process32NextW(s, &e))
        if (e.th32ParentProcessID == GetCurrentProcessId() && (!lstrcmpiW(e.szExeFile, L"pace_helper.exe") || !lstrcmpiW(e.szExeFile, L"pace_helper_vk.exe"))) id = e.th32ProcessID;
    CloseHandle(s);
    return id;
}
static DWORD WINAPI burn(void *a) { volatile unsigned x = 0; for (;;) x++; return (DWORD)(UINT_PTR)a; }
static void stop_helper(int freeze) {
    HANDLE h = OpenProcess(PROCESS_ALL_ACCESS, FALSE, helper_pid());
    CHECK(h != NULL, "helper not found");
    if (!h) return;
    if (freeze) ((LONG(NTAPI *)(HANDLE))(void *)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtSuspendProcess"))(h); else TerminateProcess(h, 7);
    CloseHandle(h);
}
static char g_said[8192];
static void say_kept(const char *f, ...) {
    va_list a; char l[1000];
    va_start(a, f); vsnprintf(l, sizeof l, f, a); va_end(a);
    printf("  %s\n", l); fflush(stdout);
    if (strlen(g_said) + strlen(l) + 2 < sizeof g_said) strcat(strcat(g_said, l), "\n");
}
static int shows(const char *what, int vulkan) {   // 100 frames, twice as many pictures
    unsigned s = pfg_frames_shown();
    for (int i = 0; i < 100; i++) frame(1, 70);
    s = pfg_frames_shown() - s;
    CHECK(pfg_running() && pfg_vulkan() == vulkan && s > 120, "%s: running %d, Vulkan %d, %u pictures of 100 frames", what, pfg_running(), pfg_vulkan(), s);
    return pfg_running();
}
static const wchar_t *const VK_DLL[3] = {L"amd_fidelityfx_loader_vk.dll", L"amd_fidelityfx_upscaler_vk.dll", L"amd_fidelityfx_framegeneration_vk.dll"};
static void vulkan_folder(const wchar_t *from, const wchar_t *to, int bad, int how) {   // the helper and its DLLs; bad: which one is 0 missing, 1 not a DLL, 2 another program
    wchar_t a[MAX_PATH], b[MAX_PATH];
    CreateDirectoryW(to, NULL);
    for (int i = 0; i < 4; i++) {
        const wchar_t *n = i < 3 ? VK_DLL[i] : L"pace_helper_vk.exe";
        _snwprintf(a, MAX_PATH, L"%ls\\%ls", from, n); _snwprintf(b, MAX_PATH, L"%ls\\%ls", to, n);
        DeleteFileW(b);
        if (i == bad && how == 0) continue;
        if (i == bad && how == 1) { FILE *f = _wfopen(b, L"wb"); if (f) { fputs("not a DLL", f); fclose(f); } continue; }
        if (i == bad) GetModuleFileNameW(NULL, a, MAX_PATH);
        CHECK(CopyFileW(a, b, FALSE), "%ls not copied (%lu)", n, GetLastError());
    }
}
static int vulkan_test(const wchar_t *run, const wchar_t *classic, const wchar_t *log, const wchar_t *cases) {
    static const struct { wchar_t key; const char *what; int bad, how; const wchar_t *fake; } C[] = {
        {L'm', "no pace_helper_vk.exe", 3, 0, L""}, {L'l', "AMD's loader missing", 0, 0, L""}, {L'u', "AMD's upscaler missing", 1, 0, L""}, {L'c', "AMD's upscaler damaged", 1, 1, L""},
        {L'x', "a helper that ends at once", 3, 2, L"end"}, {L'n', "a helper that never gets ready", 3, 2, L"sleep"}, {L'k', "killed", -1, 0, L""}, {L'f', "frozen", -1, 0, L""},
        {L'o', "a first start, with no shaders built", -2, 0, L""}, {L's', "Classic, Vulkan and Classic again by choice", -1, 0, L""}};
    wchar_t dir[MAX_PATH], exe[MAX_PATH];
    _snwprintf(dir, MAX_PATH, L"%ls\\broken_%lu", log, GetCurrentProcessId());
    _snwprintf(exe, MAX_PATH, L"%ls\\pace_helper_vk.exe", dir);
    pfg_set_vsync(0);
    for (size_t i = 0; i < sizeof C / sizeof *C; i++) {
        if (cases && !wcschr(cases, C[i].key)) continue;
        printf("-- %s\n", C[i].what);
        int during = C[i].bad < 0, cold = C[i].bad == -2, choice = C[i].key == L's', before = fails;
        // the ones that break while running use the folder of AMD's files itself: its shader cache is per folder
        _snwprintf(exe, MAX_PATH, L"%ls\\pace_helper_vk.exe", dir);
        if (!during || cold) vulkan_folder(run, dir, C[i].bad, C[i].how);
        else _snwprintf(exe, MAX_PATH, L"%ls\\pace_helper_vk.exe", run);
        SetEnvironmentVariableW(L"PACE_TEST_FAKE", *C[i].fake ? C[i].fake : NULL);
        *g_said = 0;
        for (int live = 0; live < (during ? 1 : 2); live++) {   // at the start of the game, then chosen while it runs
            if (live && !*C[i].fake && C[i].key != L'm') break;
            pfg_set_vulkan(live || choice ? NULL : exe);
            double b = now();
            DestroyWindow(wnd);   // Windows lets no second process show in it
            wnd = CreateWindowExW(0, L"bridge_test", L"Pace bridge test", WS_POPUP | WS_VISIBLE, 60, 60, W, H, NULL, NULL, GetModuleHandleW(NULL), NULL);
            if (!pfg_start(dev, ctx, wnd, W, H, DXGI_FORMAT_R8G8B8A8_UNORM, classic, log, 1, say_kept)) { CHECK(0, "no start"); break; }
            pfg_set_upscaling(1, W / 2, H / 2);
            pfg_set_vsync(0);
            if (live || choice) { shows("Classic", 0); pfg_set_vulkan(exe); b = now(); CHECK(pfg_restart() == 1, "no other helper"); }
            printf("%s: started after %.0f ms\n", C[i].what, now() - b);
            if (during) {
                shows("Vulkan", 1);
                if (choice) pfg_set_vulkan(NULL);
                else {
                    stop_helper(C[i].key == L'f');
                    b = now(); t_max = 0;
                    while (!pfg_helper_lost() && now() - b < 8000) frame(1, 70);
                    printf("%s: noticed after %.0f ms, the game's longest frame %.0f ms\n", C[i].what, now() - b, t_max);
                    CHECK(pfg_helper_lost() && now() - b < 5000, "not noticed in time");
                }
                b = now();
                CHECK(pfg_restart() == 1, "Classic did not take over");
                printf("%s: Classic after %.0f ms\n", C[i].what, now() - b);
            }
            shows("Classic after it", 0);
            CHECK(pfg_restart() == 1, "no restart");   // it must not go back to Vulkan by itself
            shows("Classic, a second time", 0);
            CHECK(C[i].key != L'n' || strstr(g_said, "it does nothing"), "a stuck helper was waited for");
            CHECK(choice || strstr(g_said, "back to Classic"), "the log does not say why");
            pfg_stop();
            CHECK(!helper_pid(), "a helper is left");
        }
        printf("%s: %s\n", C[i].what, fails == before ? "Classic shows" : "FAILED");
    }
    for (int i = 0; i < 4; i++) { wchar_t p[MAX_PATH]; _snwprintf(p, MAX_PATH, L"%ls\\%ls", dir, i < 3 ? VK_DLL[i] : L"pace_helper_vk.exe"); DeleteFileW(p); }
    RemoveDirectoryW(dir);
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
int wmain(int argc, wchar_t **argv) {
    wchar_t fake[16];
    if (GetEnvironmentVariableW(L"PACE_TEST_FAKE", fake, 16)) { if (*fake == L's') Sleep(INFINITE); return 3; }
    if (argc < 2) return 2;
    int n = argc > 2 ? _wtoi(argv[2]) : 300, busy = argc > 3 ? _wtoi(argv[3]) : 6;
    WNDCLASSW wc = {.lpfnWndProc = DefWindowProcW, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"bridge_test"};
    RegisterClassW(&wc);
    wnd = CreateWindowExW(0, L"bridge_test", L"Pace bridge test", WS_POPUP | WS_VISIBLE, 60, 60, W, H, NULL, NULL, wc.hInstance, NULL);
    if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx))) return 2;
    low = tex(W / 2, H / 2, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET, D3D11_USAGE_DEFAULT);
    bb = tex(W, H, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT);
    back = tex(W, H, DXGI_FORMAT_R8G8B8A8_UNORM, 0, D3D11_USAGE_STAGING);
    depth = tex(W / 2, H / 2, DXGI_FORMAT_R24G8_TYPELESS, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT);
    D3D11_DEPTH_STENCIL_VIEW_DESC dd = {.Format = DXGI_FORMAT_D24_UNORM_S8_UINT, .ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D};
    if (!low || !bb || !back || !depth || FAILED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)low, NULL, &low_rtv)) ||
        FAILED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)bb, NULL, &bb_rtv)) ||
        FAILED(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)depth, &dd, &dsv))) return 2;
    float zn = 0.1f, zf = 5000, a = zf / (zf - zn);   // looking along +z
    vp[0] = (float)H / W * 1.5f; vp[5] = 1.5f; vp[10] = a; vp[11] = -a * zn; vp[14] = 1;
    wchar_t exe[MAX_PATH], log[MAX_PATH];
    _snwprintf(exe, MAX_PATH, L"%ls\\pace_helper.exe", argv[1]);
    GetFullPathNameW(argv[1], MAX_PATH, log, NULL);
    if (argc > 2 && !wcscmp(argv[2], L"vk")) return vulkan_test(argv[1], exe, log, argc > 3 ? argv[3] : NULL);
    int ok = pfg_start(dev, ctx, wnd, W, H, DXGI_FORMAT_R8G8B8A8_UNORM, exe, log, 1, say);
    CHECK(ok, "no start");
    if (!ok) return 1;
    pfg_set_upscaling(1, W / 2, H / 2);
    pfg_set_vsync(0);
    for (int i = 0; i < busy; i++) CloseHandle(CreateThread(NULL, 0, burn, NULL, 0, NULL));   // the PC is as busy as with Arma
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    for (int i = 0; i < 150; i++) frame(i >= 30, 70);   // Arma starts with menus
    double hud, pre, pace; unsigned fr, q, qn, s0 = pfg_frames_shown(), to = pfg_late_frames();
    pfg_own_time(&hud, &pre, &pace, &fr); pfg_queue_waits(&q, &qn);
    t_max = 0;
    double t0 = now();
    for (int i = 0; i < n; i++) frame(1, 70);
    double s = (now() - t0) / 1000;
    pfg_own_time(&hud, &pre, &pace, &fr); pfg_queue_waits(&q, &qn);
    printf("%u frames at %.1f fps, %.1f shown; game thread per frame: before the UI %.3f ms, Present %.3f ms (of it waiting %.3f); worst frame %.1f ms; GPU waits queued %u; latency %.1f ms; timeouts %u\n",
           fr, n / s, (pfg_frames_shown() - s0) / s, hud / fr, pre / fr, pace / fr, t_max, q, pfg_input_latency_ms(), pfg_late_frames() - to);
    CHECK((pfg_frames_shown() - s0) / s > 130, "frame generation shows too few pictures");
    CHECK(pfg_late_frames() == to, "the helper fell behind");
    { ID3D11DeviceContext_Flush(ctx); float z[4] = {0}; ID3D11DeviceContext_ClearRenderTargetView(ctx, bb_rtv, z);
      float c[4] = {0.25f, 0.5f, 0.75f, 1}; ID3D11DeviceContext_ClearRenderTargetView(ctx, low_rtv, c);
      float jx, jy; pfg_next_jitter(&jx, &jy); pfg_take_scene_from((ID3D11Resource *)low, (ID3D11Resource *)bb, (ID3D11Resource *)depth, vp);
      unsigned v = middle(); printf("upscaled middle pixel %08x\n", v);
      CHECK(abs((int)(v & 255) - 64) < 6 && abs((int)(v >> 8 & 255) - 128) < 6 && abs((int)(v >> 16 & 255) - 191) < 6, "upscaled colour %08x", v);
      pfg_hand_over((ID3D11Resource *)bb); }
    {   // the real fps limit kept in the game: held, and its wait adds no input delay
        double free_ms = pfg_input_latency_ms();
        pfg_set_base_cap(1000 / 40.0f);
        for (int i = 0; i < 40; i++) frame(1, 70);
        pfg_input_latency_ms();
        double b = now();
        for (int i = 0; i < 120; i++) frame(1, 70);
        double fps = 120000 / (now() - b), ms = pfg_input_latency_ms();
        printf("limit 40: %.1f fps, latency %.1f ms (%.1f before)\n", fps, ms, free_ms);
        CHECK(fabs(fps - 40) < 1.5, "the limit is not held: %.1f", fps);
        CHECK(ms < 45, "the limit adds delay: %.1f ms", ms);
        pfg_set_base_cap(0);
    }
    for (int i = 0; i < 60; i++) frame(i > 20, 70);   // a menu, then the scene again
    CHECK(pfg_running(), "off after a menu");
    for (int k = 0; k < 2; k++) {   // killed, then frozen
        stop_helper(k);
        double b = now(); t_max = 0;
        while (!pfg_helper_lost() && now() - b < 8000) frame(1, 70);
        printf("helper %s: noticed after %.0f ms, the game's longest frame %.0f ms\n", k ? "frozen" : "killed", now() - b, t_max);
        CHECK(pfg_helper_lost(), "not noticed");
        b = now();
        int r = pfg_restart();
        printf("a new one after %.0f ms (%d)\n", now() - b, r);
        CHECK(r == 1, "no new helper");
        if (r != 1) break;
        s0 = pfg_frames_shown();
        for (int i = 0; i < 100; i++) frame(1, 70);
        CHECK(pfg_running() && pfg_frames_shown() - s0 > 120, "the new helper shows %u", pfg_frames_shown() - s0);
    }
    pfg_stop();
    CHECK(!helper_pid(), "a helper is left");
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
