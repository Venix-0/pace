// ---- Motion of the things that move by themselves (included by pace_core.c). Copyright (c) 2026 Venix
//
// The camera's motion vectors are right for everything that stands still. For the rest (people, vehicles, swaying plants, the
// weapon in your hands) the game's own vertex shader says where each vertex is now and where it was a frame ago: the draw is
// issued again into a buffer instead of onto the screen (stream output). At the end of the scene those triangles are drawn over
// the camera's vectors, each pixel getting "was minus is", where the thing is what the pixel shows (its depth is the scene's).
//
//   mo_draw    before every draw of the game: is it something that moved since the last frame? Then its positions are kept.
//   mo_pass    once a frame, after the camera's vectors: the kept triangles into the motion vectors
//   mo_frame   once a frame, at Present: this frame becomes the last one
//
// Where a thing was is read from what was kept for it a frame ago, so one that keeps moving costs one extra run of its shader a
// frame. Only what was not kept then is run a second time with last frame's constants.

// ---- Tables by address, filled by the game's loader threads too. The address is the first member. Nothing is ever taken out:
// an address used again gets the new contents before the game can draw with it.
static void *mo_slot(void *table, size_t each, unsigned size, const void *key, int add) {
    for (unsigned k = 0, h = (unsigned)((UINT_PTR)key >> 4) * 2654435761u >> 12; key && k < size; k++, h++) {
        void *volatile *at = (void *volatile *)((char *)table + (h & (size - 1)) * each);
        if (*at == key) return (void *)at;
        if (*at) continue;
        if (!add) return NULL;
        void *was = InterlockedCompareExchangePointer(at, (void *)key, NULL);
        if (!was || was == key) return (void *)at;
    }
    return NULL;
}
typedef struct {
    const void *volatile vs;
    void *code; SIZE_T len; unsigned long long sum;
    ID3D11GeometryShader *gs;         // its stream output version, made when first needed
    unsigned rows2, rows4;            // the constants its position is made of, and
    int plain, skinned, dead;         // whether of nothing else (cu_position); moved by bones; no stream output possible
    int why;                          // if not plain: what else (g_cu_fail)
    int camera;                       // it reads cb2, where the projection is
} MoShader;
typedef struct { const void *volatile il; unsigned slots; int inst; } MoLayout;   // a bit per vertex buffer slot, bit 31: not a plain mesh; the slot with instance data, -1 none
#define MO_SHADERS 8192
#define MO_LAYOUTS 4096
static MoShader g_mo_shader[MO_SHADERS];
static MoLayout g_mo_layout[MO_LAYOUTS];
static MoShader *mo_shader(const void *vs) { return mo_slot(g_mo_shader, sizeof(MoShader), MO_SHADERS, vs, 0); }
static const MoLayout *mo_layout(ID3D11DeviceContext *c) {   // the bound one; NULL: not seen being made
    ID3D11InputLayout *il = NULL;
    ID3D11DeviceContext_IAGetInputLayout(c, &il);
    if (il) ID3D11InputLayout_Release(il);
    return mo_slot(g_mo_layout, sizeof(MoLayout), MO_LAYOUTS, il, 0);
}
static int cu_position(const void *bc, SIZE_T len, unsigned *rows2, unsigned *rows4);
static __thread int g_cu_fail;   // why it said no (CU_WHY_POS)
static int mo_reads_cb(const void *code, SIZE_T len, unsigned slot) {   // is that constant buffer declared in the shader?
    const unsigned *w = code;
    if (len < 36 || memcmp(code, "DXBC", 4) || w[7] > 64 || len < 32 + 4 * (SIZE_T)w[7]) return 0;
    for (unsigned i = 0; i < w[7]; i++) {
        if (w[8 + i] & 3 || (SIZE_T)w[8 + i] + 16 > len) return 0;
        const unsigned *ch = w + w[8 + i] / 4, *t = ch + 2, n = ch[1] / 4;
        if ((ch[0] != 0x58454853u && ch[0] != 0x52444853u) || (SIZE_T)ch[1] > len - w[8 + i] - 8) continue;   // SHEX, SHDR
        for (unsigned k = 2, l; k < n; k += l) {
            l = (t[k] & 0x7FF) == 0x35 ? (k + 1 < n ? t[k + 1] : 0) : t[k] >> 24 & 0x7F;
            if (!l || l > n - k) return 0;
            if ((t[k] & 0x7FF) == 0x59 && l >= 4 && t[k + 2] == slot) return 1;   // dcl_constantbuffer
        }
    }
    return 0;
}
static void mo_shader_new(const void *vs, const void *code, SIZE_T len) {
    static const char bones[] = "BLENDINDICES";
    unsigned long long sum;
    if (len < 20) return;
    memcpy(&sum, (const char *)code + 4, sizeof sum);   // every compiled shader carries a checksum
    MoShader *s = mo_slot(g_mo_shader, sizeof *s, MO_SHADERS, vs, 1);
    if (!s || (s->code && s->len == len && s->sum == sum)) return;
    if (s->gs) ID3D11GeometryShader_Release(s->gs);
    free(s->code);
    s->gs = NULL;
    s->code = malloc(len);
    s->dead = !s->code;
    s->len = len; s->sum = sum; s->skinned = 0;
    if (s->code) memcpy(s->code, code, len);
    for (SIZE_T i = 0; i + sizeof bones - 1 <= len && !s->skinned; i++) s->skinned = !memcmp((const char *)code + i, bones, sizeof bones - 1);
    s->plain = cu_position(code, len, &s->rows2, &s->rows4);
    s->why = g_cu_fail;
    s->camera = mo_reads_cb(code, len, 2);
}
typedef HRESULT(STDMETHODCALLTYPE *make_vs_fn)(ID3D11Device *, const void *, SIZE_T, ID3D11ClassLinkage *, ID3D11VertexShader **);
typedef HRESULT(STDMETHODCALLTYPE *make_layout_fn)(ID3D11Device *, const D3D11_INPUT_ELEMENT_DESC *, UINT, const void *, SIZE_T, ID3D11InputLayout **);
typedef HRESULT(STDMETHODCALLTYPE *make_ps_fn)(ID3D11Device *, const void *, SIZE_T, ID3D11ClassLinkage *, ID3D11PixelShader **);
static make_vs_fn d3d_make_vs;
static make_layout_fn d3d_make_layout;
static make_ps_fn d3d_make_ps;
static HRESULT STDMETHODCALLTYPE on_make_ps(ID3D11Device *d, const void *bc, SIZE_T len, ID3D11ClassLinkage *cl, ID3D11PixelShader **out);   // pace_culling.h
static HRESULT STDMETHODCALLTYPE on_make_vs(ID3D11Device *d, const void *bc, SIZE_T len, ID3D11ClassLinkage *cl, ID3D11VertexShader **out) {
    HRESULT hr = d3d_make_vs(d, bc, len, cl, out);
    if (SUCCEEDED(hr) && out && *out && bc) mo_shader_new(*out, bc, len);
    return hr;
}
static HRESULT STDMETHODCALLTYPE on_make_layout(ID3D11Device *d, const D3D11_INPUT_ELEMENT_DESC *e, UINT n, const void *bc, SIZE_T len, ID3D11InputLayout **out) {
    HRESULT hr = d3d_make_layout(d, e, n, bc, len, out);
    MoLayout *l = SUCCEEDED(hr) && out && e ? mo_slot(g_mo_layout, sizeof *l, MO_LAYOUTS, *out, 1) : NULL;
    if (!l) return hr;
    unsigned slots = 0; int inst = -1;
    for (UINT i = 0; i < n; i++) {
        int per = e[i].InputSlotClass == D3D11_INPUT_PER_INSTANCE_DATA;
        slots |= per || e[i].InputSlot > 3 ? 1u << 31 : 1u << e[i].InputSlot;
        if (per && inst < 0) inst = (int)e[i].InputSlot;
    }
    l->slots = slots; l->inst = inst;
    return hr;
}
static void entry_set(void **slot, void *to);
static void device_hooks(ID3D11Device *dev) {   // the game's device, before it makes its shaders
    // shortcut: the first device's table only (devices of one driver share it); hook each table if a log shows no shaders
    if (!g_ready || !dev || d3d_make_vs) return;
    ID3D11DeviceVtbl *vt = *(ID3D11DeviceVtbl **)dev;
    d3d_make_vs = (make_vs_fn)vt->CreateVertexShader; d3d_make_layout = (make_layout_fn)vt->CreateInputLayout; d3d_make_ps = (make_ps_fn)vt->CreatePixelShader;
    entry_set((void **)&vt->CreateVertexShader, (void *)on_make_vs);
    entry_set((void **)&vt->CreateInputLayout, (void *)on_make_layout);
    entry_set((void **)&vt->CreatePixelShader, (void *)on_make_ps);
}

