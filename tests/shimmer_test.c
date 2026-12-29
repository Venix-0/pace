// How much fine detail far away flickers while the camera moves, through the real FSR: shimmer_test.exe <folder with the helper> [pixels a frame] [jitter | few]
// A wall with windows, leaves in front of it (alpha tested) and gravel up to the horizon; the camera walks sideways. "Right" is the same
// picture from 64 samples a pixel. "shimmer" is how much a spot changes while the eye follows it (standard deviation over the
// frames; the first line of a run says it for the right picture), "error" the distance to that picture, "detail" the mean step
// between neighbours. All in 0..255. Needs a GPU; shows a window.
// Copyright (c) 2026 Venix
#define COBJMACROS
#include <windows.h>
#include <d3d11_4.h>
#include <d3dcompiler.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "../pace_bridge.h"
unsigned pfg_mfg_marker(void) { return 0; }
void pace_engine_swap(void) {}
#define OK(x) do { HRESULT h_ = (x); if (FAILED(h_)) { printf("FAILED: %s -> %08lx\n", #x, (unsigned long)h_); exit(2); } } while (0)
enum { W = 1720, H = 720, WARM = 50, SEEN = 20 };
#define FX (1.5f * H / W)
#define FY 1.5f
#define EYE 1.7f
#define WALL 60.f
#define LEAF 40.f
static ID3D11Device *dev; static ID3D11DeviceContext *ctx; static ID3D11Buffer *cb; static ID3D11ShaderResourceView *tex[3];
static ID3D11VertexShader *vs; static ID3D11PixelShader *ps, *ps_ref, *ps_ms; static ID3D11Texture2D *bb, *back, *ref_t; static ID3D11RenderTargetView *bb_rtv, *ref_rtv;
static const char HL[] =
    "cbuffer C : register(b0) { float2 size, jitter; float eye, bias; float2 pad; }; SamplerState s : register(s0); Texture2D<float4> wall : register(t0), leaf : register(t1), ground : register(t2);\n"
    "float4 vs(uint i : SV_VertexID) : SV_Position { return float4(i == 2 ? 3 : -1, i == 1 ? 3 : -1, 0, 1); }\n"
    "float2 ray(float2 p) { return float2(p.x / size.x * 2 - 1, 1 - p.y / size.y * 2) / float2(" "0.627907" ", 1.5); }\n"
    "float4 look(float2 p, float part, out float z) {\n"   // part: of a pixel, for the footprint
    "  float2 r = ray(p), rx = ray(p + float2(part, 0)), ry = ray(p + float2(0, part));\n"
    "#define U(q, d) float2((q.x * d + eye), -q.y * d)\n"
    "  float2 l = U(r, 40) / 3, w = U(r, 60) / 12;\n"
    "  float4 a = leaf.SampleGrad(s, l, U(rx, 40) / 3 - l, U(ry, 40) / 3 - l);\n"
    "  bool tree = frac(U(r, 40).x / 24) < .5 && r.y * 40 < 9;\n"
    "  float gz = r.y < 0 ? 1.7 / -r.y : 1e5;\n"
    "  if (tree && a.a > .5 && gz > 40) { z = 40; return a; }\n"
    "  if (gz > 60) { z = 60; return wall.SampleGrad(s, w, U(rx, 60) / 12 - w, U(ry, 60) / 12 - w); }\n"
    "  z = gz; float gx = 1.7 / -min(rx.y, -1e-4), gy = 1.7 / -min(ry.y, -1e-4);\n"
    "  float2 g = float2(r.x * gz + eye, gz) / 3;\n"
    "  return ground.SampleGrad(s, g, float2(rx.x * gx + eye, gx) / 3 - g, float2(ry.x * gy + eye, gy) / 3 - g);\n"
    "}\n"
    "float4 ps(float4 p : SV_Position, out float d : SV_Depth) : SV_Target { float z; float4 c = look(p.xy - jitter, 1, z); d = 5000 / 4999.9 * (1 - .1 / z); return float4(c.rgb, 1); }\n"
    // like 8x FSAA: edges from eight places in the pixel, textures as with one
    "static const float2 AT[8] = {{.5625,.3125},{.4375,.6875},{.8125,.5625},{.3125,.1875},{.1875,.8125},{.0625,.4375},{.6875,.9375},{.9375,.0625}};\n"
    "float4 ps_ms(float4 p : SV_Position, out float d : SV_Depth) : SV_Target { float z, n = 1e9; float3 c = 0; for (int i = 0; i < 8; i++) { c += look(floor(p.xy) + AT[i] - jitter, 1, z).rgb; n = min(n, z); } d = 5000 / 4999.9 * (1 - .1 / n); return float4(c / 8, 1); }\n"
    "float4 ps_ref(float4 p : SV_Position) : SV_Target { float z; float3 c = 0; for (int i = 0; i < 64; i++) c += look(floor(p.xy) + (float2(i % 8, i / 8) + .5) / 8, .125, z).rgb; return float4(c / 64, 1); }\n";
