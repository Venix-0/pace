// The kinds of moving things motion_test.c does not have, each against the motion worked out on the processor: plants (instance
// records in a ring that is started over in the middle of the frame), plants that change places, people (bones in a texture that
// is filled anew each frame), the weapon in the hands. Once with last frame's positions kept, once with second runs only.
// Copyright (c) 2026 Venix
#define pfg_motion_texture t_mv_texture_
#define pfg_scene_depth t_scene_depth_
#include "../pace_core.c"
#include <stdarg.h>
#define W 640
#define H 360
#define DIE(...) do { printf("FAILED: " __VA_ARGS__); putchar('\n'); exit(1); } while (0)
#define OK(x) do { HRESULT h_ = (x); if (FAILED(h_)) DIE("%s -> %08lx", #x, (unsigned long)h_); } while (0)
static ID3D11Texture2D *t_mv, *dt, *dcopy, *stg, *bones; static ID3D11ShaderResourceView *t_dsrv, *bsrv;
ID3D11Texture2D *t_mv_texture_(void) { return t_mv; }
ID3D11ShaderResourceView *t_scene_depth_(void) { return t_dsrv; }
static void tlog(const char *f, ...) { va_list a; va_start(a, f); if (strstr(f, "motion") || strstr(f, "nudge")) { vprintf(f, a); puts(""); } va_end(a); }
static ID3D11Device *dev; static ID3D11DeviceContext *ctx; static ID3D11Buffer *cb2, *cb4, *quad, *ring;
static ID3D11RenderTargetView *mrt, *rt; static ID3D11DepthStencilView *dsv; static ID3D11PixelShader *ps;
static struct { ID3D11VertexShader *vs; ID3D11InputLayout *il; } plant, person, plain;
static const char HL[] =
    "cbuffer A : register(b2) { row_major float4x4 P; float4 x[3]; }; cbuffer B : register(b4) { float4 r[15]; }; Texture2D<float4> bone : register(t15);\n"
    "float4 at(float3 v) { return mul(float4(v, 1), P); }\n"
    "float4 plant(float3 p : POSITION, float4 a : I0, float4 b : I1, float4 c : I2) : SV_Position { float4 q = float4(p, 1); return at(float3(dot(a, q), dot(b, q), dot(c, q))); }\n"
    "float4 plain(float3 p : POSITION) : SV_Position { float4 q = float4(p, 1); return at(float3(dot(r[4], q), dot(r[5], q), dot(r[6], q))); }\n"
    "float4 person(float3 p : POSITION, uint i : BLENDINDICES) : SV_Position { float4 q = float4(p + bone[uint2((uint)r[13].y + i, 0)].xyz, 1); return at(float3(dot(r[4], q), dot(r[5], q), dot(r[6], q))); }\n"
    "float4 ps() : SV_Target { return 1; }\n";
static ID3DBlob *code(const char *entry, const char *target) {
    typedef HRESULT(WINAPI * d3dcompile_fn)(LPCVOID, SIZE_T, LPCSTR, const void *, void *, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **);
    ID3DBlob *b = NULL, *e = NULL; d3dcompile_fn comp = (d3dcompile_fn)(void *)GetProcAddress(LoadLibraryA("d3dcompiler_47.dll"), "D3DCompile");
    if (FAILED(comp(HL, sizeof HL - 1, "t", NULL, NULL, entry, target, 0, 0, &b, &e))) DIE("%s", e ? (char *)ID3D10Blob_GetBufferPointer(e) : "compiler");
    return b;
}
static void *open_(void *b, D3D11_MAP how) { D3D11_MAPPED_SUBRESOURCE m; OK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, how, 0, &m)); return m.pData; }
static void close_(void *b) { ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0); }