// ---- The constants the game writes for the main view: cb2 (112 bytes, the projection) and cb4 (240 bytes: rows 0-2 object to
// world, 4-6 object to view, 13 its bones, 14 the camera's place). Each write is kept once and everything points at it, for
// this frame and the next. As the game wrote them; jx, jy: the jitter that was added on the way to the graphics card.
typedef struct { _Alignas(64) float f[60]; float jx, jy; } MoConst;
typedef struct { const void *buf; const MoConst *now; UINT size; int stale; } MoBuf;   // stale: written since where its bytes were not seen
#define MO_CONSTS 16384
#define MO_BUFS 32
static MoConst g_mo_const[2][MO_CONSTS];
static MoBuf g_mo_buf[MO_BUFS];
static int g_mo_nconst, g_mo_nbuf, g_mo_me;   // g_mo_me: which half of every pair of buffers is this frame's
static const void *g_mo_b2, *g_mo_b4;         // the game's buffers in slots 2 and 4 (no reference kept)
static MoShader *g_mo_vs;                     // its vertex shader
static void mo_note(const void *buf, const float *data, UINT size, float jx, float jy) {
    static unsigned oldest;
    int i = 0;
    while (i < g_mo_nbuf && g_mo_buf[i].buf != buf) i++;
    if (i == g_mo_nbuf) { if (i < MO_BUFS) g_mo_nbuf++; else i = (int)(oldest++ % MO_BUFS); }
    MoConst *k = g_mo_nconst < MO_CONSTS ? &g_mo_const[g_mo_me][g_mo_nconst++] : NULL;
    if (k) { memcpy(k->f, data, size); k->jx = jx; k->jy = jy; }
    g_mo_buf[i] = (MoBuf){buf, k, size, 0};
}
static void mo_stale(const void *buf) { for (int i = 0; i < g_mo_nbuf; i++) if (g_mo_buf[i].buf == buf) g_mo_buf[i].stale = 1; }
static const MoConst *mo_const(const void *buf, UINT size) {   // what the buffer holds now; NULL: not known
    for (int i = 0; buf && i < g_mo_nbuf; i++)
        if (g_mo_buf[i].buf == buf) return g_mo_buf[i].size == size && !g_mo_buf[i].stale ? g_mo_buf[i].now : NULL;
    return NULL;
}
static void mo_const_turn(void) {   // buffers not written again keep their bytes: carried into the new frame's half
    g_mo_me ^= 1;
    g_mo_nconst = 0;
    for (int i = 0; i < g_mo_nbuf; i++) {
        if (!g_mo_buf[i].now) continue;
        MoConst *k = &g_mo_const[g_mo_me][g_mo_nconst++];
        *k = *g_mo_buf[i].now;
        g_mo_buf[i].now = k;
    }
}

// ---- What was drawn, this frame and the last
typedef struct {
    unsigned long long key;           // the same shader, mesh and range: the same kind of thing
    const MoConst *proj, *obj;
    float at[3], moved;               // its place in the world; how far that is from the last frame's
    float step[3]; int known;         // the same with its direction; how sure it is which of last frame's it was: MK_...
    UINT so, nso;                     // its positions in g_mo_so (vertices); nso 0: not kept
    UINT rec, stride, nrec;           // its instance records in g_mo_rec (bytes)
    int slot, next, paired;           // the records' vertex buffer slot, -1 not instanced; the next one in its bucket, in draw order
    unsigned id;                      // stays with it from frame to frame
} MoThing;
typedef struct { UINT now, was, n; int job; float jit[2], was_jit[2], to_px[2], locked, skip; } MoSeg;   // one kept draw, as the shaders read it
typedef struct { UINT now, was, n, stride; float eye[3], scale; } MoJob;   // one instanced draw's records to compare with last frame's
enum { MK_NEW, MK_GUESS, MK_SURE };   // not found in the last frame; only the nearest of its kind that was new too; found
#define MO_THINGS 8192
#define MO_SEGS 4096
#define MO_BUCKETS 4096
#define MO_SO_BYTES (64u << 20)
#define MO_REC_BYTES (16u << 20)
#define MO_NEAR 0.04f                 // 20 cm, squared: the same place
#define MO_FAST_PX 0.25f              // what goes this far by itself in a frame gets its motion however far away it is
static MoThing g_mo_thing[2][MO_THINGS];
static int g_mo_n[2], g_mo_head[2][MO_BUCKETS], g_mo_tail[MO_BUCKETS], g_mo_free[MO_BUCKETS];   // free: the first of last frame's not paired yet
static MoSeg g_mo_seg[MO_SEGS];
static struct { MoThing *o; const MoThing *p; D3D11_VIEWPORT vp; } g_mo_side[MO_SEGS];
static MoJob g_mo_job[MO_SEGS];
static struct { unsigned id, family; } g_mo_job_who[MO_SEGS];
static int g_mo_nseg, g_mo_njob;
static unsigned g_mo_ids;
static ID3D11Buffer *g_mo_so[2], *g_mo_rec[2], *g_mo_cb[2];   // positions; instance records; our copies of last frame's cb2 and cb4
static UINT g_mo_used, g_mo_used_inst, g_mo_was_used, g_mo_rec_used;   // bytes. g_mo_was_used: last frame's positions and, behind them, the second runs
static int g_mo_ok, g_mo_sway_ok, g_mo_measure_ok, g_mo_off, g_camera_only;
static float g_cam_back[16];          // this frame's clip space to the last one's, by the camera alone

// Settings, the F11 menu's. The budget steers the other two: how small a thing may be, and the plants' part of the space
static int g_mo_budget = 140, g_mo_keep = 1;
static float g_mo_min_px = 6, g_mo_small_px = 6, g_mo_share = 0.5f, g_mo_still_px = 0.03f;
// Figures
enum { MW_KEPT, MW_NEW, MW_FAR, MW_UNSEEN, MW_AGAIN, MW_ORDER, MW_CALM, MW_SHAPE, MW_BONES, MW_FULL, MW_CONST, MW_TAKEN, MW_N };
static const char *const MW_WHY[MW_N] = {"got their own motion", "new", "too small", "draw nothing (shadow volumes)", "the same thing drawn again", "instances not comparable", "measured as still",
                                         "not triangles", "bones not known", "no space", "constants not known", "took another's place"};
static unsigned g_mo_why[MW_N], g_mo_kept, g_mo_twice, g_mo_shown;
static double g_mo_ms;                // of the game's render thread a frame
static int g_mo_timing;
static double g_mo_cpu;

// Two kinds of answers come back from the graphics card a few frames late: how far each instanced draw's plants swayed, and how
// far each kept thing moved against the camera's vectors. What moves less than g_mo_still_px is left out for a while.
typedef struct { unsigned id, frame; float px; } MoVerdict;
static MoVerdict g_mo_verdict[65536];
#define MO_FAMILIES 8192
static unsigned g_mo_sway[MO_FAMILIES];   // by shader checksum: until which frame its instances count as swaying
static void mo_measured(unsigned id, float px) {
    MoVerdict *v = &g_mo_verdict[id & 65535];
    if (id && !(v->id == id && v->frame == g_frame && v->px > px)) *v = (MoVerdict){id, g_frame, px};
}
static int mo_calm(unsigned id, unsigned frames) {
    const MoVerdict *v = &g_mo_verdict[id & 65535];
    return v->id == id && v->frame + frames > g_frame && v->px < g_mo_still_px;
}

// ---- Instance records (plants, but people's heads and gear too). Arma writes them into a ring buffer that it starts over once or
// twice a frame (DISCARD). Each filling is copied once, just before it is lost or when the frame's motion is drawn.
typedef struct { ID3D11Resource *buf; UINT size, base, end; int here, dirty; } MoRing;   // here: has a place in this frame's copy
static MoRing g_mo_ring[16];
static void mo_ring_copy(MoRing *r) {
    D3D11_BOX box = {0, 0, 0, r->end, 1, 1};
    if (r->here && r->dirty) ORIG(CopySubresourceRegion, g_ctx)(g_ctx, (ID3D11Resource *)g_mo_rec[g_mo_me], 0, r->base, 0, 0, r->buf, 0, &box);
    r->dirty = 0;
}
static void mo_ring_lost(ID3D11Resource *buf) {   // the game is about to DISCARD it
    for (int i = 0; i < 16; i++) if (g_mo_ring[i].buf == buf) { mo_ring_copy(&g_mo_ring[i]); g_mo_ring[i].here = 0; }
}
static MoRing *mo_ring(ID3D11Resource *buf) {
    MoRing *r = NULL;
    for (int i = 0; i < 16; i++) {
        if (g_mo_ring[i].buf == buf) { r = &g_mo_ring[i]; break; }
        if (!g_mo_ring[i].here) r = &g_mo_ring[i];
    }
    if (!r || (r->buf == buf && r->here)) return r;
    D3D11_BUFFER_DESC d;
    ID3D11Buffer_GetDesc((ID3D11Buffer *)buf, &d);
    UINT room = (d.ByteWidth + 15) & ~15u;
    if (room > MO_REC_BYTES - g_mo_rec_used) return NULL;
    *r = (MoRing){.buf = buf, .size = d.ByteWidth, .base = g_mo_rec_used, .here = 1};
    g_mo_rec_used += room;
    return r;
}
static const void *mo_records(ID3D11DeviceContext *c, MoThing *o, UINT n, UINT first) {   // returns the mesh
    const MoLayout *l = mo_layout(c);
    if (!l || l->inst < 0) return NULL;
    ID3D11Buffer *mesh = NULL, *b = NULL; UINT stride = 0, at = 0;
    o->slot = l->inst;
    ID3D11DeviceContext_IAGetVertexBuffers(c, l->inst ? 0 : 1, 1, &mesh, &stride, &at);
    if (mesh) ID3D11Buffer_Release(mesh);
    ID3D11DeviceContext_IAGetVertexBuffers(c, (UINT)l->inst, 1, &b, &stride, &at);
    if (!b) return mesh;
    MoRing *r = stride ? mo_ring((ID3D11Resource *)b) : NULL;
    UINT64 from = at + (UINT64)first * stride, end = from + (UINT64)n * stride;
    if (r && end <= r->size) {
        o->rec = r->base + (UINT)from; o->stride = stride; o->nrec = n * stride;
        if (end > r->end) r->end = (UINT)end;
        r->dirty = 1;
    }
    ID3D11Buffer_Release(b);
    return mesh;
}

