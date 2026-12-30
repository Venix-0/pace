// ---- Building cull (included by pace_core.c). Rendering only: a big static mesh that this frame's own depth buffer
// already covers completely is not drawn.
//
// The rule: what an earlier frame showed never hides anything. It only picks which objects are worth a test. The test is
// made in the frame it is used in, right before the object's draw, with this frame's camera and jitter: the object's
// bounding box is rasterized (no colour, no depth write) against the depth the game has drawn so far, inside an
// occlusion predicate, and the game's draw is issued under that predicate. The GPU skips the draw only when not one sample
// of the box passed - the object, all inside its box, cannot have passed either. No readback, no latency, no history to
// go stale: a camera cut, a door opening or a vehicle driving off is in the depth buffer the test reads.
//
// What it replaces (the version before): results were tied to "the n-th draw of the frame", so one object entering or
// leaving the view shifted every result onto another object; a result hid its draw for 16 frames whatever the camera did;
// it ran in the shadow passes with the main view's matrices; and it only looked at objects whose origin is behind the
// camera - the long building you stand next to.
//
// Boxes: Arma's meshes are packed and its shaders unpack them, so a box is measured from the game's own vertex shader: one
// draw streamed out, read back a few frames later, the positions taken back to object space. Only for shaders whose position
// is made of nothing but the vertex data and the object's own matrices (cu_position reads their code: no wind, no height
// textures, no bones), and three measurements from different views must agree. Then the first
// verdicts on a mesh are only checked, not used: the object is drawn inside a real occlusion query, and a mesh whose
// box said hidden while its draw had visible samples is never culled again. One verdict in 32 stays such a check for good.
//
// Anything uncertain is drawn: the box touches the near plane, the depth / stencil / rasterizer state is not the plain
// kind, the shader's position depends on something else or it writes depth, a buffer the CPU can rewrite, constants not seen, ...
enum { CU_OFF, CU_ON, CU_VERIFY, CU_SHOW };   // Verify: every verdict checked, nothing skipped; Show: the cull runs, its boxes drawn
static int g_cull = CU_ON;
static const char *const CULL_WORD[4] = {"off", "on", "Verify (every verdict checked, nothing skipped)", "on, its boxes shown"}, *const CULL_KEY[4] = {"nobldcull", "", "bldverify", "bldshow"};
#define CU_MIN_IDX 3000      // below this a test costs about what the draw does
#define CU_MAX_IDX 60000     // a box measurement's room (vertices streamed out)
#define CU_TESTS 64          // box tests a frame at most
#define CU_PROBES 12         // of them on objects not known to be hidden
#define CU_RING (CU_TESTS * 6)
#define CU_MESH 8192
#define CU_OBJ 16384
#define CU_TRUST 3           // checked verdicts before a mesh may be skipped
#define CU_LEARN 3
#define CU_GIVE_UP 8         // wrong verdicts in a session: the whole cull goes off
enum { CR_TESTED, CR_SMALL, CR_VS, CR_CONST, CR_BUF, CR_BOX, CR_MOVING, CR_REST, CR_NEAR, CR_STATE, CR_BUDGET, CR_N };
static const char *const CR_WHY[CR_N] = {"tested", "small or huge", "shader (skinned, or its position uses more than the object's matrices)", "no current constants", "buffers the CPU rewrites",
                                         "box not measured or refused", "new or moving", "seen visible, not due", "box at the near plane", "render state", "budget"};
typedef struct { unsigned long long key; float lo[3], hi[3], o2v[12]; unsigned next, n, trust; int state; } CuMesh;   // state 0 to measure, 1 measuring, 2 ready, 3 refused
typedef struct { unsigned long long key; unsigned seen, since, next, streak; int hidden; } CuObj;
typedef struct { ID3D11Predicate *p; ID3D11Query *q; int mesh, obj, pending, audit; unsigned frame, idx; unsigned long long okey; float c[8][4], pos[3]; int vis; } CuTest;
static CuMesh g_cu_mesh[CU_MESH];
static CuObj g_cu_obj[CU_OBJ];
static CuTest g_cu_test[CU_RING];
static struct { ID3D11Buffer *so, *st; ID3D11Query *q; int mesh, busy; unsigned frame, n; float P[6]; double inv[16]; } g_cu_learn[3];
static ID3D11Device *g_cu_dev;
static ID3D11Buffer *g_cu_vb, *g_cu_ib;
static ID3D11VertexShader *g_cu_vs;
static ID3D11PixelShader *g_cu_ps;
static ID3D11Buffer *g_cu_col;
static ID3D11InputLayout *g_cu_il;
static ID3D11RasterizerState *g_cu_rs, *g_cu_rs_wire;
static ID3D11DepthStencilState *g_cu_dss, *g_cu_dss_off;
static ID3D11BlendState *g_cu_bs;   // no colour written: said outright, not left to the missing pixel shader (wined3d paints the box without it)
static int g_cu_pred;   // the self-test's answer: 1 predicated draws work, -1 they do not, 0 not known yet
static int g_cu_ok, g_cu_dead, g_cu_gameq;   // made; given up; the game's own occlusion queries open now
static unsigned g_cu_ring, g_cu_vbat, g_cu_tests, g_cu_probes, g_cu_learned_now;
static int g_cu_act; static CuTest *g_cu_t;   // for the draw being hooked: 1 under the predicate, 2 checked by a query
static unsigned g_cu_why[CR_N], g_cu_skips, g_cu_skipidx, g_cu_hid, g_cu_vis, g_cu_audits, g_cu_false, g_cu_shown, g_cu_frames;
static UINT64 g_cu_total_skips, g_cu_total_audits;
static double g_cu_ms;
// {6b0f3a52-...}: the buffer's identity, kept in the buffer itself - a new buffer at a freed one's address has none
static const GUID CU_TAG = {0x6b0f3a52, 0x1f0d, 0x4c55, {0x9a, 0x3e, 0x52, 0x71, 0xc0, 0x4d, 0x18, 0xe6}};
static unsigned g_cu_tag;

