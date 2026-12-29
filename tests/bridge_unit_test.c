// The parts of pace_bridge.c on their own, against known answers. unit_test.exe [folder with the helper: also 2,000 real frames]
// Without the folder no helper runs: its fences are signalled from here and the "upscaled" picture is ours. Needs a GPU.
#include "../pace_bridge.c"
#include <psapi.h>
#include <stdarg.h>

static int swaps, fails;
void pace_engine_swap(void) { swaps++; }
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)
static void say(const char *f, ...) { va_list a; va_start(a, f); printf("  "); vprintf(f, a); printf("\n"); va_end(a); }
static double rnd(void) { static unsigned s = 7; s = s * 1664525 + 1013904223; return (s >> 8) / 16777216.0; }
static ID3D11Device *dev;
static ID3D11DeviceContext *ctx;
static HWND wnd;

// ---- Pictures
static ID3D11Texture2D *tex(UINT w, UINT h, DXGI_FORMAT f, UINT bind, const void *data, UINT pitch) {
    D3D11_TEXTURE2D_DESC d = {w, h, 1, 1, f, {1, 0}, D3D11_USAGE_DEFAULT, bind, 0, 0};
    D3D11_SUBRESOURCE_DATA s = {data, pitch, 0};
    ID3D11Texture2D *t = NULL;
    ID3D11Device_CreateTexture2D(dev, &d, data ? &s : NULL, &t);
    CHECK(t, "no %ux%u texture of format %d", w, h, f);
    return t;
}
static void *read_back(ID3D11Texture2D *t, UINT size) {   // rows without padding; free it
    D3D11_TEXTURE2D_DESC d = texture_desc(RES(t));
    ID3D11Texture2D *s = NULL;
    D3D11_MAPPED_SUBRESOURCE m;
    char *out = calloc(d.Width * d.Height, size);
    d.BindFlags = d.MiscFlags = 0; d.Usage = D3D11_USAGE_STAGING; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Device_CreateTexture2D(dev, &d, NULL, &s);
    ID3D11DeviceContext_CopyResource(ctx, RES(s), RES(t));
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, RES(s), 0, D3D11_MAP_READ, 0, &m))) {
        for (UINT y = 0; y < d.Height; y++) memcpy(out + y * d.Width * size, (char *)m.pData + y * m.RowPitch, d.Width * size);
        ID3D11DeviceContext_Unmap(ctx, RES(s), 0);
    } else CHECK(0, "no read back");
    DROP(s);
    return out;
}
static float half(uint16_t h) {
    int e = h >> 10 & 31, m = h & 1023;
    float v = e ? ldexpf((float)(1024 + m), e - 25) : ldexpf((float)m, -24);
    return h & 0x8000 ? -v : v;
}
static ID3D11ShaderResourceView *view(ID3D11Texture2D *t) {
    ID3D11ShaderResourceView *v = NULL;
    ID3D11Device_CreateShaderResourceView(dev, RES(t), NULL, &v);
    return v;
}

// ---- The bridge without a helper
static void open_bridge(UINT w, UINT h) {
    wchar_t none[] = L"none";
    pfg_stop();
    g_log = say;
    ID3D11DeviceContext_QueryInterface(ctx, &IID_ID3D11DeviceContext4, (void **)&g_ctx);
    g_dev = dev; ID3D11Device_AddRef(dev);
    g_game_window = wnd; g_w = w; g_h = h; g_frame = 0;
    pfg_set_upscaling(0, 0, 0); use_sr(); forget();
    g_scene = g_begun = g_writable = g_vpd_set = g_reactive_clean = 0; g_first = 1;
    CHECK(start(DXGI_FORMAT_R8G8B8A8_UNORM, none, none, 0) == 0, "a helper called none started");
    g_link->state = LINK_READY; g_link->max_generate = 1; g_link->want_generator = LINK_GEN_AMD; g_link->most_render_w = w; g_link->most_render_h = h;
    for (int i = F_UPSCALED; i <= F_READ; i++) ID3D11DeviceContext4_Signal(g_ctx, g_f[i], 1u << 30);   // all done in advance
    ID3D11DeviceContext_Flush(ctx);
    CHECK(g_layers_ok, "a shader is missing");
    g_link->presented = 1u << 30;
    g_active = 1;
}