// ---- Bones: all of a frame's are in one texture (t15), written anew every frame. The last frame's is kept for second runs.
static ID3D11Resource *g_mo_bones;
static ID3D11Texture2D *g_mo_bones_was;
static ID3D11ShaderResourceView *g_mo_bones_srv;
static int g_mo_bones_ready;
static void mo_bones_take(ID3D11Resource *tex, ID3D11ShaderResourceView *view) {
    if (g_mo_bones) ID3D11Resource_Release(g_mo_bones);
    if (g_mo_bones_was) ID3D11Texture2D_Release(g_mo_bones_was);
    if (g_mo_bones_srv) ID3D11ShaderResourceView_Release(g_mo_bones_srv);
    g_mo_bones_was = NULL; g_mo_bones_srv = NULL; g_mo_bones_ready = 0;
    g_mo_bones = tex;
    ID3D11Resource_AddRef(tex);
    D3D11_RESOURCE_DIMENSION dim;
    ID3D11Resource_GetType(tex, &dim);
    if (dim != D3D11_RESOURCE_DIMENSION_TEXTURE2D) return;
    D3D11_TEXTURE2D_DESC t; D3D11_SHADER_RESOURCE_VIEW_DESC v;
    ID3D11Texture2D_GetDesc((ID3D11Texture2D *)tex, &t);
    ID3D11ShaderResourceView_GetDesc(view, &v);
    t.Usage = D3D11_USAGE_DEFAULT; t.BindFlags = D3D11_BIND_SHADER_RESOURCE; t.CPUAccessFlags = t.MiscFlags = 0;
    if (SUCCEEDED(ID3D11Device_CreateTexture2D(g_dev, &t, NULL, &g_mo_bones_was)) &&
        SUCCEEDED(ID3D11Device_CreateShaderResourceView(g_dev, (ID3D11Resource *)g_mo_bones_was, &v, &g_mo_bones_srv))) return;
    if (g_mo_bones_was) ID3D11Texture2D_Release(g_mo_bones_was);
    g_mo_bones_was = NULL;
    g_log("object motion: no copy of the bones - people keep the camera's motion");
}
static ID3D11ShaderResourceView *mo_bones(ID3D11DeviceContext *c) {   // the game's view, to be released; NULL: last frame's are not there
    static unsigned seen;
    ID3D11ShaderResourceView *v = NULL; ID3D11Resource *tex = NULL;
    ID3D11DeviceContext_VSGetShaderResources(c, 15, 1, &v);
    if (!v) return NULL;
    ID3D11ShaderResourceView_GetResource(v, &tex);
    if (tex != g_mo_bones && (!g_mo_bones || g_frame - seen > 1)) mo_bones_take(tex, v);   // the game made a new one
    int fine = tex == g_mo_bones && g_mo_bones_ready;
    if (tex == g_mo_bones) seen = g_frame;
    ID3D11Resource_Release(tex);
    if (fine) return v;
    ID3D11ShaderResourceView_Release(v);
    return NULL;
}

