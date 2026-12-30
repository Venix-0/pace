// Test for the building cull (pace_culling.h): a scene drawn the way Arma draws one - every object through the same two constant
// buffers (112-byte projection, 240-byte object matrices, Map DISCARD), a CPU frustum cull that changes the draw list as
// the camera moves, big buildings whose origin is far from their walls, a shadow pass before the main view, jitter. Each
// frame is drawn twice, cull off and cull on, and the two pictures are compared pixel by pixel (each object its own
// colour): a visible object the cull removed is a wrong pixel.
// The software drivers this runs on offline (DXVK, wined3d) ignore SetPredication; the test then stands in for it with the
// documented rule (a command is dropped when the predicate's data equals the value), read back at once. -raw: the
// driver's own SetPredication; one that ignores it must fail the cull's self-test and nothing may be skipped.
#define CU_PREDICATED(c, p, v, call) do { if (s_emul) { BOOL r_ = 9; while (ID3D11DeviceContext_GetData(c, (ID3D11Asynchronous *)(p), &r_, sizeof r_, 0) == S_FALSE) Sleep(0); if (!r_ && !(v) && g_cu_act == 1 && t_again(c)) r_ = 1; if ((r_ != 0) != ((v) != 0)) { call; } else { s_dropped++; if (g_cu_t && g_cu_act == 1 && s_ndrop < 128) s_drop[s_ndrop++] = (int)(g_cu_t - g_cu_test); } } \
    else { ID3D11DeviceContext_SetPredication(c, p, v); call; ID3D11DeviceContext_SetPredication(c, NULL, FALSE); } } while (0)
