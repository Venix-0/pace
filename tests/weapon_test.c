// Copyright (c) 2026 Venix.
// A frame like Arma's with a gun, a scope's glass, a light and a lens: do their vectors, depths and layers come out right, and is
// the game's own state as it was? weapon_test.exe [file for the numbers]
#define pfg_motion_texture t_mv_
#define pfg_depth_target t_depth_
#define pfg_scene_depth t_scene_depth_
#define pfg_weapon_layer t_gun_
#define pfg_scope_layer t_lens_
#include "../pace_core.c"
#include <stdarg.h>
enum { W = 320, H = 180, OW = 640, OH = 360 };
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
static ID3D11Texture2D *t_mv, *t_dz, *t_ds, *t_copy; static ID3D11UnorderedAccessView *u_dz; static ID3D11ShaderResourceView *s_copy, *got[8];
ID3D11Texture2D *t_mv_(void) { return t_mv; }
ID3D11UnorderedAccessView *t_depth_(void) { return u_dz; }
ID3D11ShaderResourceView *t_scene_depth_(void) { return s_copy; }
void t_gun_(ID3D11ShaderResourceView *a, ID3D11ShaderResourceView *b, ID3D11ShaderResourceView *c, ID3D11ShaderResourceView *d) { got[0] = a; got[1] = b; got[2] = c; got[3] = d; }
void t_lens_(ID3D11ShaderResourceView *a, ID3D11ShaderResourceView *b, ID3D11ShaderResourceView *c, ID3D11ShaderResourceView *d) { got[4] = a; got[5] = b; got[6] = c; got[7] = d; }
static void say(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); puts(""); }
static int bad;
#define CHECK(ok, ...) do { if (!(ok)) { bad++; printf("FAILED: " __VA_ARGS__); puts(""); } } while (0)
#define OK(x) do { if (FAILED(x)) { printf("line %d\n", __LINE__); exit(2); } } while (0)
static const char SHADERS[] =
    "cbuffer P : register(b2) { row_major float4x4 proj; float4 more[3]; } cbuffer O : register(b4) { float4 rows[15]; } cbuffer Q : register(b0) { float4 box, colour; float z; };\n"
    "float4 vs(uint i : SV_VertexID) : SV_Position { float2 t = float2(i & 1, i >> 1); float4 p = float4(lerp(box.xy, box.zw, t) * z / float2(proj[0][0], proj[1][1]), z, 1);\n"   // box: in clip space
    "  return mul(p, proj) + 0 * rows[0]; }\n"
    "Texture2D<float4> scene : register(t3); SamplerState smp : register(s0);\n"
    "float4 ps(float4 p : SV_Position) : SV_Target { return colour; }\n"
    "float4 lens(float4 p : SV_Position) : SV_Target { float2 u; scene.GetDimensions(u.x, u.y); if (u.x != 320) return 9; return abs(p.x / p.y - 1.2) < .02 ? float4(.05, .05, .05, 1) : float4(scene.Sample(smp, .3 + p.xy / 5000).rgb * .8 + .02, 1); }\n";