// ---- A draw of the game
static unsigned long long mo_mix(unsigned long long h, unsigned long long v) { h = (h ^ v) * 0x9E3779B97F4A7C15ull; return h ^ h >> 29; }
static unsigned long long mo_mix_floats(unsigned long long h, const float *f, int n) {
    for (int i = 0; i < n; i++) { unsigned u; memcpy(&u, f + i, 4); h = mo_mix(h, u); }
    return h;
}
static float mo_dist2(const float *a, const float *b) { float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; return x * x + y * y + z * z; }
// kind: 0 DrawIndexed, 1 Draw, 2 DrawIndexedInstanced, 3 DrawInstanced; a: count, instances, start, base, first instance
static void mo_redraw(ID3D11DeviceContext *c, unsigned kind, const UINT *a) {
    if (kind == 0) ORIG(DrawIndexed, c)(c, a[0], a[2], (INT)a[3]);
    else if (kind == 1) ORIG(Draw, c)(c, a[0], a[2]);
    else if (kind == 2) ORIG(DrawIndexedInstanced, c)(c, a[0], a[1], a[2], (INT)a[3], a[4]);
    else ORIG(DrawInstanced, c)(c, a[0], a[1], a[2], a[4]);
}
static ID3D11GeometryShader *mo_gs(MoShader *s) {
    static const D3D11_SO_DECLARATION_ENTRY position = {0, "SV_Position", 0, 0, 4, 0};
    static const UINT stride = 16;
    if (s->gs || s->dead) return s->gs;
    if (FAILED(ID3D11Device_CreateGeometryShaderWithStreamOutput(g_dev, s->code, s->len, &position, 1, &stride, 1, D3D11_SO_NO_RASTERIZED_STREAM, NULL, &s->gs))) {
        s->gs = NULL; s->dead = 1;
        g_log("object motion: vertex shader %016llx cannot write its positions out - its things keep the camera's motion", s->sum);
    }
    return s->gs;
}
// Which of last frame's things is this one? Of its kind, the first left in draw order if it is at the same place, else the
// nearest. Farther than 20 cm only if that one was moving already: at most twice as far as it last moved. One that was new in the
// last frame may have come into view at full speed (a plane: 2 m a frame and more), so up to 20 m, but only as a guess.
static MoThing *mo_pair(const MoThing *o, unsigned bucket) {
    MoThing *all = g_mo_thing[!g_mo_me], *best = NULL, *guess = NULL;
    float least = 400, least_new = 400;
    int first = 1, *from = &g_mo_free[bucket];
    while (*from >= 0 && all[*from].paired) *from = all[*from].next;
    for (int i = *from; i >= 0; i = all[i].next) {
        MoThing *q = &all[i];
        if (q->key != o->key || q->paired) continue;
        float d = mo_dist2(q->at, o->at), reach = 2 * q->moved + 0.2f;
        if (d == 0 || (first && d < MO_NEAR)) return q;
        first = 0;
        if (d < least && d < reach * reach) { least = d; best = q; }
        if (q->known == MK_NEW && d < least_new) { least_new = d; guess = q; }
    }
    return best ? best : guess;
}
// A guess counts once the thing goes on the same way in the next frame. Till then it has the camera's motion.
static int mo_sure(MoThing *o, const MoThing *p) {
    for (int i = 0; i < 3; i++) o->step[i] = o->at[i] - p->at[i];
    if (o->moved < 0.2f) o->known = MK_SURE;
    else if (p->known == MK_NEW) o->known = MK_GUESS;
    else if (p->known == MK_SURE || mo_dist2(o->step, p->step) < (0.5f * p->moved + 0.2f) * (0.5f * p->moved + 0.2f)) o->known = MK_SURE;
    else { o->known = MK_NEW; o->moved = 0; }   // it was another one
    return o->known == MK_SURE;
}
static int mo_unseen(ID3D11DeviceContext *c) {   // writes neither colour nor depth: Arma's shadow volumes, never what a pixel shows
    ID3D11DepthStencilState *ds = NULL; ID3D11BlendState *bs = NULL; ID3D11RenderTargetView *rt = NULL;
    D3D11_DEPTH_STENCIL_DESC d = {.DepthEnable = TRUE, .DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL};
    D3D11_BLEND_DESC b = {.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL};
    UINT ref, mask; FLOAT factor[4];
    ID3D11DeviceContext_OMGetDepthStencilState(c, &ds, &ref);
    if (ds) { ID3D11DepthStencilState_GetDesc(ds, &d); ID3D11DepthStencilState_Release(ds); }
    if (d.DepthEnable && d.DepthWriteMask == D3D11_DEPTH_WRITE_MASK_ALL) return 0;
    ID3D11DeviceContext_OMGetBlendState(c, &bs, factor, &mask);
    if (bs) { ID3D11BlendState_GetDesc(bs, &b); ID3D11BlendState_Release(bs); }
    if (!b.RenderTarget[0].RenderTargetWriteMask) return 1;
    ID3D11DeviceContext_OMGetRenderTargets(c, 1, &rt, NULL);
    if (rt) ID3D11RenderTargetView_Release(rt);
    return !rt;
}
// The game draws a thing into the depth buffer first and with its colours later. The same triangles at the same place need
// their motion once. (Colour draws may use another vertex buffer for the same indices, so the index buffer tells.)
static int mo_again(ID3D11DeviceContext *c, unsigned kind, const UINT *a, const MoThing *o, int locked, const D3D11_VIEWPORT *vp) {
    static struct { unsigned long long key; unsigned frame; } drawn[4096];
    ID3D11Buffer *b = NULL; UINT at = 0, stride = 0; DXGI_FORMAT f;
    if (kind & 1) ID3D11DeviceContext_IAGetVertexBuffers(c, 0, 1, &b, &stride, &at);
    else ID3D11DeviceContext_IAGetIndexBuffer(c, &b, &f, &at);
    if (!b) return 0;
    ID3D11Buffer_Release(b);
    unsigned long long k = mo_mix(mo_mix((UINT_PTR)b, at), (unsigned long long)o->rec << 32 | (unsigned)(locked << 2 | (int)kind));
    for (int i = 0; i < 5; i++) k = mo_mix(k, a[i]);
    k = mo_mix_floats(k, o->obj->f, 12);
    k = mo_mix_floats(k, o->obj->f + 52, 4);
    k = mo_mix_floats(k, o->proj->f, 16);
    k = mo_mix_floats(k, &vp->TopLeftX, 6);
    for (unsigned h = (unsigned)(k >> 40), n = 0; n < 16; h++, n++) {
        if (drawn[h & 4095].frame == g_frame) { if (drawn[h & 4095].key == k) return 1; continue; }
        drawn[h & 4095].key = k; drawn[h & 4095].frame = g_frame;
        break;
    }
    return 0;
}
static void mo_last_constants(ID3D11DeviceContext *c, const MoThing *p) {   // into our cb2 and cb4; the projection is mostly the one already there
    static float there[28];
    if (memcmp(there, p->proj->f, sizeof there)) {
        memcpy(there, p->proj->f, sizeof there);
        ORIG(UpdateSubresource, c)(c, (ID3D11Resource *)g_mo_cb[0], 0, NULL, there, 0, 0);
    }
    ORIG(UpdateSubresource, c)(c, (ID3D11Resource *)g_mo_cb[1], 0, NULL, p->obj->f, 0, 0);
}
static int wp_lens_slot(ID3D11DeviceContext *c);   // pace_weapon.h
static int mo_consider(ID3D11DeviceContext *c, unsigned kind, const UINT *a) {   // returns what became of it, -1: it stands still
    MoShader *s = g_mo_vs;
    int me = g_mo_me, locked = g_on_camera;
    if (locked && wp_lens_slot(c) >= 0) return -1;   // a scope's lens shows the world, not the weapon
    const MoConst *proj = mo_const(g_mo_b2, 112), *obj = mo_const(g_mo_b4, 240);
    if (!proj || !obj || g_mo_n[me] == MO_THINGS) return MW_CONST;
    const float *P = proj->f, *M = obj->f;

    // noted for the next frame, whatever happens to it in this one
    MoThing *o = &g_mo_thing[me][g_mo_n[me]];
    *o = (MoThing){.proj = proj, .obj = obj, .at = {M[3], M[7], M[11]}, .slot = -1, .next = -1};
    const void *mesh = kind >= 2 && a[1] ? mo_records(c, o, a[1], a[4]) : NULL;
    int inst = o->slot >= 0;
    o->key = mo_mix(mo_mix((UINT_PTR)s, (UINT_PTR)mesh), (unsigned long long)a[0] << 32 | a[1]);
    o->key = mo_mix(mo_mix(o->key, (unsigned long long)a[2] << 32 | a[3]), inst ? 0 : a[4]);   // records move through their ring
    unsigned bucket = (unsigned)(o->key >> 32) & (MO_BUCKETS - 1);
    if (g_mo_head[me][bucket] < 0) g_mo_head[me][bucket] = g_mo_n[me];
    else g_mo_thing[me][g_mo_tail[bucket]].next = g_mo_n[me];
    g_mo_tail[bucket] = g_mo_n[me]++;

    MoThing *p = mo_pair(o, bucket);
    if (!p) { o->id = ++g_mo_ids; return MW_NEW; }
    o->moved = sqrtf(mo_dist2(o->at, p->at));
    if (!mo_sure(o, p)) { o->id = ++g_mo_ids; return MW_NEW; }   // p stays free: the one it really was may still come
    p->paired = 1;
    o->id = p->id;
    if (!s->skinned && !locked && !inst && !memcmp(M, p->obj->f, 48)) return -1;
    // 2 m at its distance. A plane is larger and fast: 1.6 km away the camera's motion is wrong by a pixel or two for it
    float two = M[27] > 0.01f ? P[5] / M[27] * (float)g_render_h : 1e9f;
    if (!locked && !inst && two < g_mo_small_px && o->moved * two * 0.5f < MO_FAST_PX) return MW_FAR;
    // from here on only what may have moved: asking Direct3D is slow
    if (mo_unseen(c)) return MW_UNSEEN;
    UINT nvp = 1;
    D3D11_VIEWPORT vp = {0, 0, (FLOAT)g_render_w, (FLOAT)g_render_h, 0, 1};   // a weapon may use a part of the depth range
    ID3D11DeviceContext_RSGetViewports(c, &nvp, &vp);
    if (mo_again(c, kind, a, o, locked, &vp)) return MW_AGAIN;

    int job = -1;
    if (inst) {
        if (!o->nrec || p->nrec != o->nrec || p->slot != o->slot) return MW_ORDER;
        // compared on the graphics card: do they sway, or did they change places? Then the draw is left out there
        if (!locked && g_mo_sway_ok && g_mo_njob < MO_SEGS && o->stride >= 48 && !((o->rec | p->rec | o->stride) & 3)) {
            job = g_mo_njob++;
            g_mo_job[job] = (MoJob){o->rec, p->rec, a[1], o->stride, {M[56] - p->obj->f[56], M[57] - p->obj->f[57], M[58] - p->obj->f[58]}, P[0] * 0.5f * (float)g_render_w};
            g_mo_job_who[job].id = s->skinned ? 0 : o->id;   // bones move it, its records say nothing about how much
            g_mo_job_who[job].family = (unsigned)(s->sum % MO_FAMILIES);
        }
        if (!locked && !s->skinned && (job < 0 || g_mo_sway[s->sum % MO_FAMILIES] <= g_frame || mo_calm(o->id, 120))) return MW_CALM;
    }
    D3D11_PRIMITIVE_TOPOLOGY topo;
    ID3D11GeometryShader *own = NULL;
    ID3D11DeviceContext_IAGetPrimitiveTopology(c, &topo);
    ID3D11DeviceContext_GSGetShader(c, &own, NULL, NULL);
    if (own) ID3D11GeometryShader_Release(own);
    if (own || (topo != D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST && topo != D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP)) return MW_SHAPE;
    // people are never left out as still: they may start walking in any frame
    if (!locked && g_mo_measure_ok && (inst || !s->skinned) && mo_calm(o->id, 15)) return MW_CALM;

    UINT64 n = (topo == D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST ? a[0] / 3 * 3 : a[0] < 3 ? 0 : (a[0] - 2) * 3ull) * a[1], bytes = n * 16;
    ID3D11GeometryShader *gs = mo_gs(s);
    int kept = n && p->nso == n && g_mo_keep;
    if (!n || !gs) return MW_SHAPE;
    // plants come early in the frame and are many: only a part of the space is theirs
    if (g_mo_nseg == MO_SEGS || g_mo_used + bytes > MO_SO_BYTES || (inst && g_mo_used_inst + bytes > (UINT64)(MO_SO_BYTES * g_mo_share)) ||
        (!kept && g_mo_was_used + bytes > MO_SO_BYTES)) return MW_FULL;
    ID3D11ShaderResourceView *bones = NULL;
    if (s->skinned && !(bones = mo_bones(c))) return MW_BONES;

    UINT now = g_mo_used, was = kept ? p->so * 16 : g_mo_was_used, zero = 0;
    ID3D11Buffer *none = NULL;
    ID3D11DeviceContext_GSSetShader(c, gs, NULL, 0);
    ID3D11DeviceContext_SOSetTargets(c, 1, &g_mo_so[me], &now);
    mo_redraw(c, kind, a);   // as the game set it up, jitter included: the shaders take that out again
    if (!kept) {
        ID3D11Buffer *b2 = (ID3D11Buffer *)g_mo_b2, *b4 = (ID3D11Buffer *)g_mo_b4, *rec = NULL;
        UINT last[5] = {a[0], a[1], a[2], a[3], inst ? 0 : a[4]}, stride = 0, at = 0;
        mo_last_constants(c, p);
        ORIG(VSSetConstantBuffers, c)(c, 2, 1, &g_mo_cb[0]);
        ORIG(VSSetConstantBuffers, c)(c, 4, 1, &g_mo_cb[1]);
        if (bones) ID3D11DeviceContext_VSSetShaderResources(c, 15, 1, &g_mo_bones_srv);
        if (inst) {
            ID3D11DeviceContext_IAGetVertexBuffers(c, (UINT)o->slot, 1, &rec, &stride, &at);
            ID3D11DeviceContext_IASetVertexBuffers(c, (UINT)o->slot, 1, &g_mo_rec[!me], &p->stride, &p->rec);
        }
        ID3D11DeviceContext_SOSetTargets(c, 1, &g_mo_so[!me], &was);
        mo_redraw(c, kind, last);
        if (inst) ID3D11DeviceContext_IASetVertexBuffers(c, (UINT)o->slot, 1, &rec, &stride, &at);
        if (rec) ID3D11Buffer_Release(rec);
        if (bones) ID3D11DeviceContext_VSSetShaderResources(c, 15, 1, &bones);
        ORIG(VSSetConstantBuffers, c)(c, 2, 1, &b2);
        ORIG(VSSetConstantBuffers, c)(c, 4, 1, &b4);
        g_mo_was_used += (UINT)bytes;
        g_mo_twice++;
    } else g_mo_kept++;
    ID3D11DeviceContext_SOSetTargets(c, 1, &none, &zero);
    ID3D11DeviceContext_GSSetShader(c, NULL, NULL, 0);
    calls_hook();   // Direct3D puts its own draw functions back when stream output is used
    if (bones) ID3D11ShaderResourceView_Release(bones);

    o->so = now / 16; o->nso = (UINT)n;
    g_mo_side[g_mo_nseg].o = o; g_mo_side[g_mo_nseg].p = p; g_mo_side[g_mo_nseg].vp = vp;
    g_mo_seg[g_mo_nseg++] = (MoSeg){.now = o->so, .was = was / 16, .n = o->nso, .job = job, .jit = {proj->jx, proj->jy},
                                    .was_jit = {kept ? p->proj->jx : 0, kept ? p->proj->jy : 0}, .to_px = {vp.Width / 2, -vp.Height / 2}, .locked = (float)locked, .skip = (float)locked};
    g_mo_used += (UINT)bytes;
    if (inst) g_mo_used_inst += (UINT)bytes;
    return MW_KEPT;
}
static double mo_ms(void) {
    static double tick;
    LARGE_INTEGER q;
    if (!(tick > 0)) { QueryPerformanceFrequency(&q); tick = 1000.0 / (double)q.QuadPart; }
    QueryPerformanceCounter(&q);
    return (double)q.QuadPart * tick;
}
// The camera is moved a part of a pixel each frame, which is what FSR smooths edges with: does every draw follow it?
enum { MN_YES, MN_OLD, MN_NOT, MN_FLAT, MN_NOCAM, MN_UNKNOWN, MN_N };
static const char *const MN_NAME[MN_N] = {"with this frame's", "with an older one", "without any", "flat (no perspective)", "whose shader does not use the camera", "not known"};
static unsigned g_mn[MN_N], g_mn_idx[MN_N];   // draws, and thousands of indices
static void mo_nudge(UINT count, UINT inst) {
    static struct { unsigned long long sum; int what; } seen[24]; static int nseen;
    if (g_jx == 0 && g_jy == 0) return;
    const MoConst *p = mo_const(g_mo_b2, 112);
    int k = !g_mo_vs->camera ? MN_NOCAM : !p ? MN_UNKNOWN : p->f[11] != 1 ? MN_FLAT : p->jx == g_jx && p->jy == g_jy ? MN_YES : p->jx == 0 && p->jy == 0 ? MN_NOT : MN_OLD;
    g_mn[k]++;
    g_mn_idx[k] += (count * (inst ? inst : 1) + 500) / 1000;
    if (k == MN_YES || nseen == 24) return;
    for (int i = 0; i < nseen; i++) if (seen[i].sum == g_mo_vs->sum && seen[i].what == k) return;
    seen[nseen].sum = g_mo_vs->sum; seen[nseen++].what = k;
    g_log("camera nudge: shader %016llx draws %s: %u indices, %u instances, projection %.3f %.3f %.4f %.4f", g_mo_vs->sum, MN_NAME[k], count, inst, p ? p->f[0] : 0, p ? p->f[5] : 0, p ? p->f[10] : 0, p ? p->f[14] : 0);
}
static void mo_draw(ID3D11DeviceContext *c, unsigned kind, UINT count, UINT inst, UINT start, INT base, UINT first) {
    if (!g_mo_ok || g_mo_off || c != g_ctx || g_running != 1 || !g_at_world || !g_mo_vs) return;
    const UINT a[5] = {count, inst, start, (UINT)base, first};
    double t = g_mo_timing ? mo_ms() : 0;
    mo_nudge(count, inst);
    int why = mo_consider(c, kind, a);
    if (why >= 0) g_mo_why[why]++;
    if (g_mo_timing) g_mo_cpu += mo_ms() - t;
}

