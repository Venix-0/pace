// The game's Direct3D calls (included by pace_core.c). Copyright (c) 2026 Venix.
// A context's functions are found through a table. d3d11.dll keeps several, one for each kind of state, changes from one to
// another, and each time it sends its commands off (Flush, GetData, Map for reading, a full buffer) it puts seven of its own
// functions back: the draws, UpdateSubresource and the two copies. So every table seen is patched, what stood in it is kept for
// that table, and the entries are looked at again after every call that can have changed them. A write missed in between is a
// building culled by its old size: that was so until 2026-12-28.
#pragma once

#define CALLS(X) \
    X(OMSetRenderTargets, on_targets) X(OMSetRenderTargetsAndUnorderedAccessViews, on_targets_uav) X(VSSetConstantBuffers, on_vs_buffers) X(Map, on_map) \
    X(Unmap, on_unmap) X(UpdateSubresource, on_update) X(DrawIndexed, on_draw_indexed) X(Draw, on_draw_call) \
    X(DrawIndexedInstanced, on_draw_indexed_many) X(DrawInstanced, on_draw_many) X(VSSetShader, on_vertex_shader) X(PSSetSamplers, on_samplers) \
    X(RSSetViewports, on_viewports) X(PSSetShaderResources, on_textures) X(Begin, on_begin) X(End, on_end) \
    X(CopySubresourceRegion, on_copy_region) X(CopyResource, on_copy) X(Flush, on_flush) X(GetData, on_get_data)
#define X(name, ours) S_##name,
enum { CALLS(X) NSLOT };
#undef X
#define SLOT(name) (offsetof(ID3D11DeviceContextVtbl, name) / sizeof(void *))

// ---- The tables. ORIG: Direct3D's own function, past ours
enum { TABLES = 16 };
typedef struct { void **vt, *was[NSLOT]; } CallTable;
static CallTable g_table[TABLES], *g_table_at = g_table;   // g_table_at: the last one used
static int g_ntable;
static void *orig_find(void **vt, int s) {
    for (int i = 0; i < g_ntable; i++) if (g_table[i].vt == vt && g_table[i].was[s]) { g_table_at = &g_table[i]; return g_table[i].was[s]; }
    for (int i = 0; i < g_ntable; i++) if (g_table[i].was[s]) return g_table[i].was[s];   // a table copied from one of ours
    return NULL;
}
static inline void *windows_own(const void *c, int s) {
    void **vt = *(void ***)c;
    const CallTable *t = g_table_at;
    return t->vt == vt && t->was[s] ? t->was[s] : orig_find(vt, s);
}
#define ORIG(name, c) ((__typeof__(((ID3D11DeviceContextVtbl *)0)->name))windows_own((c), S_##name))   // typed as Direct3D has it
static int may_write(void *at, size_t bytes) {   // from now on; memory with code in it stays code
    DWORD was;
    if (!VirtualProtect(at, bytes, PAGE_EXECUTE_READWRITE, &was)) return 0;
    if (!(was & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) VirtualProtect(at, bytes, PAGE_READWRITE, &was);
    return 1;
}
static void entry_set(void **slot, void *to) { if (may_write(slot, sizeof *slot)) *slot = to; }
static HMODULE module_of(const void *p) {
    HMODULE m = NULL;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)p, &m);
    return m;
}
static void module_name(HMODULE m, char name[MAX_PATH]) {   // without its folder
    char p[MAX_PATH] = "?";
    if (m) GetModuleFileNameA(m, p, MAX_PATH);
    const char *b = strrchr(p, '\\');
    snprintf(name, MAX_PATH, "%s", b ? b + 1 : p);
}
static int from_d3d11(const void *f) {
    static UINT_PTR base, size;
    if (!base) {
        base = (UINT_PTR)GetModuleHandleW(L"d3d11.dll");
        if (base) size = ((IMAGE_NT_HEADERS *)(base + (UINT_PTR)((IMAGE_DOS_HEADER *)base)->e_lfanew))->OptionalHeader.SizeOfImage;
    }
    return (UINT_PTR)f - base < size;
}

