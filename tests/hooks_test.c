// Copyright (c) 2026 Venix.
// The hooks, with this program as the game: it imports Direct3D like Arma, draws frames like Arma's (shadows, a world of objects
// at coordinates around 60000, a weapon, the upscale into the back buffer, an interface) and presents. The other end, pace_bridge.c,
// is played by the test. Checked: the camera, the jitter, the picture handed over, samplers, full screen, other mods' hooks, a second
// swapchain. hooks_test.exe [time | bare]: only how long each call takes, on the graphics card, with Pace and without
#define pfg_start t_start
#define pfg_stop t_stop
#define pfg_running t_active
#define pfg_helper_lost t_lost
#define pfg_hand_over t_present
#define pfg_next_jitter t_jitter
#define pfg_set_camera t_vpd
#define pfg_set_depth_range t_range
#define pfg_take_scene t_scene
#define pfg_take_scene_from t_scene_in
#define pfg_motion_texture t_mv
#define pfg_plain_frame t_fallback
#include "../pace_core.c"
#include <stdarg.h>
// Built with -DNATIVE Arma renders at full size, with -DFSAA=4 it draws the scene with FSAA and resolves it
#ifdef NATIVE
enum { W = 960, H = 540, RW = W, RH = H };
#else
enum { W = 960, H = 540, RW = 640, RH = 360 };
#endif
#ifndef FSAA
#define FSAA 1
#endif
static int bad, quiet;
static char logs[1 << 18];
static void say(const char *f, ...) {
    char l[1200]; va_list a; va_start(a, f); vsnprintf(l, sizeof l, f, a); va_end(a);
    if (strlen(logs) + strlen(l) + 2 < sizeof logs) { strcat(logs, l); strcat(logs, "\n"); }
}
#define CHECK(ok, ...) do { if (!(ok)) { bad++; printf("FAILED: " __VA_ARGS__); puts(""); } } while (0)
#define OK(x) do { HRESULT h_ = (x); if (FAILED(h_)) { printf("line %d: 0x%08lx\n%s", __LINE__, (unsigned long)h_, logs); exit(2); } } while (0)

static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
static ID3D11Texture2D *mv;
static double vpd[2][16]; static int scenes, presents, active = 1, stops, fallbacks; static float range[2]; static float jit[2];
static ID3D11Resource *handed; static ID3D11Texture2D *kept; static IDXGISwapChain *own;
int t_start(ID3D11Device *d, ID3D11DeviceContext *c, HWND w, UINT x, UINT y, DXGI_FORMAT f, const wchar_t *h, const wchar_t *l, uint32_t n, void (*log)(const char *fmt, ...)) {
    (void)c; (void)w; (void)f; (void)h; (void)l; (void)n; (void)log;
    D3D11_TEXTURE2D_DESC t = {x, y, 1, 1, DXGI_FORMAT_R16G16_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE, 0, 0};
    OK(ID3D11Device_CreateTexture2D(d, &t, NULL, &mv)); return 1;
}
void t_stop(void) { stops++; } int t_active(void) { return active; } int t_lost(void) { return 0; }
void t_present(ID3D11Resource *bb) { (void)bb; presents++; }
void t_jitter(float *x, float *y) { jit[0] = *x = (float)(presents % 7) / 7 - .43f; jit[1] = *y = (float)(presents % 5) / 5 - .39f; }
void t_vpd(const double v[16]) { memcpy(vpd[0], vpd[1], sizeof vpd[0]); memcpy(vpd[1], v, sizeof vpd[1]); }
void t_range(float a, float b) { range[0] = a; range[1] = b; }
void t_scene_in(ID3D11Resource *in, ID3D11Resource *bb, ID3D11Resource *depth, const float vp[16]) {
    (void)bb; (void)vp; scenes++; handed = in;
    D3D11_TEXTURE2D_DESC d; ID3D11Texture2D_GetDesc((ID3D11Texture2D *)depth, &d); CHECK(d.Format == DXGI_FORMAT_R24G8_TYPELESS && d.SampleDesc.Count == 1, "the depth handed over");
    ID3D11Texture2D_GetDesc((ID3D11Texture2D *)in, &d); d.Usage = D3D11_USAGE_STAGING; d.BindFlags = d.MiscFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (quiet) return;
    if (kept) ID3D11Texture2D_Release(kept);
    OK(ID3D11Device_CreateTexture2D(dev, &d, NULL, &kept)); ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)kept, 0, 0, 0, 0, in, 0, NULL);
}
void t_scene(ID3D11Resource *bb, ID3D11Resource *depth, const float vp[16]) { t_scene_in(bb, bb, depth, vp); }
ID3D11Texture2D *t_mv(void) { return mv; }
IDXGISwapChain *t_fallback(ID3D11Resource *r, HRESULT(STDMETHODCALLTYPE *c)(IDXGIFactory *, IUnknown *, DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **)) { (void)r; fallbacks++; CHECK(c != NULL, "no way to make a swapchain"); return own; }

