// The weapon, the hands and scopes (included by pace_core.c). Copyright (c) 2026 Venix.
// They move with the camera, and FSR blurs what is thin on them: a reticle most of all. So each of their draws is repeated into
// pictures of our own, with the game's shaders: at render size, which tells where the weapon is seen, and without the jitter at
// output size, which pace_bridge.c lays over the upscaled picture.
// A scope's lens is no part of the weapon but a window: its shader reads the scene. It is drawn with a white and with a black
// scene instead. The difference is how much of the world comes through, little where its reticle is.
#pragma once

enum { WP_SCENE, WP_GUN_DEPTH, WP_GUN, WP_LENS, WP_WORLD, WP_INPUTS };
static const char WP_HLSL[] =
    "cbuffer B : register(b0) { row_major float4x4 back; float2 size, jitter; float from, range, gun, world, lens; };\n"   // back: by the camera alone
    "Texture2D<float> scene_d : register(t0), gun_d : register(t1); Texture2D<float4> gun_c : register(t2), white : register(t3);\n"
    "Texture2D<float> world_d : register(t4);\n"   // from before the weapon was drawn
    "RWTexture2D<float2> motion : register(u0); RWTexture2D<float> depth : register(u1);\n"
    "static const float STEPS = 2. / 16777215, FAR = .9999;\n"
    "float2 by_camera(int2 p, float d) {\n"
    "  float2 at = p + .5 - jitter;\n"
    "  float4 was = mul(back, float4(at / size * float2(2, -2) + float2(-1, 1), min(d, FAR), 1));\n"
    "  return (was.xy / was.w * float2(.5, -.5) + .5) * size - at; }\n"
    "bool glass(int2 p) { float a = gun_c[p].a; return a > .004 && a <= 1; }\n"
    "[numthreads(8, 8, 1)] void main(int2 p : SV_DispatchThreadID) {\n"
    "  if (any(p >= int2(size))) return;\n"
    // Some scopes have no lens draw: the camera itself sits in them and the world is seen through glass. A clear part with glass
    // all around is that window; the rim and its dark rings belong to the scope and stand still.
    "  if (gun != 0 && glass(p)) {\n"
    "    float a = gun_c[p].a;\n"
    "    if (a > .8 || !glass(p + int2(6, 0)) || !glass(p - int2(6, 0)) || !glass(p + int2(0, 6)) || !glass(p - int2(0, 6))) { motion[p] = 0; return; }\n"
    "    float d = world != 0 ? saturate((world_d[p] - from) * range) : FAR;\n"
    "    depth[p] = d; motion[p] = by_camera(p, d) * saturate(2 - 2 * a); return; }\n"
    "  if (lens != 0 && white[p].a > .01) { motion[p] = by_camera(p, FAR); return; }\n"   // through a scope one looks far
    // in front of the world's part of the depth buffer there is only the weapon; with FSAA the depths differ a little
    "  float d = scene_d[p], g = gun_d[p];\n"
    "  if (gun != 0 && g < 1 && (d < from || abs(d - g) <= STEPS)) motion[p] = 0; }\n";

static ID3D11ComputeShader *g_wp_cs;
static ID3D11Buffer *g_wp_cb;
static ID3D11DepthStencilState *g_wp_flat;   // no depth test
static ID3D11UnorderedAccessView *g_wp_motion;
static int g_wp_ok;
static unsigned g_wp_gun_frame = ~0u, g_wp_lens_frame = ~0u, g_wp_world_frame = ~0u, g_wp_frames;
typedef struct { ID3D11Texture2D *t; ID3D11ShaderResourceView *srv; ID3D11RenderTargetView *rt; ID3D11DepthStencilView *ds; UINT w, h; } WpPic;
static WpPic g_wp_gun[2], g_wp_gun_d[2], g_wp_lens[2][2], g_wp_plain[2], g_wp_world;   // [0] render size, [1] output size; lens [][0] white, [][1] black
static ID3D11ShaderResourceView *wp_gun(void) { return g_wp_gun_frame == g_frame ? g_wp_gun[0].srv : NULL; }