// ---- Camera, motion, depth
typedef struct { double eye[3], yaw, pitch; } Cam;
static const double ZN = 0.05, ZF = 12000, FX = 1.2, FY = 2.1;
static void axes(const Cam *c, double r[3][3]) {   // right, up, forward
    double cy = cos(c->yaw), sy = sin(c->yaw), cp = cos(c->pitch), sp = sin(c->pitch);
    double m[3][3] = {{cy, 0, -sy}, {-sy * sp, cp, -cy * sp}, {sy * cp, sp, cy * cp}};
    memcpy(r, m, sizeof m);
}
static void camera(const Cam *c, double vp[16]) {
    double r[3][3], a = ZF / (ZF - ZN);
    axes(c, r);
    for (int k = 0; k < 4; k++) {
        double v[3];
        for (int i = 0; i < 3; i++) v[i] = k < 3 ? r[i][k] : -(r[i][0] * c->eye[0] + r[i][1] * c->eye[1] + r[i][2] * c->eye[2]);
        vp[k] = FX * v[0]; vp[4 + k] = FY * v[1]; vp[8 + k] = a * v[2] - (k == 3 ? a * ZN : 0); vp[12 + k] = v[2];
    }
}
static double g_top = 1;   // the world is drawn into depths 0 to this, the sky is at 1
static void motion_case(const char *name, UINT w, UINT h, UINT rw, UINT rh, Cam was, Cam is, int in_double, float jx, float jy, double limit) {
    open_bridge(w, h);
    UINT dw = rw + 8, dh = rh + 3;   // larger than the render, as Arma's is
    uint32_t *d = malloc(dw * dh * 4);
    double a = ZF / (ZF - ZN);
    for (UINT i = 0; i < dw * dh; i++) {
        double z = exp(log(1.0) + rnd() * log(3000.0));
        d[i] = rnd() < 0.05 ? 0xffffff : (uint32_t)(a * (1 - ZN / z) * g_top * 16777215 + 0.5);
    }
    ID3D11Texture2D *depth = tex(dw, dh, DXGI_FORMAT_R24G8_TYPELESS, D3D11_BIND_DEPTH_STENCIL, d, dw * 4), *low = tex(rw, rh, DXGI_FORMAT_R8G8B8A8_UNORM, 0, NULL, 0),
                    *bb = tex(w, h, DXGI_FORMAT_R8G8B8A8_UNORM, 0, NULL, 0);
    double vp[16];
    float f[16], x, y;
    pfg_set_upscaling(rw < w, rw, rh);
    pfg_set_depth_range(0, (float)g_top);
    for (int n = 0; n < 2; n++) {
        camera(n ? &is : &was, vp);
        for (int i = 0; i < 16; i++) f[i] = (float)vp[i];
        pfg_next_jitter(&x, &y);
        pfg_use_jitter(jx, jy);
        if (in_double) pfg_set_camera(vp);
        if (rw < w) pfg_take_scene_from(RES(low), RES(bb), RES(depth), f);
        else pfg_take_scene(RES(bb), RES(depth), f);
        if (!n) pfg_hand_over(RES(bb));
    }
    uint16_t *m = read_back(g_t[P_MOTION], 4);
    float *o = read_back(g_t[P_DEPTH], 4);
    double r0[3][3], r1[3][3], worst = 0, most = 0, sum = 0;
    axes(&was, r0); axes(&is, r1);
    int depth_bad = 0;
    unsigned counted = 0;
    for (UINT py = 0; py < rh; py++) for (UINT px = 0; px < rw; px++) {
        UINT sx = jx < 0 && px == rw - 1 ? px - 1 : px, sy = jy < 0 && py == rh - 1 ? py - 1 : py;
        double dd = (d[sy * dw + sx] & 0xffffff) / 16777215.0 / (float)g_top, z = 0;
        dd = fmin(dd, 1); z = a * ZN / (a - dd);
        if (fabs(o[py * w + px] - dd) > (g_top < 1 ? 2e-7 : 1e-7)) depth_bad++;
        double cx = sx + 0.5 - jx, cy = sy + 0.5 - jy, v[3] = {(cx / rw * 2 - 1) / FX * z, (1 - cy / rh * 2) / FY * z, z}, p[3], q[3];
        for (int k = 0; k < 3; k++) p[k] = r1[0][k] * v[0] + r1[1][k] * v[1] + r1[2][k] * v[2] + (is.eye[k] - was.eye[k]);
        for (int k = 0; k < 3; k++) q[k] = r0[k][0] * p[0] + r0[k][1] * p[1] + r0[k][2] * p[2];
        double ex = (FX * q[0] / q[2] + 1) / 2 * rw - cx, ey = (1 - FY * q[1] / q[2]) / 2 * rh - cy;
        if (q[2] <= 0 || hypot(ex, ey) > 60) continue;   // half floats get coarse there
        double e = hypot(half(m[2 * (py * w + px)]) - ex, half(m[2 * (py * w + px) + 1]) - ey);
        worst = fmax(worst, e); most = fmax(most, hypot(ex, ey)); sum += e; counted++;
    }
    printf("motion, %-46s up to %5.1f px, wrong by at most %.4f px, %.5f on average\n", name, most, worst, sum / counted);
    CHECK(worst < limit && counted > rw * rh / 2, "motion %s", name);
    CHECK(!depth_bad, "%d depths differ", depth_bad);
    LinkFrame *lf = &g_link->frame[1];
    CHECK(lf->jitter_x == jx && lf->render_w == rw && lf->render_h == rh && lf->flags == (rw < w ? LINK_UPSCALE : 0), "record %u", lf->flags);
    CHECK(fabsf(lf->view[3]) + fabsf(lf->view[7]) + fabsf(lf->view[15]) < 1e-4, "the view is not about its eye");
    free(m); free(o); free(d);
    DROP(depth); DROP(low); DROP(bb);
}
static void motion_tests(void) {
    Cam still = {{3, 2, 1}, .4, -.1}, far_off = {{10240.3, 120.7, 9871.9}, 2.2, .05}, c;
    motion_case("no move", 1280, 720, 1280, 720, still, still, 1, 0, 0, 0.01);
    motion_case("no move, jitter, half size", 1280, 720, 640, 360, still, still, 1, -.37f, -.21f, 0.01);
    c = still; c.yaw += .02; c.pitch -= .01;
    motion_case("turn", 1280, 720, 1280, 720, still, c, 1, 0, 0, 0.05);
    motion_case("turn, jitter, 0.59 size", 1720, 720, 1015, 425, still, c, 1, .41f, -.33f, 0.05);
    c = still; c.eye[0] += .3; c.eye[2] += .25; c.yaw -= .015;
    motion_case("walk and turn, jitter, half size", 1280, 720, 640, 360, still, c, 1, -.12f, .44f, 0.05);
    c = far_off;
    motion_case("no move 14 km out", 3440, 1440, 1720, 720, far_off, c, 1, -.3f, .2f, 0.01);
    c.eye[0] += .3; c.eye[1] -= .05; c.eye[2] -= .4; c.yaw += .012;
    motion_case("walk and turn 14 km out, jitter", 3440, 1440, 1720, 720, far_off, c, 1, -.3f, -.2f, 0.05);
    c = still; c.eye[0] += .3; c.yaw += .01;
    motion_case("matrix in float only, near the origin", 1280, 720, 640, 360, still, c, 0, .1f, .2f, 0.05);
    g_top = .999;
    motion_case("the same, world up to depth 0.999", 1280, 720, 640, 360, still, c, 1, .1f, .2f, 0.05);
    pfg_set_depth_range(.999f, 1); CHECK(g_range[1] == .999f, "the sky's range taken for the world's");
    g_top = 1; pfg_set_depth_range(0, 1);
    // a depth buffer or a camera that cannot be used: no motion, and the first frame of all is a cut
    static const float zero[16] = {0};
    open_bridge(320, 200);
    ID3D11Texture2D *other = tex(320, 200, DXGI_FORMAT_R32_TYPELESS, D3D11_BIND_DEPTH_STENCIL, NULL, 0), *good = tex(320, 200, DXGI_FORMAT_R24G8_TYPELESS, D3D11_BIND_DEPTH_STENCIL, NULL, 0),
                    *bb = tex(320, 200, DXGI_FORMAT_R8G8B8A8_UNORM, 0, NULL, 0);
    for (int i = 0; i < 6; i++) {
        double vp[16];
        float f[16];
        camera(&still, vp);
        still.yaw += .01;
        for (int k = 0; k < 16; k++) f[k] = (float)vp[k];
        pfg_take_scene(RES(bb), RES(i < 3 ? other : good), i < 3 ? f : zero);
        CHECK(!!(g_link->frame[i % 4].flags & LINK_CUT) == (i == 0), "cut at frame %d: flags %u", i, g_link->frame[i % 4].flags);
        uint32_t *m = read_back(g_t[P_MOTION], 4), any = 0;
        for (int k = 0; k < 320 * 200; k++) any |= m[k] & 0x7fff7fff;
        CHECK(!any, "motion without a camera or depth");
        free(m);
        pfg_hand_over(RES(bb));
    }
    pfg_hand_over(RES(bb));
    CHECK(g_link->frame[2].flags == LINK_NO_SCENE && g_link->frame[2].render_w == 320, "a menu frame: flags %u", g_link->frame[2].flags);
    DROP(other); DROP(good); DROP(bb);
    // relative matrices see the same as the whole ones
    double a[16], b[16];
    float ra[16], rb[16];
    c = far_off; c.eye[0] += .3; c.eye[2] -= .4; c.yaw += .012;
    camera(&far_off, a); camera(&c, b);
    pfg_near_eye(b, a, ra, rb);
    double flat[16] = {1, 0, 0, 5, 0, 1, 0, 6, 0, 0, 1, 7, 0, 0, 0, 1};
    for (int i = 0; i < 100; i++) {
        double p[3] = {rnd() * 50 - 25, rnd() * 50 - 25, rnd() * 50 - 25}, big = 0;
        for (int r = 0; r < 4; r++)
            big = fmax(big, fabs(a[4 * r] * (p[0] + c.eye[0]) + a[4 * r + 1] * (p[1] + c.eye[1]) + a[4 * r + 2] * (p[2] + c.eye[2]) + a[4 * r + 3] -
                                 (rb[4 * r] * p[0] + rb[4 * r + 1] * p[1] + rb[4 * r + 2] * p[2] + rb[4 * r + 3])));
        CHECK(big < 1e-4, "camera_rel is off by %g", big);
    }
    pfg_near_eye(flat, flat, ra, rb);
    CHECK(ra[3] == 5 && ra[7] == 6 && ra[11] == 7 && rb[15] == 1, "a matrix without an eye was moved");
}

// ---- Jitter
static void jitter_tests(void) {
    open_bridge(3440, 1440);
    ID3D11Texture2D *bb = tex(3440, 1440, DXGI_FORMAT_R8G8B8A8_UNORM, 0, NULL, 0);
    float x, y, ax, ay, first[2] = {0};
    pfg_next_jitter(&x, &y);
    CHECK(x == 0 && y == 0, "jitter without upscaling");
    pfg_hand_over(RES(bb));
    pfg_set_upscaling(1, 1720, 720);
    static const float H2[4] = {0, -.25f, .25f, -.375f};
    for (int i = 1; i < 70; i++) {
        pfg_jitter_ahead(2, &ax, &ay);
        float nx, ny;
        pfg_jitter_ahead(0, &nx, &ny);
        pfg_next_jitter(&x, &y);
        CHECK(x == nx && y == ny && fabsf(x) <= .5f && fabsf(y) <= .5f, "jitter %d", i);
        if (i >= 32 && i < 36) CHECK(fabsf(x - H2[i - 32]) < 1e-6f, "frame %d: x %f", i, x);   // 32 phases at half size
        if (i == 3) { first[0] = x; first[1] = y; }
        if (i == 35) CHECK(x == first[0] && y == first[1], "no repeat after 32 frames");
        pfg_hand_over(RES(bb));
    }
    pfg_set_upscaling(1, 1000, 500);   // nothing asked for in this frame yet: at once
    CHECK(g_render_w == 1000, "render size");
    pfg_next_jitter(&x, &y);
    pfg_set_upscaling(0, 0, 0);
    CHECK(g_upscale && g_render_w == 1000, "upscaling changed within a frame");
    pfg_hand_over(RES(bb));
    CHECK(!g_upscale && g_render_w == 3440, "upscaling did not change with the next frame");
    DROP(bb);
}

