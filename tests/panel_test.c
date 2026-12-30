// The F11 panel drawn and driven without the game: pictures of the everyday page and every Dev tab, every setting set and read
// back, its value found again after a restart, keys and mouse through the panel's own input.
static unsigned t_max(void); static unsigned t_be(void); static int t_vs(void); static int t_zero(void); static int t_can(void);
#define pfg_most_generated t_fgmax_
#define pfg_upscales t_srbe_
#define pfg_generates t_pfge_
#define pfg_can_restart t_canre_
#define pfg_card_name t_gpu_
#define pfg_vulkan t_vulkan_
#define pfg_running t_running_
#define COBJMACROS
#include <windows.h>
#include "../pace_core.c"
#include <stdarg.h>
static unsigned s_max = 6; unsigned t_fgmax_(void) { return s_max; } unsigned t_srbe_(void) { return 2; } unsigned t_pfge_(void) { return 2; }
static int s_can = 1; int t_canre_(void) { return s_can; } static const wchar_t *s_gpu = L"AMD Radeon RX 9060 XT"; const wchar_t *t_gpu_(void) { return s_gpu; }
static int s_vulkan; int t_vulkan_(void) { return s_vulkan; } int t_running_(void) { return 1; }
#define unsigned_
static int t_key; static SHORT t_akey(int vk) { return vk == t_key ? (SHORT)0x8000 : 0; }
static HWND t_fg; static HWND WINAPI t_getfg(void) { return t_fg; }
#undef pfg_most_generated
#undef pfg_upscales
#undef pfg_generates
#undef pfg_card_name
#define GetAsyncKeyState t_akey
#define GetForegroundWindow t_getfg
#define pfg_fence_dummy 0
// the panel itself, with the test's keys
#include "../pace_panel.c"
#undef GetAsyncKeyState
static char logbuf[1 << 16]; static void tlog(const char *f, ...) { va_list a; va_start(a, f); size_t n = strlen(logbuf); if (n < sizeof logbuf - 600) { vsnprintf(logbuf + n, 500, f, a); strcat(logbuf, "\n"); } va_end(a); }
static ID3D11Device *dev; static ID3D11DeviceContext *ctx; static ID3D11Texture2D *bb, *stg; static int BW = 2560, BH = 1440; static int bad;
#define CHECK(c, ...) do { if (!(c)) { printf("FAILED: " __VA_ARGS__); puts(""); bad++; } } while (0)
static void save(const char *name) {
    float bg[4] = {.45f, .5f, .55f, 1}; ID3D11RenderTargetView *rt; ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)bb, NULL, &rt); ID3D11DeviceContext_ClearRenderTargetView(ctx, rt, bg); ID3D11RenderTargetView_Release(rt);
    menu_frame((ID3D11Resource *)bb, t_fg); ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)bb); D3D11_MAPPED_SUBRESOURCE m; ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
    FILE *f = fopen(name, "wb"); fprintf(f, "P6\n%d %d\n255\n", BW, BH); for (int y = 0; y < BH; y++) for (int x = 0; x < BW; x++) fwrite((char *)m.pData + y * m.RowPitch + x * 4, 3, 1, f); fclose(f); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)stg, 0); }
static int row(const char *key) { for (int i = 0; i < ui_n; i++) if (ui_it[i].key && !strcmp(ui_it[i].key, key)) return i; return -1; }
static int can_pick(const char *key, int v) { const MenuItem *t = &ui_it[row(key)]; return ui_item_on(t, -1) && ui_item_on(t, v); }
static void press(int vk) { t_key = vk; menu_frame((ID3D11Resource *)bb, t_fg); t_key = 0; menu_frame((ID3D11Resource *)bb, t_fg); }
static void mouse_to(float x, float y, int down) { ui_raw = 1; RAWINPUT r = {0}; r.header.dwType = RIM_TYPEMOUSE; float ms = BH / 1080.0f; menu_frame((ID3D11Resource *)bb, t_fg); r.data.mouse.lLastX = (LONG)((x - ui_vx) / ms); r.data.mouse.lLastY = (LONG)((y - ui_vy) / ms); menu_raw_input(&r); CHECK(!r.data.mouse.lLastX, "the game saw the mouse"); menu_frame((ID3D11Resource *)bb, t_fg);
    memset(&r, 0, sizeof r); r.header.dwType = RIM_TYPEMOUSE; r.data.mouse.usButtonFlags = down ? RI_MOUSE_LEFT_BUTTON_DOWN : RI_MOUSE_LEFT_BUTTON_UP; menu_raw_input(&r); menu_frame((ID3D11Resource *)bb, t_fg); }