static ID3D11Buffer *cbq, *cbp, *cbo; static ID3D11PixelShader *ps, *ps_lens; static ID3D11BlendState *mix, *add;
static void constants(ID3D11Buffer *b, const void *d, size_t n) { D3D11_MAPPED_SUBRESOURCE m; OK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)); memcpy(m.pData, d, n); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0); }
static void camera(float near_, float eye, float from, float to) {
    float p[28] = {[0] = 1.2f, [5] = 2.1f, [10] = 1.000007f, [11] = 1, [14] = -near_ * 1.000007f}, o[60] = {[0] = 1, [5] = 1, [10] = 1, [16] = 1, [19] = -eye, [21] = 1, [26] = 1};
    D3D11_VIEWPORT v = {0, 0, W, H, from, to};
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &v);
    constants(cbp, p, sizeof p); constants(cbo, o, sizeof o);
}
static void quad(float x0, float y0, float x1, float y1, float z, float c, float a, ID3D11BlendState *b, ID3D11PixelShader *p) {   // render pixels
    float q[12] = {x0 / W * 2 - 1, 1 - y0 / H * 2, x1 / W * 2 - 1, 1 - y1 / H * 2, c, c, c, a, z};
    static const FLOAT f[4] = {.25f, .5f, .75f, 1};
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)cbq, 0, NULL, q, 0, 0);
    ID3D11DeviceContext_OMSetBlendState(ctx, b, f, 0xFFFFFFF7);
    ID3D11DeviceContext_PSSetShader(ctx, p, NULL, 0);
    ID3D11DeviceContext_Draw(ctx, 4, 0);
}
static float *read(ID3D11Resource *r, int floats) {   // as floats; depth: one
    D3D11_TEXTURE2D_DESC d; D3D11_MAPPED_SUBRESOURCE m; ID3D11Texture2D *s;
    ID3D11Texture2D_GetDesc((ID3D11Texture2D *)r, &d); DXGI_FORMAT f = d.Format;
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = d.MiscFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; OK(ID3D11Device_CreateTexture2D(dev, &d, NULL, &s));
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)s, r);
    float *o = malloc((size_t)d.Width * d.Height * 4 * floats);
    OK(ORIG(Map, ctx)(ctx, (ID3D11Resource *)s, 0, D3D11_MAP_READ, 0, &m));
    for (UINT y = 0; y < d.Height; y++) for (UINT x = 0; x < d.Width; x++) for (int k = 0; k < floats; k++) {
        const char *row = (const char *)m.pData + (size_t)y * m.RowPitch; float v;
        if (f == DXGI_FORMAT_R24G8_TYPELESS) v = (float)((((const unsigned *)row)[x] & 0xFFFFFF) / 16777215.);
        else if (f == DXGI_FORMAT_R16G16B16A16_FLOAT) { unsigned h = ((const unsigned short *)row)[x * 4 + k]; int e = h >> 10 & 31, n = h & 1023; v = e ? ldexpf((float)(1024 + n), e - 25) : ldexpf((float)n, -24); if (h & 0x8000) v = -v; }
        else v = ((const float *)row)[x * floats + k];
        o[((size_t)y * d.Width + x) * floats + k] = v;
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)s, 0); ID3D11Texture2D_Release(s); return o;
}
static float *read_view(ID3D11ShaderResourceView *v, int floats) { ID3D11Resource *r; ID3D11ShaderResourceView_GetResource(v, &r); float *o = read(r, floats); ID3D11Resource_Release(r); return o; }
int main(int argc, char **argv) {
#ifdef HARDWARE
    OK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx));
#else
    OK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx));