// ---- The graphics card's side
static ID3D11ShaderResourceView *wp_gun(void);   // the weapon drawn alone, NULL: none this frame (pace_weapon.h)
static const char MO_HLSL[] =
    "struct Seg { uint now, was, n; int job; float2 jit, was_jit, to_px; float locked, skip; };\n"
    "struct Job { uint now, was, n, stride; float3 eye; float scale; };\n"
    "cbuffer B : register(b0) { row_major float4x4 back; float2 size; float gun, to; };\n"   // back: by the camera alone
    "StructuredBuffer<Seg> segs : register(t0);\n"
    "Buffer<float4> now : register(t1); Buffer<float4> was : register(t2);\n"
    "ByteAddressBuffer swayed : register(t3);\n"
    "Texture2D<float> depth : register(t4); Texture2D<float4> weapon : register(t5);\n"
    "StructuredBuffer<Job> jobs : register(t6);\n"
    "ByteAddressBuffer rec_now : register(t7); ByteAddressBuffer rec_was : register(t8);\n"
    "RWByteAddressBuffer result : register(u0);\n"
    "float4 unjitter(float4 p, float2 jit) { p.xy -= float2(2, -2) * jit / size * p.w; return p; }\n"
    "bool ahead(float4 a, float4 b, float4 c) { return a.w > 1e-4 && b.w > 1e-4 && c.w > 1e-6; }\n"
    "float apart(float4 a, float4 b) { return length((a.xy / a.w - b.xy / b.w) * size * 0.5); }\n"
    "struct V { float4 pos : SV_Position; float4 a : NOW; float4 b : WAS; nointerpolation uint seg : SEG; };\n"
    "V vs(uint v : SV_VertexID, uint i : SEG) {\n"
    "  Seg s = segs[i]; V o; o.seg = i; o.pos = now[s.now + v];\n"
    "  o.a = unjitter(o.pos, s.jit); o.b = unjitter(was[s.was + v], s.was_jit);\n"
    // over 6 % of the picture away from where the camera alone puts it, in one frame: two different things were paired
    "  float4 r = mul(back, o.a);\n"
    "  if (s.locked == 0 && ahead(o.a, o.b, r) && apart(o.b, r) > 0.06 * size.x) o.b = r;\n"
    "  if (s.job >= 0 && (swayed.Load(s.job * 8) & 2)) o.pos = float4(0, 0, 0, -1);\n"   // its instances changed places: left out
    "  return o; }\n"
    "float2 ps(V i) : SV_Target {\n"
    // the sky is drawn flat over the whole screen: its corners never move, and taken as a thing it stuck to the screen
    "  if (i.pos.z > to || i.pos.z >= 1) discard;\n"   // to: where the world's part of the depths ends
    "  if (abs(depth[uint2(i.pos.xy)] - i.pos.z) > 2.0 / 16777215) discard;\n"   // two steps of a 24-bit depth buffer
    "  Seg s = segs[i.seg];\n"
    // through a scope's glass one sees the world: the vectors there are the camera pass's
    "  if (s.locked != 0 && gun != 0) { float a = weapon[uint2(i.pos.xy)].a; if (a > 0.004 && a <= 1) discard; }\n"
    "  float2 v = (i.b.xy / i.b.w - i.a.xy / i.a.w) * s.to_px;\n"
    "  if (!(dot(v, v) < 1e8)) discard;\n"   // not a number, or nonsense: the camera's stays
    "  return v; }\n"
    // an instance record starts with three rows: rotation, and in w its place from the camera
    "[numthreads(64, 1, 1)] void sway(uint3 g : SV_GroupID, uint t : SV_GroupIndex) {\n"
    "  Job j = jobs[g.x]; uint found = 0; float px = 0;\n"
    "  for (uint i = t; i < j.n; i += 64) {\n"
    "    float3x4 is, by; uint at = i * j.stride;\n"
    "    [unroll] for (uint k = 0; k < 3; k++) {\n"
    "      is[k] = asfloat(rec_now.Load4(j.now + at + k * 16)); by[k] = is[k] - asfloat(rec_was.Load4(j.was + at + k * 16)); }\n"
    // how far the ends of its three axes went with the turn, and its foot
    "    float turn = sqrt(max(dot(by._m00_m10_m20, by._m00_m10_m20), max(dot(by._m01_m11_m21, by._m01_m11_m21), dot(by._m02_m12_m22, by._m02_m12_m22))));\n"
    "    float move = length(by._m03_m13_m23 + j.eye), way = turn + move;\n"
    "    if (way > 0.4) { found |= 2; continue; }\n"   // no wind does that in a frame: another plant
    "    if (turn > 1e-5 || move > 2e-4) found |= 1;\n"
    "    px = max(px, way / max(length(is._m03_m13_m23), 0.5) * j.scale); }\n"
    "  result.InterlockedOr(g.x * 8, found); result.InterlockedMax(g.x * 8 + 4, asuint(px)); }\n"
    "[numthreads(64, 1, 1)] void measure(uint3 g : SV_GroupID, uint t : SV_GroupIndex) {\n"
    "  Seg s = segs[g.x]; float px = 0;\n"
    "  if (s.skip != 0) return;\n"
    "  for (uint i = t; i < s.n; i += 64) {\n"
    "    float4 a = unjitter(now[s.now + i], s.jit), b = unjitter(was[s.was + i], s.was_jit), r = mul(back, a);\n"
    "    if (ahead(a, b, r)) px = max(px, apart(b, r)); }\n"
    "  result.InterlockedMax(g.x * 4, asuint(px)); }\n";