// a shader's tokens: 1 it reads resources, 2 it writes depth, 4 it has unordered access views, 8 unreadable
static int cu_scan(const void *bc, SIZE_T len) {
    const unsigned *w = bc;
    if (len < 36 || w[0] != 0x43425844u /* DXBC */ || w[7] > 64) return 8;
    for (unsigned i = 0; i < w[7]; i++) {
        SIZE_T at = 8 + i;
        if (at * 4 + 4 > len || w[at] + 16 > len || w[at] & 3) return 8;
        const unsigned *ch = (const unsigned *)((const char *)bc + w[at]);
        if (ch[0] != 0x58454853u /* SHEX */ && ch[0] != 0x52444853u /* SHDR */) continue;
        const unsigned *t = ch + 2, n = ch[3];
        if (n < 2 || (SIZE_T)n * 4 > len - w[at] - 8) return 8;
        int r = 0;
        for (unsigned k = 2; k < n;) {
            unsigned op = t[k] & 0x7FF, l = op == 0x35 ? (k + 1 < n ? t[k + 1] : 0) : t[k] >> 24 & 0x7F;
            if (!l || l > n - k) return 8;
            if (op == 0x58 || op == 0xA1 || op == 0xA2) r |= 1;
            if (op >= 0x9C && op <= 0x9E) r |= 4;
            if (op == 0x65 && l > 1) { unsigned ty = t[k + 1] >> 12 & 0xFF; if (ty == 12 || ty == 38 || ty == 39) r |= 2; }   // dcl_output oDepth, oDepthGE, oDepthLE
            k += l;
        }
        return r;
    }
    return 8;
}
// What a vertex shader's position is made of. Measuring a mesh a few times cannot tell a wall from a tree on a calm day; the
// shader can: its instructions are walked from the last to the first, keeping what the position still needs (per register
// component). Allowed: vertex data, numbers, the projection and the object matrices (cb2 / cb4); which rows of those two is
// reported. A texture, any other constant buffer (wind, time), indexed registers, anything not understood: 0, never culled.
typedef struct { unsigned type, reg, row, comp, words; int rel; } CuOp;   // comp: components read or written
static int cu_operand(const unsigned *t, unsigned n, CuOp *o, unsigned char live[4096], unsigned mark) {   // 0: not understood. mark: registers in relative indices are needed too
    memset(o, 0, sizeof *o);
    if (!n) return 0;
    unsigned k = 1, w = t[0], nc = w & 3, dim = w >> 20 & 3;
    for (unsigned e = w; e >> 31;) { if (k >= n) return 0; e = t[k++]; }
    o->type = w >> 12 & 0xFF;
    if (nc == 1) o->comp = 1;
    else if (nc == 2) {
        unsigned mode = w >> 2 & 3;
        if (mode == 0) o->comp = w >> 4 & 15;
        else if (mode == 1) for (int i = 0; i < 4; i++) o->comp |= 1u << (w >> (4 + 2 * i) & 3);
        else if (mode == 2) o->comp = 1u << (w >> 4 & 3);
        else return 0;
    } else if (nc == 3) return 0;
    if (o->type == 4) { k += nc == 2 ? 4 : 1; o->words = k; return k <= n; }
    if (o->type == 5) return 0;   // doubles
    for (unsigned d = 0; d < dim; d++) {
        unsigned rep = w >> (22 + 3 * d) & 7, v = 0;
        if (rep == 0 || rep == 3) { if (k >= n) return 0; v = t[k++]; } else if (rep != 2) return 0;
        if (rep >= 2) {
            CuOp in;
            if (k >= n || !cu_operand(t + k, n - k, &in, live, 0) || in.rel) return 0;
            if (mark && in.type == 0 && in.reg < 4096) live[in.reg] |= (unsigned char)in.comp;
            else if (mark && in.type != 1) return 0;
            k += in.words; o->rel = 1;
        }
        if (d == 0) o->reg = v; else if (d == 1) o->row = v; else return 0;
    }
    o->words = k;
    return k <= n;
}
static const char *const CU_WHY_POS[8] = {"not understood", "constant buffer", "constants picked by a number, buffer", "texture or buffer in slot", "too many loops", "not placed by the object's rows", "another row of buffer", "other kind of register"};
static int cu_fail(int what, unsigned n) { g_cu_fail = what << 8 | (int)min(n, 255u); return 0; }
static int cu_position(const void *bc, SIZE_T len, unsigned *rows2, unsigned *rows4) {   // 1: only from allowed things
    g_cu_fail = 0;
    const unsigned *w = bc, *t = NULL;
    unsigned n = 0, pos = ~0u, ni = 0, flow = 0;
    *rows2 = *rows4 = 0;
    if (cu_scan(bc, len) & 12) return 0;   // unreadable, or with side effects
    for (unsigned i = 0; i < w[7]; i++) { const unsigned *ch = (const unsigned *)((const char *)bc + w[8 + i]); if (ch[0] == 0x58454853u || ch[0] == 0x52444853u) { t = ch + 2; n = ch[3]; break; } }
    if (!t || t[0] >> 16 != 1) return 0;   // a vertex shader
    unsigned *at = malloc((SIZE_T)n * sizeof *at);
    unsigned char *live = calloc(4096, 1);
    int ok = at && live, again = 1;
    for (unsigned k = 2; ok && k < n;) {
        unsigned op = t[k] & 0x7FF, l = op == 0x35 ? t[k + 1] : t[k] >> 24 & 0x7F;
        if (op == 0x67 && l >= 4 && (t[k + l - 1] & 0xFFFF) == 1) pos = t[k + 2];   // dcl_output_siv o#, position
        int decl = op == 0x35 || (op >= 0x58 && op <= 0x6A) || (op >= 0x8F && op <= 0xA2);
        if (!decl) {
            at[ni++] = k;
            flow |= op == 2 || op == 3 || op == 4 || op == 5 || op == 6 || op == 7 || op == 8 || op == 10 || op == 0x12 || op == 0x15 || op == 0x16 || op == 0x1F || op == 0x2C || op == 0x30 || op == 0x3F || op == 0x4C;
        }
        k += l;
    }
    if (pos == ~0u) ok = 0;
    for (int round = 0; ok && again && round < 64; round++) {   // straight code: once. With branches or loops: nothing is ever taken as overwritten, until no more is needed
        again = 0;
        for (unsigned q = ni; ok && q-- > 0;) {
            unsigned k = at[q], op = t[k] & 0x7FF, l = t[k] >> 24 & 0x7F, h = 1;
            for (unsigned e = t[k]; e >> 31 && h < l;) e = t[k + h++];
            CuOp o[8]; unsigned no = 0, need = 0, at0[8];
            for (unsigned x = h; x < l && ok; ) { if (no == 8 || !cu_operand(t + k + x, l - x, &o[no], live, 0)) { ok = 0; break; } at0[no] = x; x += o[no++].words; }
            if (!ok) break;
            // which operands are written: none for tests and jumps, the first two for four known ones, the first for the rest up to
            // shader model 4; newer instructions: every one taken as written and read
            int test = op == 3 || op == 5 || op == 6 || op == 8 || op == 0x0D || op == 0x1F || op == 0x3F || op == 0x4C, all = op >= 0x6B;
            unsigned nd = test ? 0 : all ? no : op == 0x26 || op == 0x4D || op == 0x4E || op == 0x51 ? 2 : 1;
            if (nd > no) nd = no;
            for (unsigned d = 0; d < nd; d++) {
                if (o[d].type == 2 && (o[d].rel || (o[d].reg == pos))) need = 1;
                if (o[d].type == 0 && (o[d].reg >= 4096 || live[o[d].reg] & o[d].comp)) need = 1;
            }
            if (test && op != 0x0D && flow) need = 1;   // it decides what is run
            if (!need) continue;
            unsigned char before[4096];
            if (flow || all) memcpy(before, live, sizeof before);
            if (!flow && !all) for (unsigned d = 0; d < nd; d++) if (o[d].type == 0) live[o[d].reg] &= (unsigned char)~o[d].comp;
            for (unsigned d = all ? 0 : nd; d < no && ok; d++) {
                CuOp re;
                if (!cu_operand(t + k + at0[d], l - at0[d], &re, live, 1)) { ok = 0; break; }
                switch (o[d].type) {
                case 0: if (o[d].reg >= 4096) ok = 0; else live[o[d].reg] |= (unsigned char)o[d].comp; break;
                case 1: case 4: case 9: case 13: break;   // vertex data, numbers, the shader's own table, null
                case 2: if (!all) ok = 0; break;
                case 8: if (o[d].rel || (o[d].reg != 2 && o[d].reg != 4) || o[d].row > (o[d].reg == 2 ? 6u : 14u)) ok = cu_fail(o[d].rel ? 2 : o[d].reg != 2 && o[d].reg != 4 ? 1 : 6, o[d].reg); else if (o[d].reg == 2) *rows2 |= 1u << o[d].row; else *rows4 |= 1u << o[d].row; break;
                default: ok = o[d].type == 7 ? cu_fail(3, o[d].reg) : cu_fail(7, o[d].type);   // a texture, an indexed register, ...
                }
            }
            if (flow || all) again |= flow && memcmp(before, live, sizeof before) != 0;
        }
        if (!flow) break;
        if (again && round == 63) ok = cu_fail(4, 0);
    }
    // it must be placed by the object-to-view rows and the projection, else a box taken through them means nothing
    if (ok && ((*rows4 & 0x70) != 0x70 || !(*rows2 & 0xF))) ok = cu_fail(5, 0);
    free(at); free(live);
    return ok;
}
// the pixel shaders that may be culled under (no depth of their own, no side effects), by address; made on loader threads too
static struct { const void *volatile ps; volatile LONG bad; } g_cu_pss[16384];
static void cu_ps_add(const void *ps, const void *bc, SIZE_T len) {
    LONG bad = (cu_scan(bc, len) & 14) != 0;
    for (unsigned h = (unsigned)((UINT_PTR)ps >> 4) * 2654435761u >> 18, k = 0; k < 64; h = (h + 1) & 16383, k++)
        if (g_cu_pss[h].ps == ps) { InterlockedExchange(&g_cu_pss[h].bad, bad); return; }
        else if (!g_cu_pss[h].ps) {
            InterlockedExchange(&g_cu_pss[h].bad, 1);
            const void *was = InterlockedCompareExchangePointer((void *volatile *)&g_cu_pss[h].ps, (void *)ps, NULL);
            if (!was || was == ps) { InterlockedExchange(&g_cu_pss[h].bad, bad); return; }
        }
}
static int cu_ps_fine(const void *ps) {
    if (!ps) return 1;   // depth only
    for (unsigned h = (unsigned)((UINT_PTR)ps >> 4) * 2654435761u >> 18, k = 0; k < 64 && g_cu_pss[h].ps; h = (h + 1) & 16383, k++)
        if (g_cu_pss[h].ps == ps) return !g_cu_pss[h].bad;
    return 0;
}
static HRESULT STDMETHODCALLTYPE on_make_ps(ID3D11Device *d, const void *bc, SIZE_T len, ID3D11ClassLinkage *cl, ID3D11PixelShader **out) {
    HRESULT hr = d3d_make_ps(d, bc, len, cl, out);
    if (SUCCEEDED(hr) && out && *out && bc) cu_ps_add(*out, bc, len);
    return hr;
}
// a vertex / index buffer's identity (0: not one whose bytes can be relied on)
static unsigned cu_buf(ID3D11Buffer *b) {
    unsigned tag[2] = {0}; UINT n = sizeof tag;
    if (!b) return 0;
    if (SUCCEEDED(ID3D11Buffer_GetPrivateData(b, &CU_TAG, &n, tag)) && n == sizeof tag) return tag[1] ? 0 : tag[0];
    D3D11_BUFFER_DESC d;
    ID3D11Buffer_GetDesc(b, &d);
    tag[0] = ++g_cu_tag;
    tag[1] = (d.Usage != D3D11_USAGE_IMMUTABLE && d.Usage != D3D11_USAGE_DEFAULT) || (d.BindFlags & (D3D11_BIND_STREAM_OUTPUT | D3D11_BIND_UNORDERED_ACCESS)) ||
             (d.MiscFlags & (D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX));
    if (FAILED(ID3D11Buffer_SetPrivateData(b, &CU_TAG, sizeof tag, tag))) return 0;
    return tag[1] ? 0 : tag[0];
}
static void cu_written(ID3D11Resource *r) {   // new bytes in a buffer (UpdateSubresource, a copy): from now on another mesh
    unsigned tag[2]; UINT n = sizeof tag;
    if (!r || (const void *)r == g_mo_b2 || (const void *)r == g_mo_b4) return;
    if (FAILED(ID3D11Resource_GetPrivateData(r, &CU_TAG, &n, tag)) || n != sizeof tag) return;
    tag[0] = ++g_cu_tag;
    ID3D11Resource_SetPrivateData(r, &CU_TAG, sizeof tag, tag);
}
static unsigned long long cu_mix(unsigned long long h, unsigned long long v) { h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2); h *= 0xFF51AFD7ED558CCDull; return h ^ h >> 32; }
static void cu_release(void) {
#define CU_REL(x) do { if (x) IUnknown_Release((IUnknown *)(x)); (x) = NULL; } while (0)
    for (int i = 0; i < CU_RING; i++) { CU_REL(g_cu_test[i].p); CU_REL(g_cu_test[i].q); }
    for (int i = 0; i < 3; i++) { CU_REL(g_cu_learn[i].so); CU_REL(g_cu_learn[i].st); CU_REL(g_cu_learn[i].q); }
    memset(g_cu_test, 0, sizeof g_cu_test); memset(g_cu_learn, 0, sizeof g_cu_learn);
    memset(g_cu_mesh, 0, sizeof g_cu_mesh); memset(g_cu_obj, 0, sizeof g_cu_obj);
    CU_REL(g_cu_vb); CU_REL(g_cu_ib); CU_REL(g_cu_vs); CU_REL(g_cu_ps); CU_REL(g_cu_col); CU_REL(g_cu_il); CU_REL(g_cu_rs); CU_REL(g_cu_rs_wire); CU_REL(g_cu_dss); CU_REL(g_cu_dss_off); CU_REL(g_cu_bs);
    g_cu_t = NULL; g_cu_act = 0;
}
static int cu_init(void) {   // once per device
    if (g_cu_dev == g_dev) return g_cu_ok;
    cu_release();
    g_cu_dev = g_dev; g_cu_ok = 0;
    static const char hlsl[] = "float4 vs(float4 p : POSITION) : SV_Position { return p; }\ncbuffer C : register(b0) { float4 col; };\nfloat4 ps() : SV_Target { return col; }\n";
    typedef HRESULT(WINAPI * d3dcompile_fn)(LPCVOID, SIZE_T, LPCSTR, const void *, void *, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **);
    d3dcompile_fn comp = (d3dcompile_fn)(void *)GetProcAddress(LoadLibraryExA("d3dcompiler_47.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32), "D3DCompile");
    ID3DBlob *vb = NULL, *pb = NULL;
    static const unsigned short ix[36] = {0,1,2, 1,3,2, 4,6,5, 5,6,7, 0,4,1, 1,4,5, 2,3,6, 3,7,6, 0,2,4, 2,6,4, 1,5,3, 3,5,7};
    D3D11_INPUT_ELEMENT_DESC ie = {"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};
    D3D11_BUFFER_DESC vd = {CU_RING * 128, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0}, id = {sizeof ix, D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0, 0, 0};
    D3D11_BUFFER_DESC cd = {16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    D3D11_SUBRESOURCE_DATA sd = {ix, 0, 0};
    // both faces (the camera may be inside), a hair toward the camera: equal depths count as visible
    D3D11_RASTERIZER_DESC rd = {D3D11_FILL_SOLID, D3D11_CULL_NONE, FALSE, -16, 0, -1.0f, TRUE, FALSE, TRUE, FALSE}, rw = {D3D11_FILL_WIREFRAME, D3D11_CULL_NONE, FALSE, 0, 0, 0, TRUE, FALSE, FALSE, FALSE};
    D3D11_DEPTH_STENCIL_DESC dd = {0}, dn = {0};
    D3D11_BLEND_DESC bd = {0};   // write mask 0 on every target
    dd.DepthEnable = TRUE; dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO; dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    dn.DepthFunc = D3D11_COMPARISON_ALWAYS;
    g_cu_ok = comp && SUCCEEDED(comp(hlsl, sizeof hlsl - 1, "cull", NULL, NULL, "vs", "vs_5_0", 0, 0, &vb, NULL)) && SUCCEEDED(comp(hlsl, sizeof hlsl - 1, "cull", NULL, NULL, "ps", "ps_5_0", 0, 0, &pb, NULL)) &&
              SUCCEEDED(ID3D11Device_CreateVertexShader(g_dev, ID3D10Blob_GetBufferPointer(vb), ID3D10Blob_GetBufferSize(vb), NULL, &g_cu_vs)) &&
              SUCCEEDED(ID3D11Device_CreatePixelShader(g_dev, ID3D10Blob_GetBufferPointer(pb), ID3D10Blob_GetBufferSize(pb), NULL, &g_cu_ps)) &&
              SUCCEEDED(ID3D11Device_CreateInputLayout(g_dev, &ie, 1, ID3D10Blob_GetBufferPointer(vb), ID3D10Blob_GetBufferSize(vb), &g_cu_il)) &&
              SUCCEEDED(ID3D11Device_CreateBuffer(g_dev, &vd, NULL, &g_cu_vb)) && SUCCEEDED(ID3D11Device_CreateBuffer(g_dev, &id, &sd, &g_cu_ib)) &&
              SUCCEEDED(ID3D11Device_CreateBuffer(g_dev, &cd, NULL, &g_cu_col)) &&
              SUCCEEDED(ID3D11Device_CreateRasterizerState(g_dev, &rd, &g_cu_rs)) && SUCCEEDED(ID3D11Device_CreateRasterizerState(g_dev, &rw, &g_cu_rs_wire)) &&
              SUCCEEDED(ID3D11Device_CreateDepthStencilState(g_dev, &dd, &g_cu_dss)) && SUCCEEDED(ID3D11Device_CreateDepthStencilState(g_dev, &dn, &g_cu_dss_off)) &&
              SUCCEEDED(ID3D11Device_CreateBlendState(g_dev, &bd, &g_cu_bs));
    D3D11_QUERY_DESC pq = {D3D11_QUERY_OCCLUSION_PREDICATE, 0}, oq = {D3D11_QUERY_OCCLUSION, 0}, sq = {D3D11_QUERY_SO_STATISTICS, 0};
    for (int i = 0; g_cu_ok && i < CU_RING; i++) g_cu_ok = SUCCEEDED(ID3D11Device_CreatePredicate(g_dev, &pq, &g_cu_test[i].p)) && SUCCEEDED(ID3D11Device_CreateQuery(g_dev, &oq, &g_cu_test[i].q));
    D3D11_BUFFER_DESC so = {CU_MAX_IDX * 16, D3D11_USAGE_DEFAULT, D3D11_BIND_STREAM_OUTPUT, 0, 0, 0}, st = {CU_MAX_IDX * 16, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0};
    for (int i = 0; g_cu_ok && i < 3; i++) g_cu_ok = SUCCEEDED(ID3D11Device_CreateBuffer(g_dev, &so, NULL, &g_cu_learn[i].so)) && SUCCEEDED(ID3D11Device_CreateBuffer(g_dev, &st, NULL, &g_cu_learn[i].st)) && SUCCEEDED(ID3D11Device_CreateQuery(g_dev, &sq, &g_cu_learn[i].q));
    if (vb) ID3D10Blob_Release(vb);
    if (pb) ID3D10Blob_Release(pb);
    g_log("building cull: %s", g_cu_ok ? "ready (this frame's depth decides; every mesh is checked against its real draws before it may be skipped)" : "NOT available - every draw stays");
    return g_cu_ok;
}
// the projection as the GPU got it (with this frame's jitter): {x scale, x shift, y scale, y shift, z scale, z shift}; 0: not Arma's plain one
static int cu_proj(const MoConst *k, float P[6]) {
    const float *f = k->f;
    if (f[11] != 1 || f[15] != 0 || f[1] != 0 || f[2] != 0 || f[3] != 0 || f[4] != 0 || f[6] != 0 || f[7] != 0 || f[12] != 0 || f[13] != 0 || f[0] == 0 || f[5] == 0 || !(f[10] > 0) || !(f[14] < 0)) return 0;
    P[0] = f[0]; P[1] = f[8] + 2 * k->jx / (float)g_render_w; P[2] = f[5]; P[3] = f[9] - 2 * k->jy / (float)g_render_h; P[4] = f[10]; P[5] = f[14];
    return 1;
}
// ---- the measurement
static void cu_learn(ID3D11DeviceContext *c, int mi, MoShader *s_, UINT count, const UINT *a, const float *f4, const float P[6]) {
    CuMesh *m = &g_cu_mesh[mi];
    if (g_cu_learned_now >= 2 || g_frame < m->next || f4[27] > 1500) return;   // far away the float positions are coarse
    int s = 0;
    while (s < 3 && g_cu_learn[s].busy) s++;
    if (s == 3) return;
    if (m->n) {   // the next measurement from another view: a shader that ignores the matrices cannot agree with itself
        float d = 0;
        for (int i = 0; i < 12; i++) d = fmaxf(d, fabsf(f4[16 + i] - m->o2v[i]));
        if (d < 0.05f) return;
    }
    ID3D11GeometryShader *gs = mo_gs(s_), *ggs = NULL; ID3D11HullShader *hs = NULL;
    ID3D11DeviceContext_GSGetShader(c, &ggs, NULL, NULL); ID3D11DeviceContext_HSGetShader(c, &hs, NULL, NULL);
    if (ggs) ID3D11GeometryShader_Release(ggs);
    if (hs) ID3D11HullShader_Release(hs);
    if (!gs || ggs || hs || !pfg_invert(mat_of(f4 + 16).m, g_cu_learn[s].inv)) { m->state = 3; return; }
    UINT zero = 0; ID3D11Buffer *none = NULL;
    ID3D11DeviceContext_GSSetShader(c, gs, NULL, 0);
    ID3D11DeviceContext_SOSetTargets(c, 1, &g_cu_learn[s].so, &zero);
    ORIG(Begin, c)(c, (ID3D11Asynchronous *)g_cu_learn[s].q);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);   // every index once, whatever the driver makes of a triangle's stream output
    mo_redraw(c, 0, a);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ORIG(End, c)(c, (ID3D11Asynchronous *)g_cu_learn[s].q);
    ID3D11DeviceContext_SOSetTargets(c, 1, &none, &zero);
    ID3D11DeviceContext_GSSetShader(c, NULL, NULL, 0);
    D3D11_BOX box = {0, 0, 0, count * 16, 1, 1};
    ORIG(CopySubresourceRegion, c)(c, (ID3D11Resource *)g_cu_learn[s].st, 0, 0, 0, 0, (ID3D11Resource *)g_cu_learn[s].so, 0, &box);
    calls_hook();
    memcpy(g_cu_learn[s].P, P, 6 * sizeof(float)); memcpy(m->o2v, f4 + 16, sizeof m->o2v);
    g_cu_learn[s].mesh = mi; g_cu_learn[s].busy = 1; g_cu_learn[s].frame = g_frame; g_cu_learn[s].n = count;
    m->state = 1;
    g_cu_learned_now++;
}
static void cu_learn_read(int s) {
    D3D11_MAPPED_SUBRESOURCE r;
    if (!g_cu_learn[s].busy || g_frame - g_cu_learn[s].frame < 3) return;
    CuMesh *m = &g_cu_mesh[g_cu_learn[s].mesh];
    D3D11_QUERY_DATA_SO_STATISTICS so = {0};
    HRESULT hr = ID3D11DeviceContext_GetData(g_ctx, (ID3D11Asynchronous *)g_cu_learn[s].q, &so, sizeof so, D3D11_ASYNC_GETDATA_DONOTFLUSH);
    if (hr == S_FALSE) return;
    int whole = hr == S_OK && so.NumPrimitivesWritten == g_cu_learn[s].n && so.PrimitivesStorageNeeded == so.NumPrimitivesWritten;   // else the buffer holds an older mesh's bytes
    hr = ORIG(Map, g_ctx)(g_ctx, (ID3D11Resource *)g_cu_learn[s].st, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &r);
    if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return;
    g_cu_learn[s].busy = 0;
    if (FAILED(hr)) { m->state = 0; return; }
    const float *v = r.pData, *P = g_cu_learn[s].P; const double *I = g_cu_learn[s].inv;
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, far_ = 0;
    int bad = !whole;
    for (unsigned i = 0; i < g_cu_learn[s].n && !bad; i++, v += 4) {
        float w = v[3];
        // the depth must be the plain projection's: a shader that moves it (decals, far scenery) is not for a box
        if (!(fabsf(v[2] - (P[4] * w + P[5])) <= 1e-3f + 1e-5f * fabsf(w)) || !(fabsf(w) < 1e6f)) { bad = 1; break; }
        double x = (v[0] - (double)P[1] * w) / P[0], y = (v[1] - (double)P[3] * w) / P[2];
        for (int k = 0; k < 3; k++) {
            float p = (float)(I[k * 4] * x + I[k * 4 + 1] * y + I[k * 4 + 2] * w + I[k * 4 + 3]);
            if (!(p >= lo[k])) lo[k] = p;
            if (!(p <= hi[k])) hi[k] = p;
        }
        far_ = fmaxf(far_, fabsf(w));
    }
    ORIG(Unmap, g_ctx)(g_ctx, (ID3D11Resource *)g_cu_learn[s].st, 0);
    float tol = 0.02f + 2e-5f * far_;
    for (int k = 0; k < 3; k++) {
        if (!(hi[k] >= lo[k]) || !(hi[k] - lo[k] < 5000)) bad = 1;
        if (m->n && (fabsf(lo[k] - m->lo[k]) > tol + 0.002f * (hi[k] - lo[k]) || fabsf(hi[k] - m->hi[k]) > tol + 0.002f * (hi[k] - lo[k]))) bad = 1;
        m->lo[k] = m->n ? fminf(m->lo[k], lo[k]) : lo[k];
        m->hi[k] = m->n ? fmaxf(m->hi[k], hi[k]) : hi[k];
    }
    m->state = bad ? 3 : ++m->n >= CU_LEARN ? 2 : 0;
    m->next = g_frame + 20 + 25 * m->n;
}
static int cu_mesh_find(unsigned long long key) {
    for (unsigned h = (unsigned)key & (CU_MESH - 1), k = 0; k < 16; k++) {
        CuMesh *m = &g_cu_mesh[(h + k) & (CU_MESH - 1)];
        if (m->key == key) return (int)(m - g_cu_mesh);
        if (!m->key) { m->key = key; return (int)(m - g_cu_mesh); }
    }
    return -1;   // shortcut: a full stretch of the table - the mesh stays uncullled until the next map load clears it (cu_frame)
}
static CuObj *cu_obj_find(unsigned long long key) {
    CuObj *old = NULL;
    for (unsigned k = 0; k < 4; k++) {
        CuObj *o = &g_cu_obj[((unsigned)(key >> 20) + k) & (CU_OBJ - 1)];
        if (o->key == key) {
            if (g_frame - o->seen > 60) { o->since = g_frame; o->hidden = 0; }
            o->seen = g_frame;
            return o;
        }
        if (!old || o->seen < old->seen) old = o;
    }
    memset(old, 0, sizeof *old);
    old->key = key; old->seen = old->since = g_frame; old->next = g_frame + 8 + (unsigned)(key & 7);   // a thing that moves is another object each frame: never tested
    return old;
}
static int cu_state_fine(ID3D11DeviceContext *c) {   // the draw's state is one where "the box failed the depth test" settles it
    int ok = 1;
    ID3D11DepthStencilState *ds = NULL; UINT ref; ID3D11RasterizerState *rs = NULL; ID3D11PixelShader *ps = NULL; UINT nci = 0; ID3D11Predicate *pr = NULL; BOOL pv; ID3D11HullShader *hs = NULL; ID3D11GeometryShader *gs = NULL;
    ID3D11DeviceContext_OMGetDepthStencilState(c, &ds, &ref);
    if (ds) {
        D3D11_DEPTH_STENCIL_DESC d; ID3D11DepthStencilState_GetDesc(ds, &d); ID3D11DepthStencilState_Release(ds);
        ok = d.DepthEnable && (d.DepthFunc == D3D11_COMPARISON_LESS || d.DepthFunc == D3D11_COMPARISON_LESS_EQUAL || d.DepthFunc == D3D11_COMPARISON_EQUAL) &&
             (!d.StencilEnable || (d.FrontFace.StencilFailOp == D3D11_STENCIL_OP_KEEP && d.FrontFace.StencilDepthFailOp == D3D11_STENCIL_OP_KEEP &&
                                   d.BackFace.StencilFailOp == D3D11_STENCIL_OP_KEEP && d.BackFace.StencilDepthFailOp == D3D11_STENCIL_OP_KEEP));
    }
    ID3D11DeviceContext_RSGetState(c, &rs);
    if (rs) { D3D11_RASTERIZER_DESC d; ID3D11RasterizerState_GetDesc(rs, &d); ID3D11RasterizerState_Release(rs); ok = ok && d.DepthClipEnable && d.DepthBias >= 0 && d.SlopeScaledDepthBias >= 0 && d.FillMode == D3D11_FILL_SOLID; }
    ID3D11DeviceContext_PSGetShader(c, &ps, NULL, &nci);
    ok = ok && cu_ps_fine(ps);
    if (ps) ID3D11PixelShader_Release(ps);
    ID3D11DeviceContext_GetPredication(c, &pr, &pv);
    if (pr) { ok = 0; ID3D11Predicate_Release(pr); }
    ID3D11DeviceContext_HSGetShader(c, &hs, NULL, NULL); ID3D11DeviceContext_GSGetShader(c, &gs, NULL, NULL);
    if (hs) { ok = 0; ID3D11HullShader_Release(hs); }
    if (gs) { ok = 0; ID3D11GeometryShader_Release(gs); }
    return ok;
}
static void cu_box_draw(ID3D11DeviceContext *c, CuTest *t) {   // the box against the depth so far, inside the predicate; the game's state put back
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11InputLayout *il = NULL; ID3D11Buffer *vb = NULL, *ib = NULL; UINT st = 0, of = 0, iof = 0, ref = 0; DXGI_FORMAT fm = DXGI_FORMAT_UNKNOWN; D3D11_PRIMITIVE_TOPOLOGY tp;
    ID3D11VertexShader *vs = NULL; ID3D11PixelShader *ps = NULL; ID3D11ClassInstance *vci[8] = {0}, *pci[8] = {0}; UINT nv = 8, np = 8; ID3D11RasterizerState *rs = NULL; ID3D11DepthStencilState *ds = NULL; ID3D11BlendState *bs = NULL; FLOAT bf[4]; UINT bm = 0;
    if (SUCCEEDED(ORIG(Map, c)(c, (ID3D11Resource *)g_cu_vb, 0, g_cu_vbat ? D3D11_MAP_WRITE_NO_OVERWRITE : D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        memcpy((char *)m.pData + g_cu_vbat * 128, t->c, 128);
        ORIG(Unmap, c)(c, (ID3D11Resource *)g_cu_vb, 0);
    } else { t->pending = 0; return; }
    ID3D11DeviceContext_IAGetInputLayout(c, &il); ID3D11DeviceContext_IAGetVertexBuffers(c, 0, 1, &vb, &st, &of); ID3D11DeviceContext_IAGetIndexBuffer(c, &ib, &fm, &iof); ID3D11DeviceContext_IAGetPrimitiveTopology(c, &tp);
    ID3D11DeviceContext_VSGetShader(c, &vs, vci, &nv); ID3D11DeviceContext_PSGetShader(c, &ps, pci, &np); ID3D11DeviceContext_RSGetState(c, &rs); ID3D11DeviceContext_OMGetDepthStencilState(c, &ds, &ref); ID3D11DeviceContext_OMGetBlendState(c, &bs, bf, &bm);
    UINT s16 = 16, z = 0;
    ID3D11DeviceContext_IASetInputLayout(c, g_cu_il); ID3D11DeviceContext_IASetVertexBuffers(c, 0, 1, &g_cu_vb, &s16, &z); ID3D11DeviceContext_IASetIndexBuffer(c, g_cu_ib, DXGI_FORMAT_R16_UINT, 0);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ORIG(VSSetShader, c)(c, g_cu_vs, NULL, 0); ID3D11DeviceContext_PSSetShader(c, NULL, NULL, 0); ID3D11DeviceContext_RSSetState(c, g_cu_rs); ID3D11DeviceContext_OMSetDepthStencilState(c, g_cu_dss, 0); ID3D11DeviceContext_OMSetBlendState(c, g_cu_bs, NULL, 0xFFFFFFFF);
    ORIG(Begin, c)(c, (ID3D11Asynchronous *)t->p);
    ORIG(DrawIndexed, c)(c, 36, 0, (INT)(g_cu_vbat * 8));
    ORIG(End, c)(c, (ID3D11Asynchronous *)t->p);
    g_cu_vbat = (g_cu_vbat + 1) % CU_RING;
    ID3D11DeviceContext_IASetInputLayout(c, il); ID3D11DeviceContext_IASetVertexBuffers(c, 0, 1, &vb, &st, &of); ID3D11DeviceContext_IASetIndexBuffer(c, ib, fm, iof); ID3D11DeviceContext_IASetPrimitiveTopology(c, tp);
    ORIG(VSSetShader, c)(c, vs, nv ? vci : NULL, nv); ID3D11DeviceContext_PSSetShader(c, ps, np ? pci : NULL, np); ID3D11DeviceContext_RSSetState(c, rs); ID3D11DeviceContext_OMSetDepthStencilState(c, ds, ref); ID3D11DeviceContext_OMSetBlendState(c, bs, bf, bm);
    if (il) ID3D11InputLayout_Release(il);
    if (vb) ID3D11Buffer_Release(vb);
    if (ib) ID3D11Buffer_Release(ib);
    if (vs) ID3D11VertexShader_Release(vs);
    if (ps) ID3D11PixelShader_Release(ps);
    if (rs) ID3D11RasterizerState_Release(rs);
    if (ds) ID3D11DepthStencilState_Release(ds);
    if (bs) ID3D11BlendState_Release(bs);
    for (int i = 0; i < 8; i++) { if (vci[i]) ID3D11ClassInstance_Release(vci[i]); if (pci[i]) ID3D11ClassInstance_Release(pci[i]); }
}
static int cu_consider(ID3D11DeviceContext *c, UINT count, UINT start, INT base) {   // why not tested (CR_TESTED: g_cu_act says what to do)
    MoShader *vs = g_mo_vs;
    if (!vs || vs->skinned || !vs->plain) return CR_VS;
    const MoConst *proj = mo_const(g_mo_b2, 112), *obj = mo_const(g_mo_b4, 240);
    float P[6];
    if (!proj || !obj || !cu_proj(proj, P)) return CR_CONST;
    const float *f4 = obj->f;
    // the mesh: every byte the vertex shader gets from the input assembler, and the shader
    const MoLayout *il = mo_layout(c);
    unsigned slots = il ? il->slots : 1u << 31;
    D3D11_PRIMITIVE_TOPOLOGY tp;
    ID3D11DeviceContext_IAGetPrimitiveTopology(c, &tp);
    if (count % 3 || slots >> 31 || !slots || tp != D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST) return CR_BUF;
    ID3D11Buffer *vb[4] = {0}, *ib = NULL; UINT st[4] = {0}, of[4] = {0}, iof = 0; DXGI_FORMAT fm;
    ID3D11DeviceContext_IAGetVertexBuffers(c, 0, 4, vb, st, of); ID3D11DeviceContext_IAGetIndexBuffer(c, &ib, &fm, &iof);
    unsigned id = cu_buf(ib);
    int fine = id != 0;
    unsigned long long key = cu_mix(cu_mix(cu_mix(vs->sum, id), (unsigned long long)iof << 32 | (unsigned)fm), (unsigned long long)start << 32 | count);
    key = cu_mix(key, (unsigned)base);
    // other rows of the two buffers the position is made of (an unpacking scale, a per-object bend): another value, another mesh
    for (unsigned i = 0; i < 7; i++) if (i > 3 && vs->rows2 >> i & 1) { unsigned long long v[2]; memcpy(v, proj->f + i * 4, 16); key = cu_mix(cu_mix(key, v[0]), v[1]); }
    for (unsigned i = 0; i < 15; i++) if ((i < 4 || i > 6) && vs->rows4 >> i & 1) { unsigned long long v[2]; memcpy(v, f4 + i * 4, 16); key = cu_mix(cu_mix(key, v[0]), v[1]); }
    for (int i = 0; i < 4; i++) {
        if (slots >> i & 1) { id = cu_buf(vb[i]); fine = fine && id; key = cu_mix(cu_mix(key, id), (unsigned long long)of[i] << 32 | st[i]); }
        if (vb[i]) ID3D11Buffer_Release(vb[i]);
    }
    if (ib) ID3D11Buffer_Release(ib);
    if (!fine) return CR_BUF;
    int mi = cu_mesh_find(key | 1);
    if (mi < 0) return CR_BOX;
    CuMesh *m = &g_cu_mesh[mi];
    if (m->state == 0) { UINT a[5] = {count, 1, start, (UINT)base, 0}; cu_learn(c, mi, vs, count, a, f4, P); }
    if (m->state != 2) return CR_BOX;
    // the object: its mesh at its place (the exact matrix). Only decides whether a test is worth it.
    unsigned long long ok = key;
    for (int i = 0; i < 6; i++) { unsigned long long v; memcpy(&v, f4 + i * 2, 8); ok = cu_mix(ok, v); }
    CuObj *o = cu_obj_find(ok | 1);
    if (g_frame - o->since < 8) return CR_MOVING;
    int probe = !o->hidden;
    if (probe && g_frame < o->next) return CR_REST;
    if (g_cu_tests >= CU_TESTS || (probe && g_cu_probes >= CU_PROBES)) return CR_BUDGET;
    CuTest *t = &g_cu_test[g_cu_ring];
    if (t->pending) return CR_BUDGET;   // the GPU is more than six frames behind
    // the box in this frame's clip space, 1 % and 5 cm larger; at the near plane its front is cut away: drawn
    float lo[3], hi[3], near_ = -P[5] / P[4], wmin = 1e30f;
    for (int k = 0; k < 3; k++) { float g = 0.05f + 0.01f * (m->hi[k] - m->lo[k]); lo[k] = m->lo[k] - g; hi[k] = m->hi[k] + g; }
    for (int i = 0; i < 8; i++) {
        float p[3] = {i & 1 ? hi[0] : lo[0], i & 2 ? hi[1] : lo[1], i & 4 ? hi[2] : lo[2]}, v[3];
        for (int k = 0; k < 3; k++) v[k] = f4[16 + k * 4] * p[0] + f4[17 + k * 4] * p[1] + f4[18 + k * 4] * p[2] + f4[19 + k * 4];
        t->c[i][0] = P[0] * v[0] + P[1] * v[2]; t->c[i][1] = P[2] * v[1] + P[3] * v[2]; t->c[i][2] = P[4] * v[2] + P[5]; t->c[i][3] = v[2];
        if (!(v[2] >= wmin)) wmin = v[2];
    }
    if (!(wmin > near_ * 1.5f + 0.05f) || !(wmin < 1e6f)) { o->hidden = 0; o->next = g_frame + 10; return CR_NEAR; }
    if (!cu_state_fine(c)) { o->hidden = 0; o->next = g_frame + 30; return CR_STATE; }
    t->mesh = mi; t->obj = (int)(o - g_cu_obj); t->okey = o->key; t->frame = g_frame; t->idx = count; t->pending = 1; t->vis = -1;
    t->pos[0] = f4[3]; t->pos[1] = f4[7]; t->pos[2] = f4[11];
    t->audit = g_cull == CU_VERIFY || m->trust < CU_TRUST || (g_cu_ring * 2654435761u + g_frame * 40503u) >> 27 == 0;
    cu_box_draw(c, t);
    if (!t->pending) return CR_STATE;
    g_cu_ring = (g_cu_ring + 1) % CU_RING;
    g_cu_tests++; g_cu_probes += (unsigned)probe;
    g_cu_t = t; g_cu_act = t->audit ? 2 : 1;
    return CR_TESTED;
}
static void cu_begin(ID3D11DeviceContext *c, unsigned kind, UINT count, UINT start, INT base) {   // before every draw the game makes
    g_cu_act = 0;
    if (g_cull == CU_OFF || g_cu_dead || c != g_ctx || !g_at_world || g_running != 1 || kind != 0 || count < CU_MIN_IDX) return;
    if (g_on_camera || g_cu_gameq || !cu_init() || (g_cu_pred != 1 && g_cull != CU_VERIFY)) return;
    int why = CR_SMALL;
    if (count <= CU_MAX_IDX) {
        LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
        why = cu_consider(c, count, start, base);
        QueryPerformanceCounter(&b); g_cu_ms += (double)(b.QuadPart - a.QuadPart);
    }
    g_cu_why[why]++;
}
#ifndef CU_PREDICATED   // (culling_test.c stands in for drivers without it)
#define CU_PREDICATED(c, p, v, call) do { ID3D11DeviceContext_SetPredication(c, p, v); call; ID3D11DeviceContext_SetPredication(c, NULL, FALSE); } while (0)
#endif
// around the game's draw itself, nothing else (a predicate also stops copies, updates and clears). FALSE: the draw is
// dropped when the predicate is false, i.e. no sample of the box passed
#define CU_CALL(c, call) do { \
    if (g_cu_act == 1) CU_PREDICATED(c, g_cu_t->p, FALSE, call); \
    else if (g_cu_act == 2) { ORIG(Begin, c)(c, (ID3D11Asynchronous *)g_cu_t->q); call; ORIG(End, c)(c, (ID3D11Asynchronous *)g_cu_t->q); } \
    else { call; } g_cu_act = 0; } while (0)
static void cu_result(CuTest *t) {
    BOOL vis = TRUE; UINT64 px = 0;
    HRESULT hr = ID3D11DeviceContext_GetData(g_ctx, (ID3D11Asynchronous *)t->p, &vis, sizeof vis, D3D11_ASYNC_GETDATA_DONOTFLUSH);
    HRESULT h2 = t->audit ? ID3D11DeviceContext_GetData(g_ctx, (ID3D11Asynchronous *)t->q, &px, sizeof px, D3D11_ASYNC_GETDATA_DONOTFLUSH) : S_OK;
    // S_FALSE is "not there yet", a success code: read as an answer it was half of the old version's statistics
    if (hr == S_FALSE || h2 == S_FALSE) return;
    t->pending = 0;
    CuMesh *m = &g_cu_mesh[t->mesh]; CuObj *o = &g_cu_obj[t->obj];
    if (FAILED(hr) || FAILED(h2)) vis = TRUE;
    t->vis = vis != 0;
    if (o->key == t->okey) {
        o->hidden = !vis;
        if (vis) { if (o->streak < 5) o->streak++; o->next = g_frame + (8u << o->streak) + (unsigned)(o->key >> 40 & 7); }   // visible again and again: asked less and less (up to 256 frames)
        else o->streak = 0;
    }
    if (vis) { g_cu_vis++; return; }
    g_cu_hid++;
    if (!t->audit) { g_cu_skips++; g_cu_skipidx += t->idx; g_cu_total_skips++; }
    else {
        g_cu_audits++; g_cu_total_audits++;
        if (!px) { if (m->trust < 1000) m->trust++; }
        else {
            g_cu_false++; m->state = 3; o->hidden = 0;
            g_log("building cull: FALSE occlusion #%u caught by the check (%s): object at %.1f %.1f %.1f, mesh %016llx (%u indices), box %.2f..%.2f %.2f..%.2f %.2f..%.2f, nearest corner %.2f m, %llu samples visible, trust %u - this mesh is never culled again",
                  g_cu_false, "the object was drawn", t->pos[0], t->pos[1], t->pos[2], m->key, t->idx, m->lo[0], m->hi[0], m->lo[1], m->hi[1], m->lo[2], m->hi[2], fminf(fminf(fminf(t->c[0][3], t->c[1][3]), fminf(t->c[2][3], t->c[3][3])), fminf(fminf(t->c[4][3], t->c[5][3]), fminf(t->c[6][3], t->c[7][3]))), (unsigned long long)px, m->trust);
            if (g_cu_false >= CU_GIVE_UP && !g_cu_dead) { g_cu_dead = 1; g_log("building cull: OFF for this session after %u wrong verdicts - please keep this log", g_cu_false); }
        }
    }
    if (g_cull >= CU_VERIFY && g_cu_shown < 6) {   // the diagnostic modes: some verdicts in full
        g_cu_shown++;
        float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f, z0 = 1e30f, w0 = 1e30f;
        for (int i = 0; i < 8; i++) { float *q = t->c[i], x = (q[0] / q[3] * .5f + .5f) * g_render_w, y = (.5f - q[1] / q[3] * .5f) * g_render_h; x0 = fminf(x0, x); x1 = fmaxf(x1, x); y0 = fminf(y0, y); y1 = fmaxf(y1, y); z0 = fminf(z0, q[2] / q[3]); w0 = fminf(w0, q[3]); }
        g_log("  hidden: frame %u (verdict from that frame's own depth), object at %.1f %.1f %.1f, %u indices, box on screen x %.0f..%.0f y %.0f..%.0f, nearest %.1f m, depth %.7f, no sample passed%s",
              t->frame, t->pos[0], t->pos[1], t->pos[2], t->idx, x0, x1, y0, y1, w0, z0, t->audit ? (px ? "; its draw: VISIBLE" : "; its draw: 0 samples, agreed") : "; skipped");
    }
}
// the game's pipeline state, for drawing between its draws (Show mode, the self-test)
typedef struct { ID3D11RenderTargetView *rt[8]; ID3D11DepthStencilView *dsv; ID3D11InputLayout *il; ID3D11Buffer *vb, *ib, *pc; UINT st, of, iof, ref, bm, nvp, nv, np; DXGI_FORMAT fm; D3D11_PRIMITIVE_TOPOLOGY tp;
                 ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11GeometryShader *gs; ID3D11HullShader *hs; ID3D11DomainShader *ds; ID3D11ClassInstance *vci[8], *pci[8]; ID3D11RasterizerState *rs; ID3D11DepthStencilState *dss; ID3D11BlendState *bs; FLOAT bf[4]; D3D11_VIEWPORT vp[16]; } CuState;
static void cu_save(ID3D11DeviceContext *c, CuState *s) {
    memset(s, 0, sizeof *s);
    s->nvp = 16; s->nv = s->np = 8;
    ID3D11DeviceContext_OMGetRenderTargets(c, 8, s->rt, &s->dsv); ID3D11DeviceContext_RSGetViewports(c, &s->nvp, s->vp); ID3D11DeviceContext_IAGetInputLayout(c, &s->il); ID3D11DeviceContext_IAGetVertexBuffers(c, 0, 1, &s->vb, &s->st, &s->of);
    ID3D11DeviceContext_IAGetIndexBuffer(c, &s->ib, &s->fm, &s->iof); ID3D11DeviceContext_IAGetPrimitiveTopology(c, &s->tp); ID3D11DeviceContext_VSGetShader(c, &s->vs, s->vci, &s->nv); ID3D11DeviceContext_PSGetShader(c, &s->ps, s->pci, &s->np);
    ID3D11DeviceContext_GSGetShader(c, &s->gs, NULL, NULL); ID3D11DeviceContext_HSGetShader(c, &s->hs, NULL, NULL); ID3D11DeviceContext_DSGetShader(c, &s->ds, NULL, NULL);
    ID3D11DeviceContext_PSGetConstantBuffers(c, 0, 1, &s->pc); ID3D11DeviceContext_RSGetState(c, &s->rs); ID3D11DeviceContext_OMGetDepthStencilState(c, &s->dss, &s->ref); ID3D11DeviceContext_OMGetBlendState(c, &s->bs, s->bf, &s->bm);
}
static void cu_restore(ID3D11DeviceContext *c, CuState *s) {
    UINT n = 8;
    while (n && !s->rt[n - 1]) n--;
    ORIG(OMSetRenderTargetsAndUnorderedAccessViews, c)(c, n, s->rt, s->dsv, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, 0, NULL, NULL);
    ORIG(RSSetViewports, c)(c, s->nvp, s->vp); ID3D11DeviceContext_IASetInputLayout(c, s->il); ID3D11DeviceContext_IASetVertexBuffers(c, 0, 1, &s->vb, &s->st, &s->of); ID3D11DeviceContext_IASetIndexBuffer(c, s->ib, s->fm, s->iof); ID3D11DeviceContext_IASetPrimitiveTopology(c, s->tp);
    ORIG(VSSetShader, c)(c, s->vs, s->nv ? s->vci : NULL, s->nv); ID3D11DeviceContext_PSSetShader(c, s->ps, s->np ? s->pci : NULL, s->np);
    ID3D11DeviceContext_GSSetShader(c, s->gs, NULL, 0); ID3D11DeviceContext_HSSetShader(c, s->hs, NULL, 0); ID3D11DeviceContext_DSSetShader(c, s->ds, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &s->pc); ID3D11DeviceContext_RSSetState(c, s->rs); ID3D11DeviceContext_OMSetDepthStencilState(c, s->dss, s->ref); ID3D11DeviceContext_OMSetBlendState(c, s->bs, s->bf, s->bm);
    for (int i = 0; i < 8; i++) { CU_REL(s->rt[i]); CU_REL(s->vci[i]); CU_REL(s->pci[i]); }
    CU_REL(s->dsv); CU_REL(s->il); CU_REL(s->vb); CU_REL(s->ib); CU_REL(s->pc); CU_REL(s->vs); CU_REL(s->ps); CU_REL(s->gs); CU_REL(s->hs); CU_REL(s->ds); CU_REL(s->rs); CU_REL(s->dss); CU_REL(s->bs);
    calls_hook();
}
static void cu_pipe(ID3D11DeviceContext *c, ID3D11RenderTargetView *rt, ID3D11Buffer *vb) {   // ours: boxes from vb, one colour (g_cu_col), no depth
    UINT s16 = 16, z = 0;
    ORIG(OMSetRenderTargetsAndUnorderedAccessViews, c)(c, 1, &rt, NULL, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, 0, NULL, NULL);
    ID3D11DeviceContext_IASetInputLayout(c, g_cu_il); ID3D11DeviceContext_IASetVertexBuffers(c, 0, 1, &vb, &s16, &z); ID3D11DeviceContext_IASetIndexBuffer(c, g_cu_ib, DXGI_FORMAT_R16_UINT, 0); ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_GSSetShader(c, NULL, NULL, 0); ID3D11DeviceContext_HSSetShader(c, NULL, NULL, 0); ID3D11DeviceContext_DSSetShader(c, NULL, NULL, 0);
    ORIG(VSSetShader, c)(c, g_cu_vs, NULL, 0); ID3D11DeviceContext_PSSetShader(c, g_cu_ps, NULL, 0); ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &g_cu_col);
    ID3D11DeviceContext_OMSetDepthStencilState(c, g_cu_dss_off, 0); ID3D11DeviceContext_OMSetBlendState(c, NULL, NULL, 0xFFFFFFFF);
}
// Show mode: this frame's boxes over the picture, before the bridge takes it - red: hidden and not drawn, green: tested and visible.
// The colours come from the same predicates, so they are this frame's truth.
static void cu_show(ID3D11Resource *target) {
    if (g_cull != CU_SHOW || !g_cu_ok || g_cu_dev != g_dev || g_cu_pred != 1 || !target || !g_cu_tests) return;
    ID3D11DeviceContext *c = g_ctx;
    ID3D11RenderTargetView *rt = NULL;
    static CuState st;
    static const float col[2][4] = {{0.1f, 1, 0.2f, 1}, {1, 0.1f, 0.1f, 1}};
    if (FAILED(ID3D11Device_CreateRenderTargetView(g_dev, target, NULL, &rt))) return;
    cu_save(c, &st);
    cu_pipe(c, rt, g_cu_vb);
    D3D11_VIEWPORT vp = {0, 0, (FLOAT)g_render_w, (FLOAT)g_render_h, 0, 1};
    ORIG(RSSetViewports, c)(c, 1, &vp);
    ID3D11DeviceContext_RSSetState(c, g_cu_rs_wire);
    for (int pass = 0; pass < 2; pass++) {
        ORIG(UpdateSubresource, c)(c, (ID3D11Resource *)g_cu_col, 0, NULL, col[pass], 0, 0);
        for (unsigned k = 1; k <= g_cu_tests; k++) {
            CuTest *t = &g_cu_test[(g_cu_ring + CU_RING - k) % CU_RING];
            if (t->frame != g_frame) break;
            CU_PREDICATED(c, t->p, pass, ORIG(DrawIndexed, c)(c, 36, 0, (INT)((g_cu_vbat + CU_RING - k) % CU_RING * 8)));   // green where a sample passed, red where none did
        }
    }
    cu_restore(c, &st);
    CU_REL(rt);
}
// Does this driver drop a predicated draw, and at the right value? Asked once per device, on the side, before anything is
// skipped: four pixels, each drawn under a predicate - "samples passed" and "none passed", at FALSE and at TRUE.
// Direct3D: the first and the last are drawn, the two between dropped. Any other answer: the cull stays off.
static void cu_selftest(void) {
    static ID3D11Texture2D *stg; static unsigned at; static ID3D11Device *on;
    ID3D11DeviceContext *c = g_ctx;
    if (on != g_dev) { CU_REL(stg); on = g_dev; g_cu_pred = 0; }
    if (g_cu_pred) return;
    if (!stg) {
        float v[16][4];
        for (int i = 0; i < 16; i++) { v[i][0] = (i & 1 ? 1.f : -1.f) + (i >= 8 ? 10 : 0); v[i][1] = i & 2 ? 1.f : -1.f; v[i][2] = i & 4 ? 0.75f : 0.25f; v[i][3] = 1; }   // over the pixel; far beside it
        D3D11_BUFFER_DESC bd = {sizeof v, D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0}; D3D11_SUBRESOURCE_DATA sd = {v, 0, 0};
        D3D11_TEXTURE2D_DESC td = {4, 1, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
        D3D11_RASTERIZER_DESC rd = {D3D11_FILL_SOLID, D3D11_CULL_NONE, FALSE, 0, 0, 0, TRUE, FALSE, FALSE, FALSE};
        D3D11_QUERY_DESC pq = {D3D11_QUERY_OCCLUSION_PREDICATE, 0};
        ID3D11Buffer *vb = NULL; ID3D11Texture2D *t = NULL; ID3D11RenderTargetView *rt = NULL; ID3D11RasterizerState *rs = NULL; ID3D11Predicate *p[2] = {0};
        static CuState st; static const float black[4] = {0}, white[4] = {1, 1, 1, 1};
        int ok = SUCCEEDED(ID3D11Device_CreateBuffer(g_dev, &bd, &sd, &vb)) && SUCCEEDED(ID3D11Device_CreateTexture2D(g_dev, &td, NULL, &t)) && SUCCEEDED(ID3D11Device_CreateRenderTargetView(g_dev, (ID3D11Resource *)t, NULL, &rt)) &&
                 SUCCEEDED(ID3D11Device_CreateRasterizerState(g_dev, &rd, &rs)) && SUCCEEDED(ID3D11Device_CreatePredicate(g_dev, &pq, &p[0])) && SUCCEEDED(ID3D11Device_CreatePredicate(g_dev, &pq, &p[1]));
        td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ok = ok && SUCCEEDED(ID3D11Device_CreateTexture2D(g_dev, &td, NULL, &stg));
        if (ok) {
            cu_save(c, &st);
            cu_pipe(c, rt, vb);
            ID3D11DeviceContext_RSSetState(c, rs);
            ORIG(UpdateSubresource, c)(c, (ID3D11Resource *)g_cu_col, 0, NULL, white, 0, 0);
            D3D11_VIEWPORT vp = {0, 0, 1, 1, 0, 1};
            ORIG(RSSetViewports, c)(c, 1, &vp);
            for (int i = 0; i < 2; i++) { ORIG(Begin, c)(c, (ID3D11Asynchronous *)p[i]); ORIG(DrawIndexed, c)(c, 36, 0, i * 8); ORIG(End, c)(c, (ID3D11Asynchronous *)p[i]); }
            ID3D11DeviceContext_ClearRenderTargetView(c, rt, black);
            for (int i = 0; i < 4; i++) {
                vp.TopLeftX = (FLOAT)i;
                ORIG(RSSetViewports, c)(c, 1, &vp);
                CU_PREDICATED(c, p[i >> 1], i & 1, ORIG(DrawIndexed, c)(c, 36, 0, 0));
            }
            cu_restore(c, &st);
            ORIG(CopyResource, c)(c, (ID3D11Resource *)stg, (ID3D11Resource *)t);
            at = g_frame;
        } else g_cu_pred = -1;
        CU_REL(vb); CU_REL(t); CU_REL(rt); CU_REL(rs); CU_REL(p[0]); CU_REL(p[1]);
    } else if (g_frame - at >= 3) {
        D3D11_MAPPED_SUBRESOURCE m;
        HRESULT hr = ORIG(Map, c)(c, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return;
        unsigned v[4] = {0};
        if (SUCCEEDED(hr)) { memcpy(v, m.pData, 16); ORIG(Unmap, c)(c, (ID3D11Resource *)stg, 0); }
        g_cu_pred = SUCCEEDED(hr) && v[0] && !v[1] && !v[2] && v[3] ? 1 : -1;
        g_log("building cull: predicated draws on this GPU: %s (drawn %d %d %d %d, Direct3D: 1 0 0 1)", g_cu_pred == 1 ? "work as defined" : "DO NOT WORK - nothing is skipped (Verify still runs)", v[0] != 0, v[1] != 0, v[2] != 0, v[3] != 0);
    }
}
static void cu_frame(void) {   // once per Present
    g_cu_act = 0; g_cu_gameq = 0;
    if (g_cull != CU_OFF && g_running == 1 && g_ctx && cu_init()) cu_selftest();
    if (g_cu_ok && g_cu_dev == g_dev) {   // answers that have arrived; none is waited for
        for (int i = 0; i < CU_RING; i++) if (g_cu_test[i].pending) cu_result(&g_cu_test[i]);
        for (int i = 0; i < 3; i++) cu_learn_read(i);
    }
    g_cu_tests = g_cu_probes = g_cu_learned_now = 0;
    if (g_cull != CU_OFF) g_cu_frames++;
    if (g_cu_frames < 256) return;
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    unsigned ready = 0, refused = 0, used = 0;
    for (int i = 0; i < CU_MESH; i++) { used += g_cu_mesh[i].key != 0; ready += g_cu_mesh[i].state == 2; refused += g_cu_mesh[i].state == 3; }
    if (used > CU_MESH * 3 / 4 && !g_cu_learn[0].busy && !g_cu_learn[1].busy && !g_cu_learn[2].busy) {   // another map's meshes: start over
        int busy = 0; for (int i = 0; i < CU_RING; i++) busy |= g_cu_test[i].pending;
        if (!busy) { memset(g_cu_mesh, 0, sizeof g_cu_mesh); memset(g_cu_obj, 0, sizeof g_cu_obj); }
    }
    char t[512]; int n = 0;
    for (int i = 1; i < CR_N && n < (int)sizeof t - 80; i++) if (g_cu_why[i]) n += snprintf(t + n, sizeof t - n, "%s%s %.1f", n ? ", " : "", CR_WHY[i], g_cu_why[i] / (double)g_cu_frames);
    if (!n) t[0] = 0;
    g_log("building cull%s: a frame, %.1f draws skipped (%.1f k triangles), %.1f boxes tested, cull's own CPU time %.3f ms; verdicts %u hidden / %u visible, %u checked against the real draw, %u wrong this session; meshes %u ready, %u refused, %u seen; big draws not tested, a frame: %s",
          g_cu_dead ? " (OFF after wrong verdicts)" : g_cull == CU_VERIFY ? " (Verify: nothing skipped)" : "", g_cu_skips / (double)g_cu_frames, g_cu_skipidx / 3000.0 / g_cu_frames, g_cu_why[CR_TESTED] / (double)g_cu_frames,
          g_cu_ms * 1000 / (double)f.QuadPart / g_cu_frames, g_cu_hid, g_cu_vis, g_cu_audits, g_cu_false, ready, refused, used, t);
    menu_touch();
    memset(g_cu_why, 0, sizeof g_cu_why);
    g_cu_skips = g_cu_skipidx = g_cu_hid = g_cu_vis = g_cu_audits = g_cu_shown = g_cu_frames = 0; g_cu_ms = 0;
}
