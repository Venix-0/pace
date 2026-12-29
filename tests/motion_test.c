// Test for the per-object motion vectors' kept positions: the same scene drawn twice, once with every thing's last place made
// again by a second run of its vertex shader (g_mo_keep 0), once read from last frame's buffer. The motion vector textures must
// be the same within 0.004 px, and match the motion worked out on the processor. Everything drawn twice, as Arma does (depth, then
// colour), must give the same picture from the same number of kept draws. Then the time of both.

#define pfg_motion_texture t_mv_texture_
#define pfg_scene_depth t_scene_depth_
#include <stdio.h>
#define COBJMACROS
#include <windows.h>
#include "../pace_core.c"
#include <stdarg.h>
#define W 640
#define H 360
static ID3D11Texture2D *t_mv, *t_dcopy; ID3D11Texture2D *t_mv_texture_(void) { return t_mv; } static ID3D11ShaderResourceView *t_dsrv; ID3D11ShaderResourceView *t_scene_depth_(void) { return t_dsrv; }
static void tlog(const char *f, ...) { va_list a; va_start(a, f); if (strstr(f, "NOT") || strstr(f, "not made")) { vprintf(f, a); puts(""); } va_end(a); }
#define DIE(...) do { printf("FAILED: " __VA_ARGS__); putchar('\n'); exit(1); } while (0)
#define OK(x) do { HRESULT h_ = (x); if (FAILED(h_)) DIE("%s -> %08lx", #x, (unsigned long)h_); } while (0)
static ID3D11Device *dev; static ID3D11DeviceContext *ctx; static ID3D11Buffer *cb2, *cb4, *vb, *ib; static ID3D11Texture2D *stg, *dt, *col; static ID3D11DepthStencilView *dsv; static ID3D11RenderTargetView *rtv, *mrtv;
static ID3D11VertexShader *vs; static ID3D11PixelShader *ps; static ID3D11InputLayout *il; static ID3D11DepthStencilState *dss; static ID3D11RasterizerState *rs;
static void wr(ID3D11Buffer *b, const void *d, UINT n) { D3D11_MAPPED_SUBRESOURCE m; OK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)); memcpy(m.pData, d, n); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0); }
#define NO 300
static int t_fault, t_double, t_segs;
static const float FX = 1, FY = 1.0f * W / H;
static int there(int i, int f) { return !(i % 11 == 3 && (f / 7) % 3 == 1); }           // some leave the picture and come back
static void place(int i, int f, float *p) {
    int t = i % 5 == 1 ? (f / 9 % 2 ? f / 9 * 9 : f) : f;                                 // some stop and start again
    float k = i % 7 == 0 ? 0 : 0.02f + 0.0004f * i;                                       // some never move
    p[0] = (i % 20 - 9.5f) * 1.7f + k * (float)sin(t * 0.3 + i); p[1] = (i / 20 - 7) * 1.1f + k * (float)cos(t * 0.23 + i); p[2] = 18 + (i % 3) * 2 + k * t * 0.1f; }
static void cambase(int f, int mv, double *e) { e[0] = mv ? 0.4 * sin(f * 0.05) : 0; e[1] = mv ? 0.02 * f : 0; e[2] = 0; }
static void projm(float *P) { memset(P, 0, 112); P[0] = FX; P[5] = FY; P[10] = 1.0002f; P[11] = 1; P[14] = -0.1f * 1.0002f; }
static float *read_mv(void) {
    static float o[W * H * 2]; ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)t_mv); D3D11_MAPPED_SUBRESOURCE m; OK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m));
    for (int y = 0; y < H; y++) memcpy(o + y * W * 2, (char *)m.pData + y * m.RowPitch, W * 8); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)stg, 0); return o; }
