// Copyright (c) 2026 Venix.
// Things far away: planes that come into view at full speed 1.6 km off, two of a kind side by side, others of their kind that only
// appear and stand still, someone walking far away, and what Arma draws flat over the whole sky. The view is that of a recording
// from the game (2292x960, Quality at 3440x1440). -999 in the motion vectors: the camera's stay. motion_far_test.exe [software]
#define pfg_motion_texture t_mv_texture_
#define pfg_scene_depth t_scene_depth_
#include "../pace_core.c"
#include <stdarg.h>
#define W 2292
#define H 960
#define FOCAL 853.0
#define NEAR_ 2.577
#define DIE(...) do { printf("FAILED: " __VA_ARGS__); putchar('\n'); exit(1); } while (0)
#define OK(x) do { HRESULT h_ = (x); if (FAILED(h_)) DIE("%s -> %08lx", #x, (unsigned long)h_); } while (0)
static ID3D11Texture2D *t_mv, *dt, *dcopy, *stg; static ID3D11ShaderResourceView *t_dsrv;
ID3D11Texture2D *t_mv_texture_(void) { return t_mv; }
ID3D11ShaderResourceView *t_scene_depth_(void) { return t_dsrv; }
static void tlog(const char *f, ...) { va_list a; va_start(a, f); if (strstr(f, "NOT") || strstr(f, "not made")) { vprintf(f, a); puts(""); } va_end(a); }
static ID3D11Device *dev; static ID3D11DeviceContext *ctx; static ID3D11Buffer *cb2, *cb4, *vb, *ib;
static ID3D11RenderTargetView *mrt, *rt; static ID3D11DepthStencilView *dsv; static ID3D11PixelShader *ps;
static ID3D11VertexShader *vs, *flat; static ID3D11InputLayout *il, *fil;
static const char HL[] =
    "cbuffer A : register(b2) { row_major float4x4 P; float4 x[3]; }; cbuffer B : register(b4) { float4 r[15]; };\n"
    "float4 vs(float3 p : POSITION) : SV_Position { float4 q = float4(p, 1); return mul(float4(dot(r[4], q), dot(r[5], q), dot(r[6], q), 1), P); }\n"
    "float4 flat_(float3 p : POSITION) : SV_Position { return float4(sign(p.xy) + P[3].xy * 1e-9, .9995, 1); }\n"   // it reads the camera's constants, but not for its place
    "float4 ps() : SV_Target { return 1; }\n";
static ID3DBlob *code(const char *entry, const char *target) {
    typedef HRESULT(WINAPI * d3dcompile_fn)(LPCVOID, SIZE_T, LPCSTR, const void *, void *, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **);
    ID3DBlob *b = NULL, *e = NULL; d3dcompile_fn comp = (d3dcompile_fn)(void *)GetProcAddress(LoadLibraryA("d3dcompiler_47.dll"), "D3DCompile");
    if (FAILED(comp(HL, sizeof HL - 1, "t", NULL, NULL, entry, target, 0, 0, &b, &e))) DIE("%s", e ? (char *)ID3D10Blob_GetBufferPointer(e) : "compiler");
    return b;
}
static void put(ID3D11Buffer *b, const void *d, UINT n) {
    D3D11_MAPPED_SUBRESOURCE m; OK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)); memcpy(m.pData, d, n); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0);
}

// ---- The scene, in the map's coordinates. from: the frame it appears in; every other thing of the same mesh is one of a kind
static const double EYE[3] = {20000, 100, 9000};
typedef struct { const char *what; int from; double at[3], step[3]; int moves; } Thing;   // moves: 1 must get its own motion, 0 must not
static const Thing T[] = {
    {"a plane 1.6 km away",            10, {-60, 40, 1594},  {2.8, .3, .9},  1},
    {"its wingman, 18 m beside it",    10, {-60, 58, 1600},  {2.8, .3, .9},  1},
    {"a jet 5 km away, 12 m a frame",  14, {-900, 700, 5000}, {12, 0, -2},   1},
    {"a helicopter 700 m away",        12, {150, 90, 700},   {-.9, .05, .2}, 1},
    {"parked, appears near another",   20, {400, -60, 1500}, {0, 0, 0},      0},
    {"parked, appears one frame later", 21, {412, -60, 1500}, {0, 0, 0},     0},
    {"parked, appears two frames later", 22, {424, -60, 1500}, {0, 0, 0},    0},
    {"slow, 1 km away",                0, {-300, -60, 1000}, {.02, 0, 0},    0}};
