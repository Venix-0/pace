// The constant buffers' way through on_map / on_unmap: the bytes that reach the card, the jitter, the bytes kept for the motion
// vectors, several buffers open at once, and that nothing is read from the card's memory (time).   Copyright (c) 2026 Venix
#include "../pace_core.c"
#include <stdio.h>
static void tlog(const char *f, ...) { (void)f; }
#define CHECK(x) do { if (!(x)) { printf("FAILED: %s (line %d)\n", #x, __LINE__); bad = 1; } } while (0)
static ID3D11Device *dev; static ID3D11DeviceContext *ctx; static int bad;
static ID3D11Buffer *buf(UINT n) { ID3D11Buffer *b = NULL; D3D11_BUFFER_DESC d = {n, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0}; ID3D11Device_CreateBuffer(dev, &d, NULL, &b); return b; }
static void *open_(ID3D11Buffer *b) { D3D11_MAPPED_SUBRESOURCE m = {0}; ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m); return m.pData; }
static void close_(ID3D11Buffer *b) { ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0); }
static const float *card(ID3D11Buffer *b, UINT n) {   // what the GPU has
    static float o[1024]; ID3D11Buffer *s = NULL; D3D11_BUFFER_DESC d = {n, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0}; ID3D11Device_CreateBuffer(dev, &d, NULL, &s);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)s, (ID3D11Resource *)b); D3D11_MAPPED_SUBRESOURCE m = {0};
    ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)s, 0, D3D11_MAP_READ, 0, &m); memcpy(o, m.pData, n); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)s, 0); ID3D11Buffer_Release(s); return o; }
int main(void) {
    g_log = tlog; g_ready = 1;
    if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx))) { puts("no Direct3D 11 device"); return 1; }
    g_dev = dev; g_ctx = ctx; g_out_w = g_render_w = 1000; g_out_h = g_render_h = 500; g_fsr_on = 1; g_running = 1; g_jx = 0.25f; g_jy = -0.5f; calls_hook();
    float P[28] = {0}, M[60], Q[28]; P[0] = 1; P[5] = 2; P[10] = 1.0002f; P[11] = 1; P[14] = -0.1f; for (int i = 0; i < 60; i++) M[i] = (float)(i * 3 + 1); for (int i = 0; i < 28; i++) Q[i] = (float)i;
    ID3D11Buffer *p = buf(112), *m = buf(240), *q = buf(112), *o = buf(256), *x[6]; for (int i = 0; i < 6; i++) x[i] = buf(240);
    g_at_world = 1;
    memcpy(open_(p), P, 112); close_(p); const float *g = card(p, 112);
    CHECK(fabsf(g[8] - 2 * 0.25f / 1000) < 1e-9f && fabsf(g[9] - 2 * 0.5f / 500) < 1e-9f);   // the jitter, on the card only
    for (int i = 0; i < 28; i++) if (i != 8 && i != 9) CHECK(g[i] == P[i]);
    const MoConst *k = mo_const(p, 112); CHECK(k && !memcmp(k->f, P, 112) && k->jx == 0.25f && k->jy == -0.5f);
    memcpy(open_(m), M, 240); close_(m); CHECK(!memcmp(card(m, 240), M, 240)); k = mo_const(m, 240); CHECK(k && !memcmp(k->f, M, 240) && k->jx == 0);
    for (int i = 0; i < 5; i++) mo_const_turn();   // not written again for some frames: still known
    k = mo_const(m, 240); CHECK(k && !memcmp(k->f, M, 240)); mo_stale(m); CHECK(!mo_const(m, 240));
    memcpy(open_(q), Q, 112); close_(q); CHECK(!memcmp(card(q, 112), Q, 112));   // not a perspective projection: no jitter
    void *a = open_(m), *b = open_(q), *c = open_(o); memcpy(c, M, 240); memset((char *)c + 240, 0, 16); memcpy(b, Q, 112); memcpy(a, M, 240); close_(m); close_(o); close_(q);   // open together, closed in another order
    CHECK(!memcmp(card(m, 240), M, 240)); CHECK(!memcmp(card(q, 112), Q, 112)); CHECK(!memcmp(card(o, 256), M, 240));
    for (int i = 0; i < 6; i++) { M[0] = (float)i; memcpy(open_(x[i]), M, 240); }   // more open than are kept
    for (int i = 0; i < 6; i++) close_(x[i]);
    for (int i = 0; i < 6; i++) { M[0] = (float)i; CHECK(!memcmp(card(x[i], 240), M, 240)); }
    g = open_(m); g_at_world = 0; M[0] = 77; memcpy((void *)g, M, 240); close_(m); CHECK(!memcmp(card(m, 240), M, 240));   // the main view ends in between
    g_at_world = 1; LARGE_INTEGER t0, t1, f; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0); for (int i = 0; i < 2000; i++) { memcpy(open_(m), M, 240); close_(m); if (i % 500 == 0) mo_const_turn(); } QueryPerformanceCounter(&t1);
    double us = (t1.QuadPart - t0.QuadPart) * 1e6 / f.QuadPart / 2000; printf("%.2f us an object's constants\n", us); CHECK(us < 5);   // 8 to 20 when read back from the card
    puts(bad ? "map_test FAILED" : "map_test passed"); return bad; }