static void frame(int f, int cm, int shift) {
    double e[3]; cambase(f, cm, e); float P[28]; projm(P); static const float z4[4] = {0}, none[4] = {-999, -999, 0, 0};
    g_jx = (f * 7 % 16) / 16.f - .5f; g_jy = (f * 5 % 16) / 16.f - .5f;
    D3D11_VIEWPORT v = {0, 0, W, H, 0, 1};
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, dsv); ID3D11DeviceContext_RSSetViewports(ctx, 1, &v); ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, z4); ID3D11DeviceContext_ClearRenderTargetView(ctx, mrtv, none);
    ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 1, 0); ID3D11DeviceContext_OMSetDepthStencilState(ctx, dss, 0); ID3D11DeviceContext_RSSetState(ctx, rs);
    ID3D11DeviceContext_IASetInputLayout(ctx, il); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
    UINT st = 12, of = 0; ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &st, &of); ID3D11DeviceContext_IASetIndexBuffer(ctx, ib, DXGI_FORMAT_R32_UINT, 0);
    double vp[16]; for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) vp[r * 4 + c] = 0;   // clip = vp x world (columns)
    vp[0] = FX; vp[3] = -FX * e[0]; vp[5] = FY; vp[7] = -FY * e[1]; vp[10] = 1.0002; vp[11] = -0.1 * 1.0002 - 1.0002 * e[2]; vp[14] = 1; vp[15] = -e[2]; mo_camera(vp);
    g_world_depth = (ID3D11Resource *)dt; g_at_world = 1; wr(cb2, P, 112);
    for (int pass = 0; pass <= t_double; pass++) for (int k = 0; k < NO; k++) { int i = (k + (shift ? f * 13 : 0)) % NO; if (!there(i, f)) continue;
        float p[3], cb[60] = {0}; place(i, f, p); for (int a = 0; a < 3; a++) { cb[a * 5] = 1; cb[a * 4 + 3] = p[a]; cb[16 + a * 5] = 1; cb[16 + a * 4 + 3] = (float)(p[a] - e[a]); cb[56 + a] = (float)e[a]; }
        wr(cb4, cb, 240); ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 2, 1, &cb2); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 4, 1, &cb4); g_at_world = 1;
        ID3D11DeviceContext_DrawIndexed(ctx, 36, 0, 0); }
    if (t_fault) for (int i = 0; i < g_mo_nseg; i++) if (i % 9 == 4) g_mo_seg[i].was += 3;   // a wrong place read
    t_segs += g_mo_nseg; ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)t_dcopy, (ID3D11Resource *)dt); mo_pass(NULL, g_jx, g_jy); }
static void endf(void) { g_frame++; mo_frame(); }
static void reset(void) { g_frame += 200; do { g_frame++; mo_frame(); } while (g_frame & 1); g_frame++; mo_frame(); g_frame++; mo_frame(); g_mo_ids = 0; memset(g_mo_verdict, 0, sizeof g_mo_verdict); g_mo_small_px = g_mo_min_px = 0; g_mo_budget = 100000; }