static ID3D11VertexShader *g_mo_pass_vs;
static ID3D11PixelShader *g_mo_pass_ps;
static ID3D11ComputeShader *g_mo_sway_cs, *g_mo_measure_cs;
static ID3D11InputLayout *g_mo_pass_il;
static ID3D11RasterizerState *g_mo_pass_rs;
static ID3D11DepthStencilState *g_mo_pass_ds;
static ID3D11BlendState *g_mo_pass_bs;
static ID3D11RenderTargetView *g_mo_pass_rt;
static ID3D11Buffer *g_mo_pass_cb, *g_mo_index, *g_mo_segs, *g_mo_jobs, *g_mo_swayed, *g_mo_moved;
static ID3D11ShaderResourceView *g_mo_so_srv[2], *g_mo_rec_srv[2], *g_mo_segs_srv, *g_mo_jobs_srv, *g_mo_swayed_srv;
static ID3D11UnorderedAccessView *g_mo_swayed_uav, *g_mo_moved_uav;

// answers on their way back; never waited for
#define MO_LAG 8
typedef struct { ID3D11Buffer *cpu[MO_LAG]; UINT each; unsigned frame[MO_LAG], n[MO_LAG]; struct { unsigned id, family; } who[MO_LAG][MO_SEGS]; } MoBack;
static MoBack g_mo_back_sway, g_mo_back_moved;
static void mo_back_send(MoBack *b, ID3D11Buffer *from, int n) {
    unsigned k = g_frame % MO_LAG;
    D3D11_BOX box = {0, 0, 0, (UINT)n * b->each, 1, 1};
    ORIG(CopySubresourceRegion, g_ctx)(g_ctx, (ID3D11Resource *)b->cpu[k], 0, 0, 0, 0, (ID3D11Resource *)from, 0, &box);
    b->frame[k] = g_frame; b->n[k] = (unsigned)n;
}
static void mo_back_read(MoBack *b) {
    for (int k = 0; k < MO_LAG; k++) {
        D3D11_MAPPED_SUBRESOURCE m;
        if (!b->n[k] || g_frame - b->frame[k] < 2 ||
            FAILED(ORIG(Map, g_ctx)(g_ctx, (ID3D11Resource *)b->cpu[k], 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m))) continue;
        for (unsigned i = 0; i < b->n[k]; i++) {
            const char *e = (const char *)m.pData + i * b->each;
            unsigned found; float px;
            memcpy(&px, e + b->each - 4, 4);
            if (b == &g_mo_back_sway) { memcpy(&found, e, 4); if (found & 1) g_mo_sway[b->who[k][i].family] = g_frame + 240; }
            mo_measured(b->who[k][i].id, px);
        }
        ORIG(Unmap, g_ctx)(g_ctx, (ID3D11Resource *)b->cpu[k], 0);
        b->n[k] = 0;
    }
}
static void mo_compute(ID3D11ComputeShader *cs, UINT first, ID3D11ShaderResourceView *const *in, ID3D11UnorderedAccessView *out, int groups) {   // three inputs from slot first on; the game's state stays
    static const UINT zero[4] = {0};
    ID3D11DeviceContext *c = g_ctx;
    ID3D11ComputeShader *cs0 = NULL; ID3D11ShaderResourceView *in0[3] = {0}, *none[3] = {0}; ID3D11UnorderedAccessView *out0 = NULL; ID3D11Buffer *cb0 = NULL;
    ID3D11DeviceContext_CSGetShader(c, &cs0, NULL, NULL);
    ID3D11DeviceContext_CSGetShaderResources(c, first, 3, in0);
    ID3D11DeviceContext_CSGetUnorderedAccessViews(c, 0, 1, &out0);
    ID3D11DeviceContext_CSGetConstantBuffers(c, 0, 1, &cb0);
    ID3D11DeviceContext_ClearUnorderedAccessViewUint(c, out, zero);
    ID3D11DeviceContext_CSSetShader(c, cs, NULL, 0);
    ID3D11DeviceContext_CSSetConstantBuffers(c, 0, 1, &g_mo_pass_cb);
    ID3D11DeviceContext_CSSetShaderResources(c, first, 3, in);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(c, 0, 1, &out, NULL);
    ID3D11DeviceContext_Dispatch(c, (UINT)groups, 1, 1);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(c, 0, 1, &out0, NULL);
    ID3D11DeviceContext_CSSetShaderResources(c, first, 3, none);
    ID3D11DeviceContext_CSSetShaderResources(c, first, 3, in0);
    ID3D11DeviceContext_CSSetConstantBuffers(c, 0, 1, &cb0);
    ID3D11DeviceContext_CSSetShader(c, cs0, NULL, 0);
    if (cs0) ID3D11ComputeShader_Release(cs0);
    for (int i = 0; i < 3; i++) if (in0[i]) ID3D11ShaderResourceView_Release(in0[i]);
    if (out0) ID3D11UnorderedAccessView_Release(out0);
    if (cb0) ID3D11Buffer_Release(cb0);
}
// Paired with something over 20 cm away, but another thing of its kind is at that place now: that one's, not this one's (Arma
// leaves a thing out of a frame now and then). The camera's motion this time, and a new start.
static void mo_taken(void) {
    MoThing *all = g_mo_thing[g_mo_me];
    for (int i = 0; i < g_mo_nseg; i++) {
        MoThing *o = g_mo_side[i].o;
        if (g_mo_seg[i].locked || o->moved * o->moved < MO_NEAR) continue;
        for (int k = g_mo_head[g_mo_me][(unsigned)(o->key >> 32) & (MO_BUCKETS - 1)]; k >= 0; k = all[k].next) {
            if (&all[k] == o || all[k].key != o->key || mo_dist2(all[k].at, g_mo_side[i].p->at) >= MO_NEAR) continue;
            o->id = ++g_mo_ids;
            g_mo_seg[i].n = 0; g_mo_seg[i].skip = 1;
            g_mo_why[MW_TAKEN]++;
            break;
        }
    }
}
static void mo_upload(ID3D11Buffer *b, const void *data, size_t bytes) {
    D3D11_BOX box = {0, 0, 0, (UINT)bytes, 1, 1};
    ORIG(UpdateSubresource, g_ctx)(g_ctx, (ID3D11Resource *)b, 0, &box, data, 0, 0);
}
static void mo_paint(ID3D11ShaderResourceView *depth) {
    ID3D11DeviceContext *c = g_ctx;
    struct {
        ID3D11RenderTargetView *rt[8]; ID3D11DepthStencilView *dsv; ID3D11BlendState *bs; FLOAT factor[4]; UINT mask, ref, nvp, stride, at; D3D11_VIEWPORT vp[16];
        ID3D11RasterizerState *rs; ID3D11DepthStencilState *ds; ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11GeometryShader *gs; ID3D11HullShader *hs; ID3D11DomainShader *dom;
        ID3D11InputLayout *il; D3D11_PRIMITIVE_TOPOLOGY topo; ID3D11Buffer *vb, *vcb, *pcb; ID3D11ShaderResourceView *vsrv[4], *psrv[6];
    } was = {.nvp = 16};
    ID3D11DeviceContext_OMGetRenderTargets(c, 8, was.rt, &was.dsv);
    ID3D11DeviceContext_OMGetBlendState(c, &was.bs, was.factor, &was.mask);
    ID3D11DeviceContext_OMGetDepthStencilState(c, &was.ds, &was.ref);
    ID3D11DeviceContext_RSGetViewports(c, &was.nvp, was.vp);
    ID3D11DeviceContext_RSGetState(c, &was.rs);
    ID3D11DeviceContext_VSGetShader(c, &was.vs, NULL, NULL);
    ID3D11DeviceContext_PSGetShader(c, &was.ps, NULL, NULL);
    ID3D11DeviceContext_GSGetShader(c, &was.gs, NULL, NULL);
    ID3D11DeviceContext_HSGetShader(c, &was.hs, NULL, NULL);
    ID3D11DeviceContext_DSGetShader(c, &was.dom, NULL, NULL);
    ID3D11DeviceContext_IAGetInputLayout(c, &was.il);
    ID3D11DeviceContext_IAGetPrimitiveTopology(c, &was.topo);
    ID3D11DeviceContext_IAGetVertexBuffers(c, 0, 1, &was.vb, &was.stride, &was.at);
    ID3D11DeviceContext_VSGetConstantBuffers(c, 0, 1, &was.vcb);
    ID3D11DeviceContext_PSGetConstantBuffers(c, 0, 1, &was.pcb);
    ID3D11DeviceContext_VSGetShaderResources(c, 0, 4, was.vsrv);
    ID3D11DeviceContext_PSGetShaderResources(c, 0, 6, was.psrv);

    static const UINT four = 4, zero = 0;
    ID3D11ShaderResourceView *in[6] = {g_mo_segs_srv, g_mo_so_srv[g_mo_me], g_mo_so_srv[!g_mo_me], g_mo_swayed_srv, depth, wp_gun()};
    ID3D11ShaderResourceView *pin[6] = {in[0], NULL, NULL, NULL, in[4], in[5]};
    ORIG(OMSetRenderTargetsAndUnorderedAccessViews, c)(c, 1, &g_mo_pass_rt, NULL, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, 0, NULL, NULL);
    ID3D11DeviceContext_OMSetBlendState(c, g_mo_pass_bs, NULL, 0xFFFFFFFF);
    ID3D11DeviceContext_OMSetDepthStencilState(c, g_mo_pass_ds, 0);
    ID3D11DeviceContext_RSSetState(c, g_mo_pass_rs);
    ORIG(VSSetShader, c)(c, g_mo_pass_vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(c, g_mo_pass_ps, NULL, 0);
    ID3D11DeviceContext_GSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_HSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_IASetInputLayout(c, g_mo_pass_il);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetVertexBuffers(c, 0, 1, &g_mo_index, &four, &zero);
    ORIG(VSSetConstantBuffers, c)(c, 0, 1, &g_mo_pass_cb);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &g_mo_pass_cb);
    ID3D11DeviceContext_VSSetShaderResources(c, 0, 4, in);
    ORIG(PSSetShaderResources, c)(c, 0, 6, pin);
    const D3D11_VIEWPORT *vp = NULL;
    for (int locked = 0; locked < 2; locked++)   // the weapon last, over the world
        for (int i = 0; i < g_mo_nseg; i++) {
            if (!g_mo_seg[i].n || (g_mo_seg[i].locked != 0) != locked) continue;
            if (!vp || memcmp(vp, &g_mo_side[i].vp, sizeof *vp)) { vp = &g_mo_side[i].vp; ORIG(RSSetViewports, c)(c, 1, vp); }
            ORIG(DrawInstanced, c)(c, g_mo_seg[i].n, 1, 0, (UINT)i);
        }

    UINT n = 8;
    while (n && !was.rt[n - 1]) n--;
    ID3D11DeviceContext_VSSetShaderResources(c, 0, 4, was.vsrv);
    ORIG(PSSetShaderResources, c)(c, 0, 6, was.psrv);
    ORIG(OMSetRenderTargetsAndUnorderedAccessViews, c)(c, n, was.rt, was.dsv, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, 0, NULL, NULL);
    ID3D11DeviceContext_OMSetBlendState(c, was.bs, was.factor, was.mask);
    ID3D11DeviceContext_OMSetDepthStencilState(c, was.ds, was.ref);
    ORIG(RSSetViewports, c)(c, was.nvp, was.vp);
    ID3D11DeviceContext_RSSetState(c, was.rs);
    ORIG(VSSetShader, c)(c, was.vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(c, was.ps, NULL, 0);
    ID3D11DeviceContext_GSSetShader(c, was.gs, NULL, 0);
    ID3D11DeviceContext_HSSetShader(c, was.hs, NULL, 0);
    ID3D11DeviceContext_DSSetShader(c, was.dom, NULL, 0);
    ID3D11DeviceContext_IASetInputLayout(c, was.il);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, was.topo);
    ID3D11DeviceContext_IASetVertexBuffers(c, 0, 1, &was.vb, &was.stride, &was.at);
    ORIG(VSSetConstantBuffers, c)(c, 0, 1, &was.vcb);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &was.pcb);
    IUnknown *held[] = {(IUnknown *)was.dsv, (IUnknown *)was.bs, (IUnknown *)was.rs, (IUnknown *)was.ds, (IUnknown *)was.vs, (IUnknown *)was.ps, (IUnknown *)was.gs, (IUnknown *)was.hs,
                        (IUnknown *)was.dom, (IUnknown *)was.il, (IUnknown *)was.vb, (IUnknown *)was.vcb, (IUnknown *)was.pcb};
    for (size_t i = 0; i < sizeof held / sizeof *held; i++) if (held[i]) IUnknown_Release(held[i]);
    for (int i = 0; i < 8; i++) if (was.rt[i]) ID3D11RenderTargetView_Release(was.rt[i]);
    for (int i = 0; i < 4; i++) if (was.vsrv[i]) ID3D11ShaderResourceView_Release(was.vsrv[i]);
    for (int i = 0; i < 6; i++) if (was.psrv[i]) ID3D11ShaderResourceView_Release(was.psrv[i]);
}
// vp in double: at Arma's distances from the map's corner a float one is off by up to half a pixel, and then nothing counts as still
static double g_cam_last[16];
static unsigned g_cam_frame = ~0u;
static void mo_camera(const double vp[16]) {
    double back[16], both[16];
    int have = g_cam_frame == g_frame - 1 && pfg_invert(vp, back);
    if (have) pfg_multiply(g_cam_last, back, both);
    for (int i = 0; i < 16; i++) g_cam_back[i] = have ? (float)both[i] : i % 5 == 0;
    memcpy(g_cam_last, vp, sizeof g_cam_last);
    g_cam_frame = g_frame;
}
static int g_wp_ok;
static void wp_apply(float jx, float jy);
static int mo_pass(ID3D11Resource *depth_, float jx, float jy) {   // pace_bridge.c calls it after the camera's vectors
    (void)depth_;
    if (g_camera_only) return 0;
    ID3D11ShaderResourceView *depth = pfg_scene_depth();
    if (g_mo_ok) {
        for (int i = 0; i < 16; i++) mo_ring_copy(&g_mo_ring[i]);
        mo_back_read(&g_mo_back_sway);
        mo_back_read(&g_mo_back_moved);
        mo_taken();
        if (g_mo_njob) {
            ID3D11ShaderResourceView *in[3] = {g_mo_jobs_srv, g_mo_rec_srv[g_mo_me], g_mo_rec_srv[!g_mo_me]};
            mo_upload(g_mo_jobs, g_mo_job, (size_t)g_mo_njob * sizeof *g_mo_job);
            mo_compute(g_mo_sway_cs, 6, in, g_mo_swayed_uav, g_mo_njob);
            memcpy(g_mo_back_sway.who[g_frame % MO_LAG], g_mo_job_who, (size_t)g_mo_njob * sizeof *g_mo_job_who);
            mo_back_send(&g_mo_back_sway, g_mo_swayed, g_mo_njob);
        }
    }
    if (g_wp_ok) wp_apply(jx, jy);
    if (!g_mo_ok || !g_mo_nseg || !depth) return 0;
    float k[20] = {0}, from;
    memcpy(k, g_cam_back, sizeof g_cam_back);
    k[16] = (float)g_render_w; k[17] = (float)g_render_h; k[18] = wp_gun() != NULL;
    pfg_depth_range(&from, &k[19]);
    ORIG(UpdateSubresource, g_ctx)(g_ctx, (ID3D11Resource *)g_mo_pass_cb, 0, NULL, k, 0, 0);
    mo_upload(g_mo_segs, g_mo_seg, (size_t)g_mo_nseg * sizeof *g_mo_seg);
    mo_paint(depth);
    if (g_mo_measure_ok) {
        ID3D11ShaderResourceView *in[3] = {g_mo_segs_srv, g_mo_so_srv[g_mo_me], g_mo_so_srv[!g_mo_me]};
        mo_compute(g_mo_measure_cs, 0, in, g_mo_moved_uav, g_mo_nseg);
        for (int i = 0; i < g_mo_nseg; i++) g_mo_back_moved.who[g_frame % MO_LAG][i].id = g_mo_seg[i].skip ? 0 : g_mo_side[i].o->id;
        mo_back_send(&g_mo_back_moved, g_mo_moved, g_mo_nseg);
    }
    return 0;
}