enum { N = sizeof T / sizeof *T, LEARN = 3 };   // LEARN: frames after which a thing's motion must be known
static double turn(int f) { return f * .0008; }   // the camera turns to the right by 0.7 pixels a frame
static void view(const double *p, int f, double *o) {   // from the map to the camera
    double c = cos(turn(f)), s = sin(turn(f)), x = p[0] - EYE[0], z = p[2] - EYE[2];
    o[0] = c * x - s * z; o[1] = p[1] - EYE[1]; o[2] = s * x + c * z;
}
static void spot(int i, int f, double *p) { for (int a = 0; a < 3; a++) p[a] = EYE[a] + T[i].at[a] + T[i].step[a] * (f - T[i].from); }
static void pixel(const double *v, double *o) { o[0] = v[0] / v[2] * FOCAL + W / 2.; o[1] = H / 2. - v[1] / v[2] * FOCAL; }
static void frame(int f) {
    static const float none[4] = {-999, -999, 0, 0}, zero[4] = {0};
    double c = cos(turn(f)), s = sin(turn(f)), p[3], e[3];
    const double fx = FOCAL * 2 / W, fy = FOCAL * 2 / H, a = 1.0002;
    float P[28] = {0}; P[0] = (float)fx; P[5] = (float)fy; P[10] = (float)a; P[11] = 1; P[14] = (float)(-NEAR_ * a);
    double R[9] = {c, 0, -s, 0, 1, 0, s, 0, c}, vp[16] = {0};
    for (int r = 0; r < 3; r++) e[r] = -(R[r * 3] * EYE[0] + R[r * 3 + 1] * EYE[1] + R[r * 3 + 2] * EYE[2]);
    for (int k = 0; k < 3; k++) { vp[k] = fx * R[k]; vp[4 + k] = fy * R[3 + k]; vp[8 + k] = a * R[6 + k]; vp[12 + k] = R[6 + k]; }
    vp[3] = fx * e[0]; vp[7] = fy * e[1]; vp[11] = a * e[2] - NEAR_ * a; vp[15] = e[2];
    mo_camera(vp);
    g_jx = (f * 7 % 16) / 16.f - .5f; g_jy = (f * 5 % 16) / 16.f - .5f;
    D3D11_VIEWPORT v = {0, 0, W, H, .011f, .999f}, sky = {0, 0, W, H, 0, 1}; UINT st = 12, of = 0;
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rt, dsv); g_at_world = 1;
    ID3D11DeviceContext_ClearRenderTargetView(ctx, mrt, none); ID3D11DeviceContext_ClearRenderTargetView(ctx, rt, zero); ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 1, 0);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &st, &of); ID3D11DeviceContext_IASetIndexBuffer(ctx, ib, DXGI_FORMAT_R32_UINT, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 2, 1, &cb2); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 4, 1, &cb4);
    put(cb2, P, 112);
    for (int i = -1; i < N; i++) {   // -1: the sky, fixed to the camera, so its matrix is another one each frame
        float M[60] = {0};
        if (i >= 0 && f < T[i].from) continue;
        if (i >= 0) spot(i, f, p); else memcpy(p, EYE, sizeof p);
        view(p, f, e);
        for (int r = 0; r < 3; r++) {
            for (int k = 0; k < 3; k++) { M[r * 4 + k] = (float)(i < 0 ? R[k * 3 + r] : r == k); M[16 + r * 4 + k] = (float)(i < 0 ? r == k : R[r * 3 + k]); }
            M[r * 4 + 3] = (float)p[r]; M[16 + r * 4 + 3] = (float)(i < 0 ? 0 : e[r]); M[56 + r] = (float)EYE[r];
        }
        put(cb4, M, 240);
        ID3D11DeviceContext_RSSetViewports(ctx, 1, i < 0 ? &sky : &v);
        ID3D11DeviceContext_IASetInputLayout(ctx, i < 0 ? fil : il); ID3D11DeviceContext_VSSetShader(ctx, i < 0 ? flat : vs, NULL, 0);
        ID3D11DeviceContext_DrawIndexed(ctx, i < 0 ? 6 : 36, i < 0 ? 36 : 0, 0);
    }
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)dcopy, (ID3D11Resource *)dt);
    mo_pass(NULL, g_jx, g_jy);
}
static int bad;
int main(int argc, char **argv) {
    static struct { int seen, none, first; double worst; } r[N];
    int software = argc > 1 && !strcmp(argv[1], "software"), sky_seen = 0, sky_wrong = 0;
    setvbuf(stdout, NULL, _IONBF, 0); g_log = tlog; g_ready = 1;
    OK(D3D11CreateDevice(NULL, software ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx)); device_hooks(dev);
    D3D11_INPUT_ELEMENT_DESC e = {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};
    ID3DBlob *b = code("vs", "vs_5_0"); OK(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &vs)); OK(ID3D11Device_CreateInputLayout(dev, &e, 1, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), &il));
    b = code("flat_", "vs_5_0"); OK(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &flat)); OK(ID3D11Device_CreateInputLayout(dev, &e, 1, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), &fil));
    b = code("ps", "ps_5_0"); OK(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps));
    float x[36]; for (int i = 0; i < 8; i++) for (int k = 0; k < 3; k++) x[i * 3 + k] = (i >> k & 1 ? 1.f : -1.f) * (k == 1 ? 6 : 7);   // 14 x 12 x 14 m
    static const float q[12] = {-1, -1, 0, 1, -1, 0, -1, 1, 0, 1, 1, 0}; memcpy(x + 24, q, sizeof q);
    static const UINT ix[42] = {0,1,2,1,3,2,4,6,5,5,6,7,0,4,1,1,4,5,2,3,6,3,7,6,0,2,4,2,6,4,1,5,3,3,5,7, 8,9,10,9,11,10};
    D3D11_BUFFER_DESC bd = {sizeof x, D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0}; D3D11_SUBRESOURCE_DATA sd = {x, 0, 0}; OK(ID3D11Device_CreateBuffer(dev, &bd, &sd, &vb));
    bd.ByteWidth = sizeof ix; bd.BindFlags = D3D11_BIND_INDEX_BUFFER; sd.pSysMem = ix; OK(ID3D11Device_CreateBuffer(dev, &bd, &sd, &ib));
    bd = (D3D11_BUFFER_DESC){112, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0}; OK(ID3D11Device_CreateBuffer(dev, &bd, NULL, &cb2)); bd.ByteWidth = 240; OK(ID3D11Device_CreateBuffer(dev, &bd, NULL, &cb4));
    D3D11_TEXTURE2D_DESC td = {W, H, 1, 1, DXGI_FORMAT_R32G32_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0}; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &t_mv)); OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t_mv, NULL, &mrt));
    td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &stg));
    td = (D3D11_TEXTURE2D_DESC){W, H, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0}; ID3D11Texture2D *col; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &col)); OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)col, NULL, &rt));
    td.Format = DXGI_FORMAT_R24G8_TYPELESS; td.BindFlags = D3D11_BIND_DEPTH_STENCIL; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &dt)); D3D11_DEPTH_STENCIL_VIEW_DESC dv = {DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_DSV_DIMENSION_TEXTURE2D, 0, {{0}}}; OK(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)dt, &dv, &dsv));
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &dcopy)); D3D11_SHADER_RESOURCE_VIEW_DESC sv = {DXGI_FORMAT_R24_UNORM_X8_TYPELESS, D3D11_SRV_DIMENSION_TEXTURE2D, {{0, 1}}}; OK(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)dcopy, &sv, &t_dsrv));
    D3D11_DEPTH_STENCIL_DESC dd = {TRUE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_LESS_EQUAL}; ID3D11DepthStencilState *ds; OK(ID3D11Device_CreateDepthStencilState(dev, &dd, &ds)); ID3D11DeviceContext_OMSetDepthStencilState(ctx, ds, 0);
    D3D11_RASTERIZER_DESC rd = {.FillMode = D3D11_FILL_SOLID, .CullMode = D3D11_CULL_NONE, .DepthClipEnable = TRUE}; ID3D11RasterizerState *rs; OK(ID3D11Device_CreateRasterizerState(dev, &rd, &rs)); ID3D11DeviceContext_RSSetState(ctx, rs);
    g_dev = dev; g_ctx = ctx; g_out_w = 3440; g_out_h = 1440; g_render_w = W; g_render_h = H; g_fsr_on = 1; g_running = 1; g_cull = CU_OFF; calls_hook();
    pfg_set_depth_range(.011f, .999f);
    if (!mo_init() || !g_mo_measure_ok) DIE("the passes were not made");
    for (int i = 0; i < N; i++) r[i].first = -1;
    for (int f = 0; f < 50; f++) {
        g_frame++; frame(f);
        ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)t_mv);
        D3D11_MAPPED_SUBRESOURCE m; OK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m));