#endif
    ID3D11Texture2D *scene, *colour; ID3D11RenderTargetView *r_scene, *r_colour, *r_mv; ID3D11DepthStencilView *dsv; ID3D11ShaderResourceView *s_scene; ID3D11VertexShader *vs; ID3D11SamplerState *smp; ID3D11DepthStencilState *less;
    D3D11_TEXTURE2D_DESC d = {W, H, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 0};
    OK(ID3D11Device_CreateTexture2D(dev, &d, NULL, &scene)); OK(ID3D11Device_CreateTexture2D(dev, &d, NULL, &colour));
    OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)scene, NULL, &r_scene)); OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)colour, NULL, &r_colour)); OK(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)scene, NULL, &s_scene));
    d.Format = DXGI_FORMAT_R24G8_TYPELESS; d.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE; OK(ID3D11Device_CreateTexture2D(dev, &d, NULL, &t_ds)); d.BindFlags = D3D11_BIND_SHADER_RESOURCE; OK(ID3D11Device_CreateTexture2D(dev, &d, NULL, &t_copy));
    D3D11_DEPTH_STENCIL_VIEW_DESC dv = {DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_DSV_DIMENSION_TEXTURE2D, 0, {{0}}}; OK(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)t_ds, &dv, &dsv));
    D3D11_SHADER_RESOURCE_VIEW_DESC sv = {.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS, .ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D, .Texture2D.MipLevels = 1}; OK(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t_copy, &sv, &s_copy));
    d.Width = OW; d.Height = OH; d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS; d.Format = DXGI_FORMAT_R32G32_FLOAT; OK(ID3D11Device_CreateTexture2D(dev, &d, NULL, &t_mv)); OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t_mv, NULL, &r_mv));
    d.Format = DXGI_FORMAT_R32_FLOAT; OK(ID3D11Device_CreateTexture2D(dev, &d, NULL, &t_dz)); OK(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)t_dz, NULL, &u_dz));
    D3D11_BUFFER_DESC b = {48, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0}; OK(ID3D11Device_CreateBuffer(dev, &b, NULL, &cbq));
    b.Usage = D3D11_USAGE_DYNAMIC; b.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE; b.ByteWidth = 112; OK(ID3D11Device_CreateBuffer(dev, &b, NULL, &cbp)); b.ByteWidth = 240; OK(ID3D11Device_CreateBuffer(dev, &b, NULL, &cbo));
    HMODULE lib = LoadLibraryA("d3dcompiler_47.dll"); HRESULT(WINAPI *comp)(LPCVOID, SIZE_T, LPCSTR, const void *, void *, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **) = (void *)GetProcAddress(lib, "D3DCompile"); ID3DBlob *k;
    OK(comp(SHADERS, sizeof SHADERS - 1, "t", 0, 0, "vs", "vs_5_0", 0, 0, &k, 0)); OK(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(k), ID3D10Blob_GetBufferSize(k), NULL, &vs));
    OK(comp(SHADERS, sizeof SHADERS - 1, "t", 0, 0, "ps", "ps_5_0", 0, 0, &k, 0)); OK(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(k), ID3D10Blob_GetBufferSize(k), NULL, &ps));
    OK(comp(SHADERS, sizeof SHADERS - 1, "t", 0, 0, "lens", "ps_5_0", 0, 0, &k, 0)); OK(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(k), ID3D10Blob_GetBufferSize(k), NULL, &ps_lens));
    D3D11_BLEND_DESC bd = {0}; bd.RenderTarget[0] = (D3D11_RENDER_TARGET_BLEND_DESC){TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, 7}; OK(ID3D11Device_CreateBlendState(dev, &bd, &mix));
    bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].DestBlend = D3D11_BLEND_ONE; OK(ID3D11Device_CreateBlendState(dev, &bd, &add));
    D3D11_SAMPLER_DESC sd = {D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, 0, 1, D3D11_COMPARISON_NEVER, {0}, 0, D3D11_FLOAT32_MAX}; OK(ID3D11Device_CreateSamplerState(dev, &sd, &smp));
    D3D11_DEPTH_STENCIL_DESC dd = {TRUE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_LESS_EQUAL, FALSE, 0, 0, {0}, {0}}; OK(ID3D11Device_CreateDepthStencilState(dev, &dd, &less));

    g_log = say; g_dev = dev; g_ctx = ctx; g_out_w = OW; g_out_h = OH; g_render_w = W; g_render_h = H; g_fsr_on = 1; g_running = 1; g_cull = 0; g_mo_off = 1; calls_hook();
    CHECK(wp_init(), "not started"); mo_init();
    ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &cbq); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 2, 1, &cbp); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 4, 1, &cbo); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &cbq);
    ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &smp);
    D3D11_RECT cut[2] = {{1, 2, 317, 178}, {3, 4, 5, 6}}; ID3D11DeviceContext_RSSetScissorRects(ctx, 2, cut);
    FILE *out = argc > 1 ? fopen(argv[1], "wb") : NULL;
    static const FLOAT grey[4] = {.4f, .4f, .4f, 1}, seven[4] = {7, 7}, half_[4] = {.5f};
    for (int f = 0; f < 4; f++) {
        float eye = .2f * (float)f;
        g_frame++; mo_frame(); g_on_camera = 0;
        g_jx = f & 1 ? .25f : -.375f; g_jy = f & 2 ? -.125f : .4f; memset(got, 0, sizeof got);
        ID3D11ShaderResourceView *no = NULL; ID3D11DeviceContext_PSSetShaderResources(ctx, 3, 1, &no);
        ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &r_scene, NULL); ID3D11DeviceContext_ClearRenderTargetView(ctx, r_scene, grey);
        ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &r_colour, dsv); ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, 3, 1, 0); ID3D11DeviceContext_ClearRenderTargetView(ctx, r_colour, grey);
        ID3D11DeviceContext_OMSetDepthStencilState(ctx, less, 5);
        camera(.07f, eye, .011f, .999f);
        quad(0, 0, W, H / 2, 30, .3f, 1, NULL, ps); quad(0, H / 2, W, H, 6, .3f, 1, NULL, ps);
        if (f < 3) {   // the last frame has no weapon
            camera(.01f, eye, 0, .011f);
            quad(10, 20, 60, 160, .4f, .5f, 1, NULL, ps);        // the gun
            quad(100, 20, 180, 160, .2f, .1f, f == 2 ? 1 : .9f, f == 2 ? NULL : mix, ps);   // the scope's dark ring, or the tube behind the lens
            quad(200, 20, 290, 160, .2f, .1f, .2f, mix, ps);     // clear glass
            quad(20, 30, 30, 40, .3f, .6f, .5f, add, ps);        // a light on the gun
            if (f == 2) {
                ID3D11DeviceContext_PSSetShaderResources(ctx, 3, 1, &s_scene);
                quad(100, 20, 180, 160, .15f, 0, 1, NULL, ps_lens);   // the lens, over the ring
                ID3D11ShaderResourceView *is = NULL; ID3D11DeviceContext_PSGetShaderResources(ctx, 3, 1, &is); CHECK(is == s_scene, "the lens's picture was not put back");
            }
            D3D11_VIEWPORT v[16]; UINT nv = 16, nc = 16, ref; D3D11_RECT r[16]; ID3D11RenderTargetView *rt = NULL; ID3D11DepthStencilView *ds = NULL; ID3D11DepthStencilState *ts; ID3D11BlendState *bs; FLOAT fa[4]; UINT ma;
            ID3D11DeviceContext_RSGetViewports(ctx, &nv, v); ID3D11DeviceContext_RSGetScissorRects(ctx, &nc, r); ID3D11DeviceContext_OMGetRenderTargets(ctx, 1, &rt, &ds); ID3D11DeviceContext_OMGetDepthStencilState(ctx, &ts, &ref); ID3D11DeviceContext_OMGetBlendState(ctx, &bs, fa, &ma);
            CHECK(nv == 1 && v[0].Width == W && v[0].MaxDepth == .011f && v[0].TopLeftX == 0 && nc == 2 && !memcmp(r, cut, sizeof cut) && rt == r_colour && ds == dsv && ts == less && ref == 5 && bs == (f == 2 ? NULL : add) && fa[1] == .5f && ma == 0xFFFFFFF7, "the game's state after the weapon");
            if (f == 1) { g_running = 0; quad(10, 20, 60, 160, .39f, .5f, 1, NULL, ps); g_running = 1; }   // with FSAA the game's depth is a little different
        }
        ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)t_copy, (ID3D11Resource *)t_ds);
        ID3D11DeviceContext_ClearRenderTargetView(ctx, r_mv, seven); ID3D11DeviceContext_ClearUnorderedAccessViewFloat(ctx, u_dz, half_);
        int w = 0; for (int i = 0; i < g_cams_n; i++) if (g_cams[i].dist > .05f) w = i;
        Mat view; CHECK(cam_view(&g_cams[w].object[0], &view), "no camera"); cam_clip(g_cams[w].proj, &view); mo_camera(g_camera); pfg_set_depth_range(g_cams[w].from, g_cams[w].to);
        mo_pass(NULL, g_jx, g_jy);
        if (!f) continue;   // no last frame
        float *mv = read((ID3D11Resource *)t_mv, 2), *dz = read((ID3D11Resource *)t_dz, 1), *lay[8] = {0};
        for (int i = 0; i < 8; i++) if (got[i]) lay[i] = read_view(got[i], i == 1 || i == 3 ? 1 : 4);
        if (out) { fwrite(mv, 8, OW * OH, out); fwrite(dz, 4, OW * OH, out); for (int i = 0; i < 8; i++) if (lay[i]) fwrite(lay[i], i == 1 || i == 3 ? 4 : 16, OW * OH, out); }
