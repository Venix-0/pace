// Copyright (c) 2026 Venix.
// The first start's settings for a card and a screen, when they are taken, and the test report: what is in it and that no names are.
// setup_test.exe [folder with pace_helper.exe and AMD's DLLs]: also a first start with the real helper, and one that fails.
// setup_test.exe <folder> dlss: the first start of an RTX card, with a helper built with -DPACE_TEST_NVIDIA and mock_streamline.cpp there.
#define pfg_refresh t_hz
#define pfg_card_name t_card
#define pfg_screen_rate t_rate
#include "../pace_core.c"
static double hz = 200; double t_hz(void) { return hz; } double t_rate(HWND w) { (void)w; return hz; }
static const wchar_t *card = L"AMD Radeon RX 9060 XT"; const wchar_t *t_card(void) { return card; }
static int bad;
#define CHECK(ok, ...) do { if (!(ok)) { bad++; printf("FAILED line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)
static char said[1 << 16];
static void say(const char *fmt, ...) { va_list a; va_start(a, fmt); size_t n = strlen(said); if (n < sizeof said - 2100) { vsnprintf(said + n, 2000, fmt, a); strcat(said, "\n"); } va_end(a); }
static void file(const wchar_t *path, const char *text) { FILE *f = _wfopen(path, L"wb"); fputs(text, f); fclose(f); }
static void start(const char *panel) { wchar_t p[MAX_PATH]; if (panel) file(mod_file(L"panel.ini", p), panel); else DeleteFileW(mod_file(L"panel.ini", p)); g_mode = g_fg = 3; menu_boot(); }
static HWND window(void) {
    WNDCLASSW wc = {.lpfnWndProc = DefWindowProcW, .lpszClassName = L"setup_test"}; RegisterClassW(&wc);
    HWND w = CreateWindowExW(WS_EX_NOACTIVATE, wc.lpszClassName, L"", WS_POPUP, -8000, 0, 1920, 1080, NULL, NULL, NULL, NULL); ShowWindow(w, SW_SHOWNOACTIVATE);
    return w;
}
static const char *const NG[] = {"sl.common.dll", "sl.dlss.dll", "nvngx_dlss.dll", "sl.dlss_g.dll", "nvngx_dlssg.dll", "sl.reflex.dll", "sl.pcl.dll"};
// A card with DLSS chosen: it runs, and one that takes the helper down is dropped for good
static void rtx_start(const char *from) {
    wchar_t p[MAX_PATH], q[MAX_PATH]; WIN32_FIND_DATAW f; ID3D11Device *dev;
    _snwprintf(q, MAX_PATH, L"%hs\\*.*", from); HANDLE h = FindFirstFileW(q, &f);
    do if (wcsstr(f.cFileName, L".dll") || wcsstr(f.cFileName, L".exe")) { _snwprintf(q, MAX_PATH, L"%hs\\%ls", from, f.cFileName); CopyFileW(q, mod_file(f.cFileName, p), FALSE); } while (FindNextFileW(h, &f));
    FindClose(h);
    for (int i = 0; i < 7; i++) { _snwprintf(q, MAX_PATH, L"%hs", NG[i]); if (!have(q)) file(mod_file(q, p), ""); }
    if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, NULL))) { bad++; return; }
    card = L"NVIDIA GeForce RTX 4060"; hz = 144; folder_find();
    for (int crash = 0; crash < 2; crash++) {
        SetEnvironmentVariableA("PACE_MOCK", crash ? "crash" : "all"); g_running = 0; g_eng.known = 0; *said = 0; start("mode=2\r\nfg=1\r\nupscaler=2\r\ngenerator=2\r\n");   // what the first start saves: setup_pick, checked below
        CHECK(bridge_on((IUnknown *)dev, window(), 1920, 1080, DXGI_FORMAT_R8G8B8A8_UNORM) && g_running == 1 && pfg_running(), "%s: Pace is off: %s", crash ? "crash" : "DLSS", said);
        if (!crash) CHECK(g_upscaler == 2 && g_gen == 2 && wcsstr(pfg_upscaler_name(), L"DLSS") && pfg_generator() == 2 && pfg_most_generated() == 5, "no DLSS on an RTX card: %d %d %s", g_upscaler, g_gen, said);
        else CHECK(g_upscaler == 1 && g_gen == 0 && !pfg_generator() && ini_num(&g_ini, "upscaler", 9) == 1 && ini_num(&g_ini, "generator", 9) == 0 && strstr(said, "failed with DLSS"), "not XeSS (its file is there) after a crash: %d %d %s", g_upscaler, g_gen, said);
        pace_off();
    }
    // only its frame generation takes the helper down, when the window has its picture already: upscaling stays DLSS, at the start and from the menu
    for (int menu = 0; menu < 2; menu++) {
        SetEnvironmentVariableA("PACE_MOCK", "late"); g_running = 0; g_eng.known = 0; *said = 0; start(menu ? "mode=2\r\nfg=0\r\nupscaler=2\r\ngenerator=2\r\n" : "mode=2\r\nfg=1\r\nupscaler=2\r\ngenerator=2\r\n");
        CHECK(bridge_on((IUnknown *)dev, window(), 1920, 1080, DXGI_FORMAT_R8G8B8A8_UNORM) && g_running == 1 && pfg_running(), "late %d: Pace is off: %s", menu, said);
        if (menu && g_running == 1) { s_set(S_FG, 1); CHECK(g_restart, "no restart for frame generation"); helper_switch(); }
        CHECK(g_running == 1 && pfg_running() && g_upscaler == 2 && g_gen == 0 && g_fg == 1 && wcsstr(pfg_upscaler_name(), L"DLSS") && pfg_generator() == 0 && pfg_most_generated() >= 1, "late %d: running %d, upscaler %d, generator %d: %s", menu, g_running, g_upscaler, g_gen, said);
        if (g_running == 1) pace_off();
    }
}
int main(int argc, char **argv) {
    g_log = say;
    wchar_t p[MAX_PATH], q[MAX_PATH]; GetTempPathW(MAX_PATH - 60, g_dir); _snwprintf(g_dir + wcslen(g_dir), 50, L"pace_setup_%lu", GetCurrentProcessId());
    CreateDirectoryW(g_dir, NULL); _snwprintf(p, MAX_PATH, L"%ls\\Pace", g_dir); CreateDirectoryW(p, NULL);
    static const struct { const wchar_t *card; float gb; UINT w, h; int hz, mode, xess, fg; } T[] = {
        {L"AMD Radeon RX 6600", 8, 1920, 1080, 144, M_QUALITY, 0, 1}, {L"AMD Radeon RX 6600 XT", 8, 2560, 1440, 165, M_QUALITY, 0, 1}, {L"AMD Radeon RX 6600", 8, 3440, 1440, 144, M_BALANCED, 0, 1},
        {L"AMD Radeon RX 6600", 8, 3840, 2160, 120, M_PERF, 0, 1}, {L"AMD Radeon RX 6600", 8, 1920, 1080, 60, M_QUALITY, 0, 0}, {L"AMD Radeon RX 6600", 8, 1920, 1080, 75, M_QUALITY, 0, 0},
        {L"AMD Radeon RX 7600", 8, 3440, 1440, 144, M_BALANCED, 0, 1}, {L"AMD Radeon RX 7700 XT", 12, 3440, 1440, 144, M_QUALITY, 0, 1}, {L"AMD Radeon RX 9060 XT", 16, 3440, 1440, 200, M_QUALITY, 0, 1},
        {L"AMD Radeon RX 9060 XT", 16, 3840, 2160, 144, M_PERF, 0, 1}, {L"AMD Radeon RX 9070 XT", 16, 3840, 2160, 144, M_QUALITY, 0, 1}, {L"AMD Radeon RX 7900 XTX", 24, 3840, 2160, 144, M_QUALITY, 0, 1},
        {L"NVIDIA GeForce RTX 3060", 12, 3440, 1440, 144, M_BALANCED, 1, 1}, {L"NVIDIA GeForce RTX 3060 Ti", 8, 3440, 1440, 144, M_QUALITY, 1, 1}, {L"NVIDIA GeForce RTX 4060", 8, 2560, 1440, 144, M_QUALITY, 1, 1},
        {L"NVIDIA GeForce RTX 5060", 8, 3440, 1440, 144, M_QUALITY, 1, 1}, {L"NVIDIA GeForce RTX 4070 Laptop GPU", 8, 3840, 2160, 144, M_PERF, 1, 1}, {L"NVIDIA GeForce GTX 1660 Ti", 6, 3440, 1440, 144, M_BALANCED, 1, 1},
        {L"Intel(R) Arc(TM) A750 Graphics", 8, 2560, 1440, 144, M_QUALITY, 1, 1}, {L"AMD Radeon(TM) Graphics", .5f, 1920, 1080, 60, M_BALANCED, 0, 0}, {L"", 0, 1920, 1080, 0, M_QUALITY, 0, 1}, {NULL, 0, 1920, 1080, 59, M_QUALITY, 0, 0}};
    for (int there = 0; there < 2; there++) {   // without and with XeSS
        if (there) { file(mod_file(L"libxess.dll", p), ""); file(mod_file(L"libxess_fg.dll", p), ""); file(mod_file(L"libxell.dll", p), ""); }
        g_eng.known = 0;
        for (unsigned i = 0; i < sizeof T / sizeof *T; i++) {
            Setup s = setup_pick(T[i].card, T[i].gb, T[i].w, T[i].h, T[i].hz);
            CHECK(s.mode == T[i].mode && s.upscaler == (there && T[i].xess) && s.fg == T[i].fg && s.gen == (there && T[i].card && wcsstr(T[i].card, L"Intel")), "%ls at %ux%u, %d Hz: mode %d, upscaler %d, fg %d, generator %d", T[i].card ? T[i].card : L"-", T[i].w, T[i].h, T[i].hz, s.mode, s.upscaler, s.fg, s.gen);
        }
    }
    // DLSS for every RTX, its frame generation from RTX 40 on, with MFG-Unlocker for all
    for (int i = -1; i < 7; i++) { _snwprintf(q, MAX_PATH, L"%hs", i < 0 ? "sl.interposer.dll" : NG[i]); file(mod_file(q, p), ""); }
    for (int unlock = 0; unlock < 2; unlock++) {
        if (unlock) file(mod_file(L"MFGUnlocker.dll", p), "");
        g_eng.known = 0;
        for (unsigned i = 0; i < sizeof T / sizeof *T; i++) {
            const wchar_t *c = T[i].card ? T[i].card : L"-"; int tx = wcsstr(c, L"RTX ") != NULL, up = tx ? 2 : T[i].xess;
            int gen = wcsstr(c, L"Intel") ? 1 : tx && (unlock || wcsstr(c, L"RTX 4") || wcsstr(c, L"RTX 5")) ? 2 : 0;
            Setup s = setup_pick(T[i].card, T[i].gb, T[i].w, T[i].h, T[i].hz);
            CHECK(s.mode == T[i].mode && s.fg == T[i].fg && s.upscaler == up && s.gen == gen, "%ls with DLSS, MFG-Unlocker %d: upscaler %d, generator %d", c, unlock, s.upscaler, s.gen);
        }
    }
    card = L"NVIDIA GeForce RTX 3060"; CHECK(engine_file(3), "no DLSS frame generation with MFG-Unlocker"); DeleteFileW(mod_file(L"MFGUnlocker.dll", p)); g_eng.known = 0;
    CHECK(!engine_file(3) && upscaler_ready(2), "an RTX 3060 without MFG-Unlocker: engine %d, upscaler %d", engine_file(3), upscaler_ready(2));
    for (int i = -1; i < 7; i++) { _snwprintf(q, MAX_PATH, L"%hs", i < 0 ? "sl.interposer.dll" : NG[i]); DeleteFileW(mod_file(q, p)); }
    g_eng.known = 0; card = L"AMD Radeon RX 9060 XT";
    if (argc > 2) { rtx_start(argv[1]); puts(bad ? "setup_test dlss FAILED" : "setup_test dlss passed"); return bad; }
    // once, and only with nothing chosen before
    start(NULL); CHECK(ini_num(&g_ini, "setup", 0) == 1, "a new installation is not set up"); menu_boot(); CHECK(ini_num(&g_ini, "setup", 0) == 1, "forgotten when the game ended before its window");
    hz = 60; setup_first(NULL, 1920, 1080); CHECK(!ini_line(&g_ini, "setup") && g_fg == 0 && ini_num(&g_ini, "fg", -1) == 0 && strstr(said, "first start"), "not set up: fg %d", g_fg);
    s_set(S_FG, 1); menu_boot(); setup_first(NULL, 1920, 1080); CHECK(g_fg == 1, "the player's choice is gone at the next start");
    start("mode=4\r\nfg=1\r\n"); CHECK(!ini_line(&g_ini, "setup"), "an update is set up anew"); setup_first(NULL, 1920, 1080); CHECK(g_mode == M_PERF && g_fg == 1, "an update changed the settings");
    // Reset
    g_nitems = sizeof ITEMS / sizeof *ITEMS; g_running = g_size_ok = 1; g_out_w = g_render_w = 3440; g_out_h = g_render_h = 1440; card = L"AMD Radeon RX 6600"; hz = 144; s_set(S_FG, 0); s_set(S_RESET, 1);
    CHECK(g_mode == M_BALANCED && !g_upscaler, "Reset on an RX 6600: mode %d", g_mode);

    card = L"Intel(R) Arc(TM) B580 Graphics"; g_eng.known = 0; s_set(S_RESET, 1); CHECK(g_upscaler == 1 && g_gen == 1 && s_get(S_ENGINE) == 2, "Reset on an Intel card: upscaler %d, generator %d", g_upscaler, g_gen);
    menu_boot(); CHECK(g_upscaler == 1 && g_gen == 1, "Intel's XeSS is forgotten at the next start");
    s_set(S_UPSCALER, 0); s_set(S_ENGINE, 0); menu_boot(); setup_first(NULL, 1920, 1080); CHECK(!g_upscaler && !g_gen, "the player's choice on an Intel card is gone");
    card = L"AMD Radeon RX 6600"; file(mod_file(ENGINE[0], p), ""); g_eng.known = 0; g_gen = 1; s_set(S_RESET, 1); CHECK(!g_upscaler && !g_gen && s_get(S_ENGINE) == 0, "Reset on a Radeon after XeSS");

    // the report. Names of this PC and folders are put into the logs first
    char user[256] = "", pc[256] = "", *t = malloc(1 << 20); DWORD n = 256, m = 256; GetUserNameA(user, &n); GetComputerNameA(pc, &m); _strupr(user);
    _snwprintf(q, MAX_PATH, L"%ls\\pace.log", g_dir);
    sprintf(t, "[1] ======== Pace 1 - game started ========\r\n[1] an older start\r\n[2] ======== Pace 2 - game started ========\r\n[2] cannot copy C:\\Users\\Some One\\Arma (x86)\\x.dll (5)\r\n[2] \\\\SERVER7\\share\\y.dll\r\n"
               "[2] by %s on %s\r\n[2] Pace: frame time 1\r\n[2] Pace: frame time 2\r\n[2] the end", user, pc); file(q, t); free(t);
    _snwprintf(q, MAX_PATH, L"%ls\\pfg_helper.log", g_dir); t = calloc(1, 60000); for (int i = 0; i < 1000; i++) sprintf(t + strlen(t), "helper line %d\r\n", i); file(q, t); free(t);
    for (int i = 0; i < 100; i++) report_rate(i < 40 ? 1 : 50, 100);
    report_click(); t = file_read(L"report.txt"); CHECK(t && wcsstr(g_report_tip, L"Written"), "no report");
    if (t) {
        CHECK(!strstr(t, "Some One") && !strstr(t, "SERVER7") && !strstr(t, user) && !strstr(t, pc) && !strstr(t, ":\\"), "a name or a folder is in it:\n%s", t);
        CHECK(strstr(t, "cannot copy x.dll (5)") && strstr(t, "[2] y.dll") && strstr(t, "[2] by *** on ***"), "the lines around them are gone");
        CHECK(!strstr(t, "an older start") && strstr(t, "the end") && !strstr(t, "frame time 1") && strstr(t, "frame time 2"), "the wrong lines of pace.log");
        CHECK(!strstr(t, "helper line 879\r") && strstr(t, "helper line 880\r") && strstr(t, "helper line 999\r"), "the wrong lines of the helper's");
        CHECK(strstr(t, "real 50.0, shown 100.0") && strstr(t, "mode=3") && strstr(t, "Processor: ") && strstr(t, "Windows: 1"), "figures missing:\n%s", t);
        free(t);
    }
    _snwprintf(q, MAX_PATH, L"%ls\\pace.log", g_dir); DeleteFileW(q); CHECK(report_save("a test"), "no report without a log");
    if (argc > 1) {
        ID3D11Device *dev;
        HWND w = window();
        static const char *const DLL[] = {"pace_helper.exe", "amd_fidelityfx_loader_dx12.dll", "amd_fidelityfx_upscaler_dx12.dll", "amd_fidelityfx_framegeneration_dx12.dll"};
        for (int i = 0; i < 4; i++) { _snwprintf(q, MAX_PATH, L"%hs\\%hs", argv[1], DLL[i]); _snwprintf(p, MAX_PATH, L"%ls\\Pace\\%hs", g_dir, DLL[i]); CHECK(CopyFileW(q, p, FALSE), "%hs is missing", DLL[i]); }
        if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, NULL))) return 9;
        folder_find(); g_running = 0; hz = 60; start(NULL); *said = 0;
        CHECK(bridge_on((IUnknown *)dev, w, 1920, 1080, DXGI_FORMAT_R8G8B8A8_UNORM) && g_running == 1 && pfg_running() && g_fg == 0 && !ini_line(&g_ini, "setup"), "a first start: %s", said);
        report_click(); t = file_read(L"report.txt"); printf("%s\n", t ? t : "-"); CHECK(t && strstr(t, "upscaling AMD FSR") && strstr(t, "ready after") && strstr(t, "Graphics card: ") && !strstr(t, "Graphics card: ?") && strstr(t, "Video memory"), "the report of a running one"); free(t);
        // off: frame generation was not loaded; the menu can still turn it on, which takes a new helper
        g_running = 1; CHECK(pfg_generation_left_out() && s_on(S_FG, -1) && s_on(S_FG, 1) && !s_on(S_FG, 2), "off at the start: it cannot be turned on");
        g_restart = 0; s_set(S_FG, 1); CHECK(g_restart && g_fg == 1, "2x: restart %d, fg %d", g_restart, g_fg);
        helper_switch(); CHECK(g_running == 1 && g_fg == 1 && !g_restart && !pfg_generation_left_out() && pfg_most_generated() == 1, "2x after the restart: fg %d, most %u", g_fg, pfg_most_generated());
        s_set(S_FG, 0); CHECK(!g_restart, "off restarts the helper"); s_set(S_FG, 1); CHECK(!g_restart && g_fg == 1, "on again restarts it although it is loaded");
        pace_off(); t = file_read(L"report.txt"); CHECK(t && strstr(t, "Pace turned off"), "no report when it turned off"); free(t);
        DeleteFileW(mod_file(L"amd_fidelityfx_loader_dx12.dll", p)); g_running = 0;
        CHECK(!bridge_on((IUnknown *)dev, w, 1920, 1080, DXGI_FORMAT_R8G8B8A8_UNORM), "it started without AMD's DLL"); t = file_read(L"report.txt");
        CHECK(t && strstr(t, "Pace could not start") && strstr(t, "amd_fidelityfx_loader_dx12.dll"), "no report of a failed start:\n%s", t ? t : "-"); free(t);
    }
    puts(bad ? "setup_test FAILED" : "setup_test passed");
    return bad;
}