static void wp_drop(WpPic *p) {
    if (p->srv) ID3D11ShaderResourceView_Release(p->srv);
    if (p->rt) ID3D11RenderTargetView_Release(p->rt);
    if (p->ds) ID3D11DepthStencilView_Release(p->ds);
    if (p->t) ID3D11Texture2D_Release(p->t);
    *p = (WpPic){0};
}
// made at the first use and when the size changes
static int wp_pic(WpPic *p, UINT w, UINT h, DXGI_FORMAT f, UINT bind) {
    if (p->t && p->w == w && p->h == h) return 1;
    wp_drop(p);
    int depth = f == DXGI_FORMAT_R24G8_TYPELESS;
    D3D11_TEXTURE2D_DESC d = {w, h, 1, 1, f, {1, 0}, D3D11_USAGE_DEFAULT, bind | D3D11_BIND_SHADER_RESOURCE, 0, 0};
    D3D11_SHADER_RESOURCE_VIEW_DESC s = {.Format = depth ? DXGI_FORMAT_R24_UNORM_X8_TYPELESS : f, .ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D, .Texture2D.MipLevels = 1};
    D3D11_DEPTH_STENCIL_VIEW_DESC v = {.Format = DXGI_FORMAT_D24_UNORM_S8_UINT, .ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D};
    if (SUCCEEDED(ID3D11Device_CreateTexture2D(g_dev, &d, NULL, &p->t)) && SUCCEEDED(ID3D11Device_CreateShaderResourceView(g_dev, (ID3D11Resource *)p->t, &s, &p->srv)) &&
        (!(bind & D3D11_BIND_RENDER_TARGET) || SUCCEEDED(ID3D11Device_CreateRenderTargetView(g_dev, (ID3D11Resource *)p->t, NULL, &p->rt))) &&
        (!(bind & D3D11_BIND_DEPTH_STENCIL) || SUCCEEDED(ID3D11Device_CreateDepthStencilView(g_dev, (ID3D11Resource *)p->t, &v, &p->ds)))) { p->w = w; p->h = h; return 1; }
    static int said;
    if (!said++) g_log("Pace: no memory for a picture of the weapon (%ux%u)", w, h);
    wp_drop(p);
    return 0;
}