static void say(const char *f, ...) { va_list a; va_start(a, f); if (strstr(f, "ready")) { vprintf(f, a); puts(""); } va_end(a); }
static ID3DBlob *code(const char *entry, const char *target) {
    pD3DCompile comp = (pD3DCompile)(void *)GetProcAddress(LoadLibraryA("d3dcompiler_47.dll"), "D3DCompile"); ID3DBlob *b = NULL, *e = NULL;
    if (FAILED(comp(HL, sizeof HL - 1, "t", NULL, NULL, entry, target, 0, 0, &b, &e))) { puts(e ? (char *)ID3D10Blob_GetBufferPointer(e) : "compiler"); exit(2); }
    return b;
}
static ID3D11Texture2D *make(UINT w, UINT h, DXGI_FORMAT f, UINT bind) {
    D3D11_TEXTURE2D_DESC d = {w, h, 1, 1, f, {1, 0}, bind ? D3D11_USAGE_DEFAULT : D3D11_USAGE_STAGING, bind, bind ? 0 : D3D11_CPU_ACCESS_READ, 0}; ID3D11Texture2D *t; OK(ID3D11Device_CreateTexture2D(dev, &d, NULL, &t)); return t;
}
static unsigned rnd_s = 7; static double rnd(void) { rnd_s = rnd_s * 1664525 + 1013904223; return (rnd_s >> 8) / 16777216.0; }
static void textures(void) {   // 1024 x 1024 with all mips
    enum { N = 1024 }; static unsigned char p[N * N * 4];
    for (int k = 0; k < 3; k++) {
        for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
            unsigned char *q = p + (y * N + x) * 4; double v;
            if (k == 0) { int wx = x % 128, wy = y % 170, in = wx > 30 && wx < 98 && wy > 40 && wy < 130; v = in ? (wx % 34 < 4 || wy % 45 < 4 ? 225 : 35) : ((y % 16) < 2 || (x + y / 16 % 2 * 16) % 32 < 2 ? 95 : 165) + rnd() * 20; }
            else if (k == 1) v = 60; else v = 60 + rnd() * 90;
            q[0] = q[1] = q[2] = (unsigned char)v; q[3] = k == 1 ? 0 : 255;
        }
        if (k == 1) for (int i = 0; i < 2600; i++) {   // leaves
            double cx = rnd() * N, cy = rnd() * N, a = rnd() * 6.283, l = 10 + rnd() * 16, s = 45 + rnd() * 110;
            for (int y = -27; y <= 27; y++) for (int x = -27; x <= 27; x++) {
                double u = (x * cos(a) + y * sin(a)) / l, v = (y * cos(a) - x * sin(a)) / (l * .35); if (u * u + v * v > 1) continue;
                unsigned char *q = p + ((((int)cy + y) & (N - 1)) * N + (((int)cx + x) & (N - 1))) * 4; q[0] = q[1] = q[2] = (unsigned char)s; q[3] = 255;
            }
        }
        if (k == 2) for (int i = 0; i < 5000; i++) { int cx = (int)(rnd() * N), cy = (int)(rnd() * N), r = 2 + (int)(rnd() * 7), s = 40 + (int)(rnd() * 180); for (int y = -r; y <= r; y++) for (int x = -r; x <= r; x++) if (x * x + y * y <= r * r) memset(p + (((cy + y) & (N - 1)) * N + ((cx + x) & (N - 1))) * 4, s, 3); }
        D3D11_TEXTURE2D_DESC d = {N, N, 0, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, 0, D3D11_RESOURCE_MISC_GENERATE_MIPS};
        ID3D11Texture2D *t; OK(ID3D11Device_CreateTexture2D(dev, &d, NULL, &t)); ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)t, 0, NULL, p, N * 4, 0);
        OK(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t, NULL, &tex[k])); ID3D11DeviceContext_GenerateMips(ctx, tex[k]);
    }
}
static void draw(ID3D11RenderTargetView *rt, ID3D11DepthStencilView *ds, ID3D11PixelShader *p, ID3D11SamplerState *s, int w, int h, float jx, float jy, float eye) {
    float c[8] = {(float)w, (float)h, jx, jy, eye}; D3D11_VIEWPORT v = {0, 0, (float)w, (float)h, 0, 1};
    ID3D11DeviceContext_ClearState(ctx); ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)cb, 0, NULL, c, 0, 0);
    if (ds) ID3D11DeviceContext_ClearDepthStencilView(ctx, ds, D3D11_CLEAR_DEPTH, 1, 0);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rt, ds); ID3D11DeviceContext_RSSetViewports(ctx, 1, &v); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0); ID3D11DeviceContext_PSSetShader(ctx, p, NULL, 0); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &cb);
    ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &s); ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 3, tex); ID3D11DeviceContext_Draw(ctx, 3, 0); ID3D11DeviceContext_ClearState(ctx);
}
static ID3D11SamplerState *sampler(float bias, int aniso) {
    D3D11_SAMPLER_DESC d = {aniso > 1 ? D3D11_FILTER_ANISOTROPIC : D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_WRAP, bias, (UINT)aniso, D3D11_COMPARISON_NEVER, {0}, -D3D11_FLOAT32_MAX, D3D11_FLOAT32_MAX};
    ID3D11SamplerState *s; OK(ID3D11Device_CreateSamplerState(dev, &d, &s)); return s;
}
static unsigned char pic[W * H], want[W * H];
static struct { float sum, sq, sum2, sq2; char kind; } spot[W * H];   // kind: 0 wall, 1 leaves, 2 gravel, -1 lost
static float between(const unsigned char *p, float x) {   // Catmull-Rom along the row
    int i = (int)floorf(x); float f = x - (float)i, a = p[i - 1], b = p[i], c = p[i + 1], d = p[i + 2];
    return b + .5f * f * (c - a + f * (2 * a - 5 * b + 4 * c - d + f * (3 * (b - c) + d - a)));
}
static int kind_at(double x, int y, double eye, double *z) {
    double ry = (1 - (y + .5) / H * 2) / FY, gz = ry < 0 ? EYE / -ry : 1e5, rx = ((x + .5) / W * 2 - 1) / FX, tx = (rx * LEAF + eye) / 24;
    int k = gz <= WALL ? 2 : tx - floor(tx) < .5 && ry * LEAF < 9 ? 1 : 0;
    *z = k == 2 ? gz : k ? LEAF : WALL;
    return k;
}
static void grab(ID3D11Texture2D *t, unsigned char *o) {
    D3D11_MAPPED_SUBRESOURCE m; ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)back, (ID3D11Resource *)t); OK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m));
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) o[y * W + x] = ((unsigned char *)m.pData)[y * m.RowPitch + x * 4 + 1];
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0);
}
static double g_next, g_ms; static float vp[16];
// scale: percent of the picture, 0: native without FSR. step: how far the wall moves in a frame, pixels
static int g_ms8, g_sx = 1, g_sy = 1, g_lag, g_none;   // like 8x FSAA; what FSR is told of the jitter: signs, of how many frames later; the camera is not moved at all
static const char *g_name = "";
static void run(int scale, float bias, int aniso, float sharp, float step, ID3D11SamplerState *best) {
    static double walked; int fsr = scale > 0, w = W * (fsr ? scale : 100) / 100, h = H * (fsr ? scale : 100) / 100;
    ID3D11Texture2D *low = make(w, h, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE), *dep = make(w, h, DXGI_FORMAT_R24G8_TYPELESS, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE);
    ID3D11RenderTargetView *rt; ID3D11DepthStencilView *ds; D3D11_DEPTH_STENCIL_VIEW_DESC dd = {.Format = DXGI_FORMAT_D24_UNORM_S8_UINT, .ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D};
    OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)low, NULL, &rt)); OK(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)dep, &dd, &ds));
    ID3D11SamplerState *s = sampler(bias, aniso); pfg_set_upscaling(1, (UINT)w, (UINT)h); pfg_set_sharpness(sharp);
    double flick[3] = {0}, n[3] = {0}, err = 0, det = 0, right = 0, en = 0;
    for (int f = 0; f < WARM + SEEN; f++) {
        MSG m; while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        LARGE_INTEGER t, q; QueryPerformanceFrequency(&q); do QueryPerformanceCounter(&t); while (t.QuadPart * 1000.0 / q.QuadPart < g_next && (Sleep(0), 1)); g_next = t.QuadPart * 1000.0 / q.QuadPart + g_ms;
        walked = fmod(walked + step * WALL * 2 / (FX * W), 1200); float eye = (float)walked, jx, jy;
        pfg_input_mark(); pfg_next_jitter(&jx, &jy); { float a = jx, b = jy; if (g_lag) pfg_jitter_ahead(g_lag, &a, &b); if (g_none) jx = jy = a = b = 0; pfg_use_jitter(a * (float)g_sx, b * (float)g_sy); } vp[3] = -FX * eye;
        draw(rt, ds, g_ms8 ? ps_ms : ps, s, w, h, fsr ? jx : 0, fsr ? jy : 0, eye);
        if (fsr) pfg_take_scene_from((ID3D11Resource *)low, (ID3D11Resource *)bb, (ID3D11Resource *)dep, vp); else ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)bb, (ID3D11Resource *)low);
        if (f >= WARM) { grab(bb, pic); draw(ref_rtv, NULL, ps_ref, best, W, H, 0, 0, eye); grab(ref_t, want); }
        pfg_hand_over((ID3D11Resource *)bb);
        if (f < WARM) continue;
        if (f == WARM && _wgetenv(L"SHOT")) { static int k; char name[40]; snprintf(name, 40, "shimmer%d.pgm", k++); FILE *o = fopen(name, "wb"); fprintf(o, "P5 %d %d 255\n", W, H); fwrite(pic, 1, W * H, o); fclose(o); if (k == 1) { o = fopen("shimmer_right.pgm", "wb"); fprintf(o, "P5 %d %d 255\n", W, H); fwrite(want, 1, W * H, o); fclose(o); } }
        for (int y = 8; y < H - 8; y++) for (int x = 8, i = y * W + 8; x < W - 8; x++, i++) {
            err += abs(pic[i] - want[i]); det += abs(pic[i] - pic[i + 1]); right += abs(want[i] - want[i + 1]); en++;
            double z; if (f == WARM) { memset(&spot[i], 0, sizeof spot[i]); spot[i].kind = (char)kind_at(x, y, eye, &z); }
            if (spot[i].kind < 0) continue;
            z = spot[i].kind == 1 ? LEAF : spot[i].kind ? EYE / -((1 - (y + .5) / H * 2) / FY) : WALL;
            double at = x - step * WALL / z * (f - WARM), z2;
            if (at < 8 || kind_at(at, y, eye, &z2) != spot[i].kind) { spot[i].kind = -1; continue; }
            float v = between(pic + y * W, (float)at), r = between(want + y * W, (float)at); spot[i].sum += v; spot[i].sq += v * v; spot[i].sum2 += r; spot[i].sq2 += r * r;
        }
    }
    double best_[3] = {0};
    for (int i = 0; i < W * H; i++) { int x = i % W, y = i / W, k = spot[i].kind; if (x < 8 || y < 8 || x >= W - 8 || y >= H - 8 || k < 0) continue;
        flick[k] += sqrt(fmax(0, spot[i].sq / SEEN - pow(spot[i].sum / SEEN, 2))); best_[k] += sqrt(fmax(0, spot[i].sq2 / SEEN - pow(spot[i].sum2 / SEEN, 2))); n[k]++; }
    static float said = -1; if (said != step) { said = step; printf("%4.1f px a frame. The right picture: shimmer wall %.2f  leaves %.2f  gravel %.2f, detail %.2f\n", step, best_[0] / n[0], best_[1] / n[1], best_[2] / n[2], right / en); }
    if (!(right / en > 1)) { puts("FAILED: an empty picture"); exit(1); }
    printf("%-8s %-13s mip %+.2f  AF %2d  sharp %2.0f | shimmer: wall %5.2f  leaves %5.2f  gravel %5.2f | error %5.2f  detail %5.2f\n", !fsr ? "no FSR" : scale == 100 ? "native" : scale == 67 ? "Quality" : "Perform.", g_ms8 ? "8x FSAA" : g_name,
           bias, aniso, sharp * 100, flick[0] / n[0], flick[1] / n[1], flick[2] / n[2], err / en, det / en); fflush(stdout);
    ID3D11SamplerState_Release(s); ID3D11RenderTargetView_Release(rt); ID3D11DepthStencilView_Release(ds); ID3D11Texture2D_Release(low); ID3D11Texture2D_Release(dep);
}
int wmain(int argc, wchar_t **argv) {
    if (argc < 2) return 2;
    WNDCLASSW wc = {.lpfnWndProc = DefWindowProcW, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"shimmer_test"}; RegisterClassW(&wc);
    HWND wnd = CreateWindowExW(WS_EX_NOACTIVATE, L"shimmer_test", L"Pace shimmer test", WS_POPUP | WS_VISIBLE, 60, 60, W, H, NULL, NULL, wc.hInstance, NULL);
    OK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx));
    ID3DBlob *b = code("vs", "vs_5_0"); OK(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &vs));
    b = code("ps", "ps_5_0"); OK(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps));
    b = code("ps_ms", "ps_5_0"); OK(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_ms));
    b = code("ps_ref", "ps_5_0"); OK(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps_ref));
    D3D11_BUFFER_DESC bd = {32, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0}; OK(ID3D11Device_CreateBuffer(dev, &bd, NULL, &cb)); textures();
    bb = make(W, H, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE); ref_t = make(W, H, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET); back = make(W, H, DXGI_FORMAT_R8G8B8A8_UNORM, 0);
    OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)bb, NULL, &bb_rtv)); OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)ref_t, NULL, &ref_rtv));
    float zn = .1f, zf = 5000, a = zf / (zf - zn); vp[0] = FX; vp[5] = FY; vp[10] = a; vp[11] = -a * zn; vp[14] = 1;
    wchar_t exe[MAX_PATH], log[MAX_PATH]; _snwprintf(exe, MAX_PATH, L"%ls\\pace_helper.exe", argv[1]); GetFullPathNameW(argv[1], MAX_PATH, log, NULL);
    if (!pfg_start(dev, ctx, wnd, W, H, DXGI_FORMAT_R8G8B8A8_UNORM, exe, log, 1, say)) { puts("FAILED: no start"); return 1; }
    pfg_set_vsync(0); pfg_set_generated(0); pfg_set_steady(0);
    ID3D11SamplerState *best = sampler(0, 16); g_ms = 1000 / 60.;
    float step = argc > 2 ? (float)_wtof(argv[2]) : 1.3f;
    if (argc > 3 && !wcscmp(argv[3], L"few")) { run(100, 0, 16, 0, step, best); run(67, -.58f, 16, 0, step, best); pfg_stop(); return 0; }
    if (argc > 3) {   // "jitter": is it told right? Every other way must be worse
        static const struct { const char *name; int sx, sy, lag, none; } J[] = {{"as it is", 1, 1, 0, 0}, {"x reversed", -1, 1, 0, 0}, {"y reversed", 1, -1, 0, 0}, {"both reversed", -1, -1, 0, 0}, {"last frame's", 1, 1, -1, 0}, {"next frame's", 1, 1, 1, 0}, {"no jitter", 1, 1, 0, 1}};
        for (int k = 0; k < 2; k++) for (int i = 0; i < 7; i++) { g_name = J[i].name; g_sx = J[i].sx; g_sy = J[i].sy; g_lag = J[i].lag; g_none = J[i].none; run(k ? 67 : 100, k ? -.58f : 0, 16, 0, step, best); }
        pfg_stop(); return 0;
    }
    run(0, 0, 1, 0, step, best); run(0, 0, 16, 0, step, best); g_ms8 = 1; run(0, 0, 16, 0, step, best); g_ms8 = 0;
    run(100, 0, 1, 0, step, best); run(100, 0, 16, 0, step, best); run(100, .5f, 16, 0, step, best); g_ms8 = 1; run(100, 0, 16, 0, step, best); run(67, -1.58f, 16, 0, step, best); g_ms8 = 0;
    static const float B[] = {-1.58f, -1.08f, -.58f, -.08f, .42f};
    for (int i = 0; i < 5; i++) run(67, B[i], 16, 0, step, best);
    run(67, -1.58f, 1, 0, step, best); run(67, -1.58f, 16, .55f, step, best); run(67, -.58f, 16, .55f, step, best);
    run(50, -2, 16, 0, step, best); run(50, -1, 16, 0, step, best);
    int alive = pfg_running(); pfg_stop();
    if (!alive) puts("FAILED: the helper was lost");
    return !alive;
}
