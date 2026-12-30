// How even the pictures are on the screen, and how well they fit the moments they show, with a real helper and frame times like
// those in the owner's pace.log. pacing_test.exe <folder with a helper built with -DPACE_TEST_TRACE> <folder for the traces> [case | all] [seconds]
// Then: python tests\pacing_check.py <folder for the traces>. Needs a GPU; shows a small window.
#define wmain start_main
#include "start_test.c"
#undef wmain
typedef struct { const char *name; double ms, change, wander; int spikes; uint32_t limit_us; int steady; UINT gpu; } Play;   // change: from one frame to the next, on average, as pace.log says it; spikes: one in this many takes 10 ms longer
static const Play PLAY[] = {
    {"held to 100, light", 6.1, 1.2, 0, 0, 5000, 1}, {"held to 100, near it", 8.9, 1.0, 0, 0, 5000, 1}, {"held to 100, over it now and then", 9.4, 1.4, .5, 0, 5000, 1},
    {"held to 100, spikes", 7.7, 1.0, 0, 25, 5000, 1}, {"85 fps", 11.7, 1.3, .5, 0, 5000, 1}, {"66 fps", 15, 1.6, .7, 0, 5000, 1},
    {"66 fps, uneven", 15, 3.6, 1, 0, 5000, 1}, {"45 fps, spikes", 22, 2.5, 1, 20, 5000, 1},
    {"3440x1440, held to 100", 8.9, 1.0, 0, 0, 5000, 1, 1}, {"3440x1440, 75 fps", 13.3, 1.4, .6, 0, 5000, 1, 1}};
static double normal(void) { double v = -6; for (int i = 0; i < 12; i++) v += rnd(); return v; }
int wmain(int argc, wchar_t **argv) {
    if (argc < 3) return 2;
    int only = argc > 3 && argv[3][0] != 'a' ? _wtoi(argv[3]) : -1;
    double seconds = argc > 4 ? _wtof(argv[4]) : 5;
    static const float vp[16] = {.84f, 0, 0, 0, 0, 1.5f, 0, 0, 0, 0, 1.00002f, -.1f, 0, 0, 1, 0};
    wchar_t exe[MAX_PATH], out[MAX_PATH], a[MAX_PATH], b[MAX_PATH];
    _snwprintf(exe, MAX_PATH, L"%ls\\pace_helper.exe", argv[1]);
    GetFullPathNameW(argv[2], MAX_PATH, out, NULL);
    CreateDirectoryW(out, NULL);
    WNDCLASSW wc = {.lpfnWndProc = DefWindowProcW, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"start_test"};
    RegisterClassW(&wc);
    if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx))) return 2;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    if (!load_make()) return 2;
    for (int k = 0; k < (int)(sizeof PLAY / sizeof *PLAY); k++) {
        const Play *c = &PLAY[k];
        if (only >= 0 && only != k) continue;
        W = c->gpu ? 3440 : 1280; H = c->gpu ? 1440 : 720;
        HWND wnd = CreateWindowExW(0, L"start_test", L"Pace pacing test", WS_POPUP | WS_VISIBLE, c->gpu ? 0 : 60, c->gpu ? 0 : 60, (int)W, (int)H, NULL, NULL, wc.hInstance, NULL);
        bb = tex(W, H, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET);
        scene_textures(W / 2, H / 2);
        pfg_set_vsync(0); pfg_set_shown_limit(c->limit_us); pfg_set_steady(c->steady);
        if (!pfg_start(dev, ctx, wnd, W, H, DXGI_FORMAT_R8G8B8A8_UNORM, exe, out, 1, say)) { printf("no start\n"); return 1; }
        pfg_set_upscaling(1, W / 2, H / 2);
        s = 1; walk = 0;
        double end = ms_now() + (seconds + 1.5) * 1000; MSG m;
        while (ms_now() < end) {
            double t = ms_now(); float jx, jy, grey[4] = {.25f, .5f, .75f, 1};
            pfg_input_mark();
            while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
            pfg_next_jitter(&jx, &jy);
            ID3D11DeviceContext_ClearRenderTargetView(ctx, low_rtv, grey);
            ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, .99f, 0);
            for (UINT g = 0; g < c->gpu * 30; g++) {   // in small pieces, as a game's draws are
                ID3D11DeviceContext_CSSetShader(ctx, load_cs, NULL, 0);
                ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &load_uav, NULL);
                ID3D11DeviceContext_Dispatch(ctx, 160, 3, 1);
            }
            walk = 0.97 * walk + c->wander * normal() * 0.5;
            double until = t + fmax(2, c->ms + walk + c->change / 1.128 * normal() + (c->spikes && rnd() * c->spikes < 1 ? 10 : 0));
            while (ms_now() < until - 1) YieldProcessor();
            pfg_take_scene_from(RES(low), RES(bb), RES(depth), vp);
            while (ms_now() < until) YieldProcessor();
            pfg_hand_over(RES(bb));
        }
        pfg_stop();
        ID3D11Texture2D_Release(bb); DestroyWindow(wnd);
        _snwprintf(a, MAX_PATH, L"%ls\\pacing_trace.txt", out); _snwprintf(b, MAX_PATH, L"%ls\\%d.txt", out, k);
        FILE *f = _wfopen(a, L"a"); if (f) { fprintf(f, "N %d %s\n", k, c->name); fclose(f); }
        if (!MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING)) { printf("no trace: is the helper built with -DPACE_TEST_TRACE?\n"); return 1; }
    }
    return 0;
}