static int s_emul = 1, s_only; static unsigned s_dropped; static int s_drop[128], s_ndrop;   // this frame's dropped draws
struct ID3D11DeviceContext; static int t_again(struct ID3D11DeviceContext *c);
#include "../pace_core.c"
#include <stdarg.h>
#include <stdlib.h>
#define W 480
#define H 270
static int s_quiet = 1, s_control;   // -control: cull off for both pictures - what the driver itself gets wrong
static void tlog(const char *fmt, ...) {
    va_list a; va_start(a, fmt);
    if (!s_quiet || strstr(fmt, "FALSE") || strstr(fmt, "error")) { vprintf(fmt, a); putchar('\n'); }
    va_end(a);
}
#define DIE(...) do { printf("FAILED: " __VA_ARGS__); putchar('\n'); fflush(stdout); exit(1); } while (0)
#define OK(x) do { HRESULT h_ = (x); if (FAILED(h_)) DIE("%s -> 0x%08lx", #x, (unsigned long)h_); } while (0)
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
static ID3D11Buffer *cb2, *cb4, *pcb; static ID3D11RenderTargetView *rtv[2]; static ID3D11Texture2D *rt[2], *stg;
static ID3D11DepthStencilView *dsv, *shdsv; static ID3D11VertexShader *vs, *vs_sway; static ID3D11PixelShader *ps; static ID3D11InputLayout *il;
static ID3D11DepthStencilState *dss, *dss_eq; static ID3D11RasterizerState *rs; static ID3D11Buffer *swaycb;
typedef struct { ID3D11Buffer *vb, *ib; UINT n; float lo[3], hi[3]; } Mesh;
typedef struct { Mesh *m; float p[3], yaw; int sway; unsigned id; int off; } Obj;
static Obj ob[400]; static int nob;
static UINT nq;
static void quad(float *v, unsigned *ix, UINT *nv, UINT *ni, const float *o, const float *a, const float *b, int k) {
    UINT s = *nv;
    for (int i = 0; i <= k; i++) for (int j = 0; j <= k; j++) { for (int c = 0; c < 3; c++) v[*nv * 3 + c] = o[c] + a[c] * i / k + b[c] * j / k; ++*nv; }
    for (int i = 0; i < k; i++) for (int j = 0; j < k; j++) { unsigned q = s + i * (k + 1) + j, t[6] = {q, q + 1, q + k + 1, q + 1, q + k + 2, q + k + 1}; memcpy(ix + *ni, t, sizeof t); *ni += 6; }
}
static float *g_v; static unsigned *g_i; static UINT g_nv, g_ni;
static void boxgeo(const float *lo, const float *hi, int k) {
    float d[3] = {hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]};
    for (int f = 0; f < 3; f++) for (int s = 0; s < 2; s++) {
        float o[3] = {lo[0], lo[1], lo[2]}, a[3] = {0}, b[3] = {0};
        o[f] = s ? hi[f] : lo[f]; a[(f + 1) % 3] = d[(f + 1) % 3]; b[(f + 2) % 3] = d[(f + 2) % 3];
        quad(g_v, g_i, &g_nv, &g_ni, o, a, b, k);
    }
}
static Mesh *mesh_end(D3D11_USAGE us) {
    Mesh *m = calloc(1, sizeof *m);
    D3D11_BUFFER_DESC bd = {g_nv * 12, us, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0}; D3D11_SUBRESOURCE_DATA sd = {g_v, 0, 0};
    OK(ID3D11Device_CreateBuffer(dev, &bd, &sd, &m->vb));
    bd.ByteWidth = g_ni * 4; bd.BindFlags = D3D11_BIND_INDEX_BUFFER; sd.pSysMem = g_i;
    OK(ID3D11Device_CreateBuffer(dev, &bd, &sd, &m->ib));
    m->n = g_ni;
    for (int c = 0; c < 3; c++) { m->lo[c] = 1e9f; m->hi[c] = -1e9f; for (UINT i = 0; i < g_nv; i++) { if (g_v[i * 3 + c] < m->lo[c]) m->lo[c] = g_v[i * 3 + c]; if (g_v[i * 3 + c] > m->hi[c]) m->hi[c] = g_v[i * 3 + c]; } }
    return m;
}
static void mesh_begin(void) { g_nv = g_ni = 0; }
static Mesh *boxmesh(float x0, float y0, float z0, float x1, float y1, float z1, int k) { float l[3] = {x0, y0, z0}, h[3] = {x1, y1, z1}; mesh_begin(); boxgeo(l, h, k); return mesh_end(D3D11_USAGE_IMMUTABLE); }
static Obj *add(Mesh *m, float x, float y, float z, float yaw) { Obj *o = &ob[nob]; memset(o, 0, sizeof *o); o->m = m; o->p[0] = x; o->p[1] = y; o->p[2] = z; o->yaw = yaw; o->id = (unsigned)++nob; return o; }
static double cam[3], cyaw, cpitch, cfx = 1.0;
static UINT64 g_drawn;
static void wr(ID3D11Buffer *b, const void *d, UINT n) { D3D11_MAPPED_SUBRESOURCE m; OK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)); memcpy(m.pData, d, n); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0); }
static int cmp_o(const void *a, const void *b) {
    const Obj *p = &ob[*(const int *)a], *q = &ob[*(const int *)b];
    double dp = 0, dq = 0; for (int i = 0; i < 3; i++) { double x = p->p[i] + (p->m->lo[i] + p->m->hi[i]) / 2 - cam[i], y = q->p[i] + (q->m->lo[i] + q->m->hi[i]) / 2 - cam[i]; dp += x * x; dq += y * y; }
    return dp < dq ? -1 : dp > dq;
}
static void pass(const double e[3], double yaw, double pitch, double fx, double fy, double near_, int colour) {
    double cy = cos(yaw), sy = sin(yaw), cp = cos(pitch), sp = sin(pitch);
    double R[3][3] = {{cy, 0, -sy}, {sy * -sp, cp, cy * -sp}, {sy * cp, sp, cy * cp}};
    float P[28] = {0}; double q = 1.0002; P[0] = (float)fx; P[5] = (float)fy; P[10] = (float)q; P[11] = 1; P[14] = (float)(-near_ * q);
    wr(cb2, P, 112);
    int ord[400], n = 0;
    for (int i = 0; i < nob; i++) {   // the game's own cull: bounding spheres against the frustum
        Obj *o = &ob[i]; if (o->off) continue;
        float *l = o->m->lo, *h = o->m->hi; double c = cos(o->yaw), s = sin(o->yaw), m[3] = {(l[0] + h[0]) / 2, (l[1] + h[1]) / 2, (l[2] + h[2]) / 2}, r = 0, w[3], v[3];
        for (int k = 0; k < 3; k++) r += (h[k] - l[k]) * (h[k] - l[k]) / 4; r = sqrt(r) + 1;
        w[0] = c * m[0] + s * m[2] + o->p[0] - e[0]; w[1] = m[1] + o->p[1] - e[1]; w[2] = -s * m[0] + c * m[2] + o->p[2] - e[2];
        for (int k = 0; k < 3; k++) v[k] = R[k][0] * w[0] + R[k][1] * w[1] + R[k][2] * w[2];
        double kx = sqrt(1 + fx * fx), ky = sqrt(1 + fy * fy);
        if (v[2] < near_ - r || fx * fabs(v[0]) - v[2] > r * kx || fy * fabs(v[1]) - v[2] > r * ky) continue;
        ord[n++] = i;
    }
    qsort(ord, (size_t)n, sizeof *ord, cmp_o);
    for (int j = 0; j < n; j++) {
        Obj *o = &ob[ord[j]]; double c = cos(o->yaw), s = sin(o->yaw), O[3][4] = {{c, 0, s, o->p[0]}, {0, 1, 0, o->p[1]}, {-s, 0, c, o->p[2]}};
        float cb[60] = {0};
        for (int i = 0; i < 3; i++) for (int k = 0; k < 4; k++) {
            cb[i * 4 + k] = (float)O[i][k]; double t = 0; for (int m = 0; m < 3; m++) t += R[i][m] * (O[m][k] - (k == 3 ? e[m] : 0)); cb[16 + i * 4 + k] = (float)t; }
        cb[56] = (float)e[0]; cb[57] = (float)e[1]; cb[58] = (float)e[2];
        wr(cb4, cb, 240);
        ID3D11DeviceContext_VSSetShader(ctx, o->sway ? vs_sway : vs, NULL, 0);
        ID3D11DeviceContext_VSSetConstantBuffers(ctx, 2, 1, &cb2); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 4, 1, &cb4);
        if (colour) { float col[4] = {(o->id & 255) / 255.f, (o->id >> 8) / 255.f, 1, 1}; ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)pcb, 0, NULL, col, 0, 0); }
        UINT st = 12, of = 0; ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &o->m->vb, &st, &of); ID3D11DeviceContext_IASetIndexBuffer(ctx, o->m->ib, DXGI_FORMAT_R32_UINT, 0);
        ID3D11DeviceContext_DrawIndexed(ctx, o->m->n, 0, 0); g_drawn++;
    }
}
static int s_prepass;
static void scene(int t) {
    static const float black[4] = {0, 0, 0, 0}; ID3D11RenderTargetView *no = NULL;
    double sun[3] = {cam[0] - 60, cam[1] + 90, cam[2] - 60};
    ID3D11DeviceContext_IASetInputLayout(ctx, il); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_RSSetState(ctx, rs); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &pcb);
    D3D11_VIEWPORT sv = {0, 0, 256, 256, 0, 1}, mv = {0, 0, W, H, 0, 1};
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &no, shdsv); ID3D11DeviceContext_RSSetViewports(ctx, 1, &sv);
    ID3D11DeviceContext_ClearDepthStencilView(ctx, shdsv, D3D11_CLEAR_DEPTH, 1, 0); ID3D11DeviceContext_OMSetDepthStencilState(ctx, dss, 0);
    ID3D11DeviceContext_PSSetShader(ctx, NULL, NULL, 0); pass(sun, 0.78, -0.8, 1, 1, 1, 0);
    if (s_prepass) {
        ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &no, dsv); ID3D11DeviceContext_RSSetViewports(ctx, 1, &mv);
        ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 1, 0); pass(cam, cyaw, cpitch, cfx, cfx * W / H, 0.1, 0);
    }
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv[t], dsv); ID3D11DeviceContext_RSSetViewports(ctx, 1, &mv);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv[t], black);
    if (!s_prepass) ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 1, 0); else ID3D11DeviceContext_OMSetDepthStencilState(ctx, dss_eq, 0);
    ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0); pass(cam, cyaw, cpitch, cfx, cfx * W / H, 0.1, 1);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv[t], NULL);
}
static unsigned px[2][W * H];
static void grab(int t) {
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)rt[t]);
    D3D11_MAPPED_SUBRESOURCE m; OK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m));
    for (int y = 0; y < H; y++) memcpy(px[t] + y * W, (char *)m.pData + y * m.RowPitch, W * 4); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)stg, 0);
}
static int s_mode = CU_ON; static void cull_set(int on) { g_cull = on && !s_control ? s_mode : CU_OFF; }
static void cull_frame(void) { cu_frame(); mo_const_turn(); }
static UINT64 cull_skips(void) { return g_cu_total_skips; }
// llvmpipe (several threads) sometimes counts 0 samples for a box that has some: the same box against the same depth gave
// 0, 0, 2435. A "hidden" is therefore asked again, three times, of the same depth (the draw is not made yet); any sample
// means visible. Only the driver's miscounts are corrected so: a wrong box or matrix is wrong every time and still fails.
static unsigned s_again, s_differ;
static int t_again(struct ID3D11DeviceContext *c) {
    static CuTest t; static ID3D11Query *oq[3]; UINT64 n[3] = {0};
    if (!oq[0]) { D3D11_QUERY_DESC q = {D3D11_QUERY_OCCLUSION, 0}; for (int i = 0; i < 3; i++) OK(ID3D11Device_CreateQuery(dev, &q, &oq[i])); }
    memcpy(t.c, g_cu_t->c, sizeof t.c);
    for (int i = 0; i < 3; i++) { t.p = (ID3D11Predicate *)oq[i]; t.pending = 1; cu_box_draw(c, &t); }
    for (int i = 0; i < 3; i++) while (ID3D11DeviceContext_GetData(c, (ID3D11Asynchronous *)oq[i], &n[i], 8, 0) == S_FALSE) Sleep(0);
    s_again++;
    if (!n[0] && !n[1] && !n[2]) return 0;
    s_differ++;
    return 1;
}
static int s_fail; static void (*s_mid)(int f);
static int s_part, s_parts = 1, s_nrun;   // -part 1/4: every fourth scene (all after the warm-up)
static void run(const char *name, int frames, void (*step)(int f)) {
    if (s_nrun++ && s_nrun % s_parts != s_part) return;
    if (s_only && strcmp(name, "warm-up: slow turn") && strcmp(name, "stationary camera") && strcmp(name, "looking over a ridge") && strcmp(name, "rapid rotation")) return;
    UINT64 s0 = cull_skips(), d0 = g_drawn; unsigned bad = 0, worst = 0, first = ~0u; unsigned who = 0;
    for (int f = 0; f < frames; f++) {
        step(f);
        g_jx = (float)((f * 7) % 16) / 16 - 0.5f; g_jy = (float)((f * 5) % 16) / 16 - 0.5f;
        cull_set(0); scene(0); cull_set(1); scene(1); grab(0); grab(1);
        unsigned n = 0; for (int i = 0; i < W * H; i++) if (px[0][i] != px[1][i]) { if (!n) who = px[0][i] & 0xffff; n++; }
        if (n) { bad++; if (n > worst) worst = n; if (first == ~0u) first = (unsigned)f; }
        if (n && !s_quiet) {
            int ids[8] = {0}, ni = 0; for (int i = 0; i < W * H && ni < 8; i++) if (px[0][i] != px[1][i]) { int id = px[0][i] & 0xffff, k = 0; while (k < ni && ids[k] != id) k++; if (k == ni) ids[ni++] = id; }
            printf("  %s frame %d: %u px;", name, f, n);
            for (int k = 0; k < ni; k++) { int c = 0, fx = 0, fy = 0; unsigned now = 0; for (int i = 0; i < W * H; i++) if ((int)(px[0][i] & 0xffff) == ids[k] && px[1][i] != px[0][i]) { if (!c) { fx = i % W; fy = i / W; now = px[1][i] & 0xffff; } c++; }
                Obj *o = ids[k] ? &ob[ids[k] - 1] : NULL; int dr = -1; for (int j = 0; o && j < s_ndrop; j++) { CuTest *t = &g_cu_test[s_drop[j]]; if (t->pos[0] == o->p[0] && t->pos[2] == o->p[2]) dr = s_drop[j]; }
                printf(" object %d (%d px, first %d,%d now shows %u, dropped %s)", ids[k], c, fx, fy, now, dr >= 0 ? "yes" : "no");
                if (dr >= 0) { CuTest *t = &g_cu_test[dr]; printf(" box w"); for (int j = 0; j < 8; j++) printf(" %.2f,%.2f,%.5f,%.2f", t->c[j][0] / t->c[j][3], t->c[j][1] / t->c[j][3], t->c[j][2] / t->c[j][3], t->c[j][3]); } }
            printf("\n"); fflush(stdout);
        }
        s_ndrop = 0;
        g_frame++; cull_frame();
    }
    printf("%-44s %4d frames  wrong frames %4u  worst %6u px (%4.1f%%)  skipped %5.1f of %5.1f draws/frame%s\n", name, frames, bad, worst, 100.0 * worst / (W * H),
           (double)(cull_skips() - s0) / frames, (double)(g_drawn - d0) / 2 / frames, bad ? "   <-- VISIBLE OBJECTS LOST" : "");
    if (bad && !s_quiet) printf("   first at frame %u, object %u\n", first, who);
    s_fail += bad != 0; fflush(stdout);
}
static void base(void) { cam[0] = 6509; cam[1] = 81.7; cam[2] = 3300; cyaw = 0; cpitch = 0; cfx = 1; }
static void st_still(int f) { (void)f; base(); }
static void st_rot(int f) { base(); cyaw = f * 0.13; cpitch = 0.2 * sin(f * 0.3); }
static void st_slow(int f) { base(); cyaw = f * 0.01; }
static void st_walk(int f) { base(); cam[2] += f * 0.35; cam[0] += 3 * sin(f * 0.05); cyaw = 0.4 * sin(f * 0.07); }
static void st_run(int f) { base(); cam[2] += f * 1.5 - 40; cam[0] += 20; cyaw = 1.2 * sin(f * 0.11); }
static void st_near(int f) { base(); cam[0] = 6512 + 0.3 * sin(f * 0.1); cam[2] = 3312.2 + 0.02 * f; cyaw = f * 0.03; }
static void st_zoom(int f) { base(); cam[0] += 20; cyaw = 0.5; cfx = f % 20 < 10 ? 1 : 5; }
static void st_ridge(int f) { base(); cam[0] = 6400; cam[1] = 84 + 14 * fabs(sin(f * 0.04)); cam[2] = 3250; cyaw = 0.6; cpitch = -0.05; }
static Obj *door, *car, *bigbuf; static Mesh *mb_small, *mb_dyn;
static void st_door(int f) { base(); cam[0] = 6500; cam[2] = 3160 + 2 * sin(f * 0.05); cyaw = 3.14159; door->p[0] = 6500 - 7 + (f % 40 >= 20 ? 16 : 0); }
static void st_car(int f) { base(); cam[0] = 6530; cam[2] = 3260; cyaw = 0; car->p[0] = 6490 + f * 1.1f; car->p[2] = 3275; }
static void st_hold(int f) { base(); cam[0] = 6530; cam[2] = 3260; cyaw = 0.05 * sin(f * .1); }
static UINT s_vbn; static float *s_vkeep;
static void st_edit(int f) {   // the mesh behind the wall gets new, far taller vertices in the same buffer (UpdateSubresource), then back
    base(); cam[0] = 6530; cam[2] = 3260; cyaw = 0.03 * sin(f * 0.1);
    if (f % 30 == 15 || f % 30 == 0) { for (UINT i = 0; i < s_vbn; i++) g_v[i * 3] = s_vkeep[i * 3], g_v[i * 3 + 1] = s_vkeep[i * 3 + 1] * (f % 30 == 15 ? 12.f : 1.f), g_v[i * 3 + 2] = s_vkeep[i * 3 + 2];
        if ((f / 30) & 1) {   // every other time through a copy, which the game may use as well
            D3D11_BUFFER_DESC bd = {s_vbn * 12, D3D11_USAGE_DEFAULT, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0}; D3D11_SUBRESOURCE_DATA sd = {g_v, 0, 0}; ID3D11Buffer *t; OK(ID3D11Device_CreateBuffer(dev, &bd, &sd, &t));
            ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)mb_dyn->vb, (ID3D11Resource *)t); ID3D11Buffer_Release(t);
        } else ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)mb_dyn->vb, 0, NULL, g_v, 0, 0);
        mb_dyn->hi[1] = f % 30 == 15 ? 48.f : 4.f; }
}
static void st_reuse(int f) {   // the buffer is destroyed and another mesh made, often at the same address
    base(); cam[0] = 6530; cam[2] = 3260; cyaw = 0.03 * sin(f * 0.1);
    if (f % 12 == 0) { Mesh *m = bigbuf->m; ID3D11Buffer_Release(m->vb); ID3D11Buffer_Release(m->ib); ID3D11DeviceContext_Flush(ctx); bigbuf->m = boxmesh(-4, 0, -4, 4, f % 24 ? 40 : 4, 4, 10); free(m); }
}
static void st_sway(int f) { base(); cam[0] = 6530; cam[2] = 3262; cyaw = 0.05 * sin(f * 0.1); float s[4] = {(float)(9 * sin(f * 0.02)), 0, 0, 0}; ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)swaycb, 0, NULL, s, 0, 0); }
static const char hlsl[] =
    "cbuffer A : register(b2) { row_major float4x4 P; float4 px0[3]; }; cbuffer B : register(b4) { float4 r[15]; }; cbuffer S : register(b6) { float4 sw; };\n"
    "float4 vs(float3 p : POSITION) : SV_Position { float4 q = float4(p, 1); return mul(float4(dot(r[4], q), dot(r[5], q), dot(r[6], q), 1), P); }\n"
    "float4 vsw(float3 p : POSITION) : SV_Position { float4 q = float4(p.x + sw.x * p.y * 0.3, p.yz, 1); return mul(float4(dot(r[4], q), dot(r[5], q), dot(r[6], q), 1), P); }\n"
    "cbuffer C : register(b0) { float4 col; }; float4 ps() : SV_Target { return col; }\n";
