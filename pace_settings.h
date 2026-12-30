// ---- The F11 menu's settings (included by pace_core.c). KEPT: what is a number here and a line in panel.ini. ITEMS: what the menu
// shows, the everyday ones first (page 0), then the Dev tabs. Copyright (c) 2026 Venix.
enum { S_NONE, S_MODE, S_UPSCALER, S_SHARP, S_FG, S_ENGINE, S_TARGET, S_GUARDS, S_PACING, S_CAP, S_KEEP, S_VSYNC, S_MOTION, S_CULL, S_FPSC, S_SIZE, S_DEV, S_RESET,
       S_SCALE, S_MIP, S_FILL,
       S_BUDGET, S_MINPX, S_STILL, S_REUSE,
       S_LAT, S_GD, S_GH, S_GA, S_NEURAL, S_TEAR, S_QCUT, S_PRIO, S_HUDFIX, S_HUDLESS, S_SYNC, S_LINES, S_NECNT, S_AUTOF, S_APPLY, S_REPORT,
       S_LIMIT, S_CAMJIT, S_ANTILAG, S_LATSHOW, S_SHOT, S_BACKEND, S_RENDERER, S_DEVRESET, S_X, S_Y, S_COUNT };
static int g_upscaler, g_motion, g_corner, g_latshow, g_fill, g_short, g_ui_dev;
static float g_ui_x, g_ui_y, g_ui_size;
static const struct { int id; const char *key; int *i; float *f; float start, lo, hi; } KEPT[] = {   // start: with no line in the file
    {S_MODE, "mode", &g_mode, NULL, M_QUALITY, 0, M_ULTRA}, {S_UPSCALER, "upscaler", &g_upscaler, NULL, 0, 0, 1}, {S_NONE, "generator", &g_gen, NULL, 0, 0, 1}, {S_RENDERER, "renderer", &g_renderer, NULL, 0, 0, 1}, {S_SHARP, "sharp", NULL, &g_sharp_pct, 66, 0, 100}, {S_FG, "fg", &g_fg, NULL, 1, 0, 6},
    {S_TARGET, "target", &g_target, NULL, 0, 0, 1000}, {S_CAP, "cap", &g_cap, NULL, 0, 0, 1000}, {S_PACING, "pacing", &g_pacing, NULL, 1, 0, 1}, {S_KEEP, "autoscale", &g_keep, NULL, 0, 0, 120},
    {S_VSYNC, "vsync", &g_vsync, NULL, 0, 0, 1}, {S_MOTION, "motion", &g_motion, NULL, 0, 0, 2}, {S_CULL, "cull", &g_cull, NULL, CU_OFF, CU_OFF, CU_SHOW},
    {S_ANTILAG, "antilag", &g_antilag, NULL, 0, 0, 1}, {S_FPSC, "counter", &g_corner, NULL, 2, 0, 4}, {S_LATSHOW, "latency", &g_latshow, NULL, 0, 0, 1},
    {S_SCALE, "scale", NULL, &g_scale_pct, 32, 32, 99}, {S_MIP, "mip", NULL, &g_mip_extra, 0, -2, 2}, {S_CAMJIT, "camjit", &g_camjit, NULL, 1, 0, 1},
    {S_FILL, "rfill", &g_fill, NULL, 2, 0, 2}, {S_BUDGET, "budget", &g_mo_budget, NULL, 140, 20, 600}, {S_MINPX, "minpx", NULL, &g_mo_min_px, 6, 2, 24},
    {S_STILL, "still", NULL, &g_mo_still_px, 0.03f, 0, 0.5f}, {S_REUSE, "reuse", &g_mo_keep, NULL, 1, 0, 1},
    {S_LAT, "latcap", &g_short, NULL, 1, 0, 1}, {S_SIZE, "size", NULL, &g_ui_size, 100, 60, 150}, {S_NONE, "dev", &g_ui_dev, NULL, 0, 0, 1},
    {S_X, "x", NULL, &g_ui_x, 0.03f, 0, 0.95f}, {S_Y, "y", NULL, &g_ui_y, 0.06f, 0, 0.95f}};
enum { NKEPT = sizeof KEPT / sizeof *KEPT };
static float kept_get(int k) { return KEPT[k].i ? (float)*KEPT[k].i : *KEPT[k].f; }
static void kept_set(int k, float v) {
    v = fminf(fmaxf(v, KEPT[k].lo), KEPT[k].hi);
    if (KEPT[k].i) *KEPT[k].i = (int)lroundf(v); else *KEPT[k].f = v;
}
static int kept_of(int id) { for (int k = 0; k < NKEPT; k++) if (id && KEPT[k].id == id) return k; return -1; }
static void settings_keep(void) {   // what differs from the file goes into it
    for (int k = 0; k < NKEPT; k++) ini_put_num(&g_ini, KEPT[k].key, kept_get(k));
    ini_save(&g_ini);
}

