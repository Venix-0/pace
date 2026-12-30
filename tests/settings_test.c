// Copyright (c) 2026 Venix.
// Where Pace finds itself, what it reads from the files of this and older versions, what it writes, and the limits that follow.
#define pfg_refresh t_hz
#define pfg_set_shown_limit t_limit
#define pfg_set_base_cap t_base
#define pfg_expect_size t_room
#define pfg_vulkan t_vk
#define pfg_most_generated t_most
#define pfg_can_restart t_can
#define pfg_running t_runs
#define pfg_set_vulkan t_want
#include "../pace_core.c"
#include <stdarg.h>
static double hz = 199.98; double t_hz(void) { return hz; }
static uint32_t limit; void t_limit(uint32_t us) { limit = us; }
static float base; void t_base(float ms) { base = ms; }
static int vk, most = 5, can, runs; int t_vk(void) { return vk; } unsigned t_most(void) { return (unsigned)most; } int t_can(void) { return can; } int t_runs(void) { return runs; }
static wchar_t vk_exe[MAX_PATH]; void t_want(const wchar_t *e) { lstrcpynW(vk_exe, e ? e : L"", MAX_PATH); }
static int bad, most_changes; static UINT room_w;
void t_room(UINT w, UINT h) { (void)h; room_w = w; }
#define CHECK(ok, ...) do { if (!(ok)) { bad++; printf("FAILED line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)
static void say(const char *fmt, ...) { va_list a; va_start(a, fmt); vprintf(fmt, a); va_end(a); puts(""); }
static void file(const wchar_t *name, const char *text) { wchar_t p[MAX_PATH]; if (!text) { DeleteFileW(mod_file(name, p)); return; } FILE *f = _wfopen(mod_file(name, p), L"wb"); fputs(text, f); fclose(f); }
static void folder(int k, const wchar_t *dir, const wchar_t *exe) {   // a game folder of its own
    wchar_t p[MAX_PATH]; GetTempPathW(MAX_PATH - 60, g_dir); _snwprintf(g_dir + wcslen(g_dir), 50, L"pace_set_%lu_%d", GetCurrentProcessId(), k); CreateDirectoryW(g_dir, NULL);
    if (!dir) return;
    _snwprintf(p, MAX_PATH, L"%ls\\%ls", g_dir, dir); CreateDirectoryW(p, NULL); _snwprintf(p, MAX_PATH, L"%ls\\%ls\\%ls", g_dir, dir, exe); fclose(_wfopen(p, L"w"));
}
static void boot(const char *settings, const char *panel) {   // the start of the game with these files
    file(L"settings.txt", settings); file(L"panel.ini", panel);
    g_mode = g_fg = g_cap = g_target = g_corner = g_cull = 3; g_sharp_pct = 1;   // whatever was there does not count
    menu_boot();
}
static int line(const wchar_t *name, const char *want) { char *t = file_read(name); int n = 0; for (char *p = t; p && (p = strstr(p, want)); p++) n += (p == t || p[-1] == '\n') && strchr("\r\n", p[strlen(want)]); free(t); return n; }
// A game: cpu ms of its own, gpu ms at the mode's size of which most goes with the pixels; the two overlap by half. Minutes in a moment
typedef struct { double cpu, gpu; } Load;
static int auto_play(AutoScale *a, double *now, double minutes, Load l, Load m, double swing, double goal, double cap, double *fps) {
    int changes = 0; double end = *now + minutes * 60000, from = *now, sum = 0; unsigned n = 0; AutoLook look;
    while (*now < end) {
        double k = swing ? 0.5 + 0.5 * sin((*now - from) / swing * 6.283) : 0, cpu = l.cpu + (m.cpu - l.cpu) * k, gpu = l.gpu + (m.gpu - l.gpu) * k;
        double p = AUTO_SHARE[a->step] * AUTO_SHARE[a->step], jump = 1 + 0.25 * ((n * 7919 % 101) / 100.0 - 0.5), after = fmax(0.3, gpu * (0.25 + 0.75 * p) * jump - cpu / 2), busy = cpu * jump + after, every = fmax(busy + 0.5, cap);
        *now += every; n++; sum += every;
        if (auto_frame(a, *now, busy, after, every - cpu * jump, every, goal, 3, &look)) { changes++; *now += 60; }
    }
    if (fps) *fps = 1000 * n / sum;
    return changes;
}
static void auto_test(void) {
    AutoScale a = {0}; double now = 1000, fps; int c;
    c = auto_play(&a, &now, 5, (Load){8, 22}, (Load){0}, 0, 16.7, 0, &fps); CHECK(a.step >= 1 && c <= 2, "graphics card too slow: step %d after %d changes, %.0f fps", a.step, c, fps);
    c = auto_play(&a, &now, 5, (Load){6, 8}, (Load){0}, 0, 16.7, 0, &fps); CHECK(!a.step && c <= 2, "a lighter place: step %d after %d changes", a.step, c);
    a = (AutoScale){0}; c = auto_play(&a, &now, 5, (Load){28, 10}, (Load){0}, 0, 16.7, 0, &fps); CHECK(!a.step && !c, "a city, Arma's own work too slow: step %d, %d changes", a.step, c);
    a = (AutoScale){0}; c = auto_play(&a, &now, 5, (Load){5, 9}, (Load){0}, 0, 16.7, 20, &fps); CHECK(!a.step && !c, "held by a limit: step %d, %d changes", a.step, c);
    for (int i = 0; i < 12; i++) {   // the sizes on both sides of the goal, whatever it is: never back and forth all the time
        a = (AutoScale){0}; c = auto_play(&a, &now, 20, (Load){6, 15 + i}, (Load){0}, 0, 16.7, 0, &fps); CHECK(c <= 8, "%d ms: %d changes in 20 minutes", 15 + i, c);
        a = (AutoScale){0}; c = auto_play(&a, &now, 20, (Load){7, 10}, (Load){9, 16 + i}, 45000, 16.7, 0, &fps); CHECK(c <= 40, "swinging to %d ms: %d changes in 20 minutes", 16 + i, c); if (c > most_changes) most_changes = c;
    }
    // smaller does not help (the wait is something else): back, and not again for a minute
    a = (AutoScale){0}; AutoLook l; c = 0; for (double end = now + 300000; now < end; now += 25) c += auto_frame(&a, now, 24, 8, 8, 25, 16.7, 3, &l);
    CHECK(c <= 10, "no use: %d changes in 5 minutes", c); printf("auto render scale: at most %d changes in 20 minutes of swinging load, %d in 5 minutes when it is of no use\n", most_changes, c);
}
#define REAL(n) (fabs(1e6 / limit / (g_fg + 1) - (n)) < 0.1)
// The renderer: what bridge_on, pfg_restart and helper_switch call, in their order. works: the helper with Vulkan starts
static void helper_new(int works) {
    vk = *vk_exe != 0; runs = 0; pace_engine_swap();
    if (vk && !works) { *vk_exe = 0; vk = 0; pace_engine_swap(); }
    runs = 1; most = vk ? 1 : 5;
    renderer_settle(); choices_send();
}
static void renderer_test(void) {
    static const wchar_t *const F[] = {L"pace_helper_vk.exe", L"amd_fidelityfx_loader_vk.dll", L"amd_fidelityfx_upscaler_vk.dll", L"amd_fidelityfx_framegeneration_vk.dll"};
    can = 1; g_nitems = sizeof ITEMS / sizeof *ITEMS;
    file(MARKER, ""); boot(NULL, "mode=2\nfg=5\ntarget=120\n"); CHECK(!g_renderer && !vulkan_there() && !s_on(S_RENDERER, 1), "offered without its files");
    boot(NULL, "mode=2\nfg=5\nrenderer=1\n"); renderer_send(); CHECK(!*vk_exe, "wanted without its files"); helper_new(1); CHECK(!g_renderer && line(L"panel.ini", "renderer=0") == 1 && g_fg == 5, "without its files: Classic, fg %d", g_fg);
    for (int i = 0; i < 4; i++) { CHECK(!vulkan_there(), "offered with %d of 4 files", i); file(F[i], ""); g_eng.known = 0; }
    CHECK(vulkan_there() && s_on(S_RENDERER, 1), "not offered");
    // picked in the menu, with NoExcuse at 6x: AMD's 2x while it runs, everything back with Classic
    boot(NULL, "mode=2\nfg=5\ntarget=120\n"); renderer_send(); helper_new(1); CHECK(ne_in() && g_fg == 5 && !wcscmp(renderer_name(), L"DX12 present (Classic)"), "Classic: fg %d", g_fg);
    g_restart = 0; s_set(S_RENDERER, 1); CHECK(g_restart && wcsstr(vk_exe, L"\\Pace\\pace_helper_vk.exe"), "Vulkan: no restart"); helper_new(1);
    CHECK(g_fg == 1 && !ne_in() && !ne_ready() && !s_on(S_ENGINE, 1) && !s_on(S_FG, 2) && !s_on(S_LATSHOW, -1) && s_get(S_ENGINE) == 0 && !strcmp(engine_name(), "AMD's own DLL") && !wcscmp(renderer_name(), L"Vulkan present (proxy)"), "with Vulkan: fg %d", g_fg);
    CHECK(REAL(60) || limit, "with Vulkan: no limit"); CHECK(line(L"panel.ini", "fg_classic=5") == 1 && line(L"panel.ini", "renderer=1") == 1 && line(L"panel.ini", "vulkan_try=1") == 1, "with Vulkan: panel.ini");
    for (int i = 0; i < 400; i++) vulkan_frame();
    CHECK(!ini_line(&g_ini, "vulkan_try") && line(L"panel.ini", "vulkan_try=1") == 0, "still marked as a try");
    vk = 0; menu_boot(); CHECK(g_renderer == 1, "forgotten at the next start"); renderer_send(); helper_new(1); CHECK(vk && g_fg == 1 && line(L"panel.ini", "fg_classic=5") == 1, "the next start with Vulkan: fg %d", g_fg);
    s_set(S_RENDERER, 0); helper_new(1); CHECK(!vk && g_fg == 5 && ne_in() && !ini_line(&g_ini, "fg_classic") && !ini_line(&g_ini, "vulkan_try") && line(L"rdna3_mlfg.ini", "FrameGenMultiplier=6") == 1, "back with Classic: fg %d", g_fg);
    // it fails: Classic with the player's 6x, and the next start does not try again
    s_set(S_RENDERER, 1); helper_new(0); CHECK(!vk && !g_renderer && g_fg == 5 && line(L"panel.ini", "renderer=0") == 1 && wcsstr(g_rend_tip, L"did not work"), "after a failure: fg %d, renderer %d", g_fg, g_renderer);
    menu_boot(); renderer_send(); CHECK(!*vk_exe, "tried again at the next start");
    // the game died in its first frames
    s_set(S_RENDERER, 1); helper_new(1); vk = 0; menu_boot(); CHECK(!g_renderer && g_fg == 5 && line(L"panel.ini", "renderer=0") == 1 && !ini_line(&g_ini, "vulkan_try"), "after a crash: renderer %d, fg %d", g_renderer, g_fg);
    // frame generation picked while Vulkan runs counts afterwards; XeSS as the engine stays the choice
    vk = 0; g_gen = 1; s_set(S_RENDERER, 1); helper_new(1); s_set(S_FG, 0); CHECK(s_get(S_ENGINE) == 0, "XeSS shown with Vulkan"); s_set(S_RENDERER, 0); helper_new(1); CHECK(g_fg == 0 && g_gen == 1, "off picked with Vulkan: fg %d, generator %d", g_fg, g_gen);
    s_set(S_RENDERER, 1); s_set(S_DEVRESET, 1); CHECK(!g_renderer, "Reset leaves Vulkan on");
    for (int i = 0; i < 4; i++) file(F[i], NULL);
    file(MARKER, NULL); vk = can = runs = g_gen = g_restart = 0; most = 5; g_eng.known = 0;
}
int main(void) {
    g_log = say;
    static const struct { const wchar_t *dir, *exe, *want_dir, *want_exe; } F[] = {{L"Pace", L"pace_helper.exe", L"Pace", L"pace_helper.exe"}, {L"FrameBridge", L"helper64.exe", L"FrameBridge", L"helper64.exe"}, {L"Pace", L"helper64.exe", L"Pace", L"helper64.exe"}, {NULL, NULL, L"Pace", L"pace_helper.exe"}};
    for (int i = 0; i < 4; i++) { folder(i, F[i].dir, F[i].exe); CHECK(folder_find() == (F[i].dir != NULL) && !wcscmp(g_folder, F[i].want_dir) && !wcscmp(g_exe, F[i].want_exe), "folder %d: %ls\\%ls", i, g_folder, g_exe); }
    folder(9, L"Pace", L"pace_helper.exe"); folder_find();
    char ne[] = "; NoExcuse\r\n[Settings]\r\nFrameGenMode=2\r\nFrameGenMultiplier=2\r\nAutoVrrCap=1\r\nTargetBaseFps=60\r\nTearFree=1\r\nQueueCut=Auto";
    file(L"rdna3_mlfg.ini", ne);

    boot(NULL, NULL);   // a new installation
    CHECK(g_mode == M_QUALITY && g_fg == 1 && g_sharp_pct == 66 && g_cap == 0 && g_target == 0 && g_corner == 2 && !g_vsync && g_cull == CU_OFF && g_pacing && !g_mo_off, "a new installation: mode %d fg %d sharp %g overlay %d", g_mode, g_fg, g_sharp_pct, g_corner);
    CHECK(line(L"panel.ini", "mode=2") == 1 && line(L"panel.ini", "sharp=66") == 1, "panel.ini not made");
    CHECK(line(L"rdna3_mlfg.ini", "TearFree=0") == 1 && line(L"rdna3_mlfg.ini", "TargetBaseFps=0") == 1 && line(L"rdna3_mlfg.ini", "; NoExcuse") == 1 && line(L"rdna3_mlfg.ini", "QueueCut=Auto") == 1 && line(L"rdna3_mlfg.ini", "AutoVrrCap=2") == 1 && line(L"rdna3_mlfg.ini", "MvJitterCancel=0") == 1, "NoExcuse's file");

    // the version before: these two files as they were in use
    const char *old = "boot=20\r\ndev=1\r\nsharp=55\r\npacing=1\r\nminpx=8\r\nx=0\r\ny=0.129167\r\nmip=-0.25\r\ncamjit=1\r\nantilag=1\r\nlatency=1\r\nlatcap=1\r\npacemax=18\r\ntearoff=1\r\naf=0\r\n";
    boot("\r\n\r\n1\r\nquality vsyncoff fpstop_right q0 fg6\r\n", old);
    CHECK(g_mode == M_QUALITY && g_fg == 1 && !g_vsync && g_corner == 2 && g_motion == 0 && g_cull == CU_OFF && g_cap == 0 && g_target == 0, "the old settings.txt");
    CHECK(g_sharp_pct == 55 && g_mo_min_px == 8 && g_ui_x == 0 && fabsf(g_ui_y - .129167f) < 1e-5f && g_mip_extra == -.25f && g_antilag && g_latshow && g_ui_dev, "the old panel.ini");
    CHECK(line(L"panel.ini", "af=0") == 1 && line(L"panel.ini", "y=0.129167") == 1 && line(L"panel.ini", "counter=2") == 1, "a line is lost");
    s_set(S_MODE, M_PERF); s_set(S_CAP, 90); s_set(S_FPSC, 0); g_mode = g_cap = g_corner = 1;
    menu_boot(); CHECK(g_mode == M_PERF && g_cap == 90 && g_corner == 0 && g_sharp_pct == 55, "the next start: settings.txt came back (mode %d, limit %d, overlay %d)", g_mode, g_cap, g_corner);

    boot("\n\n0\nultra_performance cap60 sharphigh fpsbottom_left nomotion nobldcull t144 fg6\n", NULL);
    CHECK(g_mode == M_ULTRA && g_fg == 0 && g_vsync && g_cap == 60 && g_sharp_pct == 87 && g_corner == 3 && g_motion == 1 && g_mo_off && !g_camera_only && g_cull == CU_OFF && g_target == 144, "every word: mode %d fg %d cap %d sharp %g overlay %d motion %d target %d", g_mode, g_fg, g_cap, g_sharp_pct, g_corner, g_motion, g_target);
    boot("\n\n4\ndlaa capcustom75 camonly", NULL); CHECK(g_fg == 6 && g_mode == M_NATIVE && g_cap == 75 && g_camera_only && g_corner == 0, "before 5x existed, 4 was Auto: %d", g_fg);
    boot("\n\n5\noff capoff t9999999999 fg6", NULL); CHECK(g_fg == 5 && g_mode == M_OFF && g_cap == 0 && g_target >= 0 && g_target <= 1000, "limits: fg %d cap %d target %d", g_fg, g_cap, g_target);
    boot("half", NULL); CHECK(g_mode == M_QUALITY && g_fg == 1, "a cut-off settings.txt");
    boot(NULL, "mode=99\nfg=-4\nsharp=nan\ncap=1e30\nx=\n"); CHECK(g_mode == M_ULTRA && g_fg == 0 && g_sharp_pct == 66 && g_cap == 0 && g_ui_x == .03f, "a damaged panel.ini: %d %d %g %d", g_mode, g_fg, g_sharp_pct, g_cap);

    // limits, on a 200 Hz screen: real frames a second, by AMD's engine
    boot(NULL, NULL); limit_send(); CHECK(REAL(99) && base == 0, "2x: %u us", limit);
    s_set(S_CAP, 60); CHECK(REAL(60), "limit 60: %u us", limit);
    s_set(S_CAP, 9); CHECK(g_cap == 0 && REAL(99), "9 is no limit");
    s_set(S_FG, 0); CHECK(!limit, "off: %u us", limit);
    // by NoExcuse, which gets no limit of its own except for Auto
    file(MARKER, ""); boot(NULL, NULL); CHECK(ne_in(), "marker"); limit_send(); CHECK(!limit && base == 0, "NoExcuse 2x");
    s_set(S_TARGET, 120); CHECK(REAL(60) && fabsf(base - 1000 / 60.f) < .01f && line(L"rdna3_mlfg.ini", "AutoVrrCap=2"), "120 shown at 2x: %u us, %g ms", limit, base);
    s_set(S_FG, 6); CHECK(!limit && line(L"rdna3_mlfg.ini", "FrameGenMode=AUTO") == 1 && line(L"rdna3_mlfg.ini", "DfgTargetFps=120") == 1 && line(L"rdna3_mlfg.ini", "AutoVrrCap=0") == 1 && line(L"rdna3_mlfg.ini", "FrameGenMultiplier=2") == 1, "Auto to 120");
    s_set(S_TARGET, 0); CHECK(line(L"rdna3_mlfg.ini", "AutoVrrCap=1") == 1 && line(L"rdna3_mlfg.ini", "DfgAuto=1") == 1, "Auto to the screen");
    s_set(S_FG, 3); CHECK(line(L"rdna3_mlfg.ini", "FrameGenMode=4") == 1 && line(L"rdna3_mlfg.ini", "FrameGenMultiplier=4") == 1, "4x");

    renderer_test(); boot(NULL, NULL); file(MARKER, ""); boot(NULL, NULL);

    // Arma starts at its own Sampling of 67 %: the saved Native stays and is asked for; a later size changes what the menu shows
    g_running = g_size_ok = 1; g_out_w = g_render_w = 3440; g_out_h = g_render_h = 1440; s_set(S_MODE, M_NATIVE); CHECK(!g_ask, "asked although it is that size");
    g_seen_w = 2293; g_seen_h = 960; size_frame(); CHECK(g_mode == M_NATIVE && g_ask == ((LONG64)3440 << 32 | 1440) && g_fsr_on, "Arma's Sampling won: mode %d", g_mode);
    g_ask = 0; g_seen_w = 3440; g_seen_h = 1440; size_frame(); CHECK(g_mode == M_NATIVE && g_render_w == 3440, "Native: mode %d", g_mode);
    g_seen_w = 2292; g_seen_h = 960; size_frame(); s_set(S_MODE, M_QUALITY); CHECK(!g_ask && g_mode == M_QUALITY, "asked again for a size that Arma rounded");
    s_set(S_MODE, M_PERF); CHECK(g_ask == ((LONG64)1720 << 32 | 720), "Performance's size"); for (int i = 0; i < 600; i++) size_frame(); CHECK(!g_ask, "asked for ever");
    g_seen_w = 2293; g_seen_h = 960; size_frame(); CHECK(g_mode == M_QUALITY, "the mode that fits: %d", g_mode);

    // Auto render scale. The mode stays what it is while Arma renders smaller, and a new helper gets room for the mode's own size
    g_ask = 0; g_short = 1; s_set(S_KEEP, 20); CHECK(g_keep == 0, "20 fps is off"); s_set(S_KEEP, 60); CHECK(g_keep == 60 && !g_ask && line(L"panel.ini", "autoscale=60") == 1, "60 fps: %d", g_keep);
    g_auto.step = 2; mode_apply(); CHECK(g_ask == ((LONG64)1720 << 32 | 720), "the smallest size: %llx", (unsigned long long)g_ask);
    g_ask = 0; g_seen_w = 1720; g_seen_h = 720; size_frame(); CHECK(g_mode == M_QUALITY && g_render_w == 1720 && g_auto.step == 2, "the mode became %d", g_mode);
    room_send(g_render_w, g_render_h); CHECK(room_w >= 2293, "room for %u only", room_w);
    s_set(S_KEEP, 0); CHECK(!g_auto.step && g_ask == ((LONG64)2293 << 32 | 960), "off: back to the mode's size"); g_ask = 0; g_seen_w = 2292; g_seen_h = 960; size_frame();
    g_mode = M_ULTRA; CHECK(auto_steps() == 1 && !s_on(S_KEEP, -1), "Ultra cannot go lower"); g_auto.step = 2; CHECK(share() > 0.333f, "more than 3x"); g_auto.step = 0; g_mode = M_QUALITY;
    auto_test();

    // only what changed is written, and a file that cannot be written loses nothing
    settings_keep(); wchar_t p[MAX_PATH]; WIN32_FILE_ATTRIBUTE_DATA a, b; GetFileAttributesExW(mod_file(L"panel.ini", p), GetFileExInfoStandard, &a); Sleep(30);
    s_set(S_SHARP, g_sharp_pct); GetFileAttributesExW(p, GetFileExInfoStandard, &b); CHECK(!CompareFileTime(&a.ftLastWriteTime, &b.ftLastWriteTime), "written without a change");
    SetFileAttributesW(p, FILE_ATTRIBUTE_READONLY); s_set(S_SHARP, 12); CHECK(g_sharp_pct == 12 && line(L"panel.ini", "sharp=66") == 1 && !have(L"panel.ini.new"), "write-protected"); SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL);
    s_set(S_VSYNC, 1); CHECK(line(L"panel.ini", "sharp=12") == 1 && line(L"panel.ini", "vsync=1") == 1, "later");
    file(L"rdna3_mlfg.ini", NULL); menu_boot(); s_set(S_TEAR, 1); CHECK(!have(L"rdna3_mlfg.ini"), "a file for a NoExcuse that is not there");
    puts(bad ? "settings_test FAILED" : "settings_test passed");
    return bad;
}
