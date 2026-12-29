// Copyright (c) 2026 Venix.
// What the helper loads: nothing for frame generation that is off until it is turned on, and with FSR 3.1 only room for the render
// size in use until the game renders larger. memory_test.exe <folder with the helper> [1 | 2: the helper is built with -DPACE_TEST_FSR31=1 or 2]
#include "../pace_bridge.c"
#include <stdarg.h>
void pace_engine_swap(void) {}
enum { W = 3440, H = 1440 };
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
static ID3D11Texture2D *bb, *back, *low[2], *depth[2]; static ID3D11RenderTargetView *bb_rtv, *low_rtv[2]; static ID3D11DepthStencilView *dsv[2];
static const UINT SW[2] = {2292, W}, SH[2] = {960, H};
static int bad;
#define CHECK(ok, ...) do { if (!(ok)) { bad++; printf("FAILED line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)
static void say(const char *f, ...) { va_list a; va_start(a, f); printf("    "); vprintf(f, a); puts(""); va_end(a); }
static ID3D11Texture2D *tex(UINT w, UINT h, DXGI_FORMAT f, UINT bind) {
    D3D11_TEXTURE2D_DESC d = {w, h, 1, 1, f, {1, 0}, bind ? D3D11_USAGE_DEFAULT : D3D11_USAGE_STAGING, bind, bind ? 0 : D3D11_CPU_ACCESS_READ, 0};
    ID3D11Texture2D *t = NULL; ID3D11Device_CreateTexture2D(dev, &d, NULL, &t); return t;
}
static unsigned taken;   // scene frames the bridge used
static int middle_ok(void) {   // the picture under the interface is the scene's
    D3D11_MAPPED_SUBRESOURCE m; ID3D11DeviceContext_CopyResource(ctx, RES(back), RES(bb));
    if (FAILED(ID3D11DeviceContext_Map(ctx, RES(back), 0, D3D11_MAP_READ, 0, &m))) return 0;
    unsigned v = *(unsigned *)((char *)m.pData + H / 2 * m.RowPitch + W / 2 * 4); ID3D11DeviceContext_Unmap(ctx, RES(back), 0);
    return abs((int)(v & 255) - 64) < 6 && abs((int)(v >> 8 & 255) - 128) < 6 && abs((int)(v >> 16 & 255) - 191) < 6;
}
static unsigned frames(int n, int size) {   // returns how many pictures were shown
    static const float vp[16] = {.63f, 0, 0, 0, 0, 1.5f, 0, 0, 0, 0, 1.00002f, -.1f, 0, 0, 1, 0};
    static const float dark[4] = {0, 0, 0, 1}, blue[4] = {.25f, .5f, .75f, 1};
    unsigned s0 = pfg_frames_shown(); MSG m; taken = 0;
    for (int i = 0; i < n; i++) {
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        double until = ms_now() + 14; float jx, jy;
        pfg_input_mark(); pfg_next_jitter(&jx, &jy);
        ID3D11DeviceContext_ClearRenderTargetView(ctx, bb_rtv, dark);
        ID3D11DeviceContext_ClearRenderTargetView(ctx, low_rtv[size], blue);
        ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv[size], D3D11_CLEAR_DEPTH, .99f, 0);
        pfg_take_scene_from(RES(low[size]), RES(bb), RES(depth[size]), vp);
        taken += (unsigned)g_scene;
        if (i == n - 1 && g_scene) CHECK(middle_ok(), "the upscaled picture is wrong");
        while (ms_now() < until) YieldProcessor();
        pfg_hand_over(RES(bb));
    }
    return pfg_frames_shown() - s0;
}
static double memory(void) {   // MB, from the helper's log: its last start
    static char t[1 << 16]; wchar_t p[MAX_PATH]; double mb = 0;
    _snwprintf(p, MAX_PATH, L"%ls\\pfg_helper.log", _wgetenv(L"PACE_TEST_LOG")); FILE *f = _wfopen(p, L"rb"); if (!f) return 0;
    t[fread(t, 1, sizeof t - 1, f)] = 0; fclose(f);
    for (char *q = t; (q = strstr(q, "start: swapchain")); q++) sscanf(strstr(q, "memory "), "memory %lf", &mb);
    return mb;
}
int wmain(int argc, wchar_t **argv) {
    if (argc < 2) return 2;
    int kind = argc > 2 ? _wtoi(argv[2]) : 0, old = kind != 0; unsigned n; wchar_t exe[MAX_PATH], log[MAX_PATH];
    _snwprintf(exe, MAX_PATH, L"%ls\\pace_helper.exe", argv[1]); GetFullPathNameW(argv[1], MAX_PATH, log, NULL); _wputenv_s(L"PACE_TEST_LOG", log);
    WNDCLASSW wc = {.lpfnWndProc = DefWindowProcW, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"memory_test"}; RegisterClassW(&wc);
    HWND wnd = CreateWindowExW(WS_EX_NOACTIVATE, wc.lpszClassName, L"", WS_POPUP, -9000, 0, W, H, NULL, NULL, wc.hInstance, NULL); ShowWindow(wnd, SW_SHOWNOACTIVATE);
    if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx))) return 2;
    bb = tex(W, H, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE); back = tex(W, H, DXGI_FORMAT_R8G8B8A8_UNORM, 0);
    ID3D11Device_CreateRenderTargetView(dev, RES(bb), NULL, &bb_rtv);
    D3D11_DEPTH_STENCIL_VIEW_DESC dd = {.Format = DXGI_FORMAT_D24_UNORM_S8_UINT, .ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D};
    for (int i = 0; i < 2; i++) {
        low[i] = tex(SW[i], SH[i], DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET); depth[i] = tex(SW[i], SH[i], DXGI_FORMAT_R24G8_TYPELESS, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE);
        ID3D11Device_CreateRenderTargetView(dev, RES(low[i]), NULL, &low_rtv[i]); ID3D11Device_CreateDepthStencilView(dev, RES(depth[i]), &dd, &dsv[i]);
    }
    puts("frame generation off, Quality");
    pfg_set_vsync(0); pfg_set_steady(1); pfg_expect_size(2301, 968);
    if (!pfg_start(dev, ctx, wnd, W, H, DXGI_FORMAT_R8G8B8A8_UNORM, exe, log, 0, say)) { puts("no start"); return 1; }
    pfg_set_upscaling(1, SW[0], SH[0]); n = frames(100, 0); double off = memory();
    CHECK(pfg_generation_left_out() && pfg_generates() == 2 && !pfg_most_generated() && pfg_generator() == 0 && n >= 99 && n <= 101 && taken == 100, "off: %u shown of 100, %u taken", n, taken);
    CHECK(g_link->most_render_w == (kind == 1 ? 2301 : W) && g_link->most_render_h == (kind == 1 ? 968 : H), "room for %ux%u", g_link->most_render_w, g_link->most_render_h);
    puts("turned on"); pfg_set_generated(1); CHECK(pfg_restart() == 1, "no restart"); pfg_set_generated(1); n = frames(150, 0); double on = memory();
    CHECK(!pfg_generation_left_out() && pfg_most_generated() >= 1 && n > 280 && taken == 150, "2x: %u shown of 150, %u taken", n, taken);
    puts("turned off again: it stays loaded"); pfg_set_generated(0); n = frames(100, 0); CHECK(!pfg_generation_left_out() && n >= 98 && n <= 103, "off again: %u shown of 100", n); pfg_set_generated(1);
    puts("the game renders larger"); pfg_set_upscaling(1, SW[1], SH[1]); frames(50, 1); CHECK(taken == (old ? 0 : 50) && !pfg_outgrown() && pfg_running(), "%u frames taken of 50", taken);
    frames(12, 1); CHECK(pfg_outgrown() == old, "outgrown: %d", pfg_outgrown()); double large = on;
    if (old) {
        pfg_set_upscaling(1, SW[0], SH[0]); frames(5, 0); CHECK(taken == 5 && !pfg_outgrown(), "back to the size before"); pfg_set_upscaling(1, SW[1], SH[1]);
        pfg_expect_size(W, H); CHECK(pfg_restart() == 1, "no restart"); pfg_set_generated(1); n = frames(150, 1); large = memory();
        CHECK(taken == 150 && !pfg_outgrown() && n > 280 && g_link->most_render_w == W, "at the full size: %u taken, %u shown of 150", taken, n);
    }
    pfg_stop();
    printf("video memory, MB: off %.0f, on %.0f, at the full size %.0f\n", off, on, large);
    CHECK(off > 0 && off < on - 150 && (!old || on < large - 80), "nothing saved");
    puts(bad ? "memory_test FAILED" : "memory_test passed");
    return bad;
}