// ---- The layers
enum { RW = 320, RH = 180, OW = 640, OH = 360 };
static float rc[RH][RW][4], rd[RH][RW], oc[OH][OW][4], od[OH][OW], lw[2][RH][RW][4], low[2][OH][OW][4];
static uint8_t scene[RH][RW][4], up[OH][OW][4];
static uint32_t gd[RH][RW];
static void clear_layers(void) {
    memset(rc, 0, sizeof rc); memset(oc, 0, sizeof oc); memset(lw, 0, sizeof lw); memset(low, 0, sizeof low);
    for (int y = 0; y < RH; y++) for (int x = 0; x < RW; x++) { rd[y][x] = 1; gd[y][x] = (uint32_t)(.99 * 16777215); for (int k = 0; k < 4; k++) scene[y][x][k] = 100; }
    for (int y = 0; y < OH; y++) for (int x = 0; x < OW; x++) { od[y][x] = 1; for (int k = 0; k < 4; k++) up[y][x][k] = 100; }
}
typedef struct { uint8_t (*bb)[OW][4], (*up)[OW][4], (*scene)[OW][4], (*reactive)[OW]; } Out;
static void free_out(Out *o) { free(o->bb); free(o->up); free(o->scene); free(o->reactive); }
static Out layers(int gun, int lens, float jx, float jy) {   // one frame with the pictures above
    enum { HALF4 = DXGI_FORMAT_R32G32B32A32_FLOAT };
    ID3D11Texture2D *t[13] = {
        tex(RW, RH, DXGI_FORMAT_R8G8B8A8_UNORM, 0, scene, RW * 4), tex(OW, OH, DXGI_FORMAT_R8G8B8A8_UNORM, 0, NULL, 0), tex(RW, RH, DXGI_FORMAT_R24G8_TYPELESS, D3D11_BIND_DEPTH_STENCIL, gd, RW * 4),
        tex(RW, RH, HALF4, D3D11_BIND_SHADER_RESOURCE, rc, RW * 16), tex(RW, RH, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, rd, RW * 4),
        tex(OW, OH, HALF4, D3D11_BIND_SHADER_RESOURCE, oc, OW * 16), tex(OW, OH, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, od, OW * 4),
        tex(RW, RH, HALF4, D3D11_BIND_SHADER_RESOURCE, lw[0], RW * 16), tex(RW, RH, HALF4, D3D11_BIND_SHADER_RESOURCE, lw[1], RW * 16),
        tex(OW, OH, HALF4, D3D11_BIND_SHADER_RESOURCE, low[0], OW * 16), tex(OW, OH, HALF4, D3D11_BIND_SHADER_RESOURCE, low[1], OW * 16)};
    ID3D11ShaderResourceView *v[13] = {0};
    double vp[16];
    Cam c = {{0}, 0, 0};
    float x, y;
    camera(&c, vp);
    for (int i = 3; i < 11; i++) v[i] = view(t[i]);
    if (gun) pfg_weapon_layer(v[3], v[4], v[5], v[6]);
    if (lens) pfg_scope_layer(v[7], v[8], v[9], v[10]);
    ID3D11DeviceContext_UpdateSubresource(ctx, RES(g_t[P_UP0 + (g_frame & 1)]), 0, NULL, up, OW * 4, 0);
    pfg_next_jitter(&x, &y);
    pfg_use_jitter(jx, jy);
    pfg_set_camera(vp);
    int n = g_frame & 1;
    pfg_take_scene_from(RES(t[0]), RES(t[1]), RES(t[2]), NULL);
    Out o = {read_back(t[1], 4), read_back(g_t[P_UP0 + n], 4), read_back(g_t[P_SCENE], 4), read_back(g_t[P_REACTIVE], 1)};
    pfg_hand_over(RES(t[1]));
    for (int i = 0; i < 11; i++) { DROP(v[i]); DROP(t[i]); }
    return o;
}
static int near8(int a, double b, double by) { return fabs(a - b) <= by; }
static void px(float *c, float r, float g, float b, float a) { c[0] = r; c[1] = g; c[2] = b; c[3] = a; }
static int marked(uint8_t (*r)[OW]) { int n = 0; for (int y = 0; y < RH; y++) for (int x = 0; x < RW; x++) n += r[y][x] > 200; return n; }
static void fill_tests(void) {
    open_bridge(OW, OH);
    pfg_set_upscaling(1, RW, RH);
    pfg_set_sharpness(0);
    Out o;
    // a line of 1 pixel on glass that covers a tenth, with a bright halo beside it 2 pixels to the right; behind another thing at x >= 250
    static const int want[3] = {160 * 5, 160 * 4, 160 * 1};   // modes 0 and 1 also mark the line's two ends: added below
    static const int ends[3] = {4, 2, 0};
    for (int mode = 0; mode < 3; mode++) {
        clear_layers();
        for (int y = 5; y < 175; y++) for (int x = 60; x < 300; x++) {
            px(rc[y][x], .05f, .05f, .05f, .1f);
            rd[y][x] = .5f; gd[y][x] = (uint32_t)((x >= 250 ? .4 : .5) * 16777215);
        }
        for (int y = 10; y < 170; y++) {
            px(rc[y][100], 0, 0, 0, .9f);
            px(rc[y][270], 0, 0, 0, .9f);   // hidden: stays
            for (int k = 0; k < 3; k++) { scene[y][100][k] = 10; scene[y][270][k] = 10; scene[y][102][k] = 160; }
        }
        pfg_set_scope_outline(mode);
        o = layers(1, 0, 0, 0);
        CHECK(near8(o.scene[50][100][1], mode < 2 ? 100 : 100, 1), "mode %d: the line became %d", mode, o.scene[50][100][1]);
        CHECK(o.scene[50][102][1] == (mode == 2 ? 160 : 100), "mode %d: the halo became %d", mode, o.scene[50][102][1]);
        CHECK(o.scene[50][270][1] == 10, "a hidden line was filled");
        CHECK(near8(o.reactive[50][100], 229.5, .5) && near8(o.reactive[50][80], 229.5, .5) && o.reactive[50][20] == 0 && o.reactive[50][270] == 0, "mode %d: reactive %d %d %d %d", mode,
              o.reactive[50][100], o.reactive[50][80], o.reactive[50][20], o.reactive[50][270]);
        int changed = 0;
        uint8_t *m = read_back(g_t[mode < 2 ? P_SPREAD : P_MARKS], 1);
        for (int i = 0; i < OW * RH; i++) changed += i % OW < RW && (m[i] & 1);
        free(m);
        CHECK(changed == want[mode] + ends[mode] * 1, "mode %d fills %d pixels, not %d", mode, changed, want[mode] + ends[mode]);
        free_out(&o);
    }
    clear_layers();
    o = layers(0, 0, 0, 0);
    CHECK(!marked(o.reactive), "reactive is left over");
    CHECK(!memcmp(o.bb, up, sizeof up) && !memcmp(o.up, up, sizeof up), "without layers or sharpening the upscaled picture changed");
    free_out(&o);
    // the lens: the world comes through at 0.8, a line of the reticle at 0.1; outside the lens nothing
    for (int y = 20; y < 160; y++) for (int x = 80; x < 240; x++) {
        float s = x == 150 ? .1f : .8f;
        px(lw[0][y][x], s + .02f, s + .02f, s + .02f, 1); px(lw[1][y][x], .02f, .02f, .02f, 1);
        if (x == 150) scene[y][x][0] = scene[y][x][1] = scene[y][x][2] = 12;
    }
    for (int y = 40; y < 320; y++) for (int x = 160; x < 480; x++) {
        float s = x == 300 ? .2f : .8f;
        px(low[0][y][x], s + .02f, s + .02f, s + .02f, 1); px(low[1][y][x], .02f, .02f, .02f, 1);
    }
    o = layers(0, 1, 0, 0);
    CHECK(near8(o.scene[90][150][1], 100, 1), "the lens line in the scene is %d", o.scene[90][150][1]);
    CHECK(!marked(o.reactive), "a lens alone marks reactive");
    CHECK(near8(o.bb[180][300][1], 25, 1) && o.bb[180][301][1] == 100 && o.bb[180][20][1] == 100 && o.bb[180][161][1] == 100 && o.bb[180][159][1] == 100,
          "the reticle: %d %d %d %d", o.bb[180][300][1], o.bb[180][301][1], o.bb[180][161][1], o.bb[180][159][1]);
    CHECK(o.up[180][300][1] == 100, "the reticle is in the picture for frame generation");
    free_out(&o);
    // a thick post is a line too, the shade at the lens's rim is none: it is in the scene already
    for (int y = 20; y < 160; y++) for (int x = 80; x < 240; x++) { float v = x < 88 ? .1f * (x - 79) : x >= 180 && x < 187 ? .1f : .8f; px(lw[0][y][x], v + .02f, v + .02f, v + .02f, 1); }
    for (int y = 40; y < 320; y++) for (int x = 160; x < 480; x++) { float v = x < 176 ? .05f * (x - 159) : x >= 360 && x < 374 ? .1f : .8f; px(low[0][y][x], v + .02f, v + .02f, v + .02f, 1); }
    for (int y = 20; y < 160; y++) for (int x = 180; x < 187; x++) scene[y][x][1] = 12;
    o = layers(0, 1, 0, 0);
    CHECK(near8(o.scene[90][183][1], 100, 1) && near8(o.bb[180][367][1], 12.5, 1), "a thick post: %d %d", o.scene[90][183][1], o.bb[180][367][1]);
    CHECK(o.scene[90][82][1] == 100 && o.bb[180][164][1] == 100, "the lens's rim: %d %d", o.scene[90][82][1], o.bb[180][164][1]);
    free_out(&o);
    // a red dot sight: under its thin solid rim, with the sky over it, the dark border of the glass is no line; its dot is one
    clear_layers();
    for (int y = 80; y < 160; y++) for (int x = 80; x < 240; x++) { int dot = y >= 119 && y < 122 && x >= 159 && x < 162; if (y < 85) { px(rc[y][x], .05f, .05f, .05f, 2); rd[y][x] = .5f; } else px(rc[y][x], 0, 0, 0, y < 90 || dot ? .9f : .03f); gd[y][x] = (uint32_t)(.5 * 16777215); if (y < 90 || dot) scene[y][x][1] = 12; }
    for (int y = 80; y < 160; y++) for (int x = 80; x < 240; x++) rd[y][x] = .5f;
    for (int y = 160; y < 320; y++) for (int x = 160; x < 480; x++) { px(oc[y][x], .05f * (y < 170), .05f * (y < 170), .05f * (y < 170), y < 170 ? 2 : y < 180 ? .9f : .03f); od[y][x] = .5f; }
    o = layers(1, 0, 0, 0);
    CHECK(o.scene[87][130][1] == 12 && o.scene[120][160][1] == 100, "a sight's glass: border %d, dot %d", o.scene[87][130][1], o.scene[120][160][1]);
    CHECK(o.bb[174][260][1] == 100, "nothing laid over the border of a sight's glass: %d", o.bb[174][260][1]);
    free_out(&o);
}
static void gun_tests(void) {
    // an opaque gun, tilted in depth, HDR 0.5 in the render picture, shown by Arma as 180; at output size a pattern on it
    Out o;
    clear_layers();
    for (int y = 60; y < 120; y++) for (int x = 100; x < 200; x++) {
        float v = (x / 10) & 1 ? .5f : .25f;   // two tones, so that Arma's curve shows: 180 and 90 = straight
        px(rc[y][x], v, v, v, 2);
        rd[y][x] = .3f + x * 1e-4f; gd[y][x] = (uint32_t)(rd[y][x] * 16777215);
        for (int k = 0; k < 3; k++) scene[y][x][k] = v == .5f ? 180 : 90;
    }
    for (int y = 120; y < 240; y++) for (int x = 200; x < 400; x++) {
        float v = ((x / 2 / 10) & 1 ? .5f : .25f) * ((x & 1) ? 1.1f : .9f);
        px(oc[y][x], v, v, v, 2);
        od[y][x] = .3f + (x + .5f) / 2 * 1e-4f - .5e-4f;
    }
    o = layers(1, 0, 0, 0);
    int bright = o.bb[180][211][1], dark = o.bb[180][212][1];   // the middle of a bright stripe: 110..119 -> 220..239
    bright = o.bb[180][231][1]; dark = o.bb[180][230][1];
    CHECK(near8(bright, 198, 4) && near8(dark, 162, 4), "the gun's detail is %d and %d, not 198 and 162", bright, dark);
    CHECK(o.bb[180][100][1] == 100 && o.bb[100][300][1] == 100, "beside the gun %d %d", o.bb[180][100][1], o.bb[100][300][1]);
    CHECK(o.up[180][231][1] == 100, "the gun is in the picture for frame generation");
    free_out(&o);
    // the redraw is wrong at output size (twice as bright): no detail from it
    for (int y = 120; y < 240; y++) for (int x = 200; x < 400; x++) for (int k = 0; k < 3; k++) oc[y][x][k] *= 2;
    o = layers(1, 0, 0, 0);
    CHECK(near8(o.bb[180][231][1], 180, 3) && near8(o.bb[180][230][1], 180, 3), "a wrong redraw gives %d %d", o.bb[180][230][1], o.bb[180][231][1]);
    free_out(&o);
    // the scene has something else there: the gun is hidden
    for (int y = 60; y < 120; y++) for (int x = 100; x < 200; x++) gd[y][x] = (uint32_t)(.2 * 16777215);
    o = layers(1, 0, 0, 0);
    CHECK(o.bb[180][231][1] == 100, "a hidden gun is drawn");
    free_out(&o);

    // Arma's depths: the gun in 0 to 0.011, the world from there to 0.999
    for (int hidden = 0; hidden < 2; hidden++) {
        clear_layers();
        for (int y = 60; y < 120; y++) for (int x = 100; x < 200; x++) {
            px(rc[y][x], .5f, .5f, .5f, 2); rd[y][x] = .0105f; gd[y][x] = (uint32_t)((hidden ? .5 : .0105) * 16777215);
            for (int k = 0; k < 3; k++) scene[y][x][k] = 180;
        }
        for (int y = 120; y < 240; y++) for (int x = 200; x < 400; x++) { px(oc[y][x], .5f, .5f, .5f, 2); od[y][x] = .0105f; }
        pfg_set_depth_range(.011f, .999f);
        o = layers(1, 0, 0, 0);
        CHECK(near8(o.bb[180][300][1], hidden ? 100 : 180, 2), "a gun in its own depths, %s: %d", hidden ? "hidden" : "seen", o.bb[180][300][1]);
        free_out(&o);
        pfg_set_depth_range(0, 1);
    }

    // jitter: an edge at output column 201 whose render picture is shifted
    clear_layers();
    for (int y = 0; y < RH; y++) for (int x = 100; x < 200; x++) { px(rc[y][x], .5f, .5f, .5f, 2); rd[y][x] = .3f; gd[y][x] = (uint32_t)(.3 * 16777215); for (int k = 0; k < 3; k++) scene[y][x][k] = 180; }
    for (int y = 0; y < OH; y++) for (int x = 201; x < 399; x++) { px(oc[y][x], .5f, .5f, .5f, 2); od[y][x] = .3f; }
    o = layers(1, 0, -.4f, .3f);
    CHECK(o.bb[180][200][1] == 100 && near8(o.bb[180][201][1], 180, 1) && near8(o.bb[180][398][1], 180, 1) && o.bb[180][399][1] == 100, "the gun's edge: %d %d %d %d",
          o.bb[180][200][1], o.bb[180][201][1], o.bb[180][398][1], o.bb[180][399][1]);
    free_out(&o);

    // plain glass, a tenth, with a black line of 0.9 on it
    clear_layers();
    for (int y = 0; y < RH; y++) for (int x = 60; x < 260; x++) {
        int line = x == 150;
        px(rc[y][x], line ? 0 : .02f, line ? 0 : .02f, line ? 0 : .02f, line ? .9f : .1f);
        rd[y][x] = .3f; gd[y][x] = (uint32_t)(.3 * 16777215);
        for (int k = 0; k < 3; k++) scene[y][x][k] = line ? 10 : 100;   // 10 = 100 x (1 - 0.9) + 0: the line is black
    }
    for (int y = 0; y < OH; y++) for (int x = 120; x < 520; x++) { int line = x == 300 || x == 301; px(oc[y][x], line ? 0 : .02f, 0, 0, line ? .9f : .1f); od[y][x] = .3f; }
    o = layers(1, 0, 0, 0);
    double cover = (.9 - .1) / (1 - .1);
    CHECK(near8(o.bb[180][300][1], 100 * (1 - cover), 2) && near8(o.bb[180][301][1], 100 * (1 - cover), 2), "the line on glass is %d, not %.0f", o.bb[180][300][1], 100 * (1 - cover));
    CHECK(o.bb[180][299][1] == 100 && o.bb[180][200][1] == 100, "smooth glass was drawn: %d %d", o.bb[180][299][1], o.bb[180][200][1]);
    CHECK(near8(o.scene[90][150][1], 100, 1), "the line in the scene is %d", o.scene[90][150][1]);
    free_out(&o);

    // a sight on the gun: glass of 0.2 over opaque gun, a bright dot of coverage 1 that Arma shows at half its HDR value
    clear_layers();
    for (int y = 0; y < RH; y++) for (int x = 60; x < 260; x++) {
        int dot = x >= 150 && x < 152, gun = x < 149 || x > 152;
        px(rc[y][x], dot ? 1.6f : .02f, dot ? 1.6f : .02f, dot ? 1.6f : .02f, dot ? 1 : gun ? 1.8f : .2f);
        rd[y][x] = .3f; gd[y][x] = (uint32_t)(.3 * 16777215);
        for (int k = 0; k < 3; k++) scene[y][x][k] = dot ? 204 : 3;
    }
    for (int y = 0; y < OH; y++) for (int x = 120; x < 520; x++) {
        int dot = x >= 300 && x < 304, gun = x < 298 || x > 305;
        px(oc[y][x], dot ? 1.6f : .02f, dot ? 1.6f : .02f, dot ? 1.6f : .02f, dot ? 1 : gun ? 1.8f : .2f);
        od[y][x] = .3f;
    }
    o = layers(1, 0, 0, 0);
    CHECK(near8(o.bb[180][301][1], 204, 6), "the dot is %d, not 204", o.bb[180][301][1]);
    CHECK(o.bb[180][298][1] == 100, "the sight's smooth glass was drawn: %d", o.bb[180][298][1]);
    free_out(&o);
}
static void copy_tests(void) {   // the undrawn last column and row, and RCAS against the same sums in C
    clear_layers();
    for (int y = 0; y < RH; y++) for (int x = 0; x < RW; x++) for (int k = 0; k < 4; k++) scene[y][x][k] = (uint8_t)(rnd() * 255);
    Out o = layers(0, 0, -.2f, -.3f);
    int bad = 0;
    for (int y = 0; y < RH; y++) for (int x = 0; x < RW; x++) bad += memcmp(o.scene[y][x], scene[y == RH - 1 ? y - 1 : y][x == RW - 1 ? x - 1 : x], 4) != 0;
    CHECK(!bad, "%d scene pixels differ with jitter to the left and up", bad);
    free_out(&o);
    o = layers(0, 0, .2f, .3f);
    for (int y = 0; y < RH; y++) for (int x = 0; x < RW; x++) bad += memcmp(o.scene[y][x], scene[y][x], 4) != 0;
    CHECK(!bad, "%d scene pixels differ", bad);
    free_out(&o);
    for (int y = 0; y < OH; y++) for (int x = 0; x < OW; x++) for (int k = 0; k < 4; k++) up[y][x][k] = y < 40 ? (x < 320 ? 0 : 255) : (uint8_t)(60 + rnd() * 120 + (x / 40 & 1) * 70);
    pfg_set_sharpness(.7f);
    o = layers(0, 0, 0, 0);
    double worst = 0;
    for (int y = 0; y < OH; y++) for (int x = 0; x < OW; x++) {
        double lobe = -1e9, v[3][5], c[3];
        static const int dx[5] = {0, -1, 0, 1, 0}, dy[5] = {-1, 0, 0, 0, 1};
        for (int k = 0; k < 3; k++) {
            for (int i = 0; i < 5; i++) v[k][i] = up[min(max(y + dy[i], 0), OH - 1)][min(max(x + dx[i], 0), OW - 1)][k] / 255.0;
            double mn = fmin(fmin(v[k][0], v[k][1]), fmin(v[k][3], v[k][4])), mx = fmax(fmax(v[k][0], v[k][1]), fmax(v[k][3], v[k][4]));
            double lo = mx > 0 ? fmin(mn, v[k][2]) / (4 * mx) : 0, hi = mn < 1 ? (1 - fmax(mx, v[k][2])) / (4 * mn - 4) : -1e9;
            lobe = fmax(lobe, fmax(-lo, hi));
        }
        lobe = fmax(-.1875, fmin(lobe, 0)) * (double).7f;
        for (int k = 0; k < 3; k++) {
            c[k] = (lobe * (v[k][0] + v[k][1] + v[k][3] + v[k][4]) + v[k][2]) / (4 * lobe + 1) * 255;
            worst = fmax(worst, fabs(c[k] - o.bb[y][x][k]));
        }
    }
    printf("sharpening differs from RCAS by at most %.2f of 255\n", worst);
    CHECK(worst < 1, "sharpening");
    CHECK(!memcmp(o.bb, o.up, sizeof up), "the sharpened picture is not in UP");
    free_out(&o);
}