// ---- NoExcuse's own settings, in its file. missing: what no line means
static const struct { int id; const char *key; float missing; } INI[] = {
    {S_GD, "DepthAwareMfg", 0}, {S_GH, "FgGuardMfg", 0}, {S_GA, "AntiGhostMfg", 0}, {S_NEURAL, "NeuralScale", 0}, {S_TEAR, "TearFree", 0}, {S_QCUT, "QueueCut", 1},
    {S_PRIO, "HighPriorityPresentQueue", 1}, {S_HUDFIX, "HudFix", 1}, {S_HUDLESS, "DisableHudless", 0}, {S_SYNC, "ForceSyncPacing", 0}, {S_LINES, "DebugPacingLines", 0},
    {S_NECNT, "FpsCounter", 0}, {S_AUTOF, "DfgAdaptive", 1}};
static int ini_of(int id) { for (int i = 0; i < (int)(sizeof INI / sizeof *INI); i++) if (INI[i].id == id) return i; return -1; }

// ---- What can be picked now
static int ne_on(int id, int k) { (void)id; (void)k; return ne_in() || (!pfg_generator() && pfg_most_generated() >= 4); }
static int up_on(int id, int k) { (void)id; (void)k; return g_mode != M_OFF; }
static int om_on(int id, int k) { (void)id; (void)k; return g_mo_ok && !g_mo_off; }
static int s_on(int id, int k) {   // k: a choice of it, -1 the whole row
    switch (id) {
    case S_MODE: return k <= M_NATIVE || g_size_ok;
    case S_FG: return k < 0 ? pfg_most_generated() > 0 || ne_in() || pfg_generation_left_out() : !k || (pfg_generation_left_out() && (k == 1 || (g_gen && k < 6 && !pfg_vulkan()))) || (unsigned)k <= pfg_most_generated() || ne_ready();
    case S_SCALE: return g_mode >= M_QUALITY && g_size_ok;
    case S_KEEP: return g_mode != M_OFF && g_size_ok && g_short && auto_steps() > 1;
    case S_MOTION: return g_mo_ok;
    case S_ANTILAG: return latency_ready();
    case S_LATSHOW: return g_corner != 0 && !pfg_vulkan();   // it does not know it
    case S_PACING: return g_fg != 0;
    case S_UPSCALER: return upscaler_ready(k);
    case S_ENGINE: return !pfg_vulkan() && (k < 0 || engine_file(k));
    case S_RENDERER: return pfg_can_restart() && (k <= 0 || vulkan_there());
    case S_APPLY: return pfg_can_restart();
    }
    return 1;
}
static float s_get(int id);
// What is to be seen at all: what this card can run and is installed. That does not change while playing, so no row moves away under
// the mouse; what only the engine in use rules out is greyed (s_on)
static int s_there(const MenuItem *t, int k) {
    int id = t->id;
    if (t->type == MENU_INFO && id != S_LIMIT) return 1;   // its id is s_info's
    if (k >= 0 && k == (int)s_get(id)) return 1;   // a pick made on another card
    if (t->page == 4 || ini_of(id) >= 0) return ne_can() || ne_in();
    switch (id) {
    case S_UPSCALER: return k <= 0 || upscaler_ready(k);
    case S_ENGINE: return k <= 0 || (k == 1 ? ne_can() : engine_file(k));
    case S_FG: return k <= 1 || ne_can() || (k <= 3 && intel() && engine_file(2));   // Intel's own cards make 4x
    case S_TARGET: case S_GUARDS: return ne_can() || ne_in();
    case S_ANTILAG: return latency_own() || (intel() ? engine_file(2) : latency_ready());
    case S_KEEP: return g_size_ok;
    case S_RENDERER: return k <= 0 || vulkan_there();
    case S_LIMIT: return g_keep != 0 && s_on(S_KEEP, -1);   // right under the slider that brings it
    }
    return 1;
}
static float s_get(int id) {
    int i = ini_of(id), k = kept_of(id);
    if (i >= 0) return ini_num(&g_ne, INI[i].key, INI[i].missing);
    if (id == S_ANTILAG && (latency_own() || intel())) return latency_own() != 0;   // not the switch's doing
    if (k >= 0) return kept_get(k);
    switch (id) {
    case S_ENGINE: return pfg_vulkan() ? 0 : (float)engine_chosen();
    case S_GUARDS: return s_get(S_GD) > 0 && s_get(S_GH) > 0 && s_get(S_GA) > 0;
    case S_DEV: return (float)menu_dev_on();
    }
    return 0;
}