// ---- Between two frames
static void mo_steer(void) {   // toward the budget: over it, the smallest things and the plants drawn last keep the camera's motion
    static float avg;
    if (g_mo_timing) { g_mo_ms += (g_mo_cpu - g_mo_ms) / (g_mo_ms > 0 ? 8 : 1); g_mo_cpu = 0; }
    g_mo_timing = g_frame % 64 == 0 && !g_mo_off;
    g_mo_shown = (unsigned)g_mo_nseg;
    if (g_mo_nseg) avg += ((float)g_mo_nseg - avg) / 20;
    if (g_frame % 16 || !g_mo_nseg) return;
    float full = avg / (float)g_mo_budget;
    if (full > 1) { g_mo_small_px = fminf(g_mo_small_px * 1.06f, g_mo_min_px * 2); g_mo_share = fmaxf(g_mo_share * 0.93f, 0.02f); }
    else if (full < 0.7f) { g_mo_small_px = fmaxf(g_mo_small_px / 1.03f, g_mo_min_px); g_mo_share = fminf(g_mo_share * 1.03f, 0.5f); }
    if (g_frame % 4096 == 1024) {
        char n[500] = ""; int at = 0;
        for (int i = 0; i < MN_N && at < (int)sizeof n; i++) { at += snprintf(n + at, sizeof n - (size_t)at, "; %s %u (%u k)", MN_NAME[i], g_mn[i], g_mn_idx[i]); g_mn[i] = g_mn_idx[i] = 0; }
        g_log("camera nudge: draws since the last line (thousands of indices)%s", n);
    }
    if (g_frame % 4096) return;
    char t[600] = ""; int len = 0;
    for (int i = 0; i < MW_N && len < (int)sizeof t; i++) if (g_mo_why[i]) len += snprintf(t + len, sizeof t - (size_t)len, "; %s %.1f", MW_WHY[i], g_mo_why[i] / 4096.0);
    memset(g_mo_why, 0, sizeof g_mo_why);
    g_log("object motion: %.0f things a frame (aim %d), smallest %.1f px, plants' share %.0f %%, %.2f ms of the render thread; places kept %u, made twice %u; draws a frame%s", avg, g_mo_budget,
          g_mo_small_px, g_mo_share * 100, g_mo_ms, g_mo_kept, g_mo_twice, t);
}
static void mo_frame(void) {
    static UINT w, h;
    if (g_mo_ok) {
        mo_steer();
        for (int i = 0; i < 16; i++) { mo_ring_copy(&g_mo_ring[i]); g_mo_ring[i].here = 0; }   // a frame without a motion pass still is the next one's past
        if (g_mo_bones_was) { ID3D11DeviceContext_CopyResource(g_ctx, (ID3D11Resource *)g_mo_bones_was, g_mo_bones); g_mo_bones_ready = 1; }
    }
    mo_const_turn();   // the culling reads them too
    int me = g_mo_me;
    if (w != g_render_w || h != g_render_h) memset(g_mo_head[!me], 0xFF, sizeof g_mo_head[0]);   // another render size: last frame's pixels are not these
    w = g_render_w; h = g_render_h;
    memcpy(g_mo_free, g_mo_head[!me], sizeof g_mo_free);
    memset(g_mo_head[me], 0xFF, sizeof g_mo_head[0]);
    g_mo_was_used = g_mo_used;
    g_mo_n[me] = g_mo_nseg = g_mo_njob = 0;
    g_mo_used = g_mo_used_inst = g_mo_rec_used = 0;
}