static float keep[60][W * H * 2];
static int same(const char *n, int cm, int shift, int own) {
    int save = g_mo_measure_ok; unsigned bad = 0, nmv = 0, wrong = 0, chk = 0; double worst = 0; g_mo_measure_ok = own == 1; unsigned r0 = 0, t0 = 0;
    for (int run = 0; run < 2; run++) { reset(); g_mo_keep = run; r0 = g_mo_kept; t0 = g_mo_twice; t_segs = 0; t_fault = own == 2 && run;
        for (int f = 0; f < 60; f++) { frame(f, cm, shift); float *m = read_mv(); if (!run) memcpy(keep[f], m, sizeof keep[f]); else for (int i = 0; i < W * H * 2; i++) { bad += fabsf(m[i] - keep[f][i]) > 0.004f; nmv += m[i] > -900 && !(i & 1); }
            if (run && f) { double e0[3], e1[3]; cambase(f - 1, cm, e0); cambase(f, cm, e1);   // each thing's front face centre against the exact answer
                for (int i = 0; i < NO; i++) { if (!there(i, f) || !there(i, f - 1)) continue; float a[3], b[3]; place(i, f - 1, a); place(i, f, b); if (!memcmp(a, b, 12)) continue;
                    double z0 = a[2] - 0.4 - e0[2], z1 = b[2] - 0.4 - e1[2], x0 = FX * (a[0] - e0[0]) / z0, y0 = FY * (a[1] - e0[1]) / z0, x1 = FX * (b[0] - e1[0]) / z1, y1 = FY * (b[1] - e1[1]) / z1;
                    int px = (int)((x1 * .5 + .5) * W), py = (int)((.5 - y1 * .5) * H); if (px < 0 || py < 0 || px >= W || py >= H) continue; const float *q = m + (py * W + px) * 2; if (q[0] < -900) continue;
                    int hid = 0; for (int j = 0; j < NO && !hid; j++) { if (j == i || !there(j, f)) continue; float c[3]; place(j, f, c); double z = c[2] - 0.4 - e1[2]; if (z < z1) { double l = 1e9, r = -1e9, u = 1e9, d = -1e9;   // its front and back: the sides are between them
                        for (int s = 0; s < 8; s++) { double Z = z + (s & 4 ? .8 : 0), X = (FX * (c[0] - e1[0] + (s & 1 ? .4 : -.4)) / Z * .5 + .5) * W, Y = (.5 - FY * (c[1] - e1[1] + (s & 2 ? .4 : -.4)) / Z * .5) * H; l = fmin(l, X); r = fmax(r, X); u = fmin(u, Y); d = fmax(d, Y); }
                        hid = px > l - 3 && px < r + 3 && py > u - 3 && py < d + 3; } } if (hid) continue;   // a nearer thing in front of it
                    double d = hypot(q[0] - (x0 - x1) * .5 * W, q[1] - (y1 - y0) * .5 * H); chk++; if (d > worst) worst = d; wrong += d > 0.3;   // the pixel is up to half a pixel off the point worked out
                     } }
            endf(); } }
    printf("%-34s values that differ %u, pixels with motion %u; against the exact motion: %u checked, %u over 0.3 px, worst %.3f px; kept %u, made twice %u  %s\n", n, bad, nmv, chk, wrong, worst, g_mo_kept - r0, g_mo_twice - t0, (own == 1 || !bad) && !wrong && chk > 500 ? "ok" : "<-- FAILED");
    t_fault = 0; g_mo_measure_ok = save; return !((own == 1 || !bad) && !wrong && chk > 500); }