#define MV(x, y) (mv + ((y) * OW + (x)) * 2)
#define IN(l, x, y, k) lay[l][((y) * OW + (x)) * 4 + (k)]
        double up = 1.2 * .2 / 30 * W / 2, low = 1.2 * .2 / 6 * W / 2, far_ = 1.2 * .2 / 700 * W / 2;   // how far the world went
        CHECK(MV(150, 5)[0] == 7 && MV(75, 90)[0] == 7, "the world's motion was touched");
        CHECK(MV(400, 50)[0] == 7 && MV(50, 200)[0] == 7, "motion outside the render picture");
        if (f == 3) { CHECK(!got[0] && !got[4] && MV(40, 90)[0] == 7, "a weapon where none is"); }
        else {
            CHECK(MV(40, 90)[0] == 0 && MV(40, 90)[1] == 0 && MV(25, 35)[0] == 0, "the gun moves: %f", MV(40, 90)[0]);
            CHECK(MV(203, 90)[0] == 0 && MV(245, 23)[0] == 0, "the glass's edge moves");
            CHECK(fabs(MV(245, 50)[0] - up * .0 - MV(245, 50)[0]) < 1 && fabs(fabs(MV(245, 50)[0]) - up) < .02 && fabs(fabs(MV(245, 130)[0]) - low) < .05, "through glass: %f %f, should be %f %f", MV(245, 50)[0], MV(245, 130)[0], up, low);
            double z = 1.000007 * (1 - .07 / 6); CHECK(fabs(dz[130 * OW + 245] - z) < 1e-4 && dz[90 * OW + 40] == .5f, "the depth through glass: %f, should be %f", dz[130 * OW + 245], z);
            if (f == 1) CHECK(MV(140, 90)[0] == 0, "the ring moves");
            else CHECK(fabs(fabs(MV(140, 90)[0]) - far_) < .02, "through the lens: %f, should be %f", MV(140, 90)[0], far_);
            CHECK(got[0] && got[3] && IN(0, 40, 90, 3) == 2 && IN(0, 25, 35, 3) == 2 && IN(0, 25, 35, 0) > 1 && fabsf(IN(0, 245, 90, 3) - .2f) < .001f && fabsf(IN(0, 140, 90, 3) - (f == 2 ? 2 : .9f)) < .001f && IN(0, 5, 5, 3) == 0, "the gun's layer: %f %f %f %f", IN(0, 40, 90, 3), IN(0, 25, 35, 3), IN(0, 245, 90, 3), IN(0, 140, 90, 3));
            // at output size without the jitter: the gun from 20 to 119
            CHECK(IN(2, 19, 180, 3) == 0 && IN(2, 20, 180, 3) == 2 && IN(2, 119, 180, 3) == 2 && IN(2, 120, 180, 3) == 0 && IN(2, 60, 39, 3) == 0 && IN(2, 60, 40, 3) == 2, "the gun at output size");
            CHECK(!got[4] == (f == 1), "the lens's layer");
            if (f == 2 && got[4]) CHECK(fabsf(IN(4, 170, 90, 0) - IN(5, 170, 90, 0) - .8f) < .002f && fabsf(IN(4, 108, 90, 0) - IN(5, 108, 90, 0)) < .002f && IN(4, 40, 90, 3) == 0 && fabsf(IN(6, 340, 180, 0) - IN(7, 340, 180, 0) - .8f) < .002f, "the world's share through the lens: %f, on the reticle %f",
                                        IN(4, 170, 90, 0) - IN(5, 170, 90, 0), IN(4, 108, 90, 0) - IN(5, 108, 90, 0));
        }
        free(mv); free(dz); for (int i = 0; i < 8; i++) free(lay[i]);
    }
    if (out) fclose(out);
    printf("%s\n", bad ? "weapon_test FAILED" : "weapon_test passed"); return bad != 0;
}
