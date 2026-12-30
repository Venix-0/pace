// The just-in-time start, measured with a real pace_helper.exe: input delay and frame rate with and without it.
// start_test.exe <folder with the helper> [case or all] [seconds per run] [busy threads]. Needs a GPU; shows a small window.
// "scale" for the case: Auto render scale with real work on the graphics card: too much of it, then on the processor instead.
#include "../pace_bridge.c"
#include "../pace_autoscale.h"
#include <stdarg.h>

void pace_engine_swap(void) {}
static UINT W = 1280, H = 720;
static ID3D11DeviceContext *ctx;
static ID3D11Device *dev;
static ID3D11Texture2D *low, *bb, *depth;
static ID3D11RenderTargetView *low_rtv, *bb_rtv;
static ID3D11DepthStencilView *dsv;
static ID3D11ComputeShader *load_cs;
static ID3D11UnorderedAccessView *load_uav;
static int verbose;
static void say(const char *f, ...) { va_list a; if (!verbose) return; va_start(a, f); printf("    "); vprintf(f, a); printf("\n"); va_end(a); }
static ID3D11Texture2D *tex(UINT w, UINT h, DXGI_FORMAT f, UINT bind) {
    D3D11_TEXTURE2D_DESC d = {w, h, 1, 1, f, {1, 0}, D3D11_USAGE_DEFAULT, bind, 0, 0};
    ID3D11Texture2D *t = NULL;
    ID3D11Device_CreateTexture2D(dev, &d, NULL, &t);
    return t;
}
static unsigned s = 1;
static double walk;
static double rnd(void) { s = s * 1664525 + 1013904223; return (s >> 8) / 16777216.0; }
enum { EVEN, JUMPY, WALK, SPIKES, STEPS };
typedef struct { const char *name; int kind; double ms, spread; uint32_t limit_us, generate; int vsync; float cap; int steady; UINT gpu; UINT w, h; } Case;
static const Case CASES[] = {
    {"70 fps, helper held to 40", EVEN, 14.3, 0.2, 12500, 1, 0, 0, 0, 0, 1280, 720},
    {"10-22 ms, helper held to 40", JUMPY, 10, 12, 12500, 1, 0, 0, 0, 0, 1280, 720},
    {"wandering 16 ms, held to 40", WALK, 16, 1.5, 12500, 1, 0, 0, 0, 0, 1280, 720},
    {"14 ms, one in 12 takes 24, held to 40", SPIKES, 14, 0.5, 12500, 1, 0, 0, 0, 0, 1280, 720},
    {"14 and 20 ms in turns of 3 s, held to 40", STEPS, 14, 0.4, 12500, 1, 0, 0, 0, 0, 1280, 720},
    {"CPU limited, even 20 ms", EVEN, 20, 0.5, 0, 1, 0, 0, 0, 0, 1280, 720},
    {"CPU limited, 15-25 ms", JUMPY, 15, 10, 0, 1, 0, 0, 0, 0, 1280, 720},
    {"cap 40 with 14 ms, no limit", EVEN, 14, 0.5, 0, 1, 0, 25, 0, 0, 1280, 720},
    {"10-22 ms, held to 40, even pacing", JUMPY, 10, 12, 12500, 1, 0, 0, 1, 0, 1280, 720},
    {"CPU limited, 15-25 ms, even pacing", JUMPY, 15, 10, 0, 1, 0, 0, 1, 0, 1280, 720},
    {"6 ms, vsync 200 Hz", EVEN, 6, 0.3, 0, 1, 1, 0, 0, 0, 1280, 720},
    {"GPU limited, 8 ms of CPU, 3440x1440", EVEN, 8, 0.5, 0, 1, 0, 0, 0, 6, 3440, 1440},
    {"game on the edge: 24 ms, held to 40", EVEN, 24, 1.5, 12500, 1, 0, 0, 0, 0, 1280, 720},
    {"17 ms, 6x, vsync 200 Hz (NoExcuse)", EVEN, 17, 0.5, 0, 5, 1, 0, 0, 0, 1280, 720},
    {"17 ms, 6x, 3440x1440 (NoExcuse)", EVEN, 17, 0.5, 0, 5, 0, 0, 0, 2, 3440, 1440},
    {"14-24 ms, 6x, vsync 200 Hz (NoExcuse)", JUMPY, 14, 10, 0, 5, 1, 0, 0, 0, 1280, 720},
    {"wandering 18 ms", WALK, 18, 2, 0, 1, 0, 0, 0, 0, 1280, 720},
    {"wandering 18 ms, even pacing", WALK, 18, 2, 0, 1, 0, 0, 1, 0, 1280, 720},
    {"wandering 28 ms, even pacing", WALK, 28, 3, 0, 1, 0, 0, 1, 0, 1280, 720},
    {"wandering 28 ms", WALK, 28, 3, 0, 1, 0, 0, 0, 0, 1280, 720}};