// ---- The game's pipeline state, everything of it that a pass could touch
typedef struct {
    void *p[1100];
    int n;
    UINT num[400];
    int nn;
} State;
static void get_state(State *s) {
    memset(s, 0, sizeof *s);
    void **p = s->p;
    UINT n, i;
#define NUM(v) (s->num[s->nn++] = (UINT)(v))
    ID3D11ClassInstance *ci[8] = {0};
    ID3D11ComputeShader *cs; n = 8; ID3D11DeviceContext_CSGetShader(ctx, &cs, ci, &n); *p++ = cs; NUM(n); for (i = 0; i < 8; i++) *p++ = ci[i];
    ID3D11VertexShader *vs; n = 0; ID3D11DeviceContext_VSGetShader(ctx, &vs, NULL, &n); *p++ = vs;
    ID3D11PixelShader *ps; n = 0; ID3D11DeviceContext_PSGetShader(ctx, &ps, NULL, &n); *p++ = ps;
    ID3D11GeometryShader *gs; n = 0; ID3D11DeviceContext_GSGetShader(ctx, &gs, NULL, &n); *p++ = gs;
    ID3D11DeviceContext_CSGetShaderResources(ctx, 0, 128, (ID3D11ShaderResourceView **)p); p += 128;
    ID3D11DeviceContext_PSGetShaderResources(ctx, 0, 128, (ID3D11ShaderResourceView **)p); p += 128;
    ID3D11DeviceContext_VSGetShaderResources(ctx, 0, 128, (ID3D11ShaderResourceView **)p); p += 128;
    ID3D11DeviceContext_CSGetSamplers(ctx, 0, 16, (ID3D11SamplerState **)p); p += 16;
    ID3D11DeviceContext_PSGetSamplers(ctx, 0, 16, (ID3D11SamplerState **)p); p += 16;
    ID3D11DeviceContext_CSGetUnorderedAccessViews(ctx, 0, 8, (ID3D11UnorderedAccessView **)p); p += 8;
    UINT first[14], count[14];
    ID3D11DeviceContext4_CSGetConstantBuffers1(g_ctx, 0, 14, (ID3D11Buffer **)p, first, count); p += 14;
    for (i = 0; i < 14; i++) { NUM(p[(int)i - 14] ? first[i] : 0); NUM(p[(int)i - 14] ? count[i] : 0); }
    ID3D11DeviceContext_PSGetConstantBuffers(ctx, 0, 14, (ID3D11Buffer **)p); p += 14;
    ID3D11DeviceContext_VSGetConstantBuffers(ctx, 0, 14, (ID3D11Buffer **)p); p += 14;
    ID3D11DepthStencilView *dv;
    ID3D11DeviceContext_OMGetRenderTargets(ctx, 8, (ID3D11RenderTargetView **)p, &dv); p += 8; *p++ = dv;
    ID3D11BlendState *b; float f[4]; ID3D11DeviceContext_OMGetBlendState(ctx, &b, f, &n); *p++ = b; NUM(n);
    for (i = 0; i < 4; i++) { UINT u; memcpy(&u, &f[i], 4); NUM(u); }
    ID3D11DepthStencilState *ds; ID3D11DeviceContext_OMGetDepthStencilState(ctx, &ds, &n); *p++ = ds; NUM(n);
    ID3D11RasterizerState *rs; ID3D11DeviceContext_RSGetState(ctx, &rs); *p++ = rs;
    D3D11_VIEWPORT v[16]; n = 16; memset(v, 0, sizeof v); ID3D11DeviceContext_RSGetViewports(ctx, &n, v); NUM(n); memcpy(&s->num[s->nn], v, 2 * sizeof *v); s->nn += 12;
    ID3D11InputLayout *il; ID3D11DeviceContext_IAGetInputLayout(ctx, &il); *p++ = il;
    D3D11_PRIMITIVE_TOPOLOGY t; ID3D11DeviceContext_IAGetPrimitiveTopology(ctx, &t); NUM(t);
    ID3D11Predicate *pr; BOOL pv; ID3D11DeviceContext_GetPredication(ctx, &pr, &pv); *p++ = pr; NUM(pv);
    s->n = (int)(p - s->p);
    for (int k = 0; k < s->n; k++) if (s->p[k]) IUnknown_Release((IUnknown *)s->p[k]);   // the pointers are enough
}
static void state_tests(void) {
    static const char CS[] = "interface I { float f(); }; class A : I { float a; float f() { return a; } }; class B : I { float b; float f() { return b * 2; } };"
                             "I pick; cbuffer X { A aa; B bb; }; RWTexture2D<float> o : register(u0); [numthreads(1,1,1)] void main() { o[int2(0, 0)] = pick.f(); }";
    static const char VS[] = "float4 main(uint i : SV_VertexID) : SV_Position { return float4(i, 0, 0, 1); }", PS[] = "float4 main() : SV_Target { return 1; }";
    pD3DCompile compile = (pD3DCompile)(void *)GetProcAddress(LoadLibraryA("d3dcompiler_47.dll"), "D3DCompile");
    ID3DBlob *c = NULL, *v = NULL, *p = NULL;
    compile(CS, sizeof CS - 1, NULL, NULL, NULL, "main", "cs_5_0", 0, 0, &c, NULL);
    compile(VS, sizeof VS - 1, NULL, NULL, NULL, "main", "vs_5_0", 0, 0, &v, NULL);
    compile(PS, sizeof PS - 1, NULL, NULL, NULL, "main", "ps_5_0", 0, 0, &p, NULL);
    CHECK(c && v && p, "the test's shaders");
    if (!c || !v || !p) return;
    ID3D11ClassLinkage *cl; ID3D11ClassInstance *inst[2];
    ID3D11ComputeShader *cs; ID3D11VertexShader *vs; ID3D11PixelShader *ps;
    ID3D11Device_CreateClassLinkage(dev, &cl);
    CHECK(SUCCEEDED(ID3D11Device_CreateComputeShader(dev, ID3D10Blob_GetBufferPointer(c), ID3D10Blob_GetBufferSize(c), cl, &cs)), "class shader");
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(v), ID3D10Blob_GetBufferSize(v), NULL, &vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(p), ID3D10Blob_GetBufferSize(p), NULL, &ps);
    CHECK(SUCCEEDED(ID3D11ClassLinkage_GetClassInstance(cl, "aa", 0, &inst[0])) && SUCCEEDED(ID3D11ClassLinkage_GetClassInstance(cl, "bb", 0, &inst[1])), "class instances");
    open_bridge(OW, OH);
    enum { N = 12 };
    ID3D11Texture2D *t[N], *ds = tex(RW, RH, DXGI_FORMAT_R24G8_TYPELESS, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE, NULL, 0),
                    *back = tex(OW, OH, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, NULL, 0),
                    *half4 = tex(RW, RH, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE, NULL, 0), *half4_out = tex(OW, OH, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE, NULL, 0),
                    *r1 = tex(RW, RH, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, NULL, 0), *r1_out = tex(OW, OH, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, NULL, 0);
    ID3D11ShaderResourceView *sv[N], *lay[4] = {view(half4), view(r1), view(half4_out), view(r1_out)};
    ID3D11RenderTargetView *rt[N], *back_rt;
    ID3D11UnorderedAccessView *uv[N], *app;
    for (int i = 0; i < N; i++) {
        t[i] = tex(RW, RH, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS, NULL, 0);
        sv[i] = view(t[i]);
        ID3D11Device_CreateRenderTargetView(dev, RES(t[i]), NULL, &rt[i]);
        ID3D11Device_CreateUnorderedAccessView(dev, RES(t[i]), NULL, &uv[i]);
    }
    ID3D11Device_CreateRenderTargetView(dev, RES(back), NULL, &back_rt);
    D3D11_DEPTH_STENCIL_VIEW_DESC dd = {.Format = DXGI_FORMAT_D24_UNORM_S8_UINT, .ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D};
    ID3D11DepthStencilView *dsv; ID3D11Device_CreateDepthStencilView(dev, RES(ds), &dd, &dsv);
    ID3D11Buffer *cb[3], *ab, *cnt;
    D3D11_BUFFER_DESC bd = {4096, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    for (int i = 0; i < 3; i++) ID3D11Device_CreateBuffer(dev, &bd, NULL, &cb[i]);
    D3D11_BUFFER_DESC ad = {256, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4}, cd = {16, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0};
    D3D11_UNORDERED_ACCESS_VIEW_DESC ud = {.ViewDimension = D3D11_UAV_DIMENSION_BUFFER, .Buffer = {0, 64, D3D11_BUFFER_UAV_FLAG_APPEND}};
    ID3D11Device_CreateBuffer(dev, &ad, NULL, &ab); ID3D11Device_CreateBuffer(dev, &cd, NULL, &cnt);
    ID3D11Device_CreateUnorderedAccessView(dev, RES(ab), &ud, &app);
    D3D11_BLEND_DESC ld = {0}; ld.RenderTarget[0].RenderTargetWriteMask = 7;
    ID3D11BlendState *bl; ID3D11Device_CreateBlendState(dev, &ld, &bl);
    D3D11_DEPTH_STENCIL_DESC zd = {.DepthFunc = D3D11_COMPARISON_GREATER, .StencilEnable = TRUE};
    zd.FrontFace = zd.BackFace = (D3D11_DEPTH_STENCILOP_DESC){D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_COMPARISON_ALWAYS};
    ID3D11DepthStencilState *zs; ID3D11Device_CreateDepthStencilState(dev, &zd, &zs);
    D3D11_RASTERIZER_DESC rd1 = {.FillMode = D3D11_FILL_SOLID, .CullMode = D3D11_CULL_FRONT, .ScissorEnable = TRUE};
    ID3D11RasterizerState *rs; ID3D11Device_CreateRasterizerState(dev, &rd1, &rs);
    D3D11_SAMPLER_DESC sd = {.Filter = D3D11_FILTER_ANISOTROPIC, .AddressU = 1, .AddressV = 1, .AddressW = 1, .MaxAnisotropy = 7, .MaxLOD = 9};
    ID3D11SamplerState *sm; ID3D11Device_CreateSamplerState(dev, &sd, &sm);
    pfg_set_upscaling(1, RW, RH);
    double vp[16];
    Cam cam = {{0}, 0, 0};
    camera(&cam, vp);
    int bad = 0;
    for (int round = 0; round < 200; round++) {
        ID3D11DeviceContext_ClearState(ctx);
#define ODDS(x) (rnd() < (x))
        ID3D11ShaderResourceView *many[128];
        for (int stage = 0; stage < 3; stage++) {
            for (int i = 0; i < 128; i++) many[i] = ODDS(.7) ? sv[4 + (int)(rnd() * 4)] : NULL;   // 0..3 are targets, 8..11 UAVs
            if (stage == 0) ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 128, many);
            else if (stage == 1) ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 128, many);
            else ID3D11DeviceContext_VSSetShaderResources(ctx, 0, 128, many);
        }
        if (ODDS(.8)) ID3D11DeviceContext_CSSetShader(ctx, cs, &inst[round & 1], 1);
        ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0); ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
        ID3D11UnorderedAccessView *us[8] = {ODDS(.7) ? uv[8] : NULL, ODDS(.7) ? app : NULL, ODDS(.5) ? uv[9] : NULL, uv[10]};
        const UINT counts[8] = {~0u, 5, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u};
        ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 8, us, counts);
        for (UINT i = 0; i < 14; i++) if (ODDS(.6)) {
            UINT first = 16 * (UINT)(rnd() * 8), count = 16 * (1 + (UINT)(rnd() * 8));
            if (ODDS(.5)) ID3D11DeviceContext4_CSSetConstantBuffers1(g_ctx, i, 1, &cb[i % 3], &first, &count);
            else ID3D11DeviceContext_CSSetConstantBuffers(ctx, i, 1, &cb[i % 3]);
            ID3D11DeviceContext_PSSetConstantBuffers(ctx, i, 1, &cb[(i + 1) % 3]);
        }
        ID3D11DeviceContext_CSSetSamplers(ctx, (UINT)(rnd() * 16), 1, &sm);
        ID3D11RenderTargetView *rts[4] = {ODDS(.5) ? back_rt : rt[0]};
        if (rts[0] == rt[0]) rts[1] = rt[1];
        ID3D11DeviceContext_OMSetRenderTargets(ctx, 2, rts, rts[0] == rt[0] ? dsv : NULL);
        float bf[4] = {(float)rnd(), .2f, .3f, 1};
        if (ODDS(.7)) ID3D11DeviceContext_OMSetBlendState(ctx, bl, bf, (UINT)(rnd() * 65535));
        if (ODDS(.7)) ID3D11DeviceContext_OMSetDepthStencilState(ctx, zs, (UINT)(rnd() * 255));
        if (ODDS(.7)) ID3D11DeviceContext_RSSetState(ctx, rs);
        D3D11_VIEWPORT vw[2] = {{(float)(rnd() * 9), 1, 300, 100, 0, 1}, {0, 0, 9, 9, 0, 1}};
        ID3D11DeviceContext_RSSetViewports(ctx, 1 + ODDS(.5), vw);
        ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
        pfg_set_sharpness(ODDS(.5) ? .5f : 0);
        pfg_set_scope_outline((int)(rnd() * 3));
        pfg_set_camera(vp);
        if (ODDS(.5)) pfg_weapon_layer(lay[0], lay[1], lay[2], lay[3]);
        if (ODDS(.5)) pfg_scope_layer(lay[0], lay[0], lay[2], lay[2]);
        static State was, is;
        get_state(&was);
        pfg_take_scene_from(RES(t[2]), RES(back), RES(ds), NULL);
        get_state(&is);
        int d1 = memcmp(&was, &is, sizeof is) != 0;
        pfg_hand_over(RES(back));
        get_state(&is);
        int d2 = memcmp(&was, &is, sizeof is) != 0;
        UINT left = 5;
        if (us[1]) {
            D3D11_MAPPED_SUBRESOURCE m;
            ID3D11DeviceContext_CopyStructureCount(ctx, cnt, 0, app);
            if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, RES(cnt), 0, D3D11_MAP_READ, 0, &m))) { left = *(UINT *)m.pData; ID3D11DeviceContext_Unmap(ctx, RES(cnt), 0); }
        }
        bad += d1 || d2 || left != 5;
    }
    CHECK(!bad, "the pipeline state differs after %d of 200 frames", bad);
    printf("pipeline state: 200 random ones kept\n");
    ID3D11DeviceContext_ClearState(ctx);
    // everything made here is dropped with the process
}

