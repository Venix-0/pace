// The first start's settings, by graphics card and screen; the menu's Reset uses them too (included by pace_core.c).
// Copyright (c) 2026 Venix.
#pragma once

static float g_card_gb;   // the card's own memory, 0 unknown
// Millions of pixels a frame Arma may render for this card. The RX 9060 XT plays well with 2.2 (3440x1440 at Quality); the others are
// placed around it by how fast they are, not measured
static float card_pixels(const wchar_t *name, float gb) {
    static const float SMALL = 1.75f, MIDDLE = 2.4f, LARGE_ = 4;
    int n = 0, k = 0;
    const wchar_t *rx = name ? wcsstr(name, L"RX ") : NULL, *tx = name ? wcsstr(name, L"TX ") : NULL;   // GTX too
    if (rx || tx) n = _wtoi((rx ? rx : tx) + 3);
    if (n < 1000) return gb >= 11 ? MIDDLE : gb >= 5 || !gb ? SMALL : SMALL / 2;   // one it does not know
    if (rx) k = n >= 9000 ? (n % 1000 >= 70) + 1 : n < 6000 ? 0 : n % 1000 >= 800 ? 2 : n % 1000 >= 700;
    else {
        int kind = n % 100, ti = wcsstr(name, L" Ti") != NULL, of = n / 1000;   // 3060: a 60 of the third
        k = of < 2 || of > 9 ? 0 : of == 2 ? kind >= 70 : of == 3 ? kind >= 80 ? 2 : kind >= 70 || (kind == 60 && ti) : kind >= 70 ? 2 : kind == 60 && (ti || of >= 5);
        if (wcsstr(name, L"Laptop") && k) k--;
    }
    return k == 2 ? LARGE_ : k ? MIDDLE : SMALL;
}
typedef struct { int mode, upscaler, fg, gen; } Setup;
static Setup setup_pick(const wchar_t *card, float gb, UINT w, UINT h, double hz) {
    Setup s = {M_QUALITY, 0, 1, 0};
    float most = card_pixels(card, gb) * 1e6f;
    while (s.mode < M_PERF && (float)w * (float)h * MODE[s.mode].share * MODE[s.mode].share > most) s.mode++;
    // AMD's newest FSR is made for Radeon cards; others get their maker's own if it is installed, else XeSS
    ne_placed();
    if (card && wcsstr(card, L"RTX ") && g_eng.dlss) s.upscaler = 2;
    else if (card && *card && !wcsstr(card, L"Radeon") && !wcsstr(card, L"AMD") && upscaler_ready(1)) s.upscaler = 1;
    if (card && wcsstr(card, L"Intel") && engine_file(2)) s.gen = 1;   // Intel's own: frame generation too
    if (dlss_fg(card)) s.gen = 2;
    // 2x leaves Arma half the screen's rate: on a 60 Hz screen 30 real frames. Better none there
    if (hz > 0 && hz < 99) s.fg = 0;
    return s;
}
static float setup_value(int id, float otherwise) {   // what Reset sets
    Setup s = setup_pick(pfg_card_name(), g_card_gb, g_out_w, g_out_h, pfg_refresh());
    return id == S_MODE ? (float)s.mode : id == S_UPSCALER ? (float)s.upscaler : id == S_FG ? (float)s.fg : id == S_ENGINE && s.gen ? (float)s.gen + 1 : otherwise;
}
static IDXGIAdapter *card_adapter(void) {   // to be released
    IDXGIDevice *xd = NULL; IDXGIAdapter *ad = NULL;
    if (g_dev && SUCCEEDED(ID3D11Device_QueryInterface(g_dev, &iid_dxgi_device, (void **)&xd))) { IDXGIDevice_GetAdapter(xd, &ad); IDXGIDevice_Release(xd); }
    return ad;
}
static void setup_first(HWND window, UINT w, UINT h) {   // before the helper starts. "setup" stands in panel.ini until this has run once
    DXGI_ADAPTER_DESC d = {0};
    IDXGIAdapter *ad = card_adapter();
    if (ad) { IDXGIAdapter_GetDesc(ad, &d); IDXGIAdapter_Release(ad); }
    g_card_gb = (float)d.DedicatedVideoMemory / (1 << 30);
    if (!ini_num(&g_ini, "setup", 0)) return;
    double hz = pfg_screen_rate(window);
    Setup s = setup_pick(d.Description, g_card_gb, w, h, hz);
    g_mode = s.mode; g_upscaler = s.upscaler; g_fg = s.fg; g_gen = s.gen;
    pfg_set_upscaler((unsigned)g_upscaler);
    pfg_set_generator((unsigned)g_gen);
    g_log("Pace: first start, set up for %ls (%.0f GB), %ux%u, %.0f Hz: %s, %s, frame generation %s by %s", d.Description, g_card_gb, w, h, hz, MODE[g_mode].name, g_upscaler ? g_upscaler == 1 ? "XeSS" : "DLSS" : "FSR", FG_WORD[g_fg], engine_name());
    ini_put(&g_ini, "setup", NULL);
    settings_keep();
}
// The helper failed while it used DLSS: go on without its frame generation, and if that was not it, without its upscaling. Both can
// be picked again in the menu. 0: it was not DLSS
static char *log_text(const wchar_t *name);
static int dlss_drop(void) {
    if (g_upscaler != 2 && g_gen != 2) return 0;
    char *t = log_text(L"pfg_helper.log");   // the next helper may empty it
    for (char *line = t ? strtok(t, "\r\n") : NULL; line; line = strtok(NULL, "\r\n"))
        if (strstr(line, "NVIDIA") || strstr(line, "FAILED") || strstr(line, "CRASH") || strstr(line, "LOST")) g_log("  helper: %.300s", line);
    free(t);
    int gen = g_gen == 2 && (g_fg || g_upscaler != 2);   // off, it was not even loaded
    if (gen) g_gen = 0;
    else g_upscaler = upscaler_ready(1);
    pfg_set_upscaler((unsigned)g_upscaler);
    pfg_set_generator((unsigned)g_gen);
    g_log("Pace: the helper failed with DLSS: %s instead. DLSS can be picked again in the menu", gen ? "AMD's frame generation" : g_upscaler ? "XeSS" : "FSR");
    settings_keep();
    return 1;
}
