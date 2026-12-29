// The finished picture at render size, below native (included by pace_calls.h). Copyright (c) 2026 Venix.
// Arma draws the scene and its effects smaller and scales the result up in its first draw into the back buffer. The upscaler
// wants what that draw reads, texel for texel: as a copy, or through a shader where the format is another one (Arma's: 16 bit
// float). Only when that picture is not found the draw is done again at render size, without its smoothing.
#pragma once

static const char LR_HLSL[] =
    "Texture2D<float4> from : register(t0); RWTexture2D<unorm float4> to : register(u0);\n"
    "[numthreads(8, 8, 1)] void main(uint2 p : SV_DispatchThreadID) { to[p] = saturate(from[p]); }\n";
static ID3D11Texture2D *g_small;
static ID3D11RenderTargetView *g_lr_rt;
static ID3D11UnorderedAccessView *g_lr_to;   // NULL: the graphics card cannot write this format from a shader
static UINT g_small_w, g_small_h;
static DXGI_FORMAT g_lr_format;
static unsigned g_small_frame = ~0u;            // when it was last filled

static int lr_ready(void) {
    if (g_small && g_small_w == g_render_w && g_small_h == g_render_h) return 1;
    if (g_lr_to) ID3D11UnorderedAccessView_Release(g_lr_to);
    if (g_lr_rt) ID3D11RenderTargetView_Release(g_lr_rt);
    if (g_small) ID3D11Texture2D_Release(g_small);
    g_small = NULL; g_lr_rt = NULL; g_lr_to = NULL;
    ID3D11Resource *bb = backbuffer();
    if (!bb) return 0;
    D3D11_TEXTURE2D_DESC d; UINT can = 0;
    ID3D11Texture2D_GetDesc((ID3D11Texture2D *)bb, &d);
    ID3D11Resource_Release(bb);
    ID3D11Device_CheckFormatSupport(g_dev, d.Format, &can);
    int write = can & D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW ? D3D11_BIND_UNORDERED_ACCESS : 0;
    d = (D3D11_TEXTURE2D_DESC){g_render_w, g_render_h, 1, 1, d.Format, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | (UINT)write, 0, 0};
    if (FAILED(ID3D11Device_CreateTexture2D(g_dev, &d, NULL, &g_small)) || FAILED(ID3D11Device_CreateRenderTargetView(g_dev, (ID3D11Resource *)g_small, NULL, &g_lr_rt))) {
        static int said;
        if (!said++) g_log("Pace: no memory for the render-sized picture (%ux%u) - no FSR below native", g_render_w, g_render_h);
        if (g_small) ID3D11Texture2D_Release(g_small);
        g_small = NULL;
        return 0;
    }
    if (write && FAILED(ID3D11Device_CreateUnorderedAccessView(g_dev, (ID3D11Resource *)g_small, NULL, &g_lr_to))) g_lr_to = NULL;
    g_small_w = g_render_w; g_small_h = g_render_h; g_lr_format = d.Format;
    return 1;
}
static DXGI_FORMAT lr_kind(DXGI_FORMAT f) {   // what can be copied into one another
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return DXGI_FORMAT_R8G8B8A8_TYPELESS;
    case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8A8_TYPELESS;
    case DXGI_FORMAT_R10G10B10A2_UNORM: return DXGI_FORMAT_R10G10B10A2_TYPELESS;
    default: return f;
    }
}
static int small_load(ID3D11DeviceContext *c, ID3D11ShaderResourceView *from) {
    static ID3D11ComputeShader *load; static int tried;
    if (!tried++) load = mo_cs(LR_HLSL, "main");
    if (!load || !g_lr_to) return 0;
    ID3D11ComputeShader *cs; ID3D11ShaderResourceView *in; ID3D11UnorderedAccessView *out;
    ID3D11DeviceContext_CSGetShader(c, &cs, NULL, NULL);
    ID3D11DeviceContext_CSGetShaderResources(c, 0, 1, &in);
    ID3D11DeviceContext_CSGetUnorderedAccessViews(c, 0, 1, &out);
    ID3D11DeviceContext_CSSetShader(c, load, NULL, 0);
    ID3D11DeviceContext_CSSetShaderResources(c, 0, 1, &from);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(c, 0, 1, &g_lr_to, NULL);
    ID3D11DeviceContext_Dispatch(c, (g_render_w + 7) / 8, (g_render_h + 7) / 8, 1);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(c, 0, 1, &out, NULL);
    ID3D11DeviceContext_CSSetShaderResources(c, 0, 1, &in);
    ID3D11DeviceContext_CSSetShader(c, cs, NULL, 0);
    if (cs) ID3D11ComputeShader_Release(cs);
    if (in) ID3D11ShaderResourceView_Release(in);
    if (out) ID3D11UnorderedAccessView_Release(out);
    return 1;
}
enum { LR_AGAIN, LR_COPIED, LR_LOADED };
static int lr_take(ID3D11DeviceContext *c, char *seen, size_t room) {   // from the draw's own inputs
    ID3D11ShaderResourceView *in[8];
    int how = LR_AGAIN; size_t n = 0;
    ID3D11DeviceContext_PSGetShaderResources(c, 0, 8, in);
    for (int i = 0; i < 8; i++) {
        if (!in[i]) continue;
        D3D11_SHADER_RESOURCE_VIEW_DESC v;
        ID3D11ShaderResourceView_GetDesc(in[i], &v);
        if (v.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D) {
            ID3D11Resource *r; D3D11_TEXTURE2D_DESC d;
            ID3D11ShaderResourceView_GetResource(in[i], &r);
            ID3D11Texture2D_GetDesc((ID3D11Texture2D *)r, &d);
            if (n < room) n += (size_t)snprintf(seen + n, room - n, " %ux%u format %u", d.Width, d.Height, d.Format);
            if (how == LR_AGAIN && d.Width == g_render_w && d.Height == g_render_h) {
                if (d.ArraySize == 1 && lr_kind(d.Format) == lr_kind(g_lr_format)) { ORIG(CopySubresourceRegion, c)(c, (ID3D11Resource *)g_small, 0, 0, 0, 0, r, 0, NULL); how = LR_COPIED; }
                else if (small_load(c, in[i])) how = LR_LOADED;
            }
            ID3D11Resource_Release(r);
        }
        ID3D11ShaderResourceView_Release(in[i]);
    }
    return how;
}
static void lr_again(ID3D11DeviceContext *c, unsigned kind, const UINT *a) {
    static ID3D11SamplerState *point;
    ID3D11RenderTargetView *rt[8]; ID3D11DepthStencilView *ds; ID3D11SamplerState *smp[4], *ours[4]; D3D11_VIEWPORT vp[16], all = {0, 0, (FLOAT)g_render_w, (FLOAT)g_render_h, 0, 1};
    UINT nvp = 16, n = 8;
    if (!point) {
        D3D11_SAMPLER_DESC d = {.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT, .AddressU = D3D11_TEXTURE_ADDRESS_CLAMP, .AddressV = D3D11_TEXTURE_ADDRESS_CLAMP, .AddressW = D3D11_TEXTURE_ADDRESS_CLAMP,
                                .MaxAnisotropy = 1, .ComparisonFunc = D3D11_COMPARISON_NEVER, .MaxLOD = D3D11_FLOAT32_MAX};
        ID3D11Device_CreateSamplerState(g_dev, &d, &point);
    }
    for (int i = 0; i < 4; i++) ours[i] = point;
    ID3D11DeviceContext_OMGetRenderTargets(c, 8, rt, &ds);
    ID3D11DeviceContext_RSGetViewports(c, &nvp, vp);
    ID3D11DeviceContext_PSGetSamplers(c, 0, 4, smp);
    ORIG(OMSetRenderTargetsAndUnorderedAccessViews, c)(c, 1, &g_lr_rt, NULL, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, 0, NULL, NULL);
    ORIG(RSSetViewports, c)(c, 1, &all);
    ORIG(PSSetSamplers, c)(c, 0, 4, ours);
    mo_redraw(c, kind, a);
    while (n && !rt[n - 1]) n--;
    ORIG(OMSetRenderTargetsAndUnorderedAccessViews, c)(c, n, rt, ds, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, 0, NULL, NULL);
    ORIG(RSSetViewports, c)(c, nvp, vp);
    ORIG(PSSetSamplers, c)(c, 0, 4, smp);
    for (UINT i = 0; i < n; i++) if (rt[i]) ID3D11RenderTargetView_Release(rt[i]);
    for (int i = 0; i < 4; i++) if (smp[i]) ID3D11SamplerState_Release(smp[i]);
    if (ds) ID3D11DepthStencilView_Release(ds);
}
static void lr_draw(ID3D11DeviceContext *c, unsigned kind, const UINT *a) {   // after the game's own
    if (!g_at_backbuffer || g_draws_here || g_world_frame != g_frame || g_scene_done == g_frame || g_render_w >= g_out_w || !g_fsr_on || !lr_ready()) return;
    static const char *const HOW[] = {"drawn again", "copied", "read by a shader"};
    static int said = -1, lines; char seen[400] = " nothing";
    int how = lr_take(c, seen, sizeof seen);
    if (how == LR_AGAIN) lr_again(c, kind, a);
    if (how != said && lines++ < 10) { said = how; g_log("Pace: below native, the game's last step reads%s - the picture for FSR is %s", seen, HOW[how]); }
    g_small_frame = g_frame;
}