// ---- A pick
extern const MenuItem ITEMS[];
static int g_nitems, g_many;   // g_many: several at once, saved after the last
static void s_set(int id, float v);
static void s_defaults(int dev) {
    g_many = 1;
    for (const MenuItem *t = ITEMS; t < ITEMS + g_nitems; t++) {
        if ((t->page != 0) != dev || !t->get || !t->set || t->id == S_DEV || t->id == S_SIZE) continue;
        float def = setup_value(t->id, t->def);
        if (t->on && (!t->on(t->id, -1) || (t->type == MENU_CHOICE && !t->on(t->id, (int)def)))) continue;
        if (fabsf(t->get(t->id) - def) > 1e-4f) t->set(t->id, def);
    }
    g_many = 0;
}
static void motion_apply(void) { g_camera_only = g_motion == 2; g_mo_off = g_motion != 0; }
static void s_set(int id, float v) {
    int i = ini_of(id), k = kept_of(id), n = (int)lroundf(v), was = (int)s_get(id);
    if (id == S_CAP && n < 15) v = 0;
    if ((id == S_TARGET || id == S_KEEP) && n < 30) v = 0;
    if (i >= 0) { if (id == S_QCUT && n == 1) ini_put(&g_ne, INI[i].key, "Auto"); else ini_put_num(&g_ne, INI[i].key, n); }
    if (k >= 0) kept_set(k, v);
    switch (id) {
    case S_MODE: case S_SCALE: case S_KEEP: auto_reset(); mode_apply(); break;
    case S_UPSCALER: pfg_set_upscaler((unsigned)g_upscaler); if (g_upscaler != was) g_restart = pfg_can_restart(); break;
    case S_SHARP: pfg_set_sharpness(g_sharp_pct / 100); break;
    case S_FG: ini_put(&g_ini, "fg_classic", NULL); fg_apply(was); break;   // a pick made with Vulkan counts for Classic too
    case S_ENGINE:
        if (!n && g_fg > 1) { g_fg = 1; pfg_set_generated(1); limit_send(); }   // AMD's own: 2x at most
        engine_pick(n);
        break;
    case S_TARGET: ne_config(); limit_send(); if (g_target != was && g_fg == 6 && ne_in()) g_restart = pfg_can_restart(); break;   // only Auto reads it from the file
    case S_GUARDS: for (int g = S_GD; g <= S_GA; g++) ini_put_num(&g_ne, INI[ini_of(g)].key, n); if (ne_in()) g_restart = pfg_can_restart(); break;
    case S_PACING: case S_CAP: limit_send(); break;
    case S_VSYNC: pfg_set_vsync(g_vsync); break;
    case S_MOTION: motion_apply(); break;
    case S_FPSC: menu_set_fps_counter(g_corner); break;
    case S_SIZE: menu_set_scale(g_ui_size / 100); break;
    case S_DEV: g_ui_dev = n != 0; menu_set_dev(n); break;
    case S_FILL: pfg_set_scope_outline(g_fill); break;
    case S_MINPX: g_mo_small_px = g_mo_min_px; break;
    case S_LAT: pfg_set_short_queue(g_short); auto_reset(); mode_apply(); break;
    case S_RESET: s_defaults(0); break;
    case S_DEVRESET: s_defaults(1); break;
    case S_APPLY: g_restart = pfg_can_restart(); break;
    case S_REPORT: report_click(); break;
    case S_BACKEND: backend_check(); break;
    case S_RENDERER: renderer_send(); if (n != was) g_restart = pfg_can_restart(); break;
    case S_SHOT: g_shot_wanted = 1; g_shot_due = GetTickCount64() + 4000; break;
    }
    for (const MenuItem *t = ITEMS; t < ITEMS + g_nitems; t++) if (t->id == id && t->key) { g_log(t->get ? "F11 menu: %s %g" : "F11 menu: %s", t->key, t->get ? s_get(id) : 0); break; }
    if (g_many) return;
    ini_save(&g_ne);
    settings_keep();
}
static void s_info(int id, wchar_t *o, int n) {
    switch (id) {
    case 1: _snwprintf(o, n, L"%u \x00d7 %u \x2192 %u \x00d7 %u   (%.0f %%)", g_render_w, g_render_h, g_out_w, g_out_h, g_out_w ? 100.0 * g_render_w / g_out_w : 0); break;
    case 2: _snwprintf(o, n, L"%ls / %ls", pfg_upscaler_name(), !pfg_generates() ? L"-" : pfg_generator() ? L"XeSS FG" : pfg_most_generated() >= 4 ? L"NoExcuse FG" : L"AMD FG"); break;
    case 3: _snwprintf(o, n, L"%d objects, %.2f ms", (int)g_mo_shown, g_mo_ms); break;
    case 4: { unsigned t = g_mo_kept + g_mo_twice; _snwprintf(o, n, L"%.0f %% kept from the last frame", t ? 100.0 * g_mo_kept / t : 0); break; }
    case 5: _snwprintf(o, n, L"%llu draws skipped, %u wrong", (unsigned long long)g_cu_total_skips, g_cu_false); break;
    case 6: { double w, s, d; pfg_pacing_stats(&w, &s, &d); if (s > 0) _snwprintf(o, n, L"%.1f ms \x00b1 %.1f, game %.1f ms", s, d, w); else _snwprintf(o, n, L"needs frame generation"); break; }
    case S_ANTILAG:
        if (latency_own()) _snwprintf(o, n, L"on, it comes with the XeSS engine");
        else if (intel()) _snwprintf(o, n, L"comes with the XeSS engine");
        break;
    case S_LIMIT:
        if (g_look.every <= 0) _snwprintf(o, n, L"Looking what Arma waits for\x2026");
        else if (g_look.every <= g_look_goal * 1.05) _snwprintf(o, n, L"%.0f real fps: enough, %ls", 1000 / g_look.every, g_auto.step ? L"with a smaller size" : L"at the full size");
        else if (g_look.waits) _snwprintf(o, n, L"%.0f real fps, the graphics card is the limit: %.0f %% of the mode's size", 1000 / g_look.every, 100 * share() / mode_share());
        else _snwprintf(o, n, L"%.0f real fps, the processor is the limit: a smaller size would not help", 1000 / g_look.every);
        break;
    case 8: _snwprintf(o, n, L"%ls", renderer_name()); break;
    case 7: _snwprintf(o, n, L"%u timeouts in %u frames", pfg_late_frames(), pfg_frames_made()); break;
    }
}
static const wchar_t *const N_MODE[] = {L"Off", L"Native", L"Quality", L"Balanced", L"Perf", L"Ultra"};
static const wchar_t *const N_UP[] = {L"FSR", L"XeSS"};
static const wchar_t *const N_FG[] = {L"Off", L"2x", L"3x", L"4x", L"5x", L"6x", L"Auto"};
static const wchar_t *const N_ENG[] = {L"FSR", L"NoExcuse", L"XeSS"};
static const wchar_t *const N_MV[] = {L"Full", L"Weapon", L"Camera"};
static const wchar_t *const N_FPS[] = {L"Off", L"Top left", L"Top right", L"Low left", L"Low right"};
static const wchar_t *const N_QC[] = {L"Off", L"Auto", L"Mild", L"Strong"};
static const wchar_t *const N_HL[] = {L"Auto", L"Shown", L"Game's"};
static const wchar_t *const N_CU[] = {L"Off", L"On", L"Verify", L"Boxes"};
static const wchar_t *const N_FILL[] = {L"Wide", L"Thin", L"None"};
static const wchar_t *const N_TABS[] = {L"Image", L"Motion", L"Frames", L"NoExcuse", L"Tests", L"Renderer"};
static const wchar_t *const N_REND[] = {L"Classic", L"Vulkan"};
// ---- What depends on the card: texts_update writes them
static wchar_t g_lat_label[32], g_lat_tip[120], g_up_tip[120], g_fg_tip[120], g_eng_tip[120];
static void texts_update(void) {   // about 87 letters fit
    static int was = -1;
    int own = (int)latency_own(), ne = ne_can(), vk = pfg_vulkan(), key = own | vk << 6 | ne << 2 | nvidia() << 3 | intel() << 4 | upscaler_ready(1) << 5 | engine_file(2) << 7 | (int)pfg_most_generated() << 9;
    if (key == was) return;
    was = key;
    _snwprintf(g_lat_label, 31, L"%hs", latency_name());
    lstrcpynW(g_lat_tip, own ? L"Less input delay. On by itself: the frame generation engine brings it."
                         : intel() && vk ? L"Less input delay. It needs the XeSS engine, and that needs the Classic renderer."
                         : intel() ? L"Less input delay. Pick XeSS as the frame generation engine to turn it on."
                         : nvidia() ? L"NVIDIA's input delay reduction, for when the graphics card is the limit. New, untested."
                         : L"AMD's input delay reduction. Helps when the graphics card is the limit.", 120);
    lstrcpynW(g_up_tip, intel() && !upscaler_ready(1) ? L"Intel's XeSS suits this card better: run Install.bat again to add it."
                        : intel() ? L"Rebuilds the picture from the smaller one. XeSS is made for this card."
                        : L"Rebuilds the picture from the smaller one. FSR suits Radeon cards best.", 120);
    lstrcpynW(g_fg_tip, vk ? L"Shown frames for each real one. Vulkan makes 2x; more needs Classic (Dev, Renderer)."
                        : ne ? L"Shown frames for each real one. 2x is the steadiest. More changes to NoExcuse by itself."
                        : L"Shown frames for each real one. 2x is the steadiest.", 120);
    lstrcpynW(g_eng_tip, vk ? L"With Vulkan only FSR. NoExcuse and XeSS need the Classic renderer (Dev, Renderer)."
                         : ne ? engine_file(2) ? L"FSR: 2x, least delay. NoExcuse: up to 6x. XeSS: 2x." : L"FSR: 2x, least delay. NoExcuse: up to 6x."
                         : intel() && engine_file(2) ? L"XeSS is made for this card. FSR: 2x on any card."
                         : L"What makes the frames between. FSR: 2x on any card.", 120);
    menu_touch();
}
#define HEAD(pg, l) {NULL, l, NULL, pg, MENU_HEAD, 0, NULL, 0, 0, 0, 0, 0, NULL, NULL, NULL, NULL, NULL, NULL, 0}
#define CHOICE(pg, k, l, nm, d, on, fl, tip) {k, l, tip, pg, MENU_CHOICE, fl, nm, sizeof nm / sizeof *nm, 0, 0, 1, d, NULL, NULL, s_get, s_set, on, NULL, 
#define SLIDER(pg, k, l, lo, hi, st, d, f, sp, on, fl, tip) {k, l, tip, pg, MENU_SLIDER, fl, NULL, 0, lo, hi, st, d, f, sp, s_get, s_set, on, NULL, 
#define TOGGLE(pg, k, l, d, on, fl, tip) {k, l, tip, pg, MENU_TOGGLE, fl, NULL, 0, 0, 1, 1, d, NULL, NULL, s_get, s_set, on, NULL, 
#define ACTION(pg, k, l, on, fl, tip) {k, l, tip, pg, MENU_ACTION, fl, NULL, 0, 0, 1, 1, 0, NULL, NULL, NULL, s_set, on, NULL, 
#define INFO(pg, l, i) {NULL, l, NULL, pg, MENU_INFO, 0, NULL, 0, 0, 0, 0, 0, NULL, NULL, NULL, NULL, NULL, s_info, i}
#define RS L"   Needs Restart below, or the next game start."
const MenuItem ITEMS[] = {
    HEAD(0, L"PICTURE"),
    CHOICE(0, "mode", L"Mode", N_MODE, 2, s_on, 0, L"Native: best image. Quality and below: Arma renders smaller, the upscaler rebuilds it.") S_MODE},
    CHOICE(0, "upscaler", L"Upscaler", N_UP, 0, s_on, 0, g_up_tip) S_UPSCALER},
    SLIDER(0, "sharp", L"Sharpness", 0, 100, 1, 66, L"%.0f %%", L"Off", up_on, 0, L"Sharpens the finished picture. Too much makes leaves and wires shimmer.") S_SHARP},
    CHOICE(0, "motion", L"Motion vectors", N_MV, 0, s_on, 0, L"Full: all that moves. Weapon: only your gun. Camera: fastest, but things smear.") S_MOTION},
    SLIDER(0, "autoscale", L"Auto render scale", 0, 120, 5, 0, L"%.0f fps", L"Off", s_on, MENU_LAZY, L"Renders smaller while the graphics card keeps Arma under this many real fps. A short stop at each change.") S_KEEP},
    {NULL, L"", NULL, 0, MENU_INFO, 0, NULL, 0, 0, 0, 0, 0, NULL, NULL, NULL, NULL, NULL, s_info, S_LIMIT},
    HEAD(0, L"FRAME GENERATION"),
    CHOICE(0, "fg", L"Multiplier", N_FG, 1, s_on, 0, g_fg_tip) S_FG},
    CHOICE(0, "engine", L"Engine", N_ENG, 0, s_on, 0, g_eng_tip) S_ENGINE},
    TOGGLE(0, "pacing", L"Even pacing", 1, s_on, 0, L"Shows the frames at an even beat when Arma's are uneven. Costs no fps.") S_PACING},
    SLIDER(0, "target", L"Shown fps limit", 0, 360, 5, 0, L"%.0f fps", L"Screen", ne_on, MENU_LAZY, L"The most frames shown, and what Auto aims for. NoExcuse only.") S_TARGET},
    TOGGLE(0, "guards", L"Artifact guards", 1, ne_on, 0, L"Fewer halos on generated frames, a little more GPU time. NoExcuse only.") S_GUARDS},
    HEAD(0, L"DELAY AND LIMITS"),
    {"antilag", g_lat_label, g_lat_tip, 0, MENU_TOGGLE, 0, NULL, 0, 0, 1, 1, 0, NULL, NULL, s_get, s_set, s_on, s_info, S_ANTILAG},
    SLIDER(0, "cap", L"Real fps limit", 0, 200, 1, 0, L"%.0f fps", L"None", NULL, MENU_LAZY, L"The most frames Arma itself renders. A steady limit looks smoother.") S_CAP},
    TOGGLE(0, "vsync", L"V-Sync", 0, s_on, 0, L"No tearing, more delay. Leave it off with FreeSync.") S_VSYNC},
    HEAD(0, L"OVERLAY AND MENU"),
    CHOICE(0, "counter", L"Performance overlay", N_FPS, 2, NULL, 0, L"Real and shown frames a second, in a corner.") S_FPSC},
    TOGGLE(0, "latency", L"Show latency", 0, s_on, 0, L"Adds ms from input to picture to the overlay. The screen's own delay is not counted.") S_LATSHOW},
    SLIDER(0, "size", L"Panel size", 60, 150, 5, 100, L"%.0f %%", NULL, NULL, MENU_LAZY, L"This window's size. Drag its title to move it.") S_SIZE},
    ACTION(0, "reset", L"Reset", NULL, MENU_FOOT, L"Everyday settings back to what suits this graphics card and screen.") S_RESET},
    ACTION(0, "report", L"Test report", NULL, MENU_FOOT, g_report_tip) S_REPORT},
    TOGGLE(0, "dev", L"Dev", 0, NULL, MENU_FOOT, L"Experimental and test settings. They can look wrong or cost fps.") S_DEV},

    HEAD(1, L"RENDERING"),
    SLIDER(1, "scale", L"Render scale", 32, 99, 1, 32, L"%.0f %%", L"By mode", s_on, MENU_LAZY, L"Any render size instead of the mode's. Arma freezes for a moment at each change.") S_SCALE},
    SLIDER(1, "mip", L"Texture detail", -2, 2, 0.25f, 0, L"%+.2f", NULL, up_on, 0, L"Below 0: sharper textures that may shimmer. Above 0: softer and calmer.") S_MIP},
    TOGGLE(1, "camjit", L"Camera jitter", 1, up_on, 0, L"Nudges the camera a fraction of a pixel each frame so FSR can add detail. Off: steadier, softer edges.") S_CAMJIT},
    HEAD(1, L"MASKS"),
    CHOICE(1, "rfill", L"Reticle outline", N_FILL, 2, NULL, 0, L"How much around a scope's lines is kept out of the upscaler.") S_FILL},

    HEAD(2, L"OBJECT MOTION"),
    SLIDER(2, "budget", L"Objects a frame", 20, 600, 10, 140, L"%.0f", NULL, om_on, 0, L"Aim for how many things get their own motion. Fewer: less CPU time, more smearing far away.") S_BUDGET},
    SLIDER(2, "minpx", L"Smallest size", 2, 24, 1, 6, L"%.0f px", NULL, om_on, 0, L"Things smaller than this on the screen keep the camera's motion.") S_MINPX},
    SLIDER(2, "still", L"Still below", 0, 0.5f, 0.01f, 0.03f, L"%.2f px", L"Never", om_on, 0, L"Things moving less than this a frame are left out and looked at again later.") S_STILL},
    TOGGLE(2, "reuse", L"Keep positions", 1, om_on, 0, L"Uses last frame's positions again instead of working them out twice. Off: the old, slower way.") S_REUSE},
    HEAD(2, L"NOW"),
    INFO(2, L"Cost", 3),
    INFO(2, L"Positions", 4),

    HEAD(3, L"PACING"),
    TOGGLE(3, "latcap", L"Short queue", 1, NULL, 0, L"Arma waits for the GPU before the next frame: less delay. Off: maybe more fps, more delay.") S_LAT},
    HEAD(3, L"FRAME TIMES"),
    {NULL, L"", NULL, 3, MENU_GRAPH, 0, NULL, 0, 0, 0, 0, 0, NULL, NULL, NULL, NULL, NULL, NULL, 0},
    INFO(3, L"Handed over", 6),
    INFO(3, L"Bridge", 7),
    ACTION(3, "apply", L"Restart frame generation", s_on, 0, L"Applies what needs a restart, now. Pacing can be a little worse until the next game start.") S_APPLY},

    HEAD(4, L"GUARDS"),
    TOGGLE(4, "gdepth", L"Depth guard", 1, ne_on, MENU_RESTART, L"Keeps near and far things apart at edges." RS) S_GD},
    TOGGLE(4, "ghalo", L"Halo guard", 1, ne_on, MENU_RESTART, L"Protects heads and weapons in fast turns." RS) S_GH},
    TOGGLE(4, "gghost", L"Ghost guard", 1, ne_on, MENU_RESTART, L"For rotors and other fast small things." RS) S_GA},
    SLIDER(4, "neural", L"Network size", 0, 100, 25, 100, L"%.0f %%", L"Auto", ne_on, MENU_RESTART, L"The motion network's resolution. Lower: faster, rougher." RS) S_NEURAL},
    HEAD(4, L"OUTPUT"),
    TOGGLE(4, "adaptive", L"Smooth Auto", 1, ne_on, MENU_RESTART, L"Auto uses in-between ratios. Off: whole steps only." RS) S_AUTOF},
    TOGGLE(4, "tearfree", L"Tear-free", 0, ne_on, MENU_RESTART, L"No tearing without V-Sync, but about 6 ms more delay." RS) S_TEAR},
    CHOICE(4, "qcut", L"Low latency", N_QC, 1, ne_on, MENU_RESTART, L"NoExcuse's shorter GPU queue." RS) S_QCUT},
    TOGGLE(4, "prio", L"High priority", 1, ne_on, MENU_RESTART, L"The present queue goes first on the GPU." RS) S_PRIO},
    TOGGLE(4, "hudfix", L"HUD fix", 1, ne_on, MENU_RESTART, L"Keeps the HUD still on generated frames." RS) S_HUDFIX},
    CHOICE(4, "hudless", L"Made from", N_HL, 2, ne_on, MENU_RESTART, L"The picture frames are made from: with the HUD (Shown) or without (Game's)." RS) S_HUDLESS},
    TOGGLE(4, "sync", L"No async compute", 0, ne_on, MENU_RESTART, L"Frame generation waits its turn. Try it if frames flicker." RS) S_SYNC},
    ACTION(4, "apply2", L"Restart frame generation", s_on, 0, L"Applies what is changed here, now. Pacing can be a little worse until the next game start.") S_APPLY},

    HEAD(5, L"TESTS"),
    CHOICE(5, "cull", L"Culling", N_CU, 0, NULL, 0, L"The card skips hidden buildings; rarely worth it. Verify counts mistakes, Boxes draws what it tests.") S_CULL},
    TOGGLE(5, "lines", L"Pacing bar", 0, ne_on, MENU_RESTART, L"AMD's coloured bar at the screen's edge: even colours, even frames." RS) S_LINES},
    TOGGLE(5, "necount", L"NoExcuse counter", 0, ne_on, MENU_RESTART, L"NoExcuse's own line: multiplier, fps, GPU time." RS) S_NECNT},
    ACTION(5, "apply3", L"Restart frame generation", s_on, 0, L"Applies what is changed here, now. Pacing can be a little worse until the next game start.") S_APPLY},
    ACTION(5, "shot", L"Save FSR picture", NULL, 0, L"4 seconds after the click, so close the menu and move: the picture without the HUD (Pace\\shots\\fsr_<n>.bmp) and what FSR got in 4 frames (.raw, 320 MB).") S_SHOT},
    HEAD(5, L"NOW"),
    INFO(5, L"Render", 1),
    INFO(5, L"Running", 2),
    INFO(5, L"Culling", 5),
    ACTION(5, "devreset", L"Reset Dev settings", NULL, 0, L"Everything on the Dev tabs back to its default.") S_DEVRESET},

    HEAD(6, L"WHO SHOWS THE PICTURE"),
    CHOICE(6, "renderer", L"Renderer", N_REND, 0, s_on, 0, g_rend_tip) S_RENDERER},
    HEAD(6, L"NOW"),
    INFO(6, L"Shown by", 8),
    INFO(6, L"Running", 2),
    ACTION(6, "check", L"Check the renderer", NULL, 0, g_backend_tip) S_BACKEND},
};
static void panel_header(wchar_t *o, int n) {
    const wchar_t *gpu = pfg_card_name();
    if (!gpu) gpu = L"";
    const wchar_t *by = pfg_vulkan() ? L"   Vulkan" : L"";
    if (g_fsr_on) _snwprintf(o, n, L"%ls   %u\x00d7%u \x2192 %u\x00d7%u%ls", gpu, g_render_w, g_render_h, g_out_w, g_out_h, by); else _snwprintf(o, n, L"%ls   %u\x00d7%u%ls", gpu, g_out_w, g_out_h, by);
}
static void panel_moved(float x, float y) { g_ui_x = x; g_ui_y = y; settings_keep(); }