int main(int ac, char **av) {
    s_quiet = !(ac > 1 && !strcmp(av[1], "-v")); s_control = ac > 1 && !strcmp(av[1], "-control");
    if (ac > 1 && !strcmp(av[1], "-raw")) s_emul = 0;
    if (ac > 2 && !strcmp(av[1], "-part")) sscanf(av[2], "%d/%d", &s_part, &s_parts);
    if (ac > 1 && !strcmp(av[1], "-some")) s_only = 1, s_quiet = 0;
    g_log = tlog; g_ready = 1; g_v = malloc(12u << 20); g_i = malloc(12u << 20);
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0, got;
    OK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &fl, 1, D3D11_SDK_VERSION, &dev, &got, &ctx));
    device_hooks(dev);
    typedef HRESULT(WINAPI * d3dcompile_fn)(LPCVOID, SIZE_T, LPCSTR, const void *, void *, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **);
    d3dcompile_fn comp = (d3dcompile_fn)(void *)GetProcAddress(LoadLibraryA("d3dcompiler_47.dll"), "D3DCompile"); ID3DBlob *b, *e = NULL;
#define SH(en, t) do { if (FAILED(comp(hlsl, sizeof hlsl - 1, "t", NULL, NULL, en, t, 0, 0, &b, &e))) DIE("compile %s: %s", en, e ? (char *)ID3D10Blob_GetBufferPointer(e) : "?"); } while (0)
    SH("vs", "vs_5_0"); OK(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &vs));
    D3D11_INPUT_ELEMENT_DESC ie = {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};
    OK(ID3D11Device_CreateInputLayout(dev, &ie, 1, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), &il));
    SH("vsw", "vs_5_0"); OK(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &vs_sway));
    {   // what the shaders' positions are made of, read from their code
        static const char more[] = "cbuffer A : register(b2) { row_major float4x4 P; float4 px0[3]; }; cbuffer B : register(b4) { float4 r[15]; }; cbuffer S : register(b6) { float4 sw; }; Texture2D tx : register(t0); struct O { float4 c : COLOR; float4 n : NORMAL; float4 p : SV_Position; };\n"
            "float4 pr(float4 q) { return mul(float4(dot(r[4], q), dot(r[5], q), dot(r[6], q), 1), P); }\n"
            "O lit(float3 p : POSITION) { O o; float4 q = float4(p, 1); o.p = pr(q); float d = dot(p, sw.xyz); o.c = d * sw + tx.Load(int3(0, 0, 0)); o.n = o.c * d + sw.w; return o; }\n"          // light and texture, not in the position
            "O scale(float3 p : POSITION) { O o; o.p = pr(float4(p * r[12].xyz + r[13].xyz, 1)); o.c = sw; o.n = sw * 2; return o; }\n"   // unpacked by the object's rows
            "O height(float3 p : POSITION) { O o; p.y += tx.Load(int3(p.xz, 0)).x; o.p = pr(float4(p, 1)); o.c = o.n = 0; return o; }\n"  // terrain
            "O late(float3 p : POSITION) { O o; float4 q = float4(p, 1); o.p = pr(q); o.p.z += sw.x; o.c = o.n = 0; return o; }\n"        // moved after the projection
            "O branch(float3 p : POSITION) { O o; float4 q = float4(p, 1); [branch] if (sw.x > 0) q.x += p.y * sin(p.y); o.p = pr(q); o.c = o.n = 0; return o; }\n"   // the wind only as a condition
            "O loopy(float3 p : POSITION) { O o; float4 q = float4(p, 1); o.p = pr(q); float4 a = 0; [loop] for (int i = 0; i < 9; i++) a += r[i] * i; o.c = a; o.n = 0; return o; }\n"
            "O world(float3 p : POSITION) { O o; float4 q = float4(p, 1); o.p = mul(float4(dot(r[0], q), dot(r[1], q), dot(r[2], q), 1), P); o.c = o.n = 0; return o; }\n";
        static const struct { const char *n; int want; } u[] = {{"lit", 1}, {"scale", 1}, {"height", 0}, {"late", 0}, {"branch", 0}, {"world", 0}, {"loopy", -1}};   // -1: either (indexed constants)
        unsigned a2, a4; int bad = 0;
        if (!mo_shader(vs)->plain || mo_shader(vs_sway)->plain) { printf("FAILED: plain shader %d (1), swaying %d (0)\n", mo_shader(vs)->plain, mo_shader(vs_sway)->plain); bad = 1; }
        for (unsigned i = 0; i < sizeof u / sizeof *u; i++) {
            if (FAILED(comp(more, sizeof more - 1, "m", NULL, NULL, u[i].n, "vs_5_0", 0, 0, &b, &e))) { printf("shader %s: not compiled here (%s)\n", u[i].n, e ? (char *)ID3D10Blob_GetBufferPointer(e) : "?"); continue; }
            int g = cu_position(ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), &a2, &a4); printf("shader %-7s position from the matrices only: %d  rows cb2 %02x cb4 %04x%s\n", u[i].n, g, a2, a4, u[i].want >= 0 && g != u[i].want ? "  <-- FAILED" : ""); bad |= u[i].want >= 0 && g != u[i].want;
        }
        for (SIZE_T cut = 0; cut < ID3D10Blob_GetBufferSize(b); cut += 4) cu_position(ID3D10Blob_GetBufferPointer(b), cut, &a2, &a4);   // truncated: refused, not read past
        if (bad) return 1;
        if (ac > 1 && !strcmp(av[1], "-shaders")) return 0;
    }
    SH("ps", "ps_5_0"); OK(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps));
    D3D11_BUFFER_DESC bd = {112, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0}; OK(ID3D11Device_CreateBuffer(dev, &bd, NULL, &cb2)); bd.ByteWidth = 240; OK(ID3D11Device_CreateBuffer(dev, &bd, NULL, &cb4));
    D3D11_BUFFER_DESC pd = {16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0}; OK(ID3D11Device_CreateBuffer(dev, &pd, NULL, &pcb)); OK(ID3D11Device_CreateBuffer(dev, &pd, NULL, &swaycb));
    D3D11_TEXTURE2D_DESC td = {W, H, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
    for (int i = 0; i < 2; i++) { OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &rt[i])); OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)rt[i], NULL, &rtv[i])); }
    td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &stg));
    td.Usage = D3D11_USAGE_DEFAULT; td.CPUAccessFlags = 0; td.BindFlags = D3D11_BIND_DEPTH_STENCIL; td.Format = DXGI_FORMAT_R24G8_TYPELESS; D3D11_DEPTH_STENCIL_VIEW_DESC dv = {DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_DSV_DIMENSION_TEXTURE2D, 0, {{0}}};
    ID3D11Texture2D *dt; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &dt)); OK(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)dt, &dv, &dsv)); td.Width = td.Height = 256; OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &dt)); OK(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)dt, &dv, &shdsv));
    D3D11_DEPTH_STENCIL_DESC dd = {TRUE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_LESS_EQUAL}; OK(ID3D11Device_CreateDepthStencilState(dev, &dd, &dss)); dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO; dd.DepthFunc = D3D11_COMPARISON_EQUAL; OK(ID3D11Device_CreateDepthStencilState(dev, &dd, &dss_eq));
    D3D11_RASTERIZER_DESC rd = {D3D11_FILL_SOLID, D3D11_CULL_NONE}; rd.DepthClipEnable = TRUE; OK(ID3D11Device_CreateRasterizerState(dev, &rd, &rs));
    g_dev = dev; g_ctx = ctx; g_out_w = g_render_w = W; g_out_h = g_render_h = H; g_fsr_on = 1; g_running = 1; calls_hook();
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 6, 1, &swaycb);
    // the town: blocks of houses, long buildings with the origin at one end (their walls run past the camera), a hangar with a doorway, a ridge
    Mesh *house = boxmesh(-4, 0, -4, 4, 6, 4, 10), *longb = boxmesh(-1, 0, 0, 1, 9, 70, 10), *longn = boxmesh(-1, 0, -70, 1, 9, 0, 10), *ground = boxmesh(-900, -1, -900, 900, 0, 900, 10), *ridge = boxmesh(-90, 0, -10, 90, 16, 10, 10), *wall = boxmesh(-20, 0, -0.5f, 20, 12, 0.5f, 10), *vehicle = boxmesh(-6, 0, -2, 6, 5, 2, 10), *shed = boxmesh(-7, 0, -.3f, 7, 9, .3f, 10);
    for (int x = 0; x < 9; x++) for (int z = 0; z < 14; z++) add(house, 6440 + x * 16.f, 80, 3300 + z * 13.f, (x * 7 + z) * 0.37f);
    add(longn, 6517, 80, 3312, 0); add(longb, 6502, 80, 3270, 0); add(longn, 6500, 80, 3400, 0.05f); add(longb, 6536, 80, 3290, 0); add(ground, 6500, 80, 3300, 0); add(ridge, 6460, 80, 3290, 0.6f); add(wall, 6530, 80, 3284, 0);
    { float a[6][6] = {{-12, 0, -.4f, -4, 9, .4f}, {4, 0, -.4f, 12, 9, .4f}, {-4, 6, -.4f, 4, 9, .4f}, {-12, 0, -30, -11.5f, 9, 0}, {11.5f, 0, -30, 12, 9, 0}, {-12, 9, -30, 12, 9.4f, 0}}; mesh_begin(); for (int i = 0; i < 6; i++) boxgeo(a[i], a[i] + 3, 10); add(mesh_end(D3D11_USAGE_IMMUTABLE), 6500, 80, 3140, 0); }
    door = add(shed, 6493, 80, 3140.8f, 0); add(house, 6498, 80, 3130, 0.2f); add(house, 6504, 80, 3122, 0.9f); car = add(vehicle, 6450, 80, 3275, 0);
    { float l[3] = {-4, 0, -4}, h[3] = {4, 4, 4}; mesh_begin(); boxgeo(l, h, 10); s_vbn = g_nv; s_vkeep = malloc(g_nv * 12); memcpy(s_vkeep, g_v, g_nv * 12); mb_dyn = mesh_end(D3D11_USAGE_DEFAULT); add(mb_dyn, 6524, 80, 3292, 0); }
    bigbuf = add(boxmesh(-4, 0, -4, 4, 4, 4, 10), 6535, 80, 3292, 0); add(boxmesh(-1, 0, -1, 1, 11, 1, 10), 6545, 80, 3290, 0)->sway = 1; (void)mb_small; (void)nq;
    {   // does this driver drop predicated draws, and at which value? (pace_culling.h passes FALSE: dropped when no sample passed)
        int drops[2][2]; D3D11_QUERY_DESC pq = {D3D11_QUERY_OCCLUSION_PREDICATE, 0};
        for (int hid = 0; hid < 2; hid++) for (int val = 0; val < 2; val++) {
            ID3D11Predicate *pr; OK(ID3D11Device_CreatePredicate(dev, &pq, &pr)); base(); int keep = nob; static const float z4[4] = {0};
            D3D11_VIEWPORT mv = {0, 0, W, H, 0, 1}; ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv[0], dsv); ID3D11DeviceContext_RSSetViewports(ctx, 1, &mv); ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv[0], z4);
            ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, hid ? 0.f : 1.f, 0); ID3D11DeviceContext_OMSetDepthStencilState(ctx, dss, 0); ID3D11DeviceContext_RSSetState(ctx, rs);
            ID3D11DeviceContext_IASetInputLayout(ctx, il); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &pcb); ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
            g_cull = CU_OFF; ORIG(Begin, ctx)(ctx, (ID3D11Asynchronous *)pr); pass(cam, 0.3, 0, 1, 1.0 * W / H, 0.1, 1); ORIG(End, ctx)(ctx, (ID3D11Asynchronous *)pr);
            ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv[0], z4); ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 1.f, 0);
            ID3D11DeviceContext_SetPredication(ctx, pr, val); (void)keep;
            for (int i = 0; i < 1; i++) { UINT st = 12, of = 0; ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &ob[130].m->vb, &st, &of); ID3D11DeviceContext_IASetIndexBuffer(ctx, ob[130].m->ib, DXGI_FORMAT_R32_UINT, 0); ORIG(DrawIndexed, ctx)(ctx, ob[130].m->n, 0, 0); }
            ID3D11DeviceContext_SetPredication(ctx, NULL, FALSE); grab(0); int n = 0; for (int i = 0; i < W * H; i++) n += px[0][i] != 0; drops[hid][val] = !n; ID3D11Predicate_Release(pr);
        }
        printf("predication: samples passed -> dropped at FALSE %d, TRUE %d; none passed -> dropped at FALSE %d, TRUE %d  %s\n", drops[0][0], drops[0][1], drops[1][0], drops[1][1],
               !drops[0][0] && drops[1][0] && drops[0][1] && !drops[1][1] ? "(works as Direct3D defines it)" : "(NOT IMPLEMENTED BY THIS DRIVER: the pictures below prove nothing about skipping)");
        if (ac > 1 && !strcmp(av[1], "-pred")) return 0;
    }
    if (ac > 1 && !strcmp(av[1], "-measure")) {   // the draw test (pace_measure.h) in the town: what it says showed nothing against the picture
        unsigned held[ME_STEPS] = {0}; int shown = 0, all = 0; static unsigned char is[401];
        g_running = 1; g_me_settle = 150; g_me_look = 200; me_click(); g_me.due = 0;
        for (int f = 0; g_me.on && f < 200000; f++) { base(); g_cull = CU_OFF; g_drawn = 0; int step = g_me.step, on = g_me.on; scene(0); ID3D11DeviceContext_Flush(ctx); if (on == 2) held[step] = g_me.held[step]; if (!all) { grab(0); all = (int)g_drawn; for (int i = 0; i < W * H; i++) is[px[0][i] & 0xffff] = 1; for (int i = 1; i < 401; i++) shown += is[i]; } g_frame++; me_frame(); cull_frame(); }
        unsigned draws = 0, none = 0; for (int i = 0; i < MC_N; i++) { draws += g_me.k[i].draws; none += g_me.k[i].none; }
        int main_ = (int)(draws / g_me.looks), hid = (int)(none / g_me.looks), sh = (int)(g_me.shadow_draws / g_me.looks), ok = !g_me.on && main_ + sh == all && hid <= main_ - shown && hid * 2 > main_ - shown && !held[ME_PLAIN] && held[ME_VIEW] && held[ME_CARD] && held[ME_SHADOW] && held[ME_BOTH] > held[ME_VIEW];
        printf("%s: %d draws in the main view, %d of them in the picture, %d said to show nothing; %d into the shadows; %ls\n", ok ? "ok" : "FAILED", main_, shown, hid, sh, g_me.text);
        for (int i = 0; i < ME_STEPS; i++) printf("  step %d: %.3f ms a frame, %.0f draws held back\n", i, g_me.sum_every[i] / g_me.rounds[i], g_me.held[i] / (double)g_me.frames[i]);
        return !ok;
    }
    run("warm-up: slow turn", 220, st_slow);
    for (s_prepass = 0; s_prepass < 2; s_prepass++) {
        printf("-- %s\n", s_prepass ? "with a depth prepass" : "front to back, no prepass");
        run("stationary camera", 60, st_still); run("rapid rotation", 150, st_rot); run("walking the street", 200, st_walk); run("running past long buildings", 90, st_run);
        run("walls within arm's reach", 120, st_near); run("looking over a ridge", 120, st_ridge); run("zooming (FOV 1x / 5x)", 80, st_zoom);
        run("through a doorway, door opening and closing", 120, st_door); run("vehicle crossing in front", 80, st_car); run("vertex buffer rewritten in place", 121, st_edit); run("mesh freed, another in its place", 120, st_reuse); run("swaying mesh", 160, st_sway); run("standing guard", 160, st_hold);
    }
    { UINT64 a0 = g_cu_total_audits; s_mode = CU_VERIFY; run("Verify mode", 160, st_hold); printf("Verify: %llu verdicts checked against the real draws, %u false\n", (unsigned long long)(g_cu_total_audits - a0), g_cu_false); if (g_cu_false || (s_nrun % s_parts == s_part && g_cu_total_audits == a0)) s_fail++; }
    if (s_emul && !s_control && (!g_cu_total_skips || !s_dropped)) { printf("FAILED: the cull never skipped anything\n"); s_fail++; }
    if (!s_emul) printf("driver's own predication: self-test %d, %llu draws skipped\n", g_cu_pred, (unsigned long long)g_cu_total_skips);
    printf("hidden verdicts asked again: %u, miscounted by the software driver: %u\n", s_again, s_differ);
    printf("draws really dropped: %u, false verdicts: %u\n", s_dropped, g_cu_false);
    printf(s_fail ? "\n%d scenarios lost visible objects\n" : "\nall scenarios identical to the reference\n", s_fail);
    return s_fail != 0;
}