// ---- Set up, once
static ID3DBlob *mo_compile(const char *hlsl, const char *entry, const char *target) {
    typedef HRESULT(WINAPI * compile_fn)(LPCVOID, SIZE_T, LPCSTR, const void *, void *, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **);
    compile_fn compile = (compile_fn)(void *)GetProcAddress(LoadLibraryExA("d3dcompiler_47.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32), "D3DCompile");
    ID3DBlob *code = NULL, *said = NULL;
    if (compile && FAILED(compile(hlsl, strlen(hlsl), "pace", NULL, NULL, entry, target, 0, 0, &code, &said))) {
        code = NULL;
        g_log("Pace: shader %s not made: %.300s", entry, said ? (const char *)ID3D10Blob_GetBufferPointer(said) : "?");
    }
    if (said) ID3D10Blob_Release(said);
    return code;
}
enum { MB_CONSTANT, MB_STREAM, MB_RECORDS, MB_LIST, MB_RESULT, MB_CPU };
static ID3D11Buffer *mo_buffer(int kind, UINT bytes, UINT stride, ID3D11ShaderResourceView **srv, ID3D11UnorderedAccessView **uav) {
    static const UINT BIND[] = {D3D11_BIND_CONSTANT_BUFFER, D3D11_BIND_STREAM_OUTPUT | D3D11_BIND_SHADER_RESOURCE, D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_SHADER_RESOURCE,
                                D3D11_BIND_SHADER_RESOURCE, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE, 0};
    int raw = kind == MB_RECORDS || kind == MB_RESULT;
    ID3D11Buffer *b = NULL;
    D3D11_BUFFER_DESC d = {bytes, kind == MB_CPU ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT, BIND[kind], kind == MB_CPU ? D3D11_CPU_ACCESS_READ : 0,
                           raw ? D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS : kind == MB_LIST ? D3D11_RESOURCE_MISC_BUFFER_STRUCTURED : 0, kind == MB_LIST ? stride : 0};
    if (FAILED(ID3D11Device_CreateBuffer(g_dev, &d, NULL, &b))) return NULL;
    D3D11_SHADER_RESOURCE_VIEW_DESC s = {.Format = raw ? DXGI_FORMAT_R32_TYPELESS : kind == MB_LIST ? DXGI_FORMAT_UNKNOWN : DXGI_FORMAT_R32G32B32A32_FLOAT, .ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX,
                                         .BufferEx = {0, bytes / stride, raw ? D3D11_BUFFEREX_SRV_FLAG_RAW : 0}};
    D3D11_UNORDERED_ACCESS_VIEW_DESC u = {.Format = DXGI_FORMAT_R32_TYPELESS, .ViewDimension = D3D11_UAV_DIMENSION_BUFFER, .Buffer = {0, bytes / 4, D3D11_BUFFER_UAV_FLAG_RAW}};
    if ((!srv || SUCCEEDED(ID3D11Device_CreateShaderResourceView(g_dev, (ID3D11Resource *)b, &s, srv))) &&
        (!uav || SUCCEEDED(ID3D11Device_CreateUnorderedAccessView(g_dev, (ID3D11Resource *)b, &u, uav)))) return b;
    ID3D11Buffer_Release(b);
    return NULL;
}
static int mo_back_init(MoBack *b, UINT each) {
    b->each = each;
    for (int i = 0; i < MO_LAG; i++) if (!(b->cpu[i] = mo_buffer(MB_CPU, MO_SEGS * b->each, 4, NULL, NULL))) return 0;
    return 1;
}
static ID3D11ComputeShader *mo_cs(const char *hlsl, const char *entry) {
    ID3D11ComputeShader *cs = NULL;
    ID3DBlob *b = mo_compile(hlsl, entry, "cs_5_0");
    if (b && FAILED(ID3D11Device_CreateComputeShader(g_dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &cs))) cs = NULL;
    if (b) ID3D10Blob_Release(b);
    return cs;
}
static int mo_init(void) {
    static UINT number[MO_SEGS];   // 0, 1, 2 ...: a draw's first instance becomes the index of its MoSeg
    for (UINT i = 0; i < MO_SEGS; i++) number[i] = i;
    D3D11_BUFFER_DESC nd = {sizeof number, D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0};
    D3D11_SUBRESOURCE_DATA ni = {number, 0, 0};
    D3D11_INPUT_ELEMENT_DESC e = {"SEG", 0, DXGI_FORMAT_R32_UINT, 0, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1};
    D3D11_RASTERIZER_DESC rd = {.FillMode = D3D11_FILL_SOLID, .CullMode = D3D11_CULL_NONE};
    D3D11_DEPTH_STENCIL_DESC dd = {0};
    D3D11_BLEND_DESC bd = {.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN};
    ID3D11Texture2D *mv = pfg_motion_texture();
    ID3DBlob *v = mo_compile(MO_HLSL, "vs", "vs_5_0"), *p = mo_compile(MO_HLSL, "ps", "ps_5_0");
    memset(g_mo_head, 0xFF, sizeof g_mo_head);
    memset(g_mo_free, 0xFF, sizeof g_mo_free);
    g_mo_ok = mv && v && p &&
              SUCCEEDED(ID3D11Device_CreateVertexShader(g_dev, ID3D10Blob_GetBufferPointer(v), ID3D10Blob_GetBufferSize(v), NULL, &g_mo_pass_vs)) &&
              SUCCEEDED(ID3D11Device_CreatePixelShader(g_dev, ID3D10Blob_GetBufferPointer(p), ID3D10Blob_GetBufferSize(p), NULL, &g_mo_pass_ps)) &&
              SUCCEEDED(ID3D11Device_CreateInputLayout(g_dev, &e, 1, ID3D10Blob_GetBufferPointer(v), ID3D10Blob_GetBufferSize(v), &g_mo_pass_il)) &&
              SUCCEEDED(ID3D11Device_CreateRasterizerState(g_dev, &rd, &g_mo_pass_rs)) && SUCCEEDED(ID3D11Device_CreateDepthStencilState(g_dev, &dd, &g_mo_pass_ds)) &&
              SUCCEEDED(ID3D11Device_CreateBlendState(g_dev, &bd, &g_mo_pass_bs)) && SUCCEEDED(ID3D11Device_CreateRenderTargetView(g_dev, (ID3D11Resource *)mv, NULL, &g_mo_pass_rt)) &&
              SUCCEEDED(ID3D11Device_CreateBuffer(g_dev, &nd, &ni, &g_mo_index)) &&
              (g_mo_cb[0] = mo_buffer(MB_CONSTANT, 112, 16, NULL, NULL)) && (g_mo_cb[1] = mo_buffer(MB_CONSTANT, 240, 16, NULL, NULL)) &&
              (g_mo_pass_cb = mo_buffer(MB_CONSTANT, 80, 16, NULL, NULL)) && (g_mo_segs = mo_buffer(MB_LIST, sizeof g_mo_seg, sizeof(MoSeg), &g_mo_segs_srv, NULL));
    for (int i = 0; i < 2 && g_mo_ok; i++)
        g_mo_ok = (g_mo_so[i] = mo_buffer(MB_STREAM, MO_SO_BYTES, 16, &g_mo_so_srv[i], NULL)) && (g_mo_rec[i] = mo_buffer(MB_RECORDS, MO_REC_BYTES, 4, &g_mo_rec_srv[i], NULL));
    if (v) ID3D10Blob_Release(v);
    if (p) ID3D10Blob_Release(p);
    g_mo_sway_ok = g_mo_ok && (g_mo_sway_cs = mo_cs(MO_HLSL, "sway")) && (g_mo_jobs = mo_buffer(MB_LIST, sizeof g_mo_job, sizeof(MoJob), &g_mo_jobs_srv, NULL)) &&
                   (g_mo_swayed = mo_buffer(MB_RESULT, MO_SEGS * 8, 4, &g_mo_swayed_srv, &g_mo_swayed_uav)) && mo_back_init(&g_mo_back_sway, 8);
    g_mo_measure_ok = g_mo_ok && (g_mo_measure_cs = mo_cs(MO_HLSL, "measure")) && (g_mo_moved = mo_buffer(MB_RESULT, MO_SEGS * 4, 4, NULL, &g_mo_moved_uav)) && mo_back_init(&g_mo_back_moved, 4);
    g_log("object motion (people, vehicles, plants, the weapon): %s%s%s", g_mo_ok ? "on" : "NOT available", g_mo_ok && !g_mo_sway_ok ? ", plants NOT followed" : "",
          g_mo_ok && !g_mo_measure_ok ? ", still things NOT left out" : "");
    return g_mo_ok;
}