// ---- What the game draws into
static ID3D11Resource *backbuffer(void) {   // to be released
    ID3D11Resource *bb = NULL;
    if (g_chain) IDXGISwapChain_GetBuffer(g_chain, 0, &iid_resource, (void **)&bb);
    return bb;
}
static const void *g_bb;                // its address, learned once a frame
static int g_at_backbuffer, g_at_world, g_at_shadow;   // the back buffer is bound; the main view's depth is; a square depth, a shadow map's
static unsigned g_draws_here;             // draws since the targets changed
static ID3D11Resource *g_world_depth;   // one reference held
static unsigned g_world_frame = ~0u, g_scene_done = ~0u;   // when the depth was last bound; when the scene was last finished
static const void *g_drawn_into[32];           // this frame's colour targets: a scope's lens reads one (addresses only)
static unsigned g_drawn_into_n, g_drawn_into_frame = ~0u;
static void bb_learn(void) {
    ID3D11Resource *bb = backbuffer();
    g_bb = bb;
    if (bb) ID3D11Resource_Release(bb);
}
static void targets_changed(ID3D11RenderTargetView *colour, ID3D11DepthStencilView *depth) {
    g_at_backbuffer = g_at_world = g_at_shadow = g_on_camera = 0;   // the weapon's projection holds for its own targets only
    g_draws_here = 0;
    if (colour) {
        ID3D11Resource *r;
        ID3D11RenderTargetView_GetResource(colour, &r);
        ID3D11Resource_Release(r);   // the view holds it
        g_at_backbuffer = r == g_bb;
        if (g_drawn_into_frame != g_frame) { g_drawn_into_n = 0; g_drawn_into_frame = g_frame; }
        unsigned i = 0;
        while (i < g_drawn_into_n && g_drawn_into[i] != r) i++;
        if (i == g_drawn_into_n && i < 32) g_drawn_into[g_drawn_into_n++] = r;
    }
    if (!depth) return;
    ID3D11Resource *r; D3D11_RESOURCE_DIMENSION kind; D3D11_TEXTURE2D_DESC d;
    ID3D11DepthStencilView_GetResource(depth, &r);
    ID3D11Resource_Release(r);
    ID3D11Resource_GetType(r, &kind);
    if (kind != D3D11_RESOURCE_DIMENSION_TEXTURE2D) return;
    ID3D11Texture2D_GetDesc((ID3D11Texture2D *)r, &d);
    // The game's render size is its largest depth with the screen's shape: not the shadows' (square). Used from the next frame on
    UINT64 a = (UINT64)d.Width * g_out_h, b = (UINT64)d.Height * g_out_w;
    if (a + g_out_w >= b && a <= b + g_out_w && d.Width > g_seen_w) { g_seen_w = d.Width; g_seen_h = d.Height; }
    g_at_shadow = d.Width == d.Height;
    if (d.Width != g_render_w || d.Height != g_render_h) return;
    g_at_world = 1;
    static int said;
    if (d.SampleDesc.Count > 1 && g_fsr_on && !said++) g_log("Pace: the game renders with %ux FSAA: calmer edges together with FSR, for more GPU time", d.SampleDesc.Count);
    if (d.SampleDesc.Count > 1 || d.Format != DXGI_FORMAT_R24G8_TYPELESS) return;   // with FSAA the depth to read is the one it is resolved into
    g_world_frame = g_frame;
    if (r == g_world_depth) return;
    if (g_world_depth) ID3D11Resource_Release(g_world_depth);
    g_world_depth = r;
    ID3D11Resource_AddRef(r);
}
// ---- Below native size the textures are too: rendered smaller, Direct3D picks smaller versions of them than the upscaled
// picture needs. The game's samplers are replaced by the same with a bias, by the render scale and what the menu adds; not
// AMD's level more (Quality -1.58). Measured (tests/shimmer_test.c): that flickers as much as no FSR at all, half as much
// again as this, for a tenth more detail
enum { SAMPLERS = 1024 };
static struct { ID3D11SamplerState *game, *ours; } g_smp[SAMPLERS];   // both held: a freed one's address could come back as another
static int g_nsmp;
static float g_smp_bias;
static ID3D11SamplerState *sampler_for(ID3D11SamplerState *s) {
    unsigned i = (unsigned)((UINT_PTR)s >> 4) * 2654435761u >> 22;
    while (g_smp[i].game && g_smp[i].game != s) i = (i + 1) % SAMPLERS;
    if (g_smp[i].game) return g_smp[i].ours;
    if (g_nsmp == SAMPLERS / 2) return s;   // shortcut: Direct3D itself allows 4096 different ones; Arma has a few dozen
    ID3D11SamplerState *o = s;
    D3D11_SAMPLER_DESC d;
    ID3D11SamplerState_GetDesc(s, &d);
    d.MipLODBias = fmaxf(-16, d.MipLODBias + g_smp_bias);
    int shadow = d.Filter >= D3D11_FILTER_COMPARISON_MIN_MAG_MIP_POINT && d.Filter <= D3D11_FILTER_COMPARISON_ANISOTROPIC;
    if (shadow || FAILED(ID3D11Device_CreateSamplerState(g_dev, &d, &o))) { o = s; ID3D11SamplerState_AddRef(o); }
    ID3D11SamplerState_AddRef(s);
    g_smp[i].game = s; g_smp[i].ours = o;
    g_nsmp++;
    return o;
}
static void STDMETHODCALLTYPE on_samplers(ID3D11DeviceContext *c, UINT start, UINT n, ID3D11SamplerState *const *s) {
    ID3D11SamplerState *b[D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT];
    if (c == g_ctx && g_running == 1 && g_at_world && g_fsr_on && (g_render_w < g_out_w || g_mip_extra != 0) && s && n <= D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT) {
        float bias = g_mip_extra + (g_render_w < g_out_w ? log2f((float)g_render_w / (float)g_out_w) : 0);
        if (bias != g_smp_bias) {   // the slider or the mode moved: all anew
            for (int i = 0; i < SAMPLERS; i++) if (g_smp[i].game) { ID3D11SamplerState_Release(g_smp[i].game); ID3D11SamplerState_Release(g_smp[i].ours); }
            memset(g_smp, 0, sizeof g_smp);
            g_nsmp = 0; g_smp_bias = bias;
        }
        for (UINT i = 0; i < n; i++) b[i] = s[i] ? sampler_for(s[i]) : NULL;
        s = b;
    }
    ORIG(PSSetSamplers, c)(c, start, n, s);
}
#include "pace_motion.h"
#include "pace_culling.h"
#include "pace_measure.h"
#include "pace_weapon.h"
#include "pace_lowres.h"