// ---- The just-in-time start and the lead, against helpers made of sums (ms)
static double sim(int helper, int game, int on, double *delay, double *hold) {   // helper 0: a known beat, 1: its own work, 2: fast, though a beat of 25 is set. Returns fps
    enum { N = 6000 };
    const double T = 25;
    Jit j = {0};
    Lead l = {0};
    double given = 0, start = 0, shown = 0, held = 0, due = 0, walk = 0, sum = 0, holds = 0;   // shown: when the helper is done with the last frame
    srand(5);
    for (int i = 0; i < N; i++) {
        double r = rand() / (double)RAND_MAX, r2 = rand() / (double)RAND_MAX, w = 14 + .4 * r;
        if (game == 1) w = 10 + 12 * r;
        if (game == 2) w = fmax(5, 16 + (walk = .9 * walk + 4 * (r - .5)));
        if (game == 3) w += r2 < .08 ? 10 : 0;
        if (game == 4) w = (i / 200 & 1 ? 20 : 14) + r;
        if (game == 5) w = 22 + 4 * r;
        if (game == 6) w = 28 + 4 * r;
        if (game == 7) w = 15 + 20 * r;
        given = start + w;
        double wait = fmax(0, shown - given), now = given + wait;
        shown = helper == 0 ? fmax(shown + T, given + 6) : helper == 1 ? fmax(shown, given) + T + .2 * r2 : given + 2;
        sum += shown - start;
        double later = jit_hold(&j, w, wait, held), least = lead_beat(&l, helper == 1 ? 0 : T, w, now);
        if (least > 0) later = fmax(later, due + least - now);
        if (!on) later = 0;
        due = start = now + later;
        held = later;
        holds += later;
    }
    *delay = sum / N; *hold = holds / N;
    return 1000.0 * N / start;
}
static void pacing_tests(void) {
    static const char *const H[] = {"a beat of 25 ms", "25 ms of work", "fast"},
                      *const G[] = {"even 14 ms", "10-22 ms", "wandering", "spikes", "14 / 20 ms", "22-26 ms", "28-32 ms", "15-35 ms"};
    for (int h = 0; h < 3; h++) for (int g = 0; g < 8; g++) {
        double d0, d1, h0, h1, f0 = sim(h, g, 0, &d0, &h0), f1 = sim(h, g, 1, &d1, &h1), cost = 100 * (1 - f1 / f0);
        printf("sums: helper %-16s game %-11s delay %5.1f -> %5.1f ms, fps %.2f -> %.2f (%+.2f %%), held %.1f ms\n", H[h], G[g], d0, d1, f0, f1, -cost, h1);
        CHECK(cost < 1 && d1 < d0 + .1, "pacing costs %.2f %%", cost);
        if (h == 2 || g == 6) CHECK(h1 < .001, "held although the game is the slower one");
        if (h < 2 && g < 1) CHECK(d1 < d0 - 9, "no gain");
    }
    double worst = 0;
    int late = 0;
    for (int i = 0; i < 200; i++) {
        double t = ms_now() + rnd() * 12;
        wait_until(t);
        worst = fmax(worst, ms_now() - t);
        late += ms_now() - t > .3;
    }
    printf("wait_until: %d of 200 more than 0.3 ms late, the worst %.3f ms\n", late, worst);
    CHECK(late <= 4, "wait_until");   // Windows gives the processor to others now and then
}