static void click(const char *key, int value) { for (int k = 0; k < ui_nbtn; k++) if (ui_btn[k].item >= 0 && ui_it[ui_btn[k].item].key && !strcmp(ui_it[ui_btn[k].item].key, key) && ui_btn[k].value == value) { float x = ui_x + (ui_btn[k].r.left + ui_btn[k].r.right) / 2.f, y = ui_y + (ui_btn[k].r.top + ui_btn[k].r.bottom) / 2.f; mouse_to(x, y, 1); mouse_to(x, y, 0); return; } CHECK(0, "no button %s %d", key, value); }
// A driver of NVIDIA's for Reflex: what was asked of it
static int rx_inits, rx_sets, rx_sleeps, rx_is_on, rx_fail;
static int rx_init(void) { rx_inits++; return 0; }
static int rx_set(IUnknown *d, RxMode *m) { if (!d || m->version != (44 | 1 << 16) || m->boost || m->markers || m->min_interval_us) return -5; rx_sets++; rx_is_on = m->low_latency; return 0; }
static int rx_sleep(IUnknown *d) { rx_sleeps++; return d ? rx_fail : -5; }
static void *rx_query(UINT32 id) { return id == 0x0150e828 ? (void *)rx_init : id == 0xac1ca9e0 ? (void *)rx_set : id == 0x852cd1d2 ? (void *)rx_sleep : NULL; }
static void reflex_test(void) {
    int before = g_antilag, gen = g_gen; const wchar_t *gpu = s_gpu;
    s_gpu = L"NVIDIA GeForce RTX 3060"; g_gen = 0; pfg_set_generator(0); g_antilag = 0; memset(&g_rx, 0, sizeof g_rx); g_rx.query = rx_query;
    for (int i = 0; i < 5; i++) latency_tick();
    CHECK(!rx_inits && !rx_sleeps, "Reflex runs without being asked");
    CHECK(s_on(S_ANTILAG, -1) && !strcmp(latency_name(), "NVIDIA Reflex") && !latency_on(), "Reflex cannot be picked");
    s_set(S_ANTILAG, 1); for (int i = 0; i < 100; i++) latency_tick();
    CHECK(rx_inits == 1 && rx_is_on && rx_sleeps == 100 && rx_sets == 2 && latency_on(), "Reflex on: %d inits, %d sets, %d sleeps in 100 frames", rx_inits, rx_sets, rx_sleeps);
    pfg_set_generator(1); for (int i = 0; i < 10; i++) latency_tick();   // XeSS frame generation has its own in the helper
    CHECK(!rx_is_on && rx_sleeps == 100 && latency_on() && !s_on(S_ANTILAG, -1) && s_get(S_ANTILAG) == 1, "two of them at once: %d sleeps", rx_sleeps);
    { int fg = g_fg; wchar_t o[64]; g_fg = 0; latency_tick(); s_info(S_ANTILAG, o, 64); CHECK(rx_sleeps == 100 && latency_on() && wcsstr(o, L"XeSS engine"), "the helper keeps its own on with the multiplier off"); g_fg = fg; }   // xefg_begin sleeps either way
    { ID3D11Device *d = g_dev; pfg_set_generator(0); g_dev = NULL; latency_tick(); g_dev = d; CHECK(g_rx.state == 1 && rx_sleeps == 100, "no device for a moment turns Reflex off for good"); }
    pfg_set_generator(0); latency_tick(); CHECK(rx_is_on && rx_sleeps == 101, "Reflex after XeSS frame generation");
    s_set(S_ANTILAG, 0); latency_tick(); CHECK(!rx_is_on && rx_sleeps == 101, "Reflex off");
    s_set(S_ANTILAG, 1); rx_fail = -1; for (int i = 0; i < 10; i++) latency_tick();
    CHECK(rx_sleeps == 102 && !rx_is_on && !latency_on(), "Reflex goes on although it fails: %d sleeps", rx_sleeps);
    memset(&g_rx, 0, sizeof g_rx); s_gpu = gpu; g_antilag = before; g_gen = gen; pfg_set_generator((unsigned)gen);
}
static int seen(const char *key, int k) { const MenuItem *t = &ui_it[row(key)]; return there(t, -1) && there(t, k); }
// Every kind of card, with everything installed and with nothing: only what it can run is there, and the keys get to nothing else
static void cards_test(void) {
    static const struct { const wchar_t *gpu; int ne, most; char lat; const char *pic; } C[] = {
        {L"AMD Radeon RX 9060 XT", 1, 6, 'A', "amd"}, {L"AMD Radeon RX 6600", 1, 6, 'A', 0}, {L"AMD Radeon RX 5700 XT", 0, 1, 'A', 0}, {L"NVIDIA GeForce RTX 3060", 0, 1, 'N', "nvidia"},
        {L"NVIDIA GeForce RTX 5060", 0, 1, 'N', 0}, {L"NVIDIA GeForce RTX 4060 Laptop GPU", 0, 1, 'N', 0}, {L"NVIDIA GeForce GTX 1660 SUPER", 0, 1, 'N', 0}, {L"Intel(R) Arc(TM) B580 Graphics", 0, 3, 'X', "intel"},
        {L"Intel(R) UHD Graphics 770", 0, 3, 'X', 0}, {L"Some Other Card", 0, 1, 0, 0}};
    static const char *const F[] = {"libxess.dll", "libxess_fg.dll", "libxell.dll", "amd_fidelityfx_framegeneration_dx12.dll.noexcuse"};
    const wchar_t *was = s_gpu; int gen = g_gen, up = g_upscaler, fg = g_fg, dev_was = ui_dev; unsigned most = s_max; wchar_t p[MAX_PATH], q[MAX_PATH];
    _snwprintf(p, MAX_PATH, L"%ls\\Pace\\fg_mfg_on.txt", g_dir); _snwprintf(q, MAX_PATH, L"%ls\\Pace\\keep.txt", g_dir); int marker = MoveFileW(p, q);
    menu_set_dev(1);
    for (int all = 1; all >= 0; all--) for (int c = 0; c < (int)(sizeof C / sizeof *C); c++) {
        for (int i = 0; i < 4; i++) { _snwprintf(p, MAX_PATH, L"%ls\\Pace\\%hs", g_dir, F[i]); if (all) { FILE *f = _wfopen(p, L"wb"); fputc('1', f); fclose(f); } else DeleteFileW(p); }
        g_eng.known = 0; s_gpu = C[c].gpu; s_max = 1; g_upscaler = g_gen = 0; g_fg = 1; pfg_set_generator(0); memset(&g_rx, 0, sizeof g_rx); g_rx.query = rx_query; rx_fail = 0; ui_dirty = 1; menu_show((ID3D11Resource *)bb);
        int n = C[c].ne && all, x = C[c].lat == 'X', m = all ? C[c].most : 1;
        #define THERE(key, k, want) CHECK(seen(key, k) == (want), "%ls, %s: %s %d is %s", s_gpu, all ? "all files" : "no files", key, k, (want) ? "missing" : "there")
        THERE("upscaler", 0, 1); THERE("upscaler", 1, all != 0);
        THERE("engine", 0, 1); THERE("engine", 1, n); THERE("engine", 2, all != 0);
        for (int k = 0; k < 7; k++) THERE("fg", k, k <= m);
        THERE("target", -1, n); THERE("guards", -1, n); THERE("tearfree", -1, n); THERE("lines", -1, n); CHECK(tab_there(4) == n, "%ls: the NoExcuse tab", s_gpu);
        THERE("antilag", -1, C[c].lat == 'A' ? al2_ready() : C[c].lat == 'N' || (x && all));
        CHECK(!C[c].lat || !wcscmp(g_lat_label, C[c].lat == 'A' ? L"Anti-Lag 2" : x ? L"Xe Low Latency" : L"NVIDIA Reflex"), "%ls: %ls", s_gpu, g_lat_label);
        for (int own = 1; own <= 1; own++) { pfg_set_generator((unsigned)own); CHECK(seen("antilag", -1) && !s_on(S_ANTILAG, -1) && s_get(S_ANTILAG) == 1, "%ls: engine %d's own low latency", s_gpu, own); } pfg_set_generator(0);
        for (int i = 0; i < ui_n; i++) if (ui_it[i].type == MENU_HEAD && there(&ui_it[i], -1)) { int k = i + 1; while (k < ui_n && ui_it[k].page == ui_it[i].page && ui_it[k].type != MENU_HEAD && !there(&ui_it[k], -1)) k++; CHECK(k < ui_n && ui_it[k].type != MENU_HEAD && ui_it[k].page == ui_it[i].page, "%ls: nothing under %ls", s_gpu, ui_it[i].label); }
        first_row(); set_tab(1); for (int i = 0; i < 80; i++) { press(VK_DOWN); CHECK(ui_cur == -2 || ui_item_on(&ui_it[ui_cur], -1), "%ls: the keys reach a hidden row", s_gpu); }
        set_cur(-2); for (int i = 0; i < 6; i++) { press(VK_RIGHT); CHECK(tab_there(ui_tab), "%ls: an empty tab", s_gpu); } CHECK(ui_tab == 6, "%ls: the last tab", s_gpu); for (int i = 0; i < 6; i++) press(VK_LEFT); CHECK(ui_tab == 1, "%ls: the first tab", s_gpu);
        g_upscaler = 1; g_gen = 1; CHECK(seen("upscaler", 1) && seen("engine", 2), "%ls: the saved pick is not to be seen", s_gpu); g_upscaler = g_gen = 0;
        if (all && C[c].pic) { char f[64]; g_upscaler = g_gen = x; pfg_set_generator((unsigned)g_gen); s_max = (unsigned)m; g_keep = 60; g_look = (AutoLook){22, 1, 0, 21, 0}; g_look_goal = 16.7; set_cur(row("mode")); menu_set_dev(0); ui_dirty = 1; menu_show((ID3D11Resource *)bb); sprintf(f, "build/pt/%s.ppm", C[c].pic); save(f); menu_set_dev(1); g_keep = 0; g_look = (AutoLook){0}; }
    }
    // a slider that is on brings its line; without it the line is gone
    CHECK(!s_there(&ui_it[row("autoscale") + 1], -1), "the limit's line without the slider");
    { int mode = g_mode; g_keep = 60; g_mode = 2; g_short = 1; CHECK(s_there(&ui_it[row("autoscale") + 1], -1), "no line about the limit"); g_mode = 5; CHECK(!s_there(&ui_it[row("autoscale") + 1], -1), "a line about the limit at the smallest size"); g_mode = 0; CHECK(!s_there(&ui_it[row("autoscale") + 1], -1), "a line about the limit with Mode off"); g_mode = mode; g_keep = 0; }
    for (int i = 0; i < 4; i++) { _snwprintf(p, MAX_PATH, L"%ls\\Pace\\%hs", g_dir, F[i]); DeleteFileW(p); }
    if (marker) { _snwprintf(p, MAX_PATH, L"%ls\\Pace\\fg_mfg_on.txt", g_dir); MoveFileW(q, p); }
    memset(&g_rx, 0, sizeof g_rx); g_eng.known = 0; s_gpu = was; g_gen = gen; g_upscaler = up; g_fg = fg; s_max = most; pfg_set_generator((unsigned)gen); menu_set_dev(dev_was);
}
// Vulkan present on a Radeon with NoExcuse installed: what it cannot do is grey, and both pages say what runs
static void renderer_test(void) {
    static const char *const F[] = {"pace_helper_vk.exe", "amd_fidelityfx_loader_vk.dll", "amd_fidelityfx_upscaler_vk.dll", "amd_fidelityfx_framegeneration_vk.dll"};
    wchar_t p[MAX_PATH], o[64]; unsigned most = s_max; int fg = g_fg;
    g_eng.known = 0; CHECK(!seen("renderer", 1), "Vulkan is offered without its files"); s_info(8, o, 64); CHECK(!wcscmp(o, L"DX12 present (Classic)"), "shown by %ls", o);
    for (int i = 0; i < 4; i++) { _snwprintf(p, MAX_PATH, L"%ls\\Pace\\%hs", g_dir, F[i]); fclose(_wfopen(p, L"wb")); }
    g_eng.known = 0; menu_set_dev(1); set_tab(6); ui_dirty = 1; menu_show((ID3D11Resource *)bb); g_restart = 0; click("renderer", 1); CHECK(g_restart && g_renderer == 1, "click Vulkan: restart %d, renderer %d", g_restart, g_renderer);
    s_vulkan = 1; s_max = 1; g_fg = 1; g_restart = 0; menu_set_fps(46, 92); menu_set_by(L"Vulkan"); set_cur(row("renderer")); ui_dirty = 1; menu_show((ID3D11Resource *)bb); save("build/pt/vulkan.ppm");
    s_info(8, o, 64); CHECK(!wcscmp(o, L"Vulkan present (proxy)"), "shown by %ls", o); s_info(2, o, 64); CHECK(wcsstr(o, L"AMD FG"), "running %ls", o);
    CHECK(can_pick("fg", 1) && !can_pick("fg", 2) && !can_pick("engine", 1) && !can_pick("engine", 2) && can_pick("renderer", 0) && !can_pick("tearfree", 1) && !can_pick("latency", 1), "with Vulkan more can be picked than runs");
    set_cur(row("engine")); ui_dirty = 1; menu_show((ID3D11Resource *)bb); save("build/pt/vulkan2.ppm");
    s_vulkan = 0; s_max = most; g_fg = fg; s_set(S_RENDERER, 0); menu_set_by(NULL); menu_set_dev(0); g_restart = 0;
    for (int i = 0; i < 4; i++) { _snwprintf(p, MAX_PATH, L"%ls\\Pace\\%hs", g_dir, F[i]); DeleteFileW(p); }
    g_eng.known = 0;
}
int main(int ac, char **av) {
    setvbuf(stdout, NULL, _IONBF, 0); if (ac > 2) { BW = atoi(av[1]); BH = atoi(av[2]); } g_log = tlog;
    GetCurrentDirectoryW(MAX_PATH, g_dir); wcscat(g_dir, L"\\build\\pt"); CreateDirectoryW(g_dir, NULL); wchar_t p[MAX_PATH]; _snwprintf(p, MAX_PATH, L"%ls\\Pace", g_dir); CreateDirectoryW(p, NULL);
    _snwprintf(p, MAX_PATH, L"%ls\\Pace\\panel.ini", g_dir); DeleteFileW(p);
    _snwprintf(p, MAX_PATH, L"%ls\\Pace\\settings.txt", g_dir); DeleteFileW(p); _snwprintf(p, MAX_PATH, L"%ls\\Pace\\rdna3_mlfg.ini", g_dir); { FILE *f = _wfopen(p, L"wb"); fputs("[Settings]\r\nFrameGenMode=2\r\n", f); fclose(f); }
    const char *nm[3] = {"fg_mfg_on.txt", "amd_fidelityfx_framegeneration_dx12.dll.noexcuse", "amd_fidelityfx_framegeneration_dx12.dll.amd-original"}; for (int i = 0; i < 3; i++) { _snwprintf(p, MAX_PATH, L"%ls\\Pace\\%hs", g_dir, nm[i]); FILE *f = _wfopen(p, L"wb"); fprintf(f, "%d", i); fclose(f); }
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0, got; if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &fl, 1, D3D11_SDK_VERSION, &dev, &got, &ctx))) return 9;
    D3D11_TEXTURE2D_DESC td = {(UINT)BW, (UINT)BH, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0}; ID3D11Device_CreateTexture2D(dev, &td, NULL, &bb); td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; ID3D11Device_CreateTexture2D(dev, &td, NULL, &stg);
    t_fg = (HWND)1; g_dev = dev; g_ctx = ctx; g_out_w = g_render_w = (UINT)BW; g_out_h = g_render_h = (UINT)BH; g_running = 1; g_size_ok = 1; g_mo_ok = 1; g_mode = 2; g_fg = 1; g_fsr_on = 1; 
    menu_boot(); g_render_w = BW * 2 / 3; g_render_h = BH * 2 / 3; CHECK(menu_start(DXGI_FORMAT_R8G8B8A8_UNORM), "panel not made");
    menu_set_fps(46, 92); save("build/pt/closed.ppm"); set_open(1); for (int i = 0; i < 240; i++) ui_ms[ui_msn++ % UI_GRAPH_N] = 22 + 6 * sinf(i * .3f) + (i % 37 == 0) * 24;
    save("build/pt/normal.ppm"); s_set(S_DEV, 1); for (int t = 1; t <= ui_ntabs; t++) { char n[64]; set_tab(t); set_cur(-1); sprintf(n, "build/pt/dev%d.ppm", t); save(n); }
    menu_set_dev(0); g_fg = 5; menu_show((ID3D11Resource *)bb); CHECK(ui_warn != NULL, "no warning at 6x"); save("build/pt/warn6.ppm");   // 6x warns, nothing else does
    { int h6 = ui_h; g_fg = 3; menu_show((ID3D11Resource *)bb); CHECK(!ui_warn && ui_h < h6, "the warning stays at 4x"); g_fg = 1; menu_set_dev(1); }
    #define FILE_IS(n, there) do { _snwprintf(p, MAX_PATH, L"%ls\\Pace\\%hs", g_dir, n); if (there) fclose(_wfopen(p, L"wb")); else DeleteFileW(p); g_eng.known = 0; } while (0)
    FILE_IS("libxess.dll", 0);   // XeSS: only with its files
    CHECK(can_pick("upscaler", 0) && !can_pick("upscaler", 1), "XeSS without its file");
    FILE_IS("libxess.dll", 1); CHECK(can_pick("upscaler", 1), "no XeSS with its file");
    g_restart = 0; s_set(S_UPSCALER, 1); CHECK(g_restart && ini_num(&g_ini, "upscaler", -1) == 1, "XeSS: restart %d", g_restart);
    g_restart = 0; s_set(S_UPSCALER, 1); CHECK(!g_restart, "the same upscaler again restarts"); s_set(S_UPSCALER, 0); g_restart = 0;
    // the same for the frame generation engines
    static const char *const XF[] = {"libxess_fg.dll", "libxell.dll"};
    for (int i = 0; i < 2; i++) FILE_IS(XF[i], 0);
    CHECK(can_pick("engine", 0) && can_pick("engine", 1) && !can_pick("engine", 2), "XeSS FG without its files");
    for (int i = 0; i < 2; i++) FILE_IS(XF[i], 1);
    CHECK(can_pick("engine", 2), "no XeSS FG with its files"); g_restart = 0; s_max = 1; s_set(S_ENGINE, 2);
    CHECK(g_restart && g_gen == 1 && !ne_in() && ne_placed() && ini_num(&g_ini, "generator", -1) == 1 && s_get(S_ENGINE) == 2, "XeSS FG: restart %d, engine %g", g_restart, s_get(S_ENGINE));
    CHECK(!can_pick("tearfree", 1) && !can_pick("antilag", 1), "NoExcuse's rows or Anti-Lag 2 open with XeSS FG");
    g_restart = 0; s_set(S_ENGINE, 2); CHECK(!g_restart, "the same engine again restarts"); g_gen = 0; menu_boot(); CHECK(g_gen == 1 && pfg_generator() == 1, "XeSS FG after a restart");
    s_set(S_FG, 3); CHECK(g_restart && s_get(S_ENGINE) == 1 && !g_gen && g_fg == 3, "4x with XeSS FG on a Radeon: engine %g", s_get(S_ENGINE));
    s_set(S_ENGINE, 2); s_set(S_ENGINE, 0); CHECK(s_get(S_ENGINE) == 0 && !g_gen && g_fg == 1, "back to AMD's: engine %g", s_get(S_ENGINE)); s_set(S_ENGINE, 1); CHECK(ne_in(), "NoExcuse again"); s_max = 6; s_set(S_FG, 1); g_restart = 0;
    int names = 0, vals = 0;
    for (int i = 0; i < g_nitems; i++) { const MenuItem *t = &ITEMS[i]; if (!t->key || t->type == MENU_ACTION || !strcmp(t->key, "dev")) continue; names++;   // every setting: each value set and read back
        float keep = t->get(t->id); int n = t->type == MENU_CHOICE ? t->n : t->type == MENU_TOGGLE ? 2 : 5;
        for (int k = 0; k < n; k++) { float v = t->type == MENU_SLIDER ? ui_snap(t, t->lo + (t->hi - t->lo) * k / 4) : (float)k; if (t->id == S_CAP && v > 0 && v < 15) v = 0; if (!ui_item_on(t, -1) || (t->type == MENU_CHOICE && !ui_item_on(t, k))) continue; g_restart = 0; t->set(t->id, v); float b = t->get(t->id); vals++; CHECK(fabsf(b - v) < 0.011f, "%s set to %g reads %g", t->key, v, b); }
        t->set(t->id, keep); }
    printf("%d settings, %d values set and read back\n", names, vals);
    menu_set_dev(0); set_cur(row("mode")); g_mode = 1; press(VK_RIGHT); CHECK(g_mode == 2, "Right on Mode: %d", g_mode); press(VK_DOWN); press(VK_DOWN); CHECK(ui_cur >= 0 && !strcmp(ui_it[ui_cur].key, "sharp"), "Down twice goes to Sharpness");
    press('4'); press('5'); press(VK_RETURN); CHECK(g_sharp_pct == 45, "typed sharpness %g", g_sharp_pct); press(VK_UP); press(VK_UP); press(VK_UP); CHECK(!strcmp(ui_it[ui_cur].key, "dev"), "Up from the top goes to the bottom line (%s)", ui_it[ui_cur].key); press(VK_RETURN); CHECK(menu_dev_on(), "Enter on Dev"); press(VK_DOWN); CHECK(ui_cur == -2, "Down from Dev: the tabs"); press(VK_RIGHT); CHECK(ui_tab > 1 || ui_ntabs == 1, "tab by key");
    set_tab(1); menu_frame((ID3D11Resource *)bb, t_fg); click("motion", 2); CHECK(g_camera_only, "click Camera"); click("motion", 0); CHECK(!g_camera_only && !g_mo_off, "click Full"); set_tab(5); menu_frame((ID3D11Resource *)bb, t_fg); click("cull", 0); CHECK(g_cull == CU_OFF, "click cull off"); click("cull", 1); CHECK(g_cull == CU_ON, "click cull on"); click("fg", 2); CHECK(g_fg == 2 && g_restart, "click 3x"); click("sharp", -1); CHECK(g_sharp_pct > 47 && g_sharp_pct < 53, "click the middle of Sharpness: %g", g_sharp_pct);
    click("reset", -2); CHECK(g_mode == 2 && g_fg == 1 && g_sharp_pct == 66, "Reset: mode %d fg %u sharp %g", g_mode, g_fg, g_sharp_pct);
    // more than 2x with AMD's engine: NoExcuse takes over, now or from the next start; other cards stay at 2x
    #define DLL_IS(c0) do { _snwprintf(p, MAX_PATH, L"%ls\\Pace\\amd_fidelityfx_framegeneration_dx12.dll", g_dir); FILE *f = _wfopen(p, L"rb"); int c = f ? fgetc(f) : 0; if (f) fclose(f); CHECK(c == c0, "engine file %c, not %c", c, c0); } while (0)
    s_set(S_ENGINE, 0); CHECK(g_restart, "AMD's engine: no restart"); pace_engine_swap(); s_max = 1; g_restart = 0; DLL_IS('2'); CHECK(!ne_in() && s_get(S_ENGINE) == 0 && ini_num(&g_ini, "engine", -1) < 0, "AMD's engine live");
    s_gpu = L"NVIDIA GeForce RTX 4070"; CHECK(!can_pick("fg", 2) && can_pick("fg", 1), "another card: 2x only"); s_gpu = L"AMD Radeon RX 5700 XT"; CHECK(!can_pick("fg", 2), "RX 5000: 2x only"); s_gpu = L"AMD Radeon RX 9060 XT";
    s_set(S_FG, 1); CHECK(!g_restart && !ne_in(), "2x changed the engine"); CHECK(can_pick("fg", 2), "3x greyed out with AMD's engine");
    s_set(S_FG, 2); CHECK(g_fg == 2 && g_restart && s_get(S_ENGINE) == 1, "3x: fg %u, restart %d", g_fg, g_restart); pace_engine_swap(); s_max = 6; g_restart = 0; DLL_IS('1'); CHECK(ne_in() && ini_num(&g_ini, "engine", -1) < 0, "3x: NoExcuse not in place");
    s_set(S_FG, 1); CHECK(ne_in() && s_get(S_ENGINE) == 1, "back to 2x changed the engine"); s_set(S_FG, 5); s_set(S_ENGINE, 0); CHECK(g_fg == 1 && s_get(S_ENGINE) == 0, "AMD's engine picked at 6x: fg %u", g_fg); s_set(S_FG, 3); CHECK(g_fg == 3 && s_get(S_ENGINE) == 1 && ne_in(), "changed back before the restart: fg %u", g_fg);
    s_set(S_ENGINE, 0); pace_engine_swap(); s_max = 1; s_can = 0; g_restart = 0; s_set(S_FG, 5); CHECK(!g_restart && !ne_in() && ini_num(&g_ini, "engine", -1) == 1, "no live restart: kept for the next start"); menu_boot(); DLL_IS('1'); CHECK(ne_in() && g_fg == 5, "the next start: NoExcuse"); s_can = 1; s_max = 6; s_set(S_FG, 1); g_size_ok = 0; CHECK(!can_pick("mode", 2) && can_pick("mode", 1), "an unknown game version: native only"); g_size_ok = 1;
    // the next start finds what was saved; the engine is changed there
    s_set(S_SHARP, 31); s_set(S_BUDGET, 220); s_set(S_MIP, -0.5f); s_set(S_ENGINE, 0); g_sharp_pct = 0; g_mo_budget = 0; g_mip_extra = 0; menu_boot(); CHECK(g_sharp_pct == 31 && g_mo_budget == 220 && g_mip_extra == -0.5f, "after a restart: %g %d %g", g_sharp_pct, g_mo_budget, g_mip_extra);
    CHECK(!ne_in(), "AMD's engine: the marker is gone"); _snwprintf(p, MAX_PATH, L"%ls\\Pace\\amd_fidelityfx_framegeneration_dx12.dll", g_dir); { FILE *f = _wfopen(p, L"rb"); int c = f ? fgetc(f) : 0; if (f) fclose(f); CHECK(c == '2', "AMD's DLL in place (%c)", c); } s_set(S_ENGINE, 1); menu_boot(); CHECK(ne_in(), "NoExcuse back"); { FILE *f = _wfopen(p, L"rb"); int c = f ? fgetc(f) : 0; if (f) fclose(f); CHECK(c == '1', "NoExcuse's DLL in place (%c)", c); }
    { FILE *f; _snwprintf(p, MAX_PATH, L"%ls\\Pace\\panel.ini", g_dir); f = _wfopen(p, L"wb"); fprintf(f, "=\nsharp=nan\nbudget=99999999\nmip=-77\nstill=\nxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx=3\nsize=0\n"); fclose(f); menu_boot(); CHECK(g_mo_budget >= 20 && g_mo_budget <= 600 && g_mip_extra == -2 && g_sharp_pct == g_sharp_pct, "a damaged panel.ini: %d %g %g", g_mo_budget, g_mip_extra, g_sharp_pct); }
    { LARGE_INTEGER a, b, q; QueryPerformanceFrequency(&q); menu_set_dev(1); QueryPerformanceCounter(&a); for (int i = 0; i < 20; i++) { ui_dirty = 1; menu_frame((ID3D11Resource *)bb, t_fg); } QueryPerformanceCounter(&b); printf("one redraw with Dev open: %.2f ms\n", (b.QuadPart - a.QuadPart) * 1000.0 / q.QuadPart / 20); }
    reflex_test(); cards_test(); renderer_test();
    printf(bad ? "%d FAILED\n" : "panel: all checks passed\n", bad); return bad; }
