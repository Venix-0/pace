// The F11 menu's "Draw test" (included by pace_calls.h). Copyright (c) 2026 Venix.
// What could culling give at the very most? Arma is asked for nothing different; its draws are held back here, a second or so at
// a time, and the frames timed. The picture is wrong on purpose while it runs. Stand still: every step must see the same scene.
//   card      the main view's draws are sent, and the graphics card drops them: all that hiding by a predicate can ever save
//   view      the main view's draws are not sent at all: what a cull that decides on the processor could save, if all were hidden
//   shadows   the shadow maps' are not
//   both      neither. What is left is Arma's own work, out of reach from here
// Beside that a few frames count, for each draw of the main view, the samples it really showed: how many were for nothing.
#pragma once

enum { ME_PLAIN, ME_CARD, ME_VIEW, ME_SHADOW, ME_BOTH, ME_STEPS };
enum { ME_ROUNDS = 4, ME_FRAMES = 600, ME_DRAWS = 3000 };   // frames a step, draws looked at a frame
static unsigned g_me_settle = 400, g_me_look = 900;         // ms (the tests are quicker)
enum { MC_WALL, MC_MANY, MC_SWAY, MC_SKIN, MC_OTHER, MC_N };
static const char *const MC_NAME[MC_N] = {"standing still, one each", "standing still, many in one draw", "position made of more (wind, textures, ...)", "moved by bones", "without a list of corners"};
typedef struct { unsigned draws, small, seen, none, none_small; double tris, none_tris; } MeKind;
static struct {
    int on, step, round, frame, looked, asked, no_query;
    ULONGLONG due, since;
    double last;                                     // ms, when the last frame ended
    float work[ME_FRAMES], every[ME_FRAMES]; int n;
    double sum_work[ME_STEPS], sum_every[ME_STEPS], low[ME_STEPS], high[ME_STEPS]; int rounds[ME_STEPS];
    unsigned held[ME_STEPS], frames[ME_STEPS];       // draws held back
    ID3D11Predicate *never;
    ID3D11Query *q[ME_DRAWS]; unsigned char kind[ME_DRAWS], small[ME_DRAWS]; UINT tris[ME_DRAWS];
    MeKind k[MC_N];
    unsigned shadow_draws, looks; double shadow_tris;
    struct { int why; unsigned draws; } why[16];     // what the positions of ME_SWAY are made of (cu_why)
    wchar_t text[120];
} g_me;
static void me_restore(void);   // the frame limits as the menu has them (pace_choices.h)
static double me_ms(void) { LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f); return (double)t.QuadPart * 1000 / (double)f.QuadPart; }
static void me_free(void) {
    if (g_me.never) ID3D11Predicate_Release(g_me.never);
    g_me.never = NULL;
    for (int i = 0; i < ME_DRAWS; i++) { if (g_me.q[i]) ID3D11Query_Release(g_me.q[i]); g_me.q[i] = NULL; }
}
static void me_click(void) {
    if (g_me.on || g_running != 1) return;
    memset(&g_me, 0, sizeof g_me);
    g_me.on = 1; g_me.due = GetTickCount64() + 5000;
    lstrcpynW(g_me.text, L"starts in 5 s: close the menu, stand still", 120);
    menu_touch();
}
static int me_begin(void) {
    D3D11_QUERY_DESC pq = {D3D11_QUERY_OCCLUSION_PREDICATE, 0}, oq = {D3D11_QUERY_OCCLUSION, 0};
    if (FAILED(ID3D11Device_CreatePredicate(g_dev, &pq, &g_me.never))) return 0;
    for (int i = 0; i < ME_DRAWS; i++) if (FAILED(ID3D11Device_CreateQuery(g_dev, &oq, &g_me.q[i]))) return 0;
    ORIG(Begin, g_ctx)(g_ctx, (ID3D11Asynchronous *)g_me.never); ORIG(End, g_ctx)(g_ctx, (ID3D11Asynchronous *)g_me.never);   // nothing drawn: no sample passed, ever
    // nothing may hold the frames back but Arma and the graphics card
    pfg_set_steady(0); pfg_set_base_cap(0); pfg_set_shown_limit(0); pfg_set_vsync(0); pfg_set_generated(0);
    for (int i = 0; i < ME_STEPS; i++) g_me.low[i] = 1e9;
    g_me.on = 2; g_me.since = GetTickCount64();
    g_log("Pace: draw test: started");
    return 1;
}
static int me_kind(unsigned kind) {
    const MoShader *s = g_mo_vs;
    if (kind & 1) return MC_OTHER;
    if (!s) return MC_SWAY;
    return s->skinned ? MC_SKIN : !s->plain ? MC_SWAY : kind == 2 ? MC_MANY : MC_WALL;
}
static void me_count(ID3D11DeviceContext *c, unsigned kind, const UINT *a, int at) {   // one draw of a frame that is looked at
    int k = me_kind(kind);
    UINT tris = a[0] / 3 * a[1];
    MeKind *m = &g_me.k[k];
    int small = kind == 0 && a[0] < CU_MIN_IDX;
    m->draws++; m->small += (unsigned)small; m->tris += tris;
    if (k == MC_SWAY && g_mo_vs) for (int i = 0; i < 16; i++) if (!g_me.why[i].draws || g_me.why[i].why == g_mo_vs->why) { g_me.why[i].why = g_mo_vs->why; g_me.why[i].draws++; break; }
    if (at >= ME_DRAWS) { mo_redraw(c, kind, a); return; }
    g_me.kind[at] = (unsigned char)k; g_me.small[at] = (unsigned char)small; g_me.tris[at] = tris;
    ORIG(Begin, c)(c, (ID3D11Asynchronous *)g_me.q[at]);
    mo_redraw(c, kind, a);
    ORIG(End, c)(c, (ID3D11Asynchronous *)g_me.q[at]);
}
// Before anything else is done with a draw. 1: it has been dealt with. What fills the whole picture is always drawn, and so is
// everything on the back buffer: the hand-over depends on it
static int me_draw(ID3D11DeviceContext *c, unsigned kind, const UINT *a) {
    if (g_at_backbuffer || g_on_camera || (!g_at_world && !g_at_shadow)) return 0;   // the weapon stays
    int full = kind & 1 || a[0] <= 6, step = g_me.step;
    if (step == ME_PLAIN) {
        if (g_me.asked != 1) return 0;   // this frame is not looked at
        if (g_at_shadow) { g_me.shadow_draws++; g_me.shadow_tris += a[0] / 3 * a[1]; return 0; }
        mo_draw(c, kind, a[0], a[1], a[2], (INT)a[3], a[4]);
        me_count(c, kind, a, g_me.looked++);
        return 1;
    }
    if (full) return 0;
    if (g_at_shadow ? step != ME_SHADOW && step != ME_BOTH : step == ME_SHADOW) return 0;
    g_me.held[step]++;
    if (step != ME_CARD) return 1;
    mo_draw(c, kind, a[0], a[1], a[2], (INT)a[3], a[4]);   // as with today's cull
    ID3D11DeviceContext_SetPredication(c, (ID3D11Predicate *)g_me.never, FALSE);
    mo_redraw(c, kind, a);
    ID3D11DeviceContext_SetPredication(c, NULL, FALSE);
    return 1;
}
static void me_answers(void) {   // of the frame that was looked at, some frames later
    int n = min(g_me.looked, ME_DRAWS);
    UINT64 px;
    if (n && ID3D11DeviceContext_GetData(g_ctx, (ID3D11Asynchronous *)g_me.q[n - 1], &px, sizeof px, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_FALSE) return;
    for (int i = 0; i < n; i++) {
        if (ID3D11DeviceContext_GetData(g_ctx, (ID3D11Asynchronous *)g_me.q[i], &px, sizeof px, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
        MeKind *k = &g_me.k[g_me.kind[i]];
        k->seen++;
        if (!px) { k->none++; k->none_small += g_me.small[i]; k->none_tris += g_me.tris[i]; }
    }
    g_me.looks++;
    g_me.asked = 3;
}
static int me_less(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }
static double me_middle(float *v, int n) { if (!n) return 0; qsort(v, (size_t)n, sizeof *v, me_less); return v[n / 2]; }
static void me_result(void) {
    static const char *const STEP[ME_STEPS] = {"everything drawn", "main view dropped by the card", "main view not sent", "shadows not sent", "neither sent"};
    double every[ME_STEPS], work[ME_STEPS], looks = g_me.looks ? g_me.looks : 1;
    unsigned draws = 0, none = 0, seen = 0;
    for (int i = 0; i < ME_STEPS; i++) {
        if (!g_me.rounds[i]) { g_log("Pace: draw test: too few frames, no result"); lstrcpynW(g_me.text, L"no result: too few frames", 120); return; }
        every[i] = g_me.sum_every[i] / g_me.rounds[i]; work[i] = g_me.sum_work[i] / g_me.rounds[i];
        g_log("Pace: draw test: %s: %.2f ms a frame (%.2f to %.2f), %.1f fps, Arma's own part %.2f ms, %.0f draws held back", STEP[i], every[i], g_me.low[i], g_me.high[i], 1000 / every[i], work[i],
              g_me.frames[i] ? g_me.held[i] / (double)g_me.frames[i] : 0);
    }
    for (int i = 0; i < MC_N; i++) {
        const MeKind *k = &g_me.k[i];
        if (!k->draws) continue;
        double s = k->seen ? k->seen : 1;
        g_log("Pace: draw test: a frame, %s: %.0f draws (%.0f under %d corners), %.0f k triangles; showed nothing: %.0f %% of the draws (%.0f of them small), %.0f k triangles", MC_NAME[i], k->draws / looks, k->small / looks, CU_MIN_IDX,
              k->tris / looks / 1000, 100 * k->none / s, k->none_small / looks, k->none_tris / looks / 1000);
        draws += k->draws; none += k->none; seen += k->seen;
    }
    g_log("Pace: draw test: a frame, shadows: %.0f draws, %.0f k triangles", g_me.shadow_draws / looks, g_me.shadow_tris / looks / 1000);
    for (int i = 0; i < 16 && g_me.why[i].draws; i++) g_log("Pace: draw test: position made of more: %.1f draws a frame, %s %d", g_me.why[i].draws / looks, CU_WHY_POS[g_me.why[i].why >> 8 & 7], g_me.why[i].why & 255);
    double share = seen ? none / (double)seen : 0, save = (every[ME_PLAIN] - every[ME_VIEW]) * share, card = (every[ME_PLAIN] - every[ME_CARD]) * share;
    double fps = 1000 / every[ME_PLAIN], with = 1000 / fmax(every[ME_PLAIN] - save, .1), with_card = 1000 / fmax(every[ME_PLAIN] - card, .1);
    g_log("Pace: draw test: %.0f draws a frame, %.0f %% showed nothing. A cull that knew them all and cost nothing: %.1f fps instead of %.1f; one like today's, on the card: %.1f", draws / looks, 100 * share, with, fps, with_card);
    _snwprintf(g_me.text, 119, L"%.0f fps, at best %.0f with perfect culling", fps, with);
}
static void me_end(int whole) {
    int ran = g_me.on == 2;
    if (whole) me_result(); else { g_log("Pace: draw test: broken off"); lstrcpynW(g_me.text, L"broken off", 120); }
    g_me.on = 0;
    me_free();
    if (ran && g_running == 1) me_restore();
    menu_touch();
}
static void me_frame(void) {   // once per Present
    if (!g_me.on) return;
    if (g_running != 1) { me_end(0); return; }
    ULONGLONG t = GetTickCount64();
    if (g_me.on == 1) { if (t >= g_me.due && !me_begin()) me_end(0); return; }
    double now = me_ms(), every = now - g_me.last;
    g_me.last = now;
    g_me.frame++;
    if (g_me.step == ME_PLAIN && g_me.asked < 2) g_me.asked = g_me.frame == 3 ? 1 : g_me.frame > 3 ? 2 : 0;   // one frame of the settling is looked at
    else if (g_me.asked == 2 && g_me.frame > 7) me_answers();
    if (t - g_me.since < g_me_settle) { g_me.held[g_me.step] = 0; g_me.frames[g_me.step] = 0; return; }
    if (g_me.n < ME_FRAMES && every < 500) { g_me.every[g_me.n] = (float)every; g_me.work[g_me.n++] = (float)pfg_last_work(); }
    g_me.frames[g_me.step]++;
    if (t - g_me.since < g_me_settle + g_me_look) return;
    if (g_me.n >= 8) {
        double e = me_middle(g_me.every, g_me.n), w = me_middle(g_me.work, g_me.n);
        g_me.sum_every[g_me.step] += e; g_me.sum_work[g_me.step] += w; g_me.rounds[g_me.step]++;
        g_me.low[g_me.step] = fmin(g_me.low[g_me.step], e); g_me.high[g_me.step] = fmax(g_me.high[g_me.step], e);
    }
    g_me.n = g_me.frame = 0; g_me.since = t;
    // there and back again, so that a scene that slowly changes changes all steps alike
    int back = g_me.round & 1, last = back ? 0 : ME_STEPS - 1;
    if (g_me.step != last) g_me.step += back ? -1 : 1;
    else if (++g_me.round == ME_ROUNDS) { me_end(1); return; }
    if (g_me.step == ME_PLAIN) { g_me.asked = 0; g_me.looked = 0; }
}