static const char HLSL[] =
    "cbuffer P : register(b2) { row_major float4x4 proj; float4 p2[3]; } cbuffer O : register(b4) { float4 r[15]; }\n"
    "Texture2D<float4> scene : register(t0); SamplerState smp : register(s0);\n"
    "float4 vs(uint i : SV_VertexID) : SV_Position { float4 p = float4(float2(i & 1, i >> 1) - .5, 0, 1); return mul(float4(dot(p, r[4]), dot(p, r[5]), dot(p, r[6]), 1), proj); }\n"
    "float4 full(uint i : SV_VertexID) : SV_Position { return float4(float2(i << 1 & 2, i & 2) * float2(2, -2) + float2(-1, 1), 0, 1); }\n"
    "float4 ps(float4 p : SV_Position) : SV_Target { return float4(p.x % 7 / 6, p.y % 5 / 4, frac(p.x * p.y / 97) * 1.4, 1); }\n"   // over 1: must be cut
    "float4 up(float4 p : SV_Position) : SV_Target { return scene.Sample(smp, p.xy / float2(960, 540)); }\n";
static ID3D11Buffer *b2, *b4, *ib, *stage; static ID3D11VertexShader *vs, *full; static ID3D11PixelShader *ps, *up;
static ID3D11RenderTargetView *r_scene, *r_main, *r_bb, *r_shadow; static ID3D11DepthStencilView *d_scene, *d_main, *d_shadow; static ID3D11ShaderResourceView *s_scene; static ID3D11SamplerState *smp, *smp_shadow;
static ID3D11Texture2D *scene;
static void constants(ID3D11Buffer *b, const float *d, size_t n) { D3D11_MAPPED_SUBRESOURCE m; OK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)); memcpy(m.pData, d, n); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0); }
static void on_card(ID3D11Buffer *b, float *d, size_t n) { D3D11_MAPPED_SUBRESOURCE m; ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)stage, 0, 0, 0, 0, (ID3D11Resource *)b, 0, NULL);
    OK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)stage, 0, D3D11_MAP_READ, 0, &m)); memcpy(d, m.pData, n); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)stage, 0); }