// The scene is finished and the game's own interface comes next: the picture, its depth and the camera go to the bridge
static unsigned g_scenes, g_no_camera;
static void scene_done(void) {
    g_scene_done = g_frame;
    const CamProj *k = cam_world();
    static float from = 0, to = 1; static int said;
    if (!k) {
        if (g_no_camera++ >= 10) return;
        char t[CAM_PROJS * 60] = ""; int n = g_cams_frame == g_frame ? g_cams_n : 0;
        for (int i = 0; i < n; i++) snprintf(t + strlen(t), 60, " [%.3f m, %.3f, %u%s]", g_cams[i].dist, g_cams[i].wide, g_cams[i].uses, g_cams[i].objects ? "" : ", empty");
        g_log("Pace: frame %u has no camera; its %d%s projections:%s", g_frame, n, g_cams_lost ? " first" : "", t);
        return;
    }
    if ((k->from != from || k->to != to) && said++ < 20) g_log("Pace: the world is drawn into depths %.6f to %.6f", k->from, k->to);
    pfg_set_depth_range(from = k->from, to = k->to);
    int low = g_render_w != g_out_w || g_render_h != g_out_h;
    ID3D11Resource *bb = backbuffer(), *in = low ? (ID3D11Resource *)g_small : bb;
    if (bb && g_world_depth && (!low || g_small_frame == g_frame)) {
        float vp[16];
        for (int i = 0; i < 16; i++) vp[i] = (float)g_camera[i];
        g_near = k->dist;
        cu_show(in);
        mo_camera(g_camera);
        pfg_set_camera(g_camera);
        if (low) pfg_take_scene_from(in, bb, g_world_depth, vp); else pfg_take_scene(bb, g_world_depth, vp);
        g_scenes++;
        if (g_shot_wanted) shot_frame(bb);
    }
    if (bb) ID3D11Resource_Release(bb);
}