// ---- The game's draws again
// the slot of the pixel shader's input that is this frame's picture of the scene, -1 if it reads none
static int wp_lens_slot(ID3D11DeviceContext *c) {
    if (!g_on_camera || !g_at_world || g_drawn_into_frame != g_frame) return -1;
    ID3D11ShaderResourceView *in[8] = {0};
    int slot = -1;
    ID3D11DeviceContext_PSGetShaderResources(c, 0, 8, in);
    for (int i = 0; i < 8; i++) {
        if (!in[i]) continue;
        ID3D11Resource *r;
        ID3D11ShaderResourceView_GetResource(in[i], &r);
        for (unsigned k = 0; k < g_drawn_into_n && slot != i; k++) {
            D3D11_RESOURCE_DIMENSION kind = D3D11_RESOURCE_DIMENSION_UNKNOWN;
            if (g_drawn_into[k] == r) ID3D11Resource_GetType(r, &kind);
            if (kind != D3D11_RESOURCE_DIMENSION_TEXTURE2D) continue;
            D3D11_TEXTURE2D_DESC d;
            ID3D11Texture2D_GetDesc((ID3D11Texture2D *)r, &d);
            if (d.Width != g_render_w || d.Height != g_render_h) continue;
            switch (d.Format) {   // in colour: not the shadows or the ambient occlusion
            case DXGI_FORMAT_R32G32B32A32_FLOAT: case DXGI_FORMAT_R16G16B16A16_FLOAT: case DXGI_FORMAT_R11G11B10_FLOAT: case DXGI_FORMAT_R10G10B10A2_UNORM:
            case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: case DXGI_FORMAT_B8G8R8A8_UNORM: slot = i; break;
            default: break;
            }
        }
        ID3D11Resource_Release(r);
        ID3D11ShaderResourceView_Release(in[i]);
    }
    return slot;
}
// The game's way of blending with our alpha: 2 where something solid is, on glass how much it covers, light adds nothing.
// Direct3D keeps ours with the game's own state object and drops it together with that.
static void wp_blend(ID3D11DeviceContext *c, ID3D11BlendState *game, const FLOAT factor[4], UINT mask) {
    static const GUID key = {0x5b0c1f5e, 0x3a77, 0x4c1d, {0x9e, 0x42, 0x7d, 0x18, 0x60, 0xb3, 0x2a, 0x91}};
    static const struct { D3D11_BLEND from, to; } ALPHA[3] = {{D3D11_BLEND_BLEND_FACTOR, D3D11_BLEND_ZERO}, {D3D11_BLEND_ZERO, D3D11_BLEND_ONE}, {D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA}};
    static const FLOAT two[4] = {2, 2, 2, 2};
    static ID3D11BlendState *plain;   // for no state at all
    ID3D11BlendState *ours = NULL;
    D3D11_BLEND_DESC d;
    UINT size = sizeof ours;
    if (!game && plain) { ID3D11DeviceContext_OMSetBlendState(c, plain, two, mask); return; }
    if (!game || FAILED(ID3D11BlendState_GetPrivateData(game, &key, &size, &ours)) || !ours) {
        D3D11_RENDER_TARGET_BLEND_DESC rt = {FALSE, D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
        if (game) {
            ID3D11BlendState_GetDesc(game, &d);
            if (d.RenderTarget[0].BlendEnable) rt = d.RenderTarget[0];
            rt.RenderTargetWriteMask = d.RenderTarget[0].RenderTargetWriteMask | D3D11_COLOR_WRITE_ENABLE_ALPHA;
        }
        int way = !rt.BlendEnable ? 0 : rt.DestBlend == D3D11_BLEND_ONE ? 1 : 2;   // solid, light, glass
        rt.BlendEnable = TRUE;
        rt.SrcBlendAlpha = ALPHA[way].from; rt.DestBlendAlpha = ALPHA[way].to; rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        d = (D3D11_BLEND_DESC){.RenderTarget[0] = rt};
        if (FAILED(ID3D11Device_CreateBlendState(g_dev, &d, &ours))) return;
        if (!game) plain = ours;
        else ID3D11BlendState_SetPrivateDataInterface(game, &key, (IUnknown *)ours);
    }
    ID3D11BlendState_GetDesc(ours, &d);
    ID3D11DeviceContext_OMSetBlendState(c, ours, d.RenderTarget[0].SrcBlendAlpha == D3D11_BLEND_BLEND_FACTOR ? two : factor, mask);
    if (game) ID3D11BlendState_Release(ours);   // the context holds it
}
// a viewport of the render picture on the output: without the jitter (render pixels), sx and sy times the size
void weapon_viewport(const D3D11_VIEWPORT *in, float jx, float jy, float sx, float sy, D3D11_VIEWPORT *out) {
    *out = (D3D11_VIEWPORT){sx * (in->TopLeftX - jx), sy * (in->TopLeftY - jy), sx * in->Width, sy * in->Height, in->MinDepth, in->MaxDepth};
}
// The world's depth, before the weapon covers it. With FSAA it is not there yet at this point.
static void wp_keep_world(ID3D11DeviceContext *c, ID3D11DepthStencilView *bound) {
    static unsigned tried = ~0u;
    if (tried == g_frame || !bound) return;
    tried = g_frame;
    ID3D11Resource *r;
    ID3D11DepthStencilView_GetResource(bound, &r);
    if (r == g_world_depth) {
        D3D11_TEXTURE2D_DESC d;
        ID3D11Texture2D_GetDesc((ID3D11Texture2D *)r, &d);
        if (wp_pic(&g_wp_world, d.Width, d.Height, d.Format, 0)) { ORIG(CopyResource, c)(c, (ID3D11Resource *)g_wp_world.t, r); g_wp_world_frame = g_frame; }
    }
    ID3D11Resource_Release(r);
}
static int wp_ready(ID3D11DeviceContext *c, int lens, int sizes) {   // the pictures for this draw, empty at the frame's first
    static const FLOAT none[4] = {0}, white[4] = {1, 1, 1, 1}, black[4] = {0, 0, 0, 1};
    enum { COLOUR = DXGI_FORMAT_R16G16B16A16_FLOAT, TARGET = D3D11_BIND_RENDER_TARGET };
    unsigned *frame = lens ? &g_wp_lens_frame : &g_wp_gun_frame;
    if (*frame == g_frame) return 1;
    for (int k = 0; k < 2 && lens; k++) {   // as large as the scene, for a shader that asks its size
        int had = g_wp_plain[k].t && g_wp_plain[k].w == g_render_w && g_wp_plain[k].h == g_render_h;
        if (!wp_pic(&g_wp_plain[k], g_render_w, g_render_h, DXGI_FORMAT_R8G8B8A8_UNORM, TARGET)) return 0;
        if (!had) ID3D11DeviceContext_ClearRenderTargetView(c, g_wp_plain[k].rt, k ? black : white);
    }
    for (int i = 0; i < sizes; i++) {
        if (lens) {
            for (int k = 0; k < 2; k++) if (!wp_pic(&g_wp_lens[i][k], g_out_w, g_out_h, COLOUR, TARGET)) return 0;
            for (int k = 0; k < 2; k++) ID3D11DeviceContext_ClearRenderTargetView(c, g_wp_lens[i][k].rt, none);
        } else {
            if (!wp_pic(&g_wp_gun[i], g_out_w, g_out_h, COLOUR, TARGET) || !wp_pic(&g_wp_gun_d[i], g_out_w, g_out_h, DXGI_FORMAT_R24G8_TYPELESS, D3D11_BIND_DEPTH_STENCIL)) return 0;
            ID3D11DeviceContext_ClearRenderTargetView(c, g_wp_gun[i].rt, none);
            ID3D11DeviceContext_ClearDepthStencilView(c, g_wp_gun_d[i].ds, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, 0);
        }
    }
    *frame = g_frame;
    return 1;
}
static void wp_draw(ID3D11DeviceContext *c, unsigned kind, const UINT *a) {   // after each draw of the game
    if (!g_on_camera || !g_at_world || c != g_ctx || !g_wp_ok || g_running != 1 || g_camera_only) return;
    int slot = wp_lens_slot(c), lens = slot >= 0, sizes = g_fsr_on ? 2 : 1;   // at output size only for the upscaled picture
    D3D11_VIEWPORT vp[16], big; D3D11_RECT cut[16] = {{0}}; UINT nvp = 16, ncut = 16, ref, mask, n = 8; FLOAT factor[4];
    ID3D11DeviceContext_RSGetViewports(c, &nvp, vp);
    if (!nvp || !g_render_w || !g_render_h || !wp_ready(c, lens, sizes)) return;
    ID3D11RenderTargetView *rt[8]; ID3D11DepthStencilView *ds; ID3D11BlendState *blend; ID3D11DepthStencilState *test; ID3D11ShaderResourceView *scene = NULL;
    ID3D11DeviceContext_OMGetRenderTargets(c, 8, rt, &ds);
    ID3D11DeviceContext_OMGetBlendState(c, &blend, factor, &mask);
    ID3D11DeviceContext_OMGetDepthStencilState(c, &test, &ref);
    ID3D11DeviceContext_RSGetScissorRects(c, &ncut, cut);
    if (lens) { ID3D11DeviceContext_PSGetShaderResources(c, (UINT)slot, 1, &scene); ID3D11DeviceContext_OMSetDepthStencilState(c, g_wp_flat, 0); }
    wp_keep_world(c, ds);
    wp_blend(c, blend, factor, mask);
    for (int i = 0; i < sizes; i++) {
        if (i) {
            float sx = (float)g_out_w / (float)g_render_w, sy = (float)g_out_h / (float)g_render_h;
            weapon_viewport(vp, g_jx, g_jy, sx, sy, &big);
            ORIG(RSSetViewports, c)(c, 1, &big);
            D3D11_RECT r = {(LONG)floorf((float)cut[0].left * sx), (LONG)floorf((float)cut[0].top * sy), (LONG)ceilf((float)cut[0].right * sx), (LONG)ceilf((float)cut[0].bottom * sy)};
            if (ncut) ID3D11DeviceContext_RSSetScissorRects(c, 1, &r);
        }
        for (int k = 0; k <= lens; k++) {
            // the original call: our targets are not the game's changing its own (live_targets)
            ORIG(OMSetRenderTargetsAndUnorderedAccessViews, c)(c, 1, lens ? &g_wp_lens[i][k].rt : &g_wp_gun[i].rt, lens ? NULL : g_wp_gun_d[i].ds, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, 0, NULL, NULL);
            if (lens) ORIG(PSSetShaderResources, c)(c, (UINT)slot, 1, &g_wp_plain[k].srv);
            mo_redraw(c, kind, a);
        }
    }
    while (n && !rt[n - 1]) n--;
    ORIG(OMSetRenderTargetsAndUnorderedAccessViews, c)(c, n, rt, ds, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, 0, NULL, NULL);
    if (lens) ORIG(PSSetShaderResources, c)(c, (UINT)slot, 1, &scene);
    ID3D11DeviceContext_OMSetBlendState(c, blend, factor, mask);
    ID3D11DeviceContext_OMSetDepthStencilState(c, test, ref);
    if (sizes > 1) { ORIG(RSSetViewports, c)(c, nvp, vp); if (ncut) ID3D11DeviceContext_RSSetScissorRects(c, ncut, cut); }
    for (UINT i = 0; i < n; i++) if (rt[i]) ID3D11RenderTargetView_Release(rt[i]);
    if (ds) ID3D11DepthStencilView_Release(ds);
    if (blend) ID3D11BlendState_Release(blend);
    if (test) ID3D11DepthStencilState_Release(test);
    if (scene) ID3D11ShaderResourceView_Release(scene);
}

// ---- Before the picture goes to the upscaler: the weapon's vectors, over the camera's
static void wp_apply(float jx, float jy) {
    ID3D11ShaderResourceView *depth = pfg_scene_depth();
    int gun = g_wp_gun_frame == g_frame, lens = g_wp_lens_frame == g_frame, world = g_wp_world_frame == g_frame;
    if (!depth || !(gun || lens)) return;
    g_wp_frames++;
    if (g_fsr_on && lens) pfg_scope_layer(g_wp_lens[0][0].srv, g_wp_lens[0][1].srv, g_wp_lens[1][0].srv, g_wp_lens[1][1].srv);
    if (g_fsr_on && gun) pfg_weapon_layer(g_wp_gun[0].srv, g_wp_gun_d[0].srv, g_wp_gun[1].srv, g_wp_gun_d[1].srv);
    struct { float back[16], size[2], jitter[2], from, range, gun, world, lens, unused[3]; } k = {.size = {(float)g_render_w, (float)g_render_h}, .jitter = {jx, jy}, .gun = (float)gun, .world = (float)world, .lens = (float)lens};
    float to;
    memcpy(k.back, g_cam_back, sizeof k.back);
    pfg_depth_range(&k.from, &to);
    k.range = 1 / (to - k.from);
    ID3D11DeviceContext *c = g_ctx;
    ORIG(UpdateSubresource, c)(c, (ID3D11Resource *)g_wp_cb, 0, NULL, &k, 0, 0);

    ID3D11ComputeShader *cs; ID3D11Buffer *cb; ID3D11ShaderResourceView *in0[WP_INPUTS]; ID3D11UnorderedAccessView *out0[2];
    ID3D11DeviceContext_CSGetShader(c, &cs, NULL, NULL);
    ID3D11DeviceContext_CSGetConstantBuffers(c, 0, 1, &cb);
    ID3D11DeviceContext_CSGetShaderResources(c, 0, WP_INPUTS, in0);
    ID3D11DeviceContext_CSGetUnorderedAccessViews(c, 0, 2, out0);
    ID3D11ShaderResourceView *in[WP_INPUTS] = {[WP_SCENE] = depth, [WP_GUN_DEPTH] = gun ? g_wp_gun_d[0].srv : NULL, [WP_GUN] = gun ? g_wp_gun[0].srv : NULL,
                                               [WP_LENS] = lens ? g_wp_lens[0][0].srv : NULL, [WP_WORLD] = world ? g_wp_world.srv : NULL};
    ID3D11UnorderedAccessView *out[2] = {g_wp_motion, pfg_depth_target()};
    ID3D11DeviceContext_CSSetShader(c, g_wp_cs, NULL, 0);
    ID3D11DeviceContext_CSSetConstantBuffers(c, 0, 1, &g_wp_cb);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(c, 0, 2, out, NULL);
    ID3D11DeviceContext_CSSetShaderResources(c, 0, WP_INPUTS, in);
    ID3D11DeviceContext_Dispatch(c, (g_render_w + 7) / 8, (g_render_h + 7) / 8, 1);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(c, 0, 2, out0, NULL);
    ID3D11DeviceContext_CSSetShaderResources(c, 0, WP_INPUTS, in0);
    ID3D11DeviceContext_CSSetConstantBuffers(c, 0, 1, &cb);
    ID3D11DeviceContext_CSSetShader(c, cs, NULL, 0);
    if (cs) ID3D11ComputeShader_Release(cs);
    if (cb) ID3D11Buffer_Release(cb);
    for (int i = 0; i < WP_INPUTS; i++) if (in0[i]) ID3D11ShaderResourceView_Release(in0[i]);
    for (int i = 0; i < 2; i++) if (out0[i]) ID3D11UnorderedAccessView_Release(out0[i]);
}
static int wp_init(void) {
    D3D11_DEPTH_STENCIL_DESC flat = {0};
    ID3D11Texture2D *mv = pfg_motion_texture();
    g_wp_ok = mv && (g_wp_cs = mo_cs(WP_HLSL, "main")) && (g_wp_cb = mo_buffer(MB_CONSTANT, 112, 16, NULL, NULL)) &&
              SUCCEEDED(ID3D11Device_CreateDepthStencilState(g_dev, &flat, &g_wp_flat)) && SUCCEEDED(ID3D11Device_CreateUnorderedAccessView(g_dev, (ID3D11Resource *)mv, NULL, &g_wp_motion));
    g_log("Pace: the weapon and scopes on their own %s", g_wp_ok ? "on" : "NOT available");
    return g_wp_ok;
}