#define AT(X, Y) ((const float *)((const char *)m.pData + (int)(Y) * m.RowPitch) + (int)(X) * 2)
        if (f > 5) for (int y = 20; y < 200; y += 20) for (int k = 0; k < 20; k++) { sky_seen++; sky_wrong += AT(1500 + k * 30, y)[0] != -999; }
        for (int i = 0; i < N; i++) {
            double p[3], v0[3], v1[3], a[2], z[2];
            if (f <= T[i].from) continue;
            spot(i, f, p); view(p, f, v1); v1[2] -= 7; spot(i, f - 1, p); view(p, f - 1, v0); v0[2] -= 7;   // the front's middle
            pixel(v1, a); pixel(v0, z);
            const float *g = AT(a[0], a[1]);
            if (!T[i].moves) { r[i].seen++; if (g[0] != -999 && hypot(g[0] - (z[0] - a[0]), g[1] - (z[1] - a[1])) > .1) r[i].none++; continue; }
            if (g[0] != -999 && r[i].first < 0) r[i].first = f - T[i].from;
            if (f < T[i].from + LEARN) continue;
            r[i].seen++;
            if (g[0] == -999) { r[i].none++; continue; }
            r[i].worst = fmax(r[i].worst, hypot(g[0] - (z[0] - a[0]), g[1] - (z[1] - a[1])));
        }
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)stg, 0);
        mo_frame();
    }
    for (int i = 0; i < N; i++) {
        int no = T[i].moves ? r[i].none || r[i].worst > .1 : r[i].none;
        if (T[i].moves) printf("%-34s %2d frames, without its own motion in %2d, worst %.3f px, first in frame %d  %s\n", T[i].what, r[i].seen, r[i].none, r[i].worst, r[i].first, no ? "FAILED" : "ok");
        else printf("%-34s %2d frames, a wrong motion in %d  %s\n", T[i].what, r[i].seen, r[i].none, no ? "FAILED" : "ok");
        bad += no;
    }
    printf("%-34s %d places, with something else than the camera's motion %d  %s\n", "the sky", sky_seen, sky_wrong, sky_wrong ? "FAILED" : "ok");
    bad += sky_wrong > 0;
    puts(bad ? "motion_far_test FAILED" : "motion_far_test passed");
    return bad != 0;
}