// where things are: kind 0 plants, 1 plants after the ring started over, 2 plants that change places, 3 people, 4 the weapon
#define EACH 6
static double eye(int f) { return 0.05 * f; }
static void spot(int kind, int i, int f, double *p) {   // from the camera
    p[0] = (i - 2.5) * 2.2; p[1] = 3.2 - kind * 1.6; p[2] = 14 + i;
    if (kind == 4) { p[0] *= .05; p[1] *= .05; p[2] = .5 + .02 * i; p[0] += .002 * sin(f * .7 + i); p[1] += .001 * cos(f * .5); return; }   // it moves with the camera
    p[0] += 0.03 * sin(f * 0.6 + i) - (eye(f) - 2);
    if (kind == 3) p[1] += 0.05 * cos(f * 0.4 + i);
}
static void projection(float near_) { float P[28] = {0}; P[0] = 1; P[5] = (float)W / H; P[10] = 1.0002f; P[11] = 1; P[14] = -near_ * 1.0002f; memcpy(open_(cb2, D3D11_MAP_WRITE_DISCARD), P, 112); close_(cb2); }
static void object(const double *view, int bone, int f) {
    float M[60] = {0};
    for (int a = 0; a < 3; a++) { M[a * 5] = M[16 + a * 5] = 1; M[16 + a * 4 + 3] = (float)view[a]; M[a * 4 + 3] = (float)(view[a] + (a ? 0 : eye(f))); }
    M[53] = (float)bone; M[56] = (float)eye(f);
    memcpy(open_(cb4, D3D11_MAP_WRITE_DISCARD), M, 240); close_(cb4);
}
static int bad;
static void frame(int f, int swap) {
    static const float none[4] = {-999, -999, 0, 0}, zero[4] = {0};
    static const double here[3] = {0};
    D3D11_VIEWPORT v = {0, 0, W, H, 0, .999f}; UINT st[2] = {16, 80}, of[2] = {0, 0}; double p[3];
    g_jx = (f * 7 % 16) / 16.f - .5f; g_jy = (f * 5 % 16) / 16.f - .5f; g_at_world = 1;
    double vp[16] = {0}; vp[0] = 1; vp[3] = -eye(f); vp[5] = (double)W / H; vp[10] = 1.0002; vp[11] = -.1 * 1.0002; vp[14] = 1; mo_camera(vp);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rt, dsv); g_at_world = 1; ID3D11DeviceContext_RSSetViewports(ctx, 1, &v);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, mrt, none); ID3D11DeviceContext_ClearRenderTargetView(ctx, rt, zero); ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 1, 0);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP); ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
    ID3D11Buffer *vb[2] = {quad, ring}; ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 2, vb, st, of);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 2, 1, &cb2); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 4, 1, &cb4);
    projection(.1f);
    ID3D11DeviceContext_IASetInputLayout(ctx, plant.il); ID3D11DeviceContext_VSSetShader(ctx, plant.vs, NULL, 0); object(here, 0, f);
    for (int k = 0; k < 3; k++) {   // a new filling for the first two, the third behind the second; its place in the ring moves
        int first = k == 2 ? 20 + f % 5 : f % 7;
        float *r = (float *)open_(ring, k == 2 ? D3D11_MAP_WRITE_NO_OVERWRITE : D3D11_MAP_WRITE_DISCARD) + first * 20;
        for (int i = 0; i < EACH; i++, r += 20) {
            spot(k, k == 2 && swap ? EACH - 1 - i : i, f, p);
            float a = .01f * (float)sin(f * .5 + i), rec[12] = {cosf(a), -sinf(a), 0, (float)p[0], sinf(a), cosf(a), 0, (float)p[1], 0, 0, 1, (float)p[2]};
            memcpy(r, rec, sizeof rec);
        }
        close_(ring);
        ID3D11DeviceContext_DrawInstanced(ctx, 4, EACH, 0, (UINT)first);
    }
    int base = f * 13 % 40;   // the bones lie somewhere else every frame
    float *b = open_(bones, D3D11_MAP_WRITE_DISCARD);
    for (int i = 0; i < 64; i++) b[i * 4] = b[i * 4 + 1] = 50;   // everything else in it is far off
    for (int i = 0; i < EACH; i++) { double q[3]; spot(3, i, f, p); spot(3, i, 0, q); b[(base + i * 2) * 4] = b[(base + i * 2 + 1) * 4] = (float)(.03 * sin(f * .6 + i)); b[(base + i * 2) * 4 + 1] = b[(base + i * 2 + 1) * 4 + 1] = (float)(.05 * cos(f * .4 + i)); b[(base + i * 2) * 4 + 2] = b[(base + i * 2 + 1) * 4 + 2] = 0; }
    close_(bones);
    ID3D11DeviceContext_VSSetShaderResources(ctx, 15, 1, &bsrv); ID3D11DeviceContext_IASetInputLayout(ctx, person.il); ID3D11DeviceContext_VSSetShader(ctx, person.vs, NULL, 0);
    for (int i = 0; i < EACH; i++) { spot(3, i, f, p); p[0] -= .03 * sin(f * .6 + i); p[1] -= .05 * cos(f * .4 + i); object(p, base + i * 2, f); ID3D11DeviceContext_Draw(ctx, 4, 0); }
    projection(.01f);
    ID3D11DeviceContext_IASetInputLayout(ctx, plain.il); ID3D11DeviceContext_VSSetShader(ctx, plain.vs, NULL, 0);
    UINT small = 64; ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &quad, st, &small);   // the small square
    for (int i = 0; i < EACH; i++) { spot(4, i, f, p); object(p, 0, f); if (!g_on_camera) DIE("the weapon is not seen as one"); ID3D11DeviceContext_Draw(ctx, 4, 0); }
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)dcopy, (ID3D11Resource *)dt);
    mo_pass(NULL, g_jx, g_jy);
}
static void check(int f, int moved_places, unsigned *n, double *worst) {
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)t_mv);
    D3D11_MAPPED_SUBRESOURCE m; OK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m));
    for (int k = 0; k < 5; k++) for (int i = 0; i < EACH; i++) {
        double a[3], b[3]; spot(k, i, f, a); spot(k, i, f - 1, b);
        double x = (a[0] / a[2] * .5 + .5) * W, y = (.5 - a[1] / a[2] * .5 * W / H) * H, wx = (b[0] / b[2] - a[0] / a[2]) * .5 * W, wy = (a[1] / a[2] - b[1] / b[2]) * .5 * W;
        if (x < 2 || y < 2 || x >= W - 2 || y >= H - 2) continue;
        const float *q = (float *)((char *)m.pData + (int)y * m.RowPitch) + (int)x * 2;
        double d = hypot(q[0] - wx, q[1] - wy);
        if (k == 2 && moved_places) { if (q[0] != -999) { bad++; printf("  frame %d: plants that changed places got %.2f %.2f\n", f, q[0], q[1]); } continue; }
        n[k]++;
        if (d > worst[k]) worst[k] = d;
        if (!(d < .05) && bad++ < 12) printf("  frame %d kind %d no. %d: %.3f %.3f, should be %.3f %.3f\n", f, k, i, q[0], q[1], wx, wy);
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)stg, 0);
}
int main(void) {
    static const char *const KIND[5] = {"plants", "plants, second filling", "plants that change places", "people", "the weapon"};
    setvbuf(stdout, NULL, _IONBF, 0);
    g_log = tlog; g_ready = 1;
    OK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx)); device_hooks(dev);
    ID3DBlob *b;
    D3D11_INPUT_ELEMENT_DESC e[4] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"I", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1}, {"I", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1}, {"I", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
    D3D11_INPUT_ELEMENT_DESC s[2] = {e[0], {"BLENDINDICES", 0, DXGI_FORMAT_R32_UINT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0}};
#define VS(which, n, d) b = code(#which, "vs_5_0"); OK(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &which.vs)); OK(ID3D11Device_CreateInputLayout(dev, d, n, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), &which.il))
    VS(plant, 4, e); VS(person, 2, s); VS(plain, 1, e);
    if (!mo_shader(person.vs)->skinned || mo_shader(plant.vs)->skinned || mo_shader(plain.vs)->skinned) DIE("people not told from things");
    b = code("ps", "ps_5_0"); OK(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps));
    struct { float p[3]; UINT bone; } q[8]; for (int i = 0; i < 8; i++) { float h = i < 4 ? .3f : .01f; q[i].p[0] = i & 1 ? h : -h; q[i].p[1] = i & 2 ? -h : h; q[i].p[2] = 0; q[i].bone = (UINT)i & 1; }
    D3D11_BUFFER_DESC bd = {sizeof q, D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0}; D3D11_SUBRESOURCE_DATA sd = {q, 0, 0}; OK(ID3D11Device_CreateBuffer(dev, &bd, &sd, &quad));
    bd = (D3D11_BUFFER_DESC){80 * 64, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0}; OK(ID3D11Device_CreateBuffer(dev, &bd, NULL, &ring));
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; bd.ByteWidth = 112; OK(ID3D11Device_CreateBuffer(dev, &bd, NULL, &cb2)); bd.ByteWidth = 240; OK(ID3D11Device_CreateBuffer(dev, &bd, NULL, &cb4));
    D3D11_TEXTURE2D_DESC td = {64, 1, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, {1, 0}, D3D11_USAGE_DYNAMIC, D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE, 0}; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &bones)); OK(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)bones, NULL, &bsrv));
    td = (D3D11_TEXTURE2D_DESC){W, H, 1, 1, DXGI_FORMAT_R32G32_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0}; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &t_mv)); OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t_mv, NULL, &mrt));
    td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &stg));
    td = (D3D11_TEXTURE2D_DESC){W, H, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0}; ID3D11Texture2D *col; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &col)); OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)col, NULL, &rt));
    td.Format = DXGI_FORMAT_R24G8_TYPELESS; td.BindFlags = D3D11_BIND_DEPTH_STENCIL; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &dt)); D3D11_DEPTH_STENCIL_VIEW_DESC dv = {DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_DSV_DIMENSION_TEXTURE2D, 0, {{0}}}; OK(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)dt, &dv, &dsv));
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &dcopy)); D3D11_SHADER_RESOURCE_VIEW_DESC sv = {DXGI_FORMAT_R24_UNORM_X8_TYPELESS, D3D11_SRV_DIMENSION_TEXTURE2D, {{0, 1}}}; OK(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)dcopy, &sv, &t_dsrv));
    g_dev = dev; g_ctx = ctx; g_out_w = g_render_w = W; g_out_h = g_render_h = H; g_fsr_on = 1; g_running = 1; g_cull = CU_OFF; calls_hook();
    if (!mo_init() || !g_mo_sway_ok || !g_mo_measure_ok) DIE("the passes were not made");
    for (int keep = 1; keep >= 0; keep--) {
        unsigned n[5] = {0}; double worst[5] = {0};
        g_mo_keep = keep; g_mo_kept = g_mo_twice = 0;
        for (int f = 0; f < 80; f++) {
            g_frame++; frame(f, f >= 50); if (f >= 12) check(f, f == 50, n, worst);
            else { ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)t_mv); open_(stg, D3D11_MAP_READ); close_(stg); }   // like the game, never many frames ahead of the graphics card
            ID3D11DeviceContext_Flush(ctx); mo_frame();
        }
        printf("%s: kept %u, made twice %u\n", keep ? "places kept" : "second runs only", g_mo_kept, g_mo_twice);
        for (int k = 0; k < 5; k++) { printf("  %-28s %3u checked, worst %.4f px\n", KIND[k], n[k], worst[k]); if (n[k] < 100) { bad++; puts("  FAILED: too few seen"); } }
        // the counting of draws that do not follow the camera's nudge
        if (!g_mn[MN_YES] || g_mn[MN_OLD] || g_mn[MN_NOT] || g_mn[MN_NOCAM]) { bad++; printf("  FAILED: nudges %u %u %u %u\n", g_mn[MN_YES], g_mn[MN_OLD], g_mn[MN_NOT], g_mn[MN_NOCAM]); }
        g_jx += .1f; mo_nudge(4, 1); if (g_mn[MN_OLD] != 1) { bad++; puts("  FAILED: an old nudge not noticed"); }
        memset(g_mn, 0, sizeof g_mn);
        for (int f = 0; f < 3; f++) { g_frame++; mo_frame(); }
    }
    // the depths the world is drawn into are the game's viewport's
    { int k = -1; for (int i = 0; i < g_cams_n; i++) if (g_cams[i].objects && (k < 0 || g_cams[i].uses > g_cams[k].uses)) k = i;
      if (k < 0 || g_cams[k].from != 0 || g_cams[k].to != .999f) { bad++; printf("  FAILED: depth range of projection %d: %f to %f\n", k, k < 0 ? 0 : g_cams[k].from, k < 0 ? 0 : g_cams[k].to); } }
    // the game's texture samplers: sharper by the render scale and no more, shadow ones as they are
    static const struct { D3D11_FILTER is; UINT rw; float bias; } SM[] = {
        {D3D11_FILTER_MIN_MAG_MIP_LINEAR, W, 0}, {D3D11_FILTER_MIN_MAG_MIP_LINEAR, W / 2, -1}, {D3D11_FILTER_ANISOTROPIC, W / 2, -1},
        {D3D11_FILTER_MIN_MAG_MIP_POINT, W / 2, -1}, {D3D11_FILTER_COMPARISON_MIN_MAG_MIP_LINEAR, W / 2, 0}};
    for (int i = 0; i < 5; i++) {
        D3D11_SAMPLER_DESC d = {SM[i].is, D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_WRAP, 0, 1, D3D11_COMPARISON_LESS, {0}, 0, D3D11_FLOAT32_MAX}; ID3D11SamplerState *a, *b;
        OK(ID3D11Device_CreateSamplerState(dev, &d, &a)); g_render_w = SM[i].rw; g_at_world = 1;
        ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &a); ID3D11DeviceContext_PSGetSamplers(ctx, 0, 1, &b); ID3D11SamplerState_GetDesc(b, &d);
        if (d.Filter != SM[i].is || d.MaxAnisotropy > 1 || fabsf(d.MipLODBias - SM[i].bias) > .001f) { bad++; printf("  FAILED: sampler %d became filter %x, %u, %.2f\n", i, d.Filter, d.MaxAnisotropy, d.MipLODBias); }
    }
    puts(bad ? "motion_kinds_test FAILED" : "motion_kinds_test passed");
    return bad != 0;
}