static double work_ms(const Case *c, int i) {
    switch (c->kind) {
    case JUMPY: return c->ms + c->spread * rnd();
    case WALK: walk = 0.9 * walk + c->spread * (rnd() + rnd() + rnd() - 1.5) * 2; return fmax(5, c->ms + walk);
    case SPIKES: return c->ms + c->spread * rnd() + (rnd() < 1 / 12.0 ? 10 : 0);
    case STEPS: return ((i / 120) & 1 ? 20 : c->ms) + c->spread * rnd();
    default: return c->ms + c->spread * (rnd() + rnd() - 1);
    }
}
typedef struct { double fps, shown, delay, hold, wait, vary; } Result;
static Result run(const Case *c, int jit, double seconds) {
    static const float vp[16] = {.84f, 0, 0, 0, 0, 1.5f, 0, 0, 0, 0, 1.00002f, -.1f, 0, 0, 1, 0};
    Result r = {0};
    s = 1; walk = 0;   // the same frames each time
    MSG m;
    double t0 = 0, end = ms_now() + 1500, sum = 0;   // 1.5 s to settle
    unsigned f0 = 0, s0 = 0, n = 0;
    for (int i = 0, on = 0;; i++) {
        double t = ms_now();
        if (t > end) {
            if (on) break;
            on = 1; t0 = t; end = t + seconds * 1000; f0 = pfg_frames_made(); s0 = pfg_frames_shown(); sum = 0; n = 0; r.hold = r.wait = r.vary = 0;
        }
        pfg_input_mark();
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        float jx, jy, grey[4] = {.25f, .5f, .75f, 1};
        pfg_next_jitter(&jx, &jy);
        ID3D11DeviceContext_ClearRenderTargetView(ctx, low_rtv, grey);
        ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, .99f, 0);
        for (UINT k = 0; k < c->gpu; k++) {
            ID3D11DeviceContext_CSSetShader(ctx, load_cs, NULL, 0);
            ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &load_uav, NULL);
            ID3D11DeviceContext_Dispatch(ctx, 160, 90, 1);
        }
        double until = t + work_ms(c, i);
        while (ms_now() < until - 1) YieldProcessor();
        pfg_take_scene_from(RES(low), RES(bb), RES(depth), vp);
        while (ms_now() < until) YieldProcessor();
        if (!jit) g_pace.jit.n = g_pace.lead.n = 0;   // always "not measured yet"
        pfg_hand_over(RES(bb));
        r.hold += g_pace.held;
        sum += pfg_input_latency_ms();
        double w_, s_, v_; pfg_pacing_stats(&w_, &s_, &v_); r.vary += v_;
        n++;
    }
    double took = (ms_now() - t0) / 1000;
    r.fps = (pfg_frames_made() - f0) / took; r.shown = (pfg_frames_shown() - s0) / took; r.delay = sum / n; r.hold /= n; r.vary /= n;
    return r;
}
static void scene_textures(UINT w, UINT h) {
    D3D11_DEPTH_STENCIL_VIEW_DESC dd = {.Format = DXGI_FORMAT_D24_UNORM_S8_UINT, .ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D};
    DROP(low_rtv); DROP(dsv); DROP(low); DROP(depth);
    low = tex(w, h, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET);
    depth = tex(w, h, DXGI_FORMAT_R24G8_TYPELESS, D3D11_BIND_DEPTH_STENCIL);
    ID3D11Device_CreateRenderTargetView(dev, RES(low), NULL, &low_rtv);
    ID3D11Device_CreateDepthStencilView(dev, RES(depth), &dd, &dsv);
}
// cpu: the game's own work, ms; gpu: how often the card's is done, each with as much as there are pixels. Returns the size it ends at
static int scale_run(AutoScale *a, double cpu, UINT gpu, double goal, double seconds) {
    static const float vp[16] = {.84f, 0, 0, 0, 0, 1.5f, 0, 0, 0, 0, 1.00002f, -.1f, 0, 0, 1, 0};
    double end = ms_now() + seconds * 1000, busy, after, wait, every, sum[4] = {0}; unsigned n = 0; MSG m; AutoLook l;
    int first = a->step;
    while (ms_now() < end) {
        double until = ms_now() + cpu;
        float jx, jy, grey[4] = {.25f, .5f, .75f, 1}, p = AUTO_SHARE[a->step];
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        pfg_input_mark(); pfg_next_jitter(&jx, &jy);
        ID3D11DeviceContext_ClearRenderTargetView(ctx, low_rtv, grey);
        ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, .99f, 0);
        for (UINT k = 0; k < gpu; k++) {
            ID3D11DeviceContext_CSSetShader(ctx, load_cs, NULL, 0);
            ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &load_uav, NULL);
            ID3D11DeviceContext_Dispatch(ctx, (UINT)(160 * p), (UINT)(90 * p), 1);
        }
        while (ms_now() < until) YieldProcessor();
        pfg_take_scene_from(RES(low), RES(bb), RES(depth), vp);
        pfg_hand_over(RES(bb));
        if (!pfg_frame_load(&busy, &after, &wait, &every)) continue;
        sum[0] += busy; sum[1] += after; sum[2] += every; sum[3] += wait; n++;
        if (!auto_frame(a, ms_now(), busy, after, wait, every, goal, 3, &l)) continue;
        printf("    %.0f %% now: it was busy %.1f ms, %.1f of it the card alone, the game waited %.1f, a frame every %.1f ms\n", AUTO_SHARE[a->step] * 100, l.busy, l.after, l.wait, l.every);
        UINT w = (UINT)(W / 2 * AUTO_SHARE[a->step]) & ~1u, h = (UINT)(H / 2 * AUTO_SHARE[a->step]) & ~1u;
        scene_textures(w, h); pfg_set_upscaling(1, w, h);
        sum[0] = sum[1] = sum[2] = sum[3] = n = 0;
    }
    printf("  %4.0f ms of its own, card %u: %.0f %% to %.0f %%; now busy %.1f ms, the card alone %.1f, waiting %.1f, every %.1f ms\n", cpu, gpu, AUTO_SHARE[first] * 100, AUTO_SHARE[a->step] * 100, sum[0] / n, sum[1] / n, sum[3] / n, sum[2] / n);
    fflush(stdout);
    return a->step;
}
static DWORD WINAPI burn(void *a) { volatile unsigned x = 0; for (;;) x++; return (DWORD)(UINT_PTR)a; }
static int load_make(void) {   // work for the graphics card
    static const char LOAD[] = "RWTexture2D<float4> o : register(u0); [numthreads(8,8,1)] void main(uint2 id : SV_DispatchThreadID)"
                               "{ float4 v = float4(id, 1, 2); for (int i = 0; i < 1500; i++) v = sin(v * 1.1 + v.yzwx); o[id] = v; }";
    pD3DCompile compile = (pD3DCompile)(void *)GetProcAddress(LoadLibraryA("d3dcompiler_47.dll"), "D3DCompile");
    ID3DBlob *code = NULL;
    if (FAILED(compile(LOAD, sizeof LOAD - 1, NULL, NULL, NULL, "main", "cs_5_0", 0, 0, &code, NULL)) ||
        FAILED(ID3D11Device_CreateComputeShader(dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &load_cs))) return 0;
    ID3D11Texture2D *load = tex(1280, 720, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_UNORDERED_ACCESS);
    ID3D11Device_CreateUnorderedAccessView(dev, RES(load), NULL, &load_uav);
    return 1;
}
int wmain(int argc, wchar_t **argv) {
    if (argc < 2) return 2;
    int only = argc > 2 && argv[2][0] != 'a' ? _wtoi(argv[2]) : -1, busy = argc > 4 ? _wtoi(argv[4]) : 0, bad = 0;
    double seconds = argc > 3 ? _wtof(argv[3]) : 6;
    verbose = argc > 5;
    wchar_t exe[MAX_PATH], log[MAX_PATH];
    _snwprintf(exe, MAX_PATH, L"%ls\\pace_helper.exe", argv[1]);
    GetFullPathNameW(argv[1], MAX_PATH, log, NULL);
    WNDCLASSW wc = {.lpfnWndProc = DefWindowProcW, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"start_test"};
    RegisterClassW(&wc);
    if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx))) return 2;
    for (int i = 0; i < busy; i++) CloseHandle(CreateThread(NULL, 0, burn, NULL, 0, NULL));
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    if (!load_make()) return 2;
    if (argc > 2 && !wcscmp(argv[2], L"scale")) {
        AutoScale a = {0};
        HWND wnd = CreateWindowExW(0, L"start_test", L"Pace start test", WS_POPUP | WS_VISIBLE, 0, 0, (int)(W = 1920), (int)(H = 1080), NULL, NULL, wc.hInstance, NULL);
        bb = tex(W, H, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET);
        scene_textures(W / 2, H / 2);
        if (!pfg_start(dev, ctx, wnd, W, H, DXGI_FORMAT_R8G8B8A8_UNORM, exe, log, 1, say)) { printf("no start\n"); return 1; }
        pfg_set_upscaling(1, W / 2, H / 2);
        UINT gpu = argc > 3 ? (UINT)_wtoi(argv[3]) : 7;
        if (scale_run(&a, 25, 1, 16.7, 9)) { bad++; printf("FAIL: smaller although the processor is the limit\n"); }
        if (!scale_run(&a, 5, gpu, 16.7, 20)) { bad++; printf("FAIL: the graphics card is too slow and the size stays\n"); }
        if (scale_run(&a, 5, 1, 16.7, 26)) { bad++; printf("FAIL: a light place and not the full size\n"); }
        pfg_stop();
        printf(bad ? "%d FAILED\n" : "scale passed\n", bad);
        return bad;
    }
    for (int k = 0; k < (int)(sizeof CASES / sizeof *CASES); k++) {
        const Case *c = &CASES[k];
        if (only >= 0 && only != k) continue;
        if (only < 0 && k >= 11) break;   // the others on their own: a minute is the limit
        W = c->w; H = c->h;
        HWND wnd = CreateWindowExW(0, L"start_test", L"Pace start test", WS_POPUP | WS_VISIBLE, W == 1280 ? 60 : 0, W == 1280 ? 60 : 0, (int)W, (int)H, NULL, NULL, wc.hInstance, NULL);
        D3D11_DEPTH_STENCIL_VIEW_DESC dd = {.Format = DXGI_FORMAT_D24_UNORM_S8_UINT, .ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D};
        low = tex(W / 2, H / 2, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET);
        bb = tex(W, H, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET);
        depth = tex(W / 2, H / 2, DXGI_FORMAT_R24G8_TYPELESS, D3D11_BIND_DEPTH_STENCIL);
        ID3D11Device_CreateRenderTargetView(dev, RES(low), NULL, &low_rtv);
        ID3D11Device_CreateRenderTargetView(dev, RES(bb), NULL, &bb_rtv);
        ID3D11Device_CreateDepthStencilView(dev, RES(depth), &dd, &dsv);
        pfg_set_vsync(c->vsync); pfg_set_shown_limit(c->limit_us); pfg_set_base_cap(c->cap); pfg_set_steady(c->steady);
        if (!pfg_start(dev, ctx, wnd, W, H, DXGI_FORMAT_R8G8B8A8_UNORM, exe, log, c->generate, say)) { printf("no start\n"); return 1; }
        pfg_set_upscaling(1, W / 2, H / 2);
        Result a = run(c, 0, seconds), b = run(c, 1, seconds);
        double cost = 100 * (1 - b.fps / a.fps);
        printf("%2d %-42s without %5.1f ms at %6.2f fps (%.0f shown) | with %5.1f ms at %6.2f fps, held %4.1f ms, steps change by %.1f ms | delay %+5.1f ms, frame rate %+.2f %%\n",
               k, c->name, a.delay, a.fps, a.shown, b.delay, b.fps, b.hold, b.vary, b.delay - a.delay, -cost);
        fflush(stdout);
        if (cost > 1.0) { bad++; printf("FAIL: it costs more than 1 %% of the frame rate\n"); }
        if (b.delay > a.delay + 1) { bad++; printf("FAIL: more input delay\n"); }
        pfg_stop();
        DROP(low_rtv); DROP(bb_rtv); DROP(dsv); DROP(low); DROP(bb); DROP(depth);
        DestroyWindow(wnd);
    }
    printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