// ---- Draws. kind and a: as mo_redraw takes them
static void STDMETHODCALLTYPE on_draw_indexed(ID3D11DeviceContext *, UINT, UINT, INT);
static void STDMETHODCALLTYPE on_draw_call(ID3D11DeviceContext *, UINT, UINT);
static void STDMETHODCALLTYPE on_draw_indexed_many(ID3D11DeviceContext *, UINT, UINT, UINT, INT, UINT);
static void STDMETHODCALLTYPE on_draw_many(ID3D11DeviceContext *, UINT, UINT, UINT, UINT);
static inline void hooks_check(ID3D11DeviceContext *c) {   // are they still ours? The seven go together
    void **vt = *(void ***)c;
    if (vt[SLOT(DrawIndexed)] != (void *)on_draw_indexed || vt[SLOT(DrawIndexedInstanced)] != (void *)on_draw_indexed_many || vt[SLOT(Draw)] != (void *)on_draw_call || vt[SLOT(DrawInstanced)] != (void *)on_draw_many) calls_hook();
}
static inline void on_draw(ID3D11DeviceContext *c, unsigned kind, UINT count, UINT inst, UINT start, INT base, UINT first) {
    const UINT a[5] = {count, inst, start, (UINT)base, first};
    if (c != g_ctx) { mo_redraw(c, kind, a); return; }
    if (g_me.on == 2 && g_running == 1 && me_draw(c, kind, a)) { hooks_check(c); return; }
    if (g_running != 1 || !(g_at_world || g_at_backbuffer)) { mo_redraw(c, kind, a); hooks_check(c); return; }   // shadows and the like
    mo_draw(c, kind, count, inst, start, base, first);
    if (g_me.on != 2) cu_begin(c, kind, count, start, base);
    CU_CALL(c, mo_redraw(c, kind, a));
    wp_draw(c, kind, a);
    lr_draw(c, kind, a);
    hooks_check(c);
    // the first draw into the back buffer after the scene's depth is the finished scene; those at the frame's start come before it
    if (g_at_backbuffer && !g_draws_here++ && g_world_frame == g_frame && g_scene_done != g_frame) scene_done();
}
static void STDMETHODCALLTYPE on_draw_indexed(ID3D11DeviceContext *c, UINT count, UINT start, INT base) { on_draw(c, 0, count, 1, start, base, 0); }
static void STDMETHODCALLTYPE on_draw_call(ID3D11DeviceContext *c, UINT count, UINT start) { on_draw(c, 1, count, 1, start, 0, 0); }
static void STDMETHODCALLTYPE on_draw_indexed_many(ID3D11DeviceContext *c, UINT count, UINT inst, UINT start, INT base, UINT first) { on_draw(c, 2, count, inst, start, base, first); }
static void STDMETHODCALLTYPE on_draw_many(ID3D11DeviceContext *c, UINT count, UINT inst, UINT start, UINT first) { on_draw(c, 3, count, inst, start, 0, first); }

// ---- State
#define LIVE(c) ((c) == g_ctx && g_running == 1)
static void STDMETHODCALLTYPE on_targets(ID3D11DeviceContext *c, UINT n, ID3D11RenderTargetView *const *rt, ID3D11DepthStencilView *ds) {
    ORIG(OMSetRenderTargets, c)(c, n, rt, ds);
    if (LIVE(c)) { targets_changed(n && rt ? rt[0] : NULL, ds); calls_hook(); }
}
static void STDMETHODCALLTYPE on_targets_uav(ID3D11DeviceContext *c, UINT n, ID3D11RenderTargetView *const *rt, ID3D11DepthStencilView *ds, UINT from, UINT nu, ID3D11UnorderedAccessView *const *u, const UINT *counts) {
    ORIG(OMSetRenderTargetsAndUnorderedAccessViews, c)(c, n, rt, ds, from, nu, u, counts);
    if (!LIVE(c)) return;
    if (n != D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL) targets_changed(n && rt ? rt[0] : NULL, ds);
    calls_hook();
}
static void STDMETHODCALLTYPE on_viewports(ID3D11DeviceContext *c, UINT n, const D3D11_VIEWPORT *vp) {
    ORIG(RSSetViewports, c)(c, n, vp);
    if (LIVE(c)) hooks_check(c);
}
static void STDMETHODCALLTYPE on_textures(ID3D11DeviceContext *c, UINT start, UINT n, ID3D11ShaderResourceView *const *v) {
    ORIG(PSSetShaderResources, c)(c, start, n, v);
    if (LIVE(c)) hooks_check(c);
}
static void STDMETHODCALLTYPE on_vertex_shader(ID3D11DeviceContext *c, ID3D11VertexShader *vs, ID3D11ClassInstance *const *ci, UINT n) {
    ORIG(VSSetShader, c)(c, vs, ci, n);
    if (c != g_ctx) return;
    g_mo_vs = mo_shader(vs);
    if (g_running == 1) hooks_check(c);
}
static void STDMETHODCALLTYPE on_vs_buffers(ID3D11DeviceContext *c, UINT start, UINT n, ID3D11Buffer *const *b) {
    ORIG(VSSetConstantBuffers, c)(c, start, n, b);
    if (c != g_ctx) return;
    if (start <= 2 && 2 - start < n) g_mo_b2 = b ? b[2 - start] : NULL;
    if (start <= 4 && 4 - start < n) g_mo_b4 = b ? b[4 - start] : NULL;
    if (g_running == 1) hooks_check(c);
}