// ---- Hooks, the fallback
static HRESULT STDMETHODCALLTYPE no_chain(IDXGIFactory *f, IUnknown *d, DXGI_SWAP_CHAIN_DESC *s, IDXGISwapChain **o) { (void)f; (void)d; (void)s; *o = NULL; return E_FAIL; }
static void hook_tests(void) {
    IDXGIFactory *f = NULL;
    HMODULE x = GetModuleHandleA("dxgi.dll");
    HRESULT(WINAPI *make)(REFIID, void **) = (HRESULT(WINAPI *)(REFIID, void **))(void *)GetProcAddress(x, "CreateDXGIFactory");
    make(&IID_IDXGIFactory, (void **)&f);
    void **vt = *(void ***)f, *was = vt[10], *orig = pfg_system_entry(vt, 10);
    DWORD old;
    CHECK(orig, "no original for the factory's slot");
    if (orig == was) CHECK(pfg_if_clean(was) == was, "an untouched function counts as hooked");
    else printf("  (another program has hooked CreateSwapChain here)\n");
    VirtualProtect(&vt[10], 8, PAGE_READWRITE, &old);
    vt[10] = (void *)no_chain;
    CHECK(pfg_system_entry(vt, 10) == orig, "the original of a hooked slot");
    vt[10] = was;
    VirtualProtect(&vt[10], 8, old, &old);
    unsigned char *fn = (unsigned char *)(void *)GetProcAddress(x, "DXGIReportAdapterConfiguration"), keep;
    if (fn && pfg_if_clean(fn)) {
        VirtualProtect(fn, 1, PAGE_EXECUTE_READWRITE, &old);
        keep = *fn; *fn = 0xe9;
        CHECK(!pfg_if_clean(fn), "a patched function counts as unhooked");
        *fn = keep;
        VirtualProtect(fn, 1, old, &old);
    } else CHECK(0, "no function to patch");
    void *local[3] = {was, was, was};
    CHECK(!pfg_system_entry(local, 1) && !pfg_system_entry(NULL, 0) && !pfg_if_clean(NULL) && !pfg_if_clean(local), "memory outside a DLL");
    DROP(f);
}
static void fallback_tests(void) {
    pfg_stop();
    ID3D11Texture2D *a = tex(OW, OH, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, D3D11_BIND_RENDER_TARGET, up, OW * 4), *b = tex(300, 200, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_RENDER_TARGET, NULL, 0);
    IDXGISwapChain *s = pfg_plain_frame(RES(a), no_chain);
    CHECK(!s && !pfg_plain_frame(RES(a), NULL), "a failure is not waited out");
    int n = 0;
    for (; n < 200 && !(s = pfg_plain_frame(RES(a), NULL)); n++) {}
    CHECK(s && n >= 110 && n <= 120, "tried again after %d frames", n);
    for (int i = 0; i < 5 && s; i++) { CHECK(SUCCEEDED(IDXGISwapChain_Present(s, 0, 0)), "present"); s = pfg_plain_frame(RES(a), NULL); }
    ID3D11Texture2D *in = NULL;
    if (s && SUCCEEDED(IDXGISwapChain_GetBuffer(s, 0, &IID_ID3D11Texture2D, (void **)&in))) {
        uint8_t *g = read_back(in, 4);
        CHECK(!memcmp(g, up, sizeof up), "the fallback's picture");
        free(g);
        DROP(in);
    }
    IDXGISwapChain *s2 = pfg_plain_frame(RES(b), NULL);
    DXGI_SWAP_CHAIN_DESC d = {0};
    if (s2) IDXGISwapChain_GetDesc(s2, &d);
    CHECK(s2 && d.BufferDesc.Width == 300 && d.BufferDesc.Format == DXGI_FORMAT_B8G8R8A8_UNORM, "it does not follow size and format");
    SetWindowPos(wnd, NULL, 0, 0, 500, 300, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    pfg_plain_frame(RES(b), NULL);
    RECT r = {0};
    GetClientRect(g_fb.wnd, &r);
    CHECK(r.right == 500 && r.bottom == 300, "its window is %ld x %ld", r.right, r.bottom);
    ID3D11Device *other; ID3D11DeviceContext *octx;
    D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &other, NULL, &octx);
    D3D11_TEXTURE2D_DESC od1 = texture_desc(RES(b));
    ID3D11Texture2D *ot; ID3D11Device_CreateTexture2D(other, &od1, NULL, &ot);
    CHECK(pfg_plain_frame(RES(ot), NULL) && g_fb.dev == other, "it does not follow the device");
    pfg_plain_close();
    CHECK(!FindWindowExW(wnd, NULL, L"pace_picture", NULL), "its window is left");
    DROP(ot); DROP(octx); DROP(other); DROP(a); DROP(b);
}