static void projection(float *p, float near_) { memset(p, 0, 112); p[0] = 1.2f; p[5] = 1.2f * W / H; p[10] = 1.00001f; p[11] = 1; p[14] = -near_ * 1.00001f; }
typedef struct { double eye[3], yaw; } Eye;
static void object(float *f, const Eye *e, double x, double y, double z) {   // as Arma: the place in float, seen from the camera's exact one
    double c = cos(e->yaw), s = sin(e->yaw), r[3][3] = {{c, 0, -s}, {0, 1, 0}, {s, 0, c}};
    float at[3] = {(float)x, (float)y, (float)z};
    memset(f, 0, 240);
    for (int i = 0; i < 3; i++) { f[i * 5] = 1; f[i * 4 + 3] = at[i]; double t = 0; for (int k = 0; k < 3; k++) { f[16 + i * 4 + k] = (float)r[i][k]; t += r[i][k] * (at[k] - e->eye[k]); } f[19 + i * 4] = (float)t; }
}
static double off_px(const Eye *a, const Eye *b) {   // the camera's motion handed over against the true one, worst of things 2 to 200 m away
    double inv[16], worst = 0; if (!pfg_invert(vpd[1], inv)) return 1e9;
    for (int d = 0; d < 4; d++) for (int s = -1; s < 2; s++) {
        double z = (double[]){2, 5, 20, 200}[d], v[3] = {.5 * s * z, .2 * z, z}, w[3], n[4] = {v[0] * (double)1.2f, v[1] * (double)(1.2f * W / H), v[2] * (double)1.00001f - (double)(.07f * 1.00001f), v[2]}, p[4], q[4], u[3];
        double c = cos(b->yaw), t = sin(b->yaw); w[0] = c * v[0] + t * v[2] + b->eye[0]; w[1] = v[1] + b->eye[1]; w[2] = -t * v[0] + c * v[2] + b->eye[2];
        for (int i = 0; i < 4; i++) { p[i] = 0; for (int k = 0; k < 4; k++) p[i] += inv[i * 4 + k] * n[k]; }
        for (int i = 0; i < 4; i++) { q[i] = 0; for (int k = 0; k < 4; k++) q[i] += vpd[0][i * 4 + k] * p[k]; }
        c = cos(a->yaw); t = sin(a->yaw); for (int i = 0; i < 3; i++) w[i] -= a->eye[i];
        u[0] = c * w[0] - t * w[2]; u[1] = w[1]; u[2] = t * w[0] + c * w[2];
        double x = (q[0] / q[3] - u[0] * 1.2 / u[2]) * RW / 2, y = (q[1] / q[3] - u[1] * 1.2 * W / H / u[2]) * RH / 2;
        worst = fmax(worst, sqrt(x * x + y * y));
    }
    return worst;
}
static void frame(int n, const Eye *e, int objects, int weapon) {
    float p[28], o[60]; D3D11_VIEWPORT v = {0, 0, 512, 512, 0, 1}; ID3D11ShaderResourceView *none = NULL;
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &none);
    ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0); ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP); ID3D11DeviceContext_IASetIndexBuffer(ctx, ib, DXGI_FORMAT_R16_UINT, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 2, 1, &b2); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 4, 1, &b4);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &r_shadow, d_shadow); ID3D11DeviceContext_RSSetViewports(ctx, 1, &v);
    projection(p, 1); constants(b2, p, 112); object(o, e, e->eye[0], 0, e->eye[2] + 9); constants(b4, o, 240); ID3D11DeviceContext_DrawIndexed(ctx, 4, 0, 0);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &r_main, d_main); ID3D11DeviceContext_ClearDepthStencilView(ctx, d_main, D3D11_CLEAR_DEPTH, 1, 0);
    v = (D3D11_VIEWPORT){0, 0, RW, RH, .011f, .999f}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &v);
    ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &smp); ID3D11DeviceContext_PSSetSamplers(ctx, 1, 1, &smp_shadow);
    for (int i = 0; i < objects; i++) {
        projection(p, .07f); constants(b2, p, 112);
        int drives = i % 5 == 2, k = (i + (n / 9) * 3) % objects;   // some move; now and then others are drawn first
        object(o, e, 60010.37 + k % 40 * 3.1 + drives * n * .3, 12.3 + k % 7, 58007.9 + k / 40 * 7.7); constants(b4, o, 240);
        if (i % 50 == 3) { float card[28], q[28]; on_card(b2, card, 112); memcpy(q, p, 112); q[8] += 2 * g_jx / RW; q[9] -= 2 * g_jy / RH; CHECK(quiet || !memcmp(card, q, 112), "frame %d, object %d: the projection on the card", n, i); on_card(b4, card, 112); CHECK(quiet || !memcmp(card, o, 112), "the object on the card"); }
        ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 4, 1, &b4);
        if (i & 1) ID3D11DeviceContext_DrawIndexed(ctx, 4, 0, 0); else ID3D11DeviceContext_DrawInstanced(ctx, 4, 1, 0, 0);
    }
    if (weapon) {
        v.MinDepth = 0; v.MaxDepth = .011f; ID3D11DeviceContext_RSSetViewports(ctx, 1, &v); projection(p, .01f); p[0] = 1.5f; constants(b2, p, 112);
        object(o, e, e->eye[0], e->eye[1], e->eye[2] + 1); constants(b4, o, 240); ID3D11DeviceContext_Draw(ctx, 4, 0); CHECK(g_on_camera, "the weapon not seen as one");
    }
    v = (D3D11_VIEWPORT){0, 0, RW, RH, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &v);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &r_scene, FSAA > 1 ? d_scene : NULL); ID3D11DeviceContext_VSSetShader(ctx, full, NULL, 0); ID3D11DeviceContext_Draw(ctx, 3, 0);   // the scene's picture everywhere
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &r_bb, NULL); v.Width = W; v.Height = H; ID3D11DeviceContext_RSSetViewports(ctx, 1, &v);
    ID3D11DeviceContext_PSSetShader(ctx, up, NULL, 0); ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &s_scene);
    int before = scenes; ID3D11DeviceContext_Draw(ctx, 3, 0);
    CHECK(g_running != 1 || scenes == before + (n > 0 || RW == W), "frame %d: the scene handed over %d times", n, scenes - before);   // the first frame only learns the render size
    ID3D11RenderTargetView *rt; ID3D11DepthStencilView *ds; D3D11_VIEWPORT w[16]; UINT nv = 16; ID3D11SamplerState *sm; ID3D11ComputeShader *cs; ID3D11ShaderResourceView *sr;
    ID3D11DeviceContext_OMGetRenderTargets(ctx, 1, &rt, &ds); ID3D11DeviceContext_RSGetViewports(ctx, &nv, w); ID3D11DeviceContext_PSGetSamplers(ctx, 0, 1, &sm); ID3D11DeviceContext_CSGetShader(ctx, &cs, NULL, NULL); ID3D11DeviceContext_PSGetShaderResources(ctx, 0, 1, &sr);
    CHECK(rt == r_bb && !ds && nv == 1 && w[0].Width == W && !cs && sr == s_scene, "the game's state after the last step");
    if (rt) ID3D11RenderTargetView_Release(rt);
    if (sm) ID3D11SamplerState_Release(sm);
    if (sr) ID3D11ShaderResourceView_Release(sr);
    ID3D11DeviceContext_DrawInstanced(ctx, 3, 1, 0, 0); CHECK(scenes <= before + 1, "the interface taken for the scene");
}
static int picture_wrong(void) {   // what was handed over against the scene itself
    D3D11_TEXTURE2D_DESC d; D3D11_MAPPED_SUBRESOURCE a, b; ID3D11Texture2D *s; int wrong = 0;
    ID3D11Texture2D_GetDesc(scene, &d); d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; OK(ID3D11Device_CreateTexture2D(dev, &d, NULL, &s)); ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)s, (ID3D11Resource *)scene);
    OK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)s, 0, D3D11_MAP_READ, 0, &a)); OK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)kept, 0, D3D11_MAP_READ, 0, &b));
    for (UINT y = 0; y < d.Height; y++) for (UINT x = 0; x < d.Width * 4; x++) {
        unsigned h = ((unsigned short *)((char *)a.pData + y * a.RowPitch))[x]; int e = h >> 10 & 31; float f = e ? ldexpf((float)(1024 + (h & 1023)), e - 25) : ldexpf((float)(h & 1023), -24);
        wrong += fabsf(fminf(f, 1) * 255 - ((unsigned char *)b.pData + y * b.RowPitch)[x]) > .51f;
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)s, 0); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)kept, 0); ID3D11Texture2D_Release(s);
    return wrong;
}
static __typeof__(((ID3D11DeviceContextVtbl *)0)->CopyResource) other_cr_was; static int other_calls; static void STDMETHODCALLTYPE other_cr(ID3D11DeviceContext *c, ID3D11Resource *a, ID3D11Resource *b) { other_calls++; other_cr_was(c, a, b); }
static HRESULT(STDMETHODCALLTYPE *other_present_was)(IDXGISwapChain *, UINT, UINT); static int inside;
static HRESULT STDMETHODCALLTYPE other_present(IDXGISwapChain *sc, UINT s, UINT f) { return other_present_was(sc, s, f); }
static HRESULT(STDMETHODCALLTYPE *loop_was)(IDXGISwapChain *, UINT, UINT); static HRESULT STDMETHODCALLTYPE loop(IDXGISwapChain *sc, UINT s, UINT f) { if (inside++ < 3) IDXGISwapChain_Present(sc, s, f); return loop_was(sc, s, f); }
static int deep; static HRESULT STDMETHODCALLTYPE round_and_round(IDXGISwapChain *sc, UINT s, UINT f) { return deep++ < 1000 ? IDXGISwapChain_Present(sc, s, f) : S_OK; }   // an overlay inside DXGI's own Present
static HWND window(void) {
    WNDCLASSW c = {.lpfnWndProc = DefWindowProcW, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"hooks_test"}; RegisterClassW(&c);
    return CreateWindowExW(0, c.lpszClassName, L"", WS_POPUP, 0, 0, W, H, NULL, NULL, c.hInstance, NULL);
}
int main(int argc, char **argv) {
    static const GUID factory = {0x7b7166ec, 0x21c7, 0x44ae, {0xb2, 0x1a, 0xc9, 0xae, 0x32, 0x1a, 0xe3, 0x69}};
    int bare = argc > 1 && !strcmp(argv[1], "bare"), timing = bare || (argc > 1 && !strcmp(argv[1], "time"));
    wchar_t dir[MAX_PATH], p[MAX_PATH]; GetTempPathW(MAX_PATH, dir); swprintf(dir + wcslen(dir), 60, L"pace_hooks_%lu", GetCurrentProcessId()); CreateDirectoryW(dir, NULL);
    swprintf(p, MAX_PATH, L"%ls\\Pace", dir); CreateDirectoryW(p, NULL);
    swprintf(p, MAX_PATH, L"%ls\\Pace\\pace_helper.exe", dir); fclose(_wfopen(p, L"w"));
    swprintf(p, MAX_PATH, L"%ls\\Pace\\settings.txt", dir); FILE *f = _wfopen(p, L"w"); fputs("\n\n0\nquality vsyncoff nobldcull fg6\n", f); fclose(f);
    if (!bare) { CHECK(pace_install(GetModuleHandleW(NULL), dir, say), "not installed"); CHECK(g_ready && g_mode == 2, "the settings were not read"); }
    IDXGIFactory *fac; IDXGISwapChain *sc; HWND w = window();
    OK(D3D11CreateDevice(NULL, timing ? D3D_DRIVER_TYPE_HARDWARE : D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx)); OK(CreateDXGIFactory(&factory, (void **)&fac));
    DXGI_SWAP_CHAIN_DESC sd = {{W, H, {0, 1}, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 0}, {1, 0}, DXGI_USAGE_RENDER_TARGET_OUTPUT, 1, w, TRUE, DXGI_SWAP_EFFECT_DISCARD, 0};
    OK(IDXGIFactory_CreateSwapChain(fac, (IUnknown *)dev, &sd, &sc)); CHECK(bare || (g_running == 1 && g_own_chain == sc), "not running");
    DXGI_SWAP_CHAIN_DESC is; IDXGISwapChain_GetDesc(sc, &is); CHECK(bare || is.OutputWindow != w && is.BufferDesc.Width == W, "the game's swapchain is on its own window");

    ID3DBlob *k; HRESULT(WINAPI *comp)(LPCVOID, SIZE_T, LPCSTR, const void *, void *, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **) = (void *)GetProcAddress(LoadLibraryA("d3dcompiler_47.dll"), "D3DCompile");
#define SHADER(kind, name, entry, target) OK(comp(HLSL, sizeof HLSL - 1, "t", 0, 0, entry, target, 0, 0, &k, 0)); OK(ID3D11Device_Create##kind##Shader(dev, ID3D10Blob_GetBufferPointer(k), ID3D10Blob_GetBufferSize(k), NULL, &name))
    SHADER(Vertex, vs, "vs", "vs_5_0"); SHADER(Vertex, full, "full", "vs_5_0"); SHADER(Pixel, ps, "ps", "ps_5_0"); SHADER(Pixel, up, "up", "ps_5_0");
    ID3D11Texture2D *bb, *t; D3D11_TEXTURE2D_DESC td = {RW, RH, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 0};
    OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &scene)); OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)scene, NULL, &r_scene)); OK(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)scene, NULL, &s_scene));
    D3D11_DEPTH_STENCIL_VIEW_DESC dv = {DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_DSV_DIMENSION_TEXTURE2D, 0, {{0}}};
    td.Format = DXGI_FORMAT_R24G8_TYPELESS; td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &t)); OK(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)t, &dv, &d_scene));
    r_main = r_scene; d_main = d_scene;
    if (FSAA > 1) {
        D3D11_TEXTURE2D_DESC m = td; D3D11_DEPTH_STENCIL_VIEW_DESC mv_ = dv; m.SampleDesc.Count = FSAA; mv_.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DMS;
        OK(ID3D11Device_CreateTexture2D(dev, &m, NULL, &t)); OK(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)t, &mv_, &d_main));
        m.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; m.BindFlags = D3D11_BIND_RENDER_TARGET; OK(ID3D11Device_CreateTexture2D(dev, &m, NULL, &t)); OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t, NULL, &r_main));
    }
    td.Width = td.Height = 512; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &t)); OK(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)t, &dv, &d_shadow));
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.BindFlags = D3D11_BIND_RENDER_TARGET; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &t)); OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t, NULL, &r_shadow));
    OK(IDXGISwapChain_GetBuffer(sc, 0, &iid_resource, (void **)&bb)); OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)bb, NULL, &r_bb));
    D3D11_BUFFER_DESC bd = {112, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0}; OK(ID3D11Device_CreateBuffer(dev, &bd, NULL, &b2)); bd.ByteWidth = 240; OK(ID3D11Device_CreateBuffer(dev, &bd, NULL, &b4));
    bd.Usage = D3D11_USAGE_STAGING; bd.BindFlags = 0; bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ; OK(ID3D11Device_CreateBuffer(dev, &bd, NULL, &stage));
    static const unsigned short idx[4] = {0, 1, 2, 3}; D3D11_SUBRESOURCE_DATA id = {idx, 0, 0}; bd = (D3D11_BUFFER_DESC){sizeof idx, D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0, 0, 0}; OK(ID3D11Device_CreateBuffer(dev, &bd, &id, &ib));
    D3D11_SAMPLER_DESC md = {D3D11_FILTER_MIN_MAG_MIP_LINEAR, 1, 1, 1, .5f, 1, D3D11_COMPARISON_LESS, {0}, 0, D3D11_FLOAT32_MAX}; OK(ID3D11Device_CreateSamplerState(dev, &md, &smp)); md.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_MIP_LINEAR; OK(ID3D11Device_CreateSamplerState(dev, &md, &smp_shadow));

    if (timing) {   // ns a call in the main view, the best of 30 rounds; what "bare" shows is Direct3D's own
        static const char *const WHAT[] = {"projection written", "object written", "vertex shader", "constant buffer", "texture", "viewport", "draw"};
        Eye e = {{60030, 14, 58000}, 0}; LARGE_INTEGER a, b, q; QueryPerformanceFrequency(&q); double best[7]; float pr[28], o[60]; quiet = 1; g_mo_off = 1;
        for (int i = 0; i < 7; i++) best[i] = 1e9;
        projection(pr, .07f); object(o, &e, 60010, 12, 58007);
        for (int n = 0; n < 34; n++) {
            scenes = 0; if (n < 4) { quiet = 1; frame(n, &e, 60, 1); IDXGISwapChain_Present(sc, 0, 0); continue; }
            D3D11_VIEWPORT v = {0, 0, RW, RH, .011f, .999f}; ID3D11ShaderResourceView *none = NULL;
            ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &none); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &r_scene, d_scene); ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
            for (int i = 0; i < 7; i++) {
                QueryPerformanceCounter(&a);
                for (int k = 0; k < 2000; k++) switch (i) {
                    case 0: constants(b2, pr, 112); break; case 1: constants(b4, o, 240); break;
                    case 2: ID3D11DeviceContext_VSSetShader(ctx, k & 1 ? vs : full, NULL, 0); break; case 3: ID3D11DeviceContext_VSSetConstantBuffers(ctx, 4, 1, k & 1 ? &b4 : &b2); break;
                    case 4: ID3D11DeviceContext_PSSetShaderResources(ctx, 1, 1, &none); break; case 5: ID3D11DeviceContext_RSSetViewports(ctx, 1, &v); break; default: ID3D11DeviceContext_DrawIndexed(ctx, 4, 0, 0);
                }
                QueryPerformanceCounter(&b); best[i] = fmin(best[i], (double)(b.QuadPart - a.QuadPart) * 1e9 / (double)q.QuadPart / 2000);
            }
            ID3D11DeviceContext_Flush(ctx); IDXGISwapChain_Present(sc, 0, 0);
        }
        for (int i = 0; i < 7; i++) printf("%s %.0f  ", WHAT[i], best[i]);
        puts(""); return 0;
    }
    double worst = 0, sum = 0; Eye was = {{0}}; int nsum = 0;
    for (int n = 0; n < 40; n++) {
        Eye e = {{60030.2 + n * .0213, 14.02 + .01 * sin(n * .7), 58000.6 + n * .057}, .003 * n}; MSG m; while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&m);
        frame(n, &e, 200, n % 3);
        if (n > 1) { double o = off_px(&was, &e); worst = fmax(worst, o); sum += o; nsum++; CHECK(range[0] == .011f && range[1] == .999f, "depths %f %f", range[0], range[1]); }
        if (n == 5 || n == 6) { int wrong = picture_wrong(); CHECK(!wrong, "%d values of the picture handed over are wrong", wrong); }
        was = e; IDXGISwapChain_Present(sc, 0, 0); CHECK(presents == n + 1, "frame %d not handed over", n); CHECK(g_render_w == RW && g_render_h == RH && g_fsr_on, "the render size %ux%u", g_render_w, g_render_h);
        CHECK(g_jx == jit[0] && g_jy == jit[1], "the jitter");
    }
    printf("the camera's motion for things from 2 m on: off by %.4f px on average, %.4f at worst\n", sum / nsum, worst); CHECK(worst < .02, "the camera's motion");

    // the draw test: every step holds back what it says, the picture and the limits are the game's again afterwards
    {
        Eye e = {{60030, 14, 58000}, 0}; int seen[ME_STEPS] = {0}, n = 0, was = presents; unsigned draws = 0, none = 0;
        quiet = 1; g_me_settle = 60; g_me_look = 100; me_click(); CHECK(g_me.on == 1, "not waiting"); g_me.due = 0;
        for (ULONGLONG t0 = GetTickCount64(); g_me.on && GetTickCount64() - t0 < 90000; n++) { if (g_me.on == 2) seen[g_me.step]++; frame(1 + n % 3, &e, 60, 0); IDXGISwapChain_Present(sc, 0, 0); if (g_me.on == 2) { CHECK(g_me.held[ME_PLAIN] == 0, "held back while all is drawn"); } }
        CHECK(!g_me.on, "the draw test does not end"); for (int i = 0; i < ME_STEPS; i++) CHECK(seen[i] > 8 && g_me.rounds[i] == ME_ROUNDS, "step %d: %d frames, %d rounds", i, seen[i], g_me.rounds[i]);
        for (int i = 0; i < MC_N; i++) { draws += g_me.k[i].draws; none += g_me.k[i].none; }
        CHECK(g_me.looks == ME_ROUNDS && draws / g_me.looks >= 60 && draws / g_me.looks <= 62, "%u looks, %u draws", g_me.looks, draws);
        printf("draw test: %d frames, %u draws looked at, %u showed nothing: %ls\n", n, draws, none, g_me.text);
        quiet = 0; presents = was;
    }
    // samplers: sharper by the render scale and the menu's; through many positions of its slider
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &r_scene, d_scene);
    for (int i = 0; i < 700; i++) {
        ID3D11SamplerState *in[2] = {smp, smp_shadow}, *g[2]; D3D11_SAMPLER_DESC a, b; g_mip_extra = -1 + i * .0025f; ID3D11DeviceContext_PSSetSamplers(ctx, 0, 2, in); ID3D11DeviceContext_PSGetSamplers(ctx, 0, 2, g);
        ID3D11SamplerState_GetDesc(g[0], &a); ID3D11SamplerState_GetDesc(g[1], &b); float want = .5f + g_mip_extra + log2f((float)RW / W);
        if (fabsf(a.MipLODBias - want) > .001f || b.MipLODBias != .5f) { CHECK(0, "sampler %d: bias %.3f, should be %.3f; the shadows' %.3f", i, a.MipLODBias, want, b.MipLODBias); break; }
        ID3D11SamplerState_Release(g[0]); ID3D11SamplerState_Release(g[1]);
    }
    g_mip_extra = 0;
    // full screen: answered, not done
    BOOL fs = 0; IDXGIOutput *o = NULL; OK(IDXGISwapChain_SetFullscreenState(sc, TRUE, NULL)); OK(IDXGISwapChain_GetFullscreenState(sc, &fs, &o)); IDXGISwapChain_GetDesc(sc, &is); CHECK(fs && is.Windowed, "full screen %d, windowed %d", fs, is.Windowed);
    if (o) { static DXGI_GAMMA_CONTROL_CAPABILITIES c; static DXGI_GAMMA_CONTROL g; CHECK(SUCCEEDED(IDXGIOutput_GetGammaControlCapabilities(o, &c)) && c.NumGammaControlPoints >= 2, "gamma"); CHECK(SUCCEEDED(IDXGIOutput_GetGammaControl(o, &g)) && g.GammaCurve[1024].Red > .9f, "gamma curve"); CHECK(SUCCEEDED(IDXGIOutput_SetGammaControl(o, &g)), "setting gamma"); IDXGIOutput_Release(o); }
    else puts("  (no monitor for the gamma check)");
    OK(IDXGISwapChain_SetFullscreenState(sc, FALSE, NULL)); IDXGISwapChain_GetFullscreenState(sc, &fs, NULL); CHECK(!fs, "still full screen");

    // Direct3D puts its own functions back whenever it sends its commands off: the very next call must be ours again
    ID3D11Query *qu; D3D11_QUERY_DESC qd = {D3D11_QUERY_EVENT, 0}; OK(ID3D11Device_CreateQuery(dev, &qd, &qu)); D3D11_MAPPED_SUBRESOURCE ma; BOOL done;
    for (int i = 0; i < 3; i++) {
        ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)qu);
        if (!i) ID3D11DeviceContext_Flush(ctx); else if (i == 1) ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)qu, &done, sizeof done, 0);
        else { ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)stage, 0, 0, 0, 0, (ID3D11Resource *)b4, 0, NULL); OK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)stage, 0, D3D11_MAP_READ, 0, &ma)); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)stage, 0); }
        void **vt = *(void ***)ctx; CHECK(vt[SLOT(UpdateSubresource)] == (void *)on_update && vt[SLOT(CopyResource)] == (void *)on_copy && vt[SLOT(CopySubresourceRegion)] == (void *)on_copy_region && vt[SLOT(DrawIndexed)] == (void *)on_draw_indexed, "after %s the hooks are gone", i ? i == 1 ? "GetData" : "Map" : "Flush");
    }
    // another mod patches the same entries after us: its hook stays and ours still runs, without going round
    void **vt = *(void ***)ctx, **at = &vt[SLOT(CopyResource)]; other_cr_was = (__typeof__(other_cr_was))*at; entry_set(at, (void *)other_cr);
    vt = *(void ***)sc; at = &vt[offsetof(IDXGISwapChainVtbl, Present) / sizeof(void *)]; other_present_was = (void *)*at; entry_set(at, (void *)other_present);
    calls_hook(); ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)stage, (ID3D11Resource *)b4); CHECK(other_calls == 1 && strstr(logs, "left to it"), "another mod's hook: %d calls", other_calls);
    { ID3D11Device *d2; ID3D11DeviceContext *c2; ID3D11DeviceContext1 *c1; (void)c1; OK(d3d_device(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &d2, NULL, &c2)); void **v2 = *(void ***)c2, *was2 = v2[SLOT(CopyResource)];
      entry_set(&v2[SLOT(CopyResource)], (void *)other_cr); D3D11_VIEWPORT v = {0, 0, 9, 9, 0, 1}; ID3D11DeviceContext_RSSetViewports(c2, 1, &v); ID3D11DeviceContext_OMSetRenderTargets(c2, 0, NULL, NULL); ID3D11DeviceContext_Draw(c2, 3, 0); ID3D11DeviceContext_Flush(c2);
      printf("a context Pace never touched: another mod's hook %s\n", v2[SLOT(CopyResource)] == (void *)other_cr ? "stays" : v2[SLOT(CopyResource)] == was2 ? "is undone by Direct3D itself" : "is replaced"); }
    Eye e = {{60031, 14, 58003}, .1};
    for (int n = 40; n < 43; n++) { frame(n, &e, 60, 1); ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)stage, (ID3D11Resource *)b4); IDXGISwapChain_Present(sc, 0, 0); }
    CHECK(presents == 43, "another mod's Present hook: %d frames", presents);
    // a swapchain for another window (an overlay's, a video's): Pace goes on
    IDXGISwapChain *sc2; HWND w2 = window(); sd.OutputWindow = w2; OK(IDXGIFactory_CreateSwapChain(fac, (IUnknown *)dev, &sd, &sc2)); CHECK(g_running == 1 && g_chain == sc, "another window's swapchain ended Pace");
    frame(43, &e, 60, 1); IDXGISwapChain_Present(sc, 0, 0); CHECK(presents == 44, "no frames after another window's swapchain"); own = sc2;
    // a new one for the game's: the helper stops, the frames go on without it
    IDXGISwapChain *sc3; sd.OutputWindow = w; OK(IDXGIFactory_CreateSwapChain(fac, (IUnknown *)dev, &sd, &sc3)); CHECK(g_running == 2 && stops == 1 && g_chain == sc3, "a new swapchain of the game's: state %d", g_running);
    IDXGISwapChain_GetDesc(sc3, &is); CHECK(is.OutputWindow != w, "the new one is on the game's window"); OK(IDXGISwapChain_Present(sc3, 0, 0)); CHECK(fallbacks == 1 && presents == 44, "the frame without the helper");
    // a Present that leads back into itself
    loop_was = (void *)dxgi_present; dxgi_present = loop; OK(IDXGISwapChain_Present(sc2, 0, 0)); CHECK(inside == 1 && g_presents_inside == 1, "a Present inside a Present: %d, %u", inside, g_presents_inside);
    { __typeof__(g_present_dxgi) was = g_present_dxgi; g_present_dxgi = round_and_round; OK(IDXGISwapChain_Present(sc3, 0, 0)); CHECK(deep >= 1 && deep <= 2, "an overlay leads back %d times", deep); g_present_dxgi = was; }
    ID3D11Device *d4; ID3D11DeviceContext *c4; IDXGISwapChain *sc4; sd.OutputWindow = window(); OK(D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &sd, &sc4, &d4, NULL, &c4)); dxgi_present = loop_was; OK(IDXGISwapChain_Present(sc4, 0, 0));
    if (bad || argc > 1) puts(logs);
    puts(bad ? "hooks_test FAILED" : "hooks_test passed");
    return bad != 0;
}