// ---- What the game writes. Its camera and object constants come through Map. That memory is the graphics card's: writing is
// cheap, one read takes most of a microsecond, and every object's matrices are needed here. So the game gets ordinary memory to
// write to, everything is read from there, and Unmap copies it to the card once
typedef struct { ID3D11Resource *res; void *card; UINT size; _Alignas(64) float data[CAM_OBJECT / 4]; } Written;
static Written g_written[4];   // open at the same time
static UINT cam_buffer(ID3D11Resource *r) {   // the size of one with the camera's or an object's constants, else 0
    D3D11_RESOURCE_DIMENSION kind; D3D11_BUFFER_DESC d;
    ID3D11Resource_GetType(r, &kind);
    if (kind != D3D11_RESOURCE_DIMENSION_BUFFER) return 0;
    ID3D11Buffer_GetDesc((ID3D11Buffer *)r, &d);
    return d.BindFlags & D3D11_BIND_CONSTANT_BUFFER && (d.ByteWidth == CAM_PROJ || d.ByteWidth == CAM_OBJECT) ? d.ByteWidth : 0;
}
static void written(ID3D11Resource *r, float *f, UINT size) {   // noted as the game wrote it, then with the jitter
    int jit = size == CAM_PROJ && cam_jitters(f);
    cam_note(f, size);
    mo_note(r, f, size, jit ? g_jx : 0, jit ? g_jy : 0);
    if (jit) cam_jitter(f);
}
static HRESULT STDMETHODCALLTYPE on_map(ID3D11DeviceContext *c, ID3D11Resource *r, UINT sub, D3D11_MAP how, UINT flags, D3D11_MAPPED_SUBRESOURCE *m) {
    int fresh = c == g_ctx && how == D3D11_MAP_WRITE_DISCARD;
    if (fresh) mo_ring_lost(r);   // copied before DISCARD hands out new memory
    if (c == g_ctx && !g_at_world && how != D3D11_MAP_READ) mo_stale(r);
    HRESULT hr = ORIG(Map, c)(c, r, sub, how, flags, m);
    if (c == g_ctx) hooks_check(c);
    // a constant buffer of a Direct3D 11.0 game can only be mapped with DISCARD: all of it is written anew
    UINT size = fresh && g_at_world && SUCCEEDED(hr) && m ? cam_buffer(r) : 0;
    if (!size) return hr;
    Written *w = NULL;
    for (int i = 0; i < 4; i++) {
        if (g_written[i].res == r) { w = &g_written[i]; break; }   // mapped before and never unmapped
        if (!g_written[i].res && !w) w = &g_written[i];
    }
    if (!w) return hr;   // shortcut: 4 at once (Arma: 1 or 2); a fifth goes to the card as it is, without jitter
    w->res = r; w->card = m->pData; w->size = size;
    m->pData = w->data;
    return hr;
}
static void STDMETHODCALLTYPE on_unmap(ID3D11DeviceContext *c, ID3D11Resource *r, UINT sub) {
    for (Written *w = g_written; c == g_ctx && w < g_written + 4; w++) {
        if (w->res != r) continue;
        if (g_at_world) written(r, w->data, w->size);
        memcpy(w->card, w->data, w->size);
        w->res = NULL;
        break;
    }
    ORIG(Unmap, c)(c, r, sub);
}
static void STDMETHODCALLTYPE on_update(ID3D11DeviceContext *c, ID3D11Resource *r, UINT sub, const D3D11_BOX *box, const void *data, UINT row, UINT slice) {
    float f[CAM_OBJECT / 4];
    if (c == g_ctx) {
        UINT size = g_at_world && !box && data ? cam_buffer(r) : 0;
        if (size) { memcpy(f, data, size); written(r, f, size); data = f; }
        cu_written(r);
        if (!g_at_world || box) mo_stale(r);
    }
    ORIG(UpdateSubresource, c)(c, r, sub, box, data, row, slice);
}
static void STDMETHODCALLTYPE on_copy_region(ID3D11DeviceContext *c, ID3D11Resource *to, UINT ts, UINT x, UINT y, UINT z, ID3D11Resource *from, UINT fs, const D3D11_BOX *box) {
    if (c == g_ctx) { cu_written(to); if (!box || box->right) mo_stale(to); }
    ORIG(CopySubresourceRegion, c)(c, to, ts, x, y, z, from, fs, box);
}
static void STDMETHODCALLTYPE on_copy(ID3D11DeviceContext *c, ID3D11Resource *to, ID3D11Resource *from) {
    if (c == g_ctx) { cu_written(to); mo_stale(to); }
    ORIG(CopyResource, c)(c, to, from);
}
static void STDMETHODCALLTYPE on_flush(ID3D11DeviceContext *c) {
    ORIG(Flush, c)(c);
    if (c == g_ctx) hooks_check(c);
}
static HRESULT STDMETHODCALLTYPE on_get_data(ID3D11DeviceContext *c, ID3D11Asynchronous *a, void *to, UINT size, UINT flags) {
    HRESULT hr = ORIG(GetData, c)(c, a, to, size, flags);
    if (c == g_ctx) hooks_check(c);
    return hr;
}
// Queries of the game that count samples: the culling's boxes would be counted too
static int counts_samples(ID3D11Asynchronous *a) {
    static const GUID iid_query = {0xd6c00747, 0x87b7, 0x425e, {0xb8, 0x4d, 0x44, 0xd1, 0x08, 0x56, 0x0a, 0xfd}};
    ID3D11Query *q; D3D11_QUERY_DESC d;
    if (!a || FAILED(ID3D11Asynchronous_QueryInterface(a, &iid_query, (void **)&q))) return 0;
    ID3D11Query_GetDesc(q, &d);
    ID3D11Query_Release(q);
    return d.Query == D3D11_QUERY_OCCLUSION || d.Query == D3D11_QUERY_OCCLUSION_PREDICATE || d.Query == D3D11_QUERY_PIPELINE_STATISTICS;
}
static void STDMETHODCALLTYPE on_begin(ID3D11DeviceContext *c, ID3D11Asynchronous *a) {
    if (c == g_ctx && counts_samples(a)) g_cu_gameq++;
    ORIG(Begin, c)(c, a);
}
static void STDMETHODCALLTYPE on_end(ID3D11DeviceContext *c, ID3D11Asynchronous *a) {
    ORIG(End, c)(c, a);
    if (c == g_ctx && g_cu_gameq > 0 && counts_samples(a)) g_cu_gameq--;
}