// ---- The graphics card's time in pfg_take_scene_from at 3440x1440 from half size
static void gpu_times(void) {
    enum { GW = 3440, GH = 1440 };
    static const char *const NAME[4] = {"plain", "sharpened", "and a gun on a quarter of the screen", "and all of it glass and lens"};
    open_bridge(GW, GH);
    pfg_set_upscaling(1, GW / 2, GH / 2);
    ID3D11Texture2D *in = tex(GW / 2, GH / 2, DXGI_FORMAT_R8G8B8A8_UNORM, 0, NULL, 0), *bb = tex(GW, GH, DXGI_FORMAT_R8G8B8A8_UNORM, 0, NULL, 0),
                    *ds = tex(GW / 2, GH / 2, DXGI_FORMAT_R24G8_TYPELESS, D3D11_BIND_DEPTH_STENCIL, NULL, 0), *t[4];
    ID3D11RenderTargetView *rt[4];
    ID3D11ShaderResourceView *v[4];
    for (int i = 0; i < 4; i++) {
        t[i] = tex(i < 2 ? GW / 2 : GW, i < 2 ? GH / 2 : GH, i & 1 ? DXGI_FORMAT_R32_FLOAT : DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, NULL, 0);
        ID3D11Device_CreateRenderTargetView(dev, RES(t[i]), NULL, &rt[i]);
        v[i] = view(t[i]);
    }
    ID3D11DeviceContext1 *c1;
    ID3D11DeviceContext_QueryInterface(ctx, &IID_ID3D11DeviceContext1, (void **)&c1);
    ID3D11Query *q[3];
    for (int i = 0; i < 3; i++) {
        D3D11_QUERY_DESC d = {i ? D3D11_QUERY_TIMESTAMP : D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        ID3D11Device_CreateQuery(dev, &d, &q[i]);
    }
    for (int k = 0; k < 4; k++) {
        double sum = 0;
        int n = 0;
        for (int i = 0; i < 4; i++) {   // depth 0 as the scene's: seen
            float c[4] = {i & 1 ? 0 : .3f, .3f, .3f, k == 3 ? .5f : 2}, none[4] = {i & 1, 0, 0, 0};
            D3D11_RECT r = {0, 0, k == 3 ? GW : (i < 2 ? GW / 4 : GW / 2), k == 3 ? GH : (i < 2 ? GH / 4 : GH / 2)};
            ID3D11DeviceContext_ClearRenderTargetView(ctx, rt[i], none);
            ID3D11DeviceContext1_ClearView(c1, (ID3D11View *)rt[i], c, &r, 1);
        }
        pfg_set_sharpness(k ? .5f : 0);
        for (int i = 0; i < 40; i++) {
            float zero[16] = {0};
            UINT64 a, b;
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj;
            if (k > 1) pfg_weapon_layer(v[0], v[1], v[2], v[3]);
            if (k > 2) pfg_scope_layer(v[0], v[0], v[2], v[2]);
            ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)q[0]);
            ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)q[1]);
            pfg_take_scene_from(RES(in), RES(bb), RES(ds), zero);
            ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)q[2]);
            ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)q[0]);
            pfg_hand_over(RES(bb));
            while (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)q[0], &dj, sizeof dj, 0) != S_OK) {}
            while (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)q[1], &a, 8, 0) != S_OK) {}
            while (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)q[2], &b, 8, 0) != S_OK) {}
            if (i >= 10 && !dj.Disjoint) { sum += (double)(b - a) * 1000 / (double)dj.Frequency; n++; }
        }
        printf("graphics card, 3440x1440 from half size: %.2f ms, %s\n", sum / n, NAME[k]);
    }
    for (int i = 0; i < 4; i++) { DROP(t[i]); DROP(rt[i]); DROP(v[i]); }
    for (int i = 0; i < 3; i++) DROP(q[i]);
    DROP(c1); DROP(in); DROP(bb); DROP(ds);
}