// ---- At the start of the game, before the helper
// settings.txt: the older versions' everyday settings. Its third line is frame generation, its fourth has a word for each other
// one that was not at its usual value. Taken over once and left as it is, for a way back
static int settings_import(void) {   // 0: there are none
    static int limit, sharp;
    static const struct { const char *word; int *to, value; } WORD[] = {
        {"dlaa", &g_mode, M_NATIVE}, {"quality", &g_mode, M_QUALITY}, {"balanced", &g_mode, M_BALANCED}, {"performance", &g_mode, M_PERF}, {"ultra_performance", &g_mode, M_ULTRA},
        {"vsyncoff", &g_vsync, 0}, {"fpstop_left", &g_corner, 1}, {"fpstop_right", &g_corner, 2}, {"fpsbottom_left", &g_corner, 3}, {"fpsbottom_right", &g_corner, 4},
        {"camonly", &g_motion, 2}, {"nomotion", &g_motion, 1}, {"nobldcull", &g_cull, CU_OFF}, {"bldverify", &g_cull, CU_VERIFY}, {"bldshow", &g_cull, CU_SHOW},
        {"cap60", &limit, 60}, {"cap90", &limit, 90}, {"cap120", &limit, 120}, {"sharpoff", &sharp, 0}, {"sharplow", &sharp, 42}, {"sharphigh", &sharp, 87}};
    char *t = file_read(L"settings.txt"), *l = t;
    for (int i = 0; l && i < 2; i++) if ((l = strchr(l, '\n'))) l++;
    char *words = l ? strchr(l, '\n') : NULL;
    if (!words) { free(t); return 0; }
    g_fg = min(max(atoi(l), 0), 6);
    if (!strstr(words, " fg6")) g_fg = (int[]){0, 1, 2, 3, 6, 4, 5}[g_fg];   // Auto was before 5x once
    g_mode = M_OFF; g_vsync = 1; g_corner = 0; limit = 0; sharp = 66;
    for (char *w = strtok(words, " \r\n"); w; w = strtok(NULL, " \r\n")) {
        for (unsigned i = 0; i < sizeof WORD / sizeof *WORD; i++) if (!strcmp(w, WORD[i].word)) *WORD[i].to = WORD[i].value;
        sscanf(w, "capcustom%d", &limit);
        sscanf(w, "t%d", &g_target);
    }
    g_cap = limit < 15 ? 0 : min(limit, 1000);
    g_target = g_target < 30 ? 0 : min(g_target, 1000);
    if (!ini_line(&g_ini, "sharp")) g_sharp_pct = (float)sharp;
    free(t);
    g_log("Pace: the settings of the version before are taken over (settings.txt)");
    return 1;
}
static void menu_boot(void) {
    g_ini.read = g_ne.read = g_eng.known = 0;
    for (int k = 0; k < NKEPT; k++) kept_set(k, ini_num(&g_ini, KEPT[k].key, KEPT[k].start));
    if (ini_num(&g_ini, "vulkan_try", 0)) {
        g_log("Pace: the game ended within the first frames with Vulkan present: back to Classic");
        g_renderer = 0;
        ini_put(&g_ini, "vulkan_try", NULL);
    }
    if (!g_ini.there) ini_put(&g_ini, "; Pace's settings, set in the F11 menu. Delete this file for the usual ones", NULL);
    if (!ini_line(&g_ini, "mode") && !settings_import()) ini_put(&g_ini, "setup", "1");   // nothing chosen yet: setup_first
    g_mo_small_px = g_mo_min_px;
    motion_apply();
    pfg_set_upscaler((unsigned)g_upscaler);
    pfg_set_generator((unsigned)g_gen);
    pace_engine_swap();   // a choice that waited for this start
    ne_config();
    if (ini_num(&g_ini, "tearoff", 0) == 0) { ini_put(&g_ne, "TearFree", "0"); ini_put(&g_ini, "tearoff", "1"); }   // once: it was on at first and costs about 6 ms of delay
    ini_save(&g_ne);
    settings_keep();
}
static int menu_start(DXGI_FORMAT format) {   // once the helper runs
    g_nitems = sizeof ITEMS / sizeof *ITEMS;
    pfg_set_scope_outline(g_fill);
    pfg_set_short_queue(g_short);
    int ok = menu_init(g_dev, g_ctx, g_out_w, g_out_h, format, ITEMS, g_nitems, N_TABS, sizeof N_TABS / sizeof *N_TABS, panel_header, panel_moved, g_ui_x, g_ui_y, g_ui_size / 100, g_ui_dev);
    menu_set_there(s_there);
    texts_update();
    menu_set_key(VK_F11, L"F11");   // Arma's F1 to F10 pick squad members
    menu_set_fps_counter(g_corner);
    return ok;
}