static void calls_hook(void) {
#define X(name, ours) {SLOT(name), (void *)ours},
    static const struct { size_t at; void *ours; } HOOK[NSLOT] = {CALLS(X)};
#undef X
    if (!g_ctx) return;
    void **vt = *(void ***)g_ctx;
    CallTable *t = g_table_at;
    if (t->vt != vt) {
        for (t = g_table; t < g_table + g_ntable && t->vt != vt; t++) ;
        if (t == g_table + TABLES) return;   // shortcut: 16 tables (2 seen)
        if (t == g_table + g_ntable) { if (!may_write(vt, sizeof(ID3D11DeviceContextVtbl))) return; t->vt = vt; g_ntable++; }
        g_table_at = t;
    }
    for (int s = 0; s < NSLOT; s++) {
        void **slot = &vt[HOOK[s].at], *there = *slot;
        if (there == HOOK[s].ours) continue;
        if (t->was[s] && !from_d3d11(there)) {
            // Another mod's, which calls ours as what it found there. Hooked again, ours would call it back without end
            static int said; char who[MAX_PATH];
            module_name(module_of(there), who);
            if (!said++) g_log("Pace: %s hooked a Direct3D function after Pace (slot %u) - left to it", who, (unsigned)HOOK[s].at);
            continue;
        }
        t->was[s] = there;
        *slot = HOOK[s].ours;
    }
}