int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0); g_log = tlog; g_ready = 1; D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0, got; OK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &fl, 1, D3D11_SDK_VERSION, &dev, &got, &ctx)); device_hooks(dev);
    typedef HRESULT(WINAPI * d3dcompile_fn)(LPCVOID, SIZE_T, LPCSTR, const void *, void *, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **); d3dcompile_fn comp = (d3dcompile_fn)(void *)GetProcAddress(LoadLibraryA("d3dcompiler_47.dll"), "D3DCompile"); ID3DBlob *b, *er;
    static const char hl[] = "cbuffer A : register(b2) { row_major float4x4 P; float4 x[3]; }; cbuffer B : register(b4) { float4 r[15]; }; float4 vs(float3 p : POSITION) : SV_Position { float4 q = float4(p, 1); return mul(float4(dot(r[4], q), dot(r[5], q), dot(r[6], q), 1), P); } float4 ps() : SV_Target { return 1; }";
    OK(comp(hl, sizeof hl - 1, "t", NULL, NULL, "vs", "vs_5_0", 0, 0, &b, &er)); OK(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &vs));
    D3D11_INPUT_ELEMENT_DESC ie = {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}; OK(ID3D11Device_CreateInputLayout(dev, &ie, 1, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), &il));
    OK(comp(hl, sizeof hl - 1, "t", NULL, NULL, "ps", "ps_5_0", 0, 0, &b, &er)); OK(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps));
    D3D11_BUFFER_DESC bd = {112, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0}; OK(ID3D11Device_CreateBuffer(dev, &bd, NULL, &cb2)); bd.ByteWidth = 240; OK(ID3D11Device_CreateBuffer(dev, &bd, NULL, &cb4));
    float v[24]; for (int i = 0; i < 8; i++) for (int k = 0; k < 3; k++) v[i * 3 + k] = i >> k & 1 ? .4f : -.4f; UINT ix[36] = {0,1,2,1,3,2,4,6,5,5,6,7,0,4,1,1,4,5,2,3,6,3,7,6,0,2,4,2,6,4,1,5,3,3,5,7};
    D3D11_BUFFER_DESC gd = {sizeof v, D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0}; D3D11_SUBRESOURCE_DATA sd = {v, 0, 0}; OK(ID3D11Device_CreateBuffer(dev, &gd, &sd, &vb)); gd.ByteWidth = sizeof ix; gd.BindFlags = D3D11_BIND_INDEX_BUFFER; sd.pSysMem = ix; OK(ID3D11Device_CreateBuffer(dev, &gd, &sd, &ib));
    D3D11_TEXTURE2D_DESC td = {W, H, 1, 1, DXGI_FORMAT_R32G32_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS, 0, 0}; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &t_mv)); OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t_mv, NULL, &mrtv));
    D3D11_TEXTURE2D_DESC sg = td; sg.Usage = D3D11_USAGE_STAGING; sg.BindFlags = 0; sg.CPUAccessFlags = D3D11_CPU_ACCESS_READ; OK(ID3D11Device_CreateTexture2D(dev, &sg, NULL, &stg)); td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.BindFlags = D3D11_BIND_RENDER_TARGET; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &col)); OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)col, NULL, &rtv));
    td.Format = DXGI_FORMAT_R24G8_TYPELESS; td.BindFlags = D3D11_BIND_DEPTH_STENCIL; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &dt)); D3D11_DEPTH_STENCIL_VIEW_DESC dv = {DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_DSV_DIMENSION_TEXTURE2D, 0, {{0}}}; OK(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)dt, &dv, &dsv)); td.BindFlags = D3D11_BIND_SHADER_RESOURCE; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &t_dcopy)); D3D11_SHADER_RESOURCE_VIEW_DESC sv = {DXGI_FORMAT_R24_UNORM_X8_TYPELESS, D3D11_SRV_DIMENSION_TEXTURE2D, {{0, 1}}}; OK(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t_dcopy, &sv, &t_dsrv));
    D3D11_DEPTH_STENCIL_DESC dd = {TRUE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_LESS_EQUAL}; OK(ID3D11Device_CreateDepthStencilState(dev, &dd, &dss)); D3D11_RASTERIZER_DESC rd = {D3D11_FILL_SOLID, D3D11_CULL_NONE}; rd.DepthClipEnable = TRUE; OK(ID3D11Device_CreateRasterizerState(dev, &rd, &rs));
    g_dev = dev; g_ctx = ctx; g_out_w = g_render_w = W; g_out_h = g_render_h = H; g_fsr_on = 1; g_running = 1; g_cull = CU_OFF; calls_hook(); if (!mo_init()) DIE("pass not made"); int have = g_mo_measure_ok; if (!have || !g_mo_sway_ok) DIE("the compute passes are missing");
    int bad = same("camera still", 0, 0, 0) + same("camera moving", 1, 0, 0) + same("moving, draw order changing", 1, 1, 0); int once = t_segs; t_double = 1; bad += same("everything drawn twice", 1, 1, 0); if (t_segs != once) { printf("FAILED: %d kept draws, %d when drawn once\n", t_segs, once); bad++; } t_double = 0; puts("a deliberate fault (must fail):"); if (!same("fault", 1, 0, 2)) { puts("FAILED: the fault was not seen"); bad++; } if (have) bad += same("with still things skipped", 1, 0, 1);
    for (int rep = 0; rep < 2; rep++) for (int m = 1; m >= 0; m--) { g_mo_measure_ok = 0; reset(); g_mo_keep = !m; double t = 0; int n = 0; unsigned d = 0;
        for (int f = 0; f < 400; f++) { g_mo_timing = 1; g_mo_cpu = 0; frame(f, 1, 0); if (f > 50) { t += g_mo_cpu; n++; d += (unsigned)g_mo_nseg; } endf(); if (f % 4 == 3) read_mv(); } g_mo_timing = 0;
        if (rep) printf("%s: %.3f ms of the render thread a frame for %.0f things (this software driver)\n", m ? "made twice " : "kept       ", t / n, (double)d / n); }
    puts(bad ? "FAILED" : "all the same"); return bad; }