static int on_screen(void) {   // the green of the window's middle as the screen shows it
    HDC dc = GetDC(NULL);
    POINT p = {OW / 2, OH / 2};
    ClientToScreen(wnd, &p);
    Sleep(60);
    COLORREF c = GetPixel(dc, p.x, p.y);
    ReleaseDC(NULL, dc);
    return GetGValue(c);
}

// ---- 2,000 frames with the real helper
static void long_run(const wchar_t *folder) {
    wchar_t exe[MAX_PATH], log[MAX_PATH];
    _snwprintf(exe, MAX_PATH, L"%ls\\pace_helper.exe", folder);
    GetFullPathNameW(folder, MAX_PATH, log, NULL);
    SetWindowPos(wnd, NULL, 0, 0, OW, OH, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    clear_layers();
    pfg_set_vsync(0); pfg_set_sharpness(.5f);
    DWORD h0 = 0, h1 = 0, start_handles = 0;
    for (int turn = 0; turn < 4; turn++) {
        if (!pfg_start(dev, ctx, wnd, OW, OH, DXGI_FORMAT_R8G8B8A8_UNORM, exe, log, 1, say)) { CHECK(0, "no start"); return; }
        pfg_set_upscaling(1, RW, RH);
        ID3D11Texture2D *in = tex(RW, RH, DXGI_FORMAT_R8G8B8A8_UNORM, 0, scene, RW * 4), *bb = tex(OW, OH, DXGI_FORMAT_R8G8B8A8_UNORM, 0, NULL, 0),
                        *ds = tex(RW, RH, DXGI_FORMAT_R24G8_TYPELESS, D3D11_BIND_DEPTH_STENCIL, gd, RW * 4), *g4 = tex(RW, RH, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE, NULL, 0),
                        *g1 = tex(RW, RH, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, rd, RW * 4), *o4 = tex(OW, OH, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE, NULL, 0),
                        *o1 = tex(OW, OH, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, od, OW * 4);
        ID3D11ShaderResourceView *v[4] = {view(g4), view(g1), view(o4), view(o1)};
        PROCESS_MEMORY_COUNTERS_EX m0 = {0}, m1 = {0};
        MSG m;
        double worst = 0, first_layer = 0;
        for (int i = 0; i < (turn ? 60 : 2400); i++) {
            while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
            Cam c = {{i * .1, 0, 0}, i * .001, 0};
            double vp[16], hud, pre, wait;
            float x, y;
            unsigned n;
            pfg_input_mark();
            pfg_next_jitter(&x, &y);
            camera(&c, vp);
            pfg_set_camera(vp);
            if (i % 200 >= 100) { pfg_weapon_layer(v[0], v[1], v[2], v[3]); if (i % 400 >= 200) pfg_scope_layer(v[0], v[0], v[2], v[2]); }
            pfg_own_time(&hud, &pre, &wait, &n);
            if (i % 500 != 499) pfg_take_scene_from(RES(in), RES(bb), RES(ds), NULL);   // now and then a menu
            pfg_hand_over(RES(bb));
            pfg_own_time(&hud, &pre, &wait, &n);
            if (i > 20) worst = fmax(worst, hud + pre - wait);
            if (i == 100) first_layer = hud;
            if (i == 399) { GetProcessHandleCount(GetCurrentProcess(), &h0); GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&m0, sizeof m0); }
        }
        if (!turn) {
            GetProcessHandleCount(GetCurrentProcess(), &h1);
            GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&m1, sizeof m1);
            double grown = ((double)m1.PrivateUsage - (double)m0.PrivateUsage) / 1048576;
            printf("2,000 frames: handles %lu -> %lu, memory %+.1f MB; worst call %.2f ms, the first frame with a gun %.2f ms\n", h0, h1, grown, worst, first_layer);
            CHECK(h1 <= h0 + 4 && grown < 4, "it grows");
        }
        if (turn) {
            int was = swaps, before = on_screen();
            CHECK(pfg_restart() == 1 && swaps == was + 1 && pfg_running(), "restart of a running helper");
            for (int i = 0; i < 60; i++) {
                double vp[16];
                float x, y;
                Cam c = {{0}, 0, 0};
                while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
                pfg_next_jitter(&x, &y);
                camera(&c, vp);
                pfg_set_camera(vp);
                pfg_take_scene_from(RES(in), RES(bb), RES(ds), NULL);
                pfg_hand_over(RES(bb));
            }
            int after = on_screen();
            printf("on the screen: %d, after a restart %d, not black and about 100\n", before, after);
            CHECK(near8(before, 100, 6) && near8(after, 100, 6), "the picture is not on the screen (or another window is over it)");
        }
        for (int i = 0; i < 4; i++) DROP(v[i]);
        DROP(in); DROP(bb); DROP(ds); DROP(g4); DROP(g1); DROP(o4); DROP(o1);
        pfg_stop();
        CHECK(!pfg_running() && !pfg_motion_texture() && pfg_restart() == 0, "not off after a stop");
        DWORD h;
        GetProcessHandleCount(GetCurrentProcess(), &h);
        if (turn == 1) start_handles = h;   // Windows' own are made by then
        if (turn == 3) { printf("handles after the second stop %lu, after the fourth %lu\n", start_handles, h); CHECK(h <= start_handles + 2, "a start and stop leaves handles"); }
    }
}
static void idle_calls(void) {   // before a start and after a stop everything is safe
    float x = 1, y = 1;
    double a, b, c;
    unsigned n, q;
    pfg_hand_over(NULL); pfg_take_scene_from(NULL, NULL, NULL, NULL); pfg_take_scene(NULL, NULL, NULL);
    pfg_next_jitter(&x, &y); pfg_jitter_ahead(3, &x, &y); pfg_use_jitter(0, 0); pfg_input_mark(); pfg_stop();
    pfg_set_generated(3); pfg_set_vsync(1); pfg_set_shown_limit(0); pfg_set_base_cap(0); pfg_set_short_queue(1); pfg_set_steady(0);
    pfg_set_upscaling(1, 100, 100); pfg_set_upscaling(0, 0, 0); pfg_weapon_layer(NULL, NULL, NULL, NULL); pfg_scope_layer(NULL, NULL, NULL, NULL); pfg_set_passes(NULL);
    pfg_own_time(&a, &b, &c, &n); pfg_queue_waits(&q, &n); pfg_pacing_stats(&a, &b, &c);
    CHECK(x == 0 && !pfg_running() && !pfg_helper_lost() && !pfg_can_restart() && pfg_restart() == 0 && !pfg_frames_shown() && !pfg_most_generated() && !pfg_motion_texture() && !pfg_depth_target() &&
          !pfg_upscales() && !pfg_generates() && pfg_input_latency_ms() == 0 && pfg_card_name(), "calls while off");
    pfg_plain_close();
}
int wmain(int argc, wchar_t **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    pacing_tests();
    if (argc > 1 && !lstrcmpW(argv[1], L"sums")) return fails != 0;   // nothing of this uses the GPU
    WNDCLASSW wc = {.lpfnWndProc = DefWindowProcW, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"unit_test"};
    RegisterClassW(&wc);
    idle_calls();
    wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"unit_test", L"Pace unit test", WS_POPUP | WS_VISIBLE, 60, 60, OW, OH, NULL, NULL, wc.hInstance, NULL);
    if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx))) return 2;
    if (argc > 1) long_run(argv[1]);   // first: its memory is compared
    motion_tests();
    jitter_tests();
    fill_tests();
    gun_tests();
    copy_tests();
    state_tests();
    gpu_times();
    hook_tests();
    fallback_tests();
    pfg_stop();
    idle_calls();
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
