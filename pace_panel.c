// The F11 panel: GDI draws it into a bitmap when something changed, D3D11 blends it over the back buffer.
#define COBJMACROS
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dinput.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include "pace_panel.h"

typedef struct { RECT r; int item, value, enabled; } UiButton;
typedef struct { HDC dc; HBITMAP bm; uint32_t *bits; int w, h; } Canvas;
typedef struct { ID3D11Texture2D *tex; ID3D11ShaderResourceView *srv; int w, h; } Sprite;

// the item list and what the host told us
static const MenuItem *ui_it;
static int ui_n, ui_tab = 1, ui_ntabs, ui_dev, ui_corner, ui_key = VK_F8;
static const wchar_t *const *ui_tabs;
static void (*ui_header)(wchar_t *, int);
static void (*ui_moved)(float, float);
static double ui_game, ui_shown, ui_latency;
static const wchar_t *ui_by;
static wchar_t ui_keyname[24] = L"F8";

// state of the panel
static int ui_ready, ui_open, ui_cur = -1, ui_dirty, ui_upload;
static const wchar_t *ui_warn;                   // a line above the tip, NULL none
static int ui_x, ui_y, ui_w, ui_h;              // panel position and size, back-buffer pixels
static float ui_fx, ui_fy, ui_scale = 1, ui_u = 1;  // wanted position (fractions), user scale, pixels per unit
static UiButton ui_btn[256];
static int ui_nbtn, ui_hov_item = -1, ui_hov_val;
static int ui_pend = -1;                     // a lazy change waiting to be applied
static float ui_pend_v;
static ULONGLONG ui_pend_at;                 // 0: applied when the mouse button is let go
static wchar_t ui_typed[12];
#define UI_GRAPH_N 240
static float ui_ms[UI_GRAPH_N];
static unsigned ui_msn;

// mouse
static float ui_vx = -1, ui_vy = -1;
static int ui_raw, ui_di_seen, ui_mdown, ui_mclick, ui_was_down;
static int ui_drag = -1, ui_moving, ui_grab_x, ui_grab_y, ui_track0, ui_track1;

// graphics
static ID3D11Device *g_dev;
static ID3D11DeviceContext *g_ctx;
static UINT g_bw, g_bh;
static ID3D11VertexShader *g_vs;
static ID3D11PixelShader *g_ps;
static ID3D11BlendState *g_blend;
static ID3D11RasterizerState *g_rast;
static ID3D11DepthStencilState *g_depth;
static Canvas c_panel, c_fps, c_arrow;
static Sprite s_panel, s_fps, s_arrow;
static HFONT f_norm, f_small, f_fps;
static float f_u;
static wchar_t ui_fpstext[48];

static void draw(void);

// ---------------------------------------------------------------- values

static int (*ui_there)(const MenuItem *, int);
static int there(const MenuItem *t, int k) {   // a heading: with something under it
    if (t->type != MENU_HEAD) return !ui_there || ui_there(t, k);
    for (const MenuItem *u = t + 1; u < ui_it + ui_n && u->page == t->page && u->type != MENU_HEAD; u++)
        if (!(u->flags & MENU_FOOT) && there(u, -1)) return 1;
    return 0;
}
static int tab_there(int tab) {
    for (int i = 0; i < ui_n; i++) if (ui_it[i].page == tab && there(&ui_it[i], -1)) return 1;
    return 0;
}
static int ui_item_on(const MenuItem *t, int k) { return there(t, -1) && (k < 0 || there(t, k)) && (!t->on || t->on(t->id, k)); }

static float ui_snap(const MenuItem *t, float v) {
    if (t->type != MENU_SLIDER) return v;
    v = v < t->lo ? t->lo : v > t->hi ? t->hi : v;
    if (t->step > 0) v = t->lo + floorf((v - t->lo) / t->step + .5f) * t->step;
    return v > t->hi ? t->hi : v;
}

static int selectable(int i) { return ui_it[i].type >= MENU_CHOICE && ui_it[i].type <= MENU_ACTION; }
static float current(int i) { return ui_it[i].get ? ui_it[i].get(ui_it[i].id) : 0; }
static float shown_value(int i) { return i == ui_pend ? ui_pend_v : current(i); }

// a user change, applied now
static void change(int i, float v) {
    const MenuItem *t = &ui_it[i];
    ui_dirty = 1;
    if (!ui_item_on(t, -1)) return;
    if (t->type == MENU_CHOICE && (v < 0 || v >= t->n || !ui_item_on(t, (int)v))) return;
    v = ui_snap(t, v);
    if (t->set && (t->type == MENU_ACTION || v != current(i))) t->set(t->id, v);
}

static void apply_pending(void) {
    int i = ui_pend;
    ui_pend = -1;
    if (i >= 0) change(i, ui_pend_v);
}

static void hold(int i, float v, ULONGLONG at) {
    if (ui_pend != i) apply_pending();
    ui_pend = i;
    ui_pend_v = ui_snap(&ui_it[i], v);
    ui_pend_at = at;
    ui_dirty = 1;
}

// a change from the keyboard: costly ones wait for a pause
static void key_change(int i, float v) {
    if (ui_it[i].type != MENU_ACTION && (ui_it[i].flags & (MENU_LAZY | MENU_RESTART))) hold(i, v, GetTickCount64() + 700);
    else change(i, v);
}

// ---------------------------------------------------------------- active row

// the rows in the order Up / Down visit them; -2 is the tab bar
static int row_order(int *out) {
    int n = 0;
    for (int pass = 0; pass < 3; pass++) {
        if (pass == 2) {
            if (!ui_dev) break;
            out[n++] = -2;
        }
        for (int i = 0; i < ui_n && n < 255; i++) {
            const MenuItem *t = &ui_it[i];
            int here = pass == 2 ? t->page == ui_tab : !t->page && !(t->flags & MENU_FOOT) == !pass;
            if (here && selectable(i) && ui_item_on(t, -1)) out[n++] = i;
        }
    }
    return n;
}

static void set_cur(int i) {
    if (i == ui_cur) return;
    apply_pending();
    ui_cur = i;
    ui_typed[0] = 0;
    ui_dirty = 1;
}

static void first_row(void) {
    int o[256], n = row_order(o);
    set_cur(n ? o[0] : -1);
}

static void step_row(int d) {
    int o[256], n = row_order(o), k = 0;
    if (!n) return;
    while (k < n && o[k] != ui_cur) k++;
    if (k == n) k = d > 0 ? -1 : n;
    set_cur(o[(k + d + n) % n]);
}

static void set_tab(int tab) {
    if (tab < 1 || tab > ui_ntabs || !tab_there(tab)) return;
    if (ui_cur >= 0 && ui_it[ui_cur].page) set_cur(-2);
    ui_tab = tab;
    ui_dirty = 1;
}

static void set_open(int open) {
    if (open == ui_open) return;
    apply_pending();
    ui_typed[0] = 0;
    ui_drag = -1;
    ui_moving = 0;
    ui_open = open;
    ui_hov_item = -1;
    ui_vx = ui_vy = -1;
    ui_was_down = 1;  // a button already held must not click
    ui_mdown = ui_mclick = 0;
    if (open && ui_ready) {
        draw();
        ui_vx = ui_x + ui_w * .5f;
        ui_vy = ui_y + ui_h * .5f;
    }
}

// ---------------------------------------------------------------- keyboard

static int is_typing_key(int vk) {
    return (vk >= '0' && vk <= '9') || (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) || vk == VK_OEM_PERIOD ||
           vk == VK_DECIMAL || vk == VK_OEM_MINUS || vk == VK_SUBTRACT;
}

static void key_press(int vk) {
    const MenuItem *t = ui_cur >= 0 ? &ui_it[ui_cur] : NULL;
    int len = (int)wcslen(ui_typed), dir = vk == VK_RIGHT ? 1 : -1;
    if (vk == VK_UP || vk == VK_DOWN) { step_row(vk == VK_DOWN ? 1 : -1); return; }
    if (ui_cur == -2 && (vk == VK_LEFT || vk == VK_RIGHT)) {
        int tab = ui_tab + dir;
        while (tab >= 1 && tab <= ui_ntabs && !tab_there(tab)) tab += dir;
        set_tab(tab);
        return;
    }
    if (!t || !ui_item_on(t, -1)) return;
    ui_dirty = 1;
    if (vk == VK_LEFT || vk == VK_RIGHT) {
        ui_typed[0] = 0;
        if (t->type == MENU_SLIDER) key_change(ui_cur, shown_value(ui_cur) + dir * t->step);
        else if (t->type == MENU_TOGGLE) key_change(ui_cur, dir > 0);
        else if (t->type == MENU_CHOICE)
            for (int k = (int)shown_value(ui_cur) + dir; k >= 0 && k < t->n; k += dir)
                if (ui_item_on(t, k)) { key_change(ui_cur, (float)k); break; }
    } else if (vk == VK_RETURN) {
        if (ui_typed[0]) {
            wchar_t *end;
            float v = (float)wcstod(ui_typed, &end);
            int ok = end != ui_typed, i = ui_cur;
            ui_typed[0] = 0;
            if (ok) {
                if (ui_pend == i) ui_pend = -1;
                change(i, v);
            }
        } else if (t->type == MENU_TOGGLE) key_change(ui_cur, shown_value(ui_cur) == 0);
        else if (t->type == MENU_ACTION) change(ui_cur, 1);
    } else if (t->type == MENU_SLIDER) {
        wchar_t c = 0;
        if (vk >= '0' && vk <= '9') c = (wchar_t)vk;
        else if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) c = (wchar_t)(L'0' + vk - VK_NUMPAD0);
        else if ((vk == VK_OEM_PERIOD || vk == VK_DECIMAL) && !wcschr(ui_typed, L'.')) c = L'.';
        else if ((vk == VK_OEM_MINUS || vk == VK_SUBTRACT) && !len) c = L'-';
        if (c && len < 10) { ui_typed[len] = c; ui_typed[len + 1] = 0; }
        else if (vk == VK_BACK && len) ui_typed[len - 1] = 0;
    }
}

static void poll_keys(int focus) {
    static unsigned char was[256];
    static ULONGLONG again[256];
    ULONGLONG now = GetTickCount64();
    for (int vk = 8; vk < 256; vk++) {
        int arrow = vk >= VK_LEFT && vk <= VK_DOWN;
        if (vk != ui_key && !arrow && vk != VK_RETURN && vk != VK_BACK && !is_typing_key(vk)) continue;
        int down = (GetAsyncKeyState(vk) & 0x8000) != 0, hit = 0;
        if (down && !was[vk]) { hit = 1; again[vk] = now + 380; }
        else if (down && arrow && now >= again[vk]) { hit = 1; again[vk] = now + 45; }
        was[vk] = (unsigned char)down;
        if (!hit || !focus) continue;
        if (vk == ui_key) set_open(!ui_open);
        else if (ui_open) key_press(vk);
    }
}

// ---------------------------------------------------------------- drawing the bitmaps

static int canvas_size(Canvas *c, int w, int h) {
    if (c->dc && c->w == w && c->h == h) return 1;
    BITMAPINFO bi = {{sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0}, {{0, 0, 0, 0}}};
    void *bits;
    if (!c->dc) c->dc = CreateCompatibleDC(NULL);
    HBITMAP bm = CreateDIBSection(c->dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!bm) return 0;
    SelectObject(c->dc, bm);
    if (c->bm) DeleteObject(c->bm);
    c->bm = bm;
    c->bits = bits;
    c->w = w;
    c->h = h;
    return 1;
}

static int U(float units) { return (int)(units * ui_u + .5f); }

static HFONT font(float px, int weight, const wchar_t *face) {
    return CreateFontW(-(int)(px + .5f), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, face);
}

static void fill(int x, int y, int w, int h, int grey) {
    RECT r = {x, y, x + (w > 0 ? w : 1), y + (h > 0 ? h : 1)};
    SetDCBrushColor(c_panel.dc, RGB(grey, grey, grey));
    FillRect(c_panel.dc, &r, GetStockObject(DC_BRUSH));
}

static void frame_rect(int x, int y, int w, int h, int grey) {
    RECT r = {x, y, x + w, y + h};
    SetDCBrushColor(c_panel.dc, RGB(grey, grey, grey));
    FrameRect(c_panel.dc, &r, GetStockObject(DC_BRUSH));
}

static int text_width(HFONT f, const wchar_t *s) {
    SIZE z = {0, 0};
    SelectObject(c_panel.dc, f);
    GetTextExtentPoint32W(c_panel.dc, s, (int)wcslen(s), &z);
    return z.cx;
}

static void text(HFONT f, int x, int y, int w, int h, int grey, UINT how, const wchar_t *s) {
    RECT r = {x, y, x + w, y + h};
    SelectObject(c_panel.dc, f);
    SetTextColor(c_panel.dc, RGB(grey, grey, grey));
    DrawTextW(c_panel.dc, s, -1, &r, how | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
}

static void button(int x, int y, int w, int h, int item, int value, int enabled) {
    if (ui_nbtn < (int)(sizeof ui_btn / sizeof *ui_btn))
        ui_btn[ui_nbtn++] = (UiButton){{x, y, x + w, y + h}, item, value, enabled};
}

static void graph(int x, int y, int w, int h) {
    unsigned have = ui_msn < UI_GRAPH_N ? ui_msn : UI_GRAPH_N;
    float max = 0, top = 20;
    for (unsigned k = 0; k < have; k++)
        if (ui_ms[k] > max) max = ui_ms[k];
    while (top < max && top < 320) top *= 2;
    for (unsigned k = 0; k < have; k++) {
        float v = ui_ms[(ui_msn - have + k) % UI_GRAPH_N];
        int bar = (int)(h * (v > top ? 1 : v / top));
        int x0 = x + (int)(w * (UI_GRAPH_N - have + k) / UI_GRAPH_N), x1 = x + (int)(w * (UI_GRAPH_N + 1 - have + k) / UI_GRAPH_N);
        fill(x0, y + h - bar, x1 - x0, bar, 135);
    }
    fill(x, y, w, 1, 48);
    fill(x, y + h, w, 1, 48);
    wchar_t s[16];
    swprintf(s, 16, L"%d ms", (int)top);
    text(f_small, x, y + 1, w, U(16), 205, DT_LEFT, s);
}

// One item: label at x, control at nx, not past right. Returns the height used; *end is where it stopped.
static int draw_item(int i, int x, int y, int nx, int right, int *end) {
    const MenuItem *t = &ui_it[i];
    int rh = U(27), on = ui_item_on(t, -1), lit = i == ui_cur && selectable(i);
    int name = !on ? 62 : lit ? 255 : 205, hov = i == ui_hov_item;
    const wchar_t *label = t->label ? t->label : L"";
    wchar_t s[512] = L"";
    *end = right;

    if (t->type == MENU_HEAD) {
        int tw = text_width(f_small, label);
        text(f_small, x, y + U(12), tw, U(24), 135, DT_LEFT, label);
        fill(x + tw + U(12), y + U(24), right - x - tw - U(10), 1, 48);
        return U(36);
    }
    if (t->type == MENU_INFO) {
        if (t->info) t->info(t->id, s, 512);
        int tx = *label ? nx : x;
        RECT r = {tx, y + U(5), right, y + U(5)};
        SelectObject(c_panel.dc, f_small);
        DrawTextW(c_panel.dc, s, -1, &r, DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
        r.right = right;
        SetTextColor(c_panel.dc, RGB(135, 135, 135));
        DrawTextW(c_panel.dc, s, -1, &r, DT_WORDBREAK | DT_NOPREFIX);
        if (*label) text(f_norm, x, y, nx - x, rh, name, DT_LEFT, label);
        int used = r.bottom - y + U(5);
        return used > rh ? used : rh;
    }
    if (t->type == MENU_GRAPH) {
        int head = *label ? U(22) : U(4);
        if (*label) text(f_small, x, y, right - x, head, 135, DT_LEFT, label);
        graph(x, y + head, right - x, U(96));
        return head + U(96) + U(8);
    }

    if (lit && !(t->flags & MENU_FOOT)) fill(x - U(12), y + (rh - U(15)) / 2, U(3), U(15), 255);
    if (t->type == MENU_ACTION) {
        int w = text_width(f_norm, label) + U(24), inv = hov && on;
        if (inv) fill(x, y + U(2), w, rh - U(4), 255);
        frame_rect(x, y + U(2), w, rh - U(4), inv ? 255 : on ? 96 : 48);
        text(f_norm, x, y, w, rh, inv ? 0 : name, DT_CENTER, label);
        button(x, y, w, rh, i, -2, on);
        *end = x + w;
        return rh;
    }

    text(f_norm, x, y, nx - x - U(8), rh, name, DT_LEFT | DT_END_ELLIPSIS, label);
    if (t->type == MENU_CHOICE) {
        // blocks side by side on one line; too wide: the gaps give way first, then the padding
        int sum = 0, n = 0, pick = (int)shown_value(i), side = U(8), gap = U(6);
        for (int k = 0; k < t->n; k++) if (there(t, k)) { sum += text_width(f_norm, t->names[k]); n++; }
        int spare = right - nx - sum, pads = 2 * n - 1;  // the first block's left padding is outside nx
        if (n > 1 && pads * side + (n - 1) * gap > spare) gap = (spare - pads * side) / (n - 1);
        if (gap < 0) gap = 0;
        if (pads > 0 && pads * side + (n - 1) * gap > spare) side = spare > 0 ? spare / pads : 0;
        int cx = nx - side;
        for (int k = 0; k < t->n; k++) {
            if (!there(t, k)) continue;
            int w = text_width(f_norm, t->names[k]) + 2 * side, ok = on && ui_item_on(t, k);
            if (k == pick) fill(cx, y + U(3), w, rh - U(6), on ? 255 : 62);
            text(f_norm, cx, y, w, rh, k == pick ? 0 : !ok ? 62 : hov && ui_hov_val == k ? 255 : 135,
                 DT_CENTER, t->names[k]);
            button(cx, y, w, rh, i, k, ok);
            cx += w + gap;
        }
        *end = cx - gap;
        return rh;
    }
    if (t->type == MENU_TOGGLE) {
        int q = U(13), qy = y + (rh - q) / 2;
        frame_rect(nx, qy, q, q, !on ? 62 : hov ? 255 : 135);
        if (shown_value(i) != 0) fill(nx + U(3), qy + U(3), q - 2 * U(3), q - 2 * U(3), on ? 255 : 62);
        wchar_t say[64] = L"";
        if (t->info) t->info(t->id, say, 64);   // why it is greyed
        text(f_small, nx + U(26), y, right - nx - U(26), rh, 110, DT_LEFT | DT_END_ELLIPSIS, say);
        button(x, y, nx + q - x, rh, i, -2, on);
        *end = nx + q;
        return rh;
    }
    // slider
    int w = right - U(70) - nx, mid = y + rh / 2;
    float v = shown_value(i), span = t->hi - t->lo;
    float f = span > 0 ? (v - t->lo) / span : 0;
    f = f < 0 ? 0 : f > 1 ? 1 : f;
    int filled = (int)(w * f), kw = U(hov || ui_drag == i ? 7 : 4);
    fill(nx, mid, w, 1, 80);
    if (filled > 0) fill(nx, mid, filled, U(2), on ? 255 : 62);
    fill(nx + filled - kw / 2, mid + U(1) - U(8), kw, U(16), on ? 255 : 62);
    if (i == ui_cur && ui_typed[0]) swprintf(s, 64, L"%ls_", ui_typed);
    else if (t->special && v <= t->lo) swprintf(s, 64, L"%ls", t->special);
    else swprintf(s, 64, t->fmt ? t->fmt : L"%g", (double)v);
    text(f_norm, right - U(70), y, U(70), rh, on ? 255 : 62, DT_RIGHT, s);
    button(nx - U(6), y, w + 2 * U(6), rh, i, -1, on);
    return rh;
}

// a bottom-line toggle or action: plain text, the toggle's box before it. Returns where it ends.
static int draw_foot(int i, int x, int y) {
    const MenuItem *t = &ui_it[i];
    const wchar_t *label = t->label ? t->label : L"";
    int rh = U(27), on = ui_item_on(t, -1), q = U(13), qy = y + (rh - q) / 2;
    int grey = !on ? 62 : i == ui_cur || i == ui_hov_item ? 255 : 205;
    int lx = t->type == MENU_TOGGLE ? x + U(20) : x, w = text_width(f_norm, label);
    if (t->type == MENU_TOGGLE) {
        frame_rect(x, qy, q, q, !on ? 62 : i == ui_hov_item ? 255 : 135);
        if (shown_value(i) != 0) fill(x + U(3), qy + U(3), q - 2 * U(3), q - 2 * U(3), on ? 255 : 62);
    }
    text(f_norm, lx, y, w, rh, grey, DT_LEFT, label);
    if (i == ui_cur) fill(lx, y + rh - U(4), w, U(1), 255);
    button(x, y, lx + w - x, rh, i, -2, on);
    return lx + w;
}

static void render(void) {
    if (ui_u != f_u) {
        if (f_norm) { DeleteObject(f_norm); DeleteObject(f_small); }
        f_norm = font(14.5f * ui_u, FW_NORMAL, L"Consolas");
        f_small = font(12.5f * ui_u, FW_NORMAL, L"Consolas");
        f_u = ui_u;
    }
    int col = U(652), pad = U(26), top = U(46), end, y, left, right;
    ui_w = ui_dev ? 2 * col + 1 : col;
    ui_nbtn = 0;
    memset(c_panel.bits, 0, (size_t)c_panel.w * c_panel.h * 4);
    SetBkMode(c_panel.dc, TRANSPARENT);

    // top bar
    wchar_t head[256] = L"", fps[64];
    if (ui_header) ui_header(head, 256);
    if (ui_shown > 1.2 * ui_game) swprintf(fps, 64, L"%.0f \x2192 %.0f fps", ui_game, ui_shown);
    else swprintf(fps, 64, L"%.0f fps", ui_game);
    int nw = text_width(f_norm, L"Pace"), fw = text_width(f_norm, fps);
    text(f_norm, pad, 0, nw, top, 255, DT_LEFT, L"Pace");
    int hx = pad + U(56);
    text(f_norm, hx, 0, ui_w - pad - fw - U(16) - hx, top, 135, DT_LEFT | DT_END_ELLIPSIS, head);
    text(f_norm, ui_w - pad - fw, 0, fw, top, 255, DT_LEFT, fps);
    fill(0, top - 1, ui_w, 1, 48);

    // left column
    y = top;
    for (int i = 0; i < ui_n; i++)
        if (!ui_it[i].page && !(ui_it[i].flags & MENU_FOOT) && there(&ui_it[i], -1))
            y += draw_item(i, pad, y, pad + U(176), col - pad, &end);
    left = right = y;

    if (ui_dev) {
        int x0 = col + 1 + pad, x = x0;
        y = top;  // the tab bar is as high as a heading
        for (int k = 1; k <= ui_ntabs; k++) {
            if (!tab_there(k)) continue;
            int w = text_width(f_norm, ui_tabs[k - 1]);
            if (x > x0 && x + w > ui_w - pad) { x = x0; y += U(27); }
            int sel = k == ui_tab, hov = ui_hov_item == -2 && ui_hov_val == k;
            text(f_norm, x, y, w, U(36), sel || hov ? 255 : 135, DT_LEFT, ui_tabs[k - 1]);
            if (sel) fill(x, y + U(28), w, U(1.5f), 255);
            button(x - U(8), y, w + U(16), U(36), -2, k, 1);
            x += w + U(28);
        }
        if (ui_cur == -2) fill(x0 - U(12), y + (U(36) - U(15)) / 2, U(3), U(15), 255);
        y += U(40);
        for (int i = 0; i < ui_n; i++)
            if (ui_it[i].page == ui_tab && !(ui_it[i].flags & MENU_FOOT) && there(&ui_it[i], -1))
                y += draw_item(i, x0, y, x0 + U(176), ui_w - pad, &end);
        right = y;
    }

    // bottom area
    int bottom = left > right ? left : right;
    int warn_h = ui_warn ? U(26) : 0;
    ui_h = bottom + warn_h + U(64);
    if (ui_dev) fill(col, top, 1, bottom - top, 48);
    fill(0, bottom, ui_w, 1, 48);
    if (ui_warn) text(f_norm, pad, bottom + U(5), ui_w - 2 * pad, U(24), 255, DT_LEFT | DT_END_ELLIPSIS, ui_warn);
    bottom += warn_h;
    int tip = ui_hov_item >= 0 ? ui_hov_item : ui_cur;
    const wchar_t *say = tip >= 0 && ui_it[tip].tip ? ui_it[tip].tip
                         : L"Arrows move and change   Enter switches   type a number for sliders";
    wchar_t line[64];
    text(f_small, pad, bottom + U(5), ui_w - 2 * pad, U(22), 135, DT_LEFT | DT_END_ELLIPSIS, say);
    int x = pad;
    for (int i = 0; i < ui_n; i++) {
        const MenuItem *t = &ui_it[i];
        if (t->page || !(t->flags & MENU_FOOT) || !there(t, -1)) continue;
        if (t->type == MENU_TOGGLE || t->type == MENU_ACTION) {
            x = draw_foot(i, x, bottom + U(31)) + U(30);
            continue;
        }
        int nx = x + text_width(f_norm, t->label ? t->label : L"") + U(12);
        draw_item(i, x, bottom + U(31), nx, t->type == MENU_SLIDER ? nx + U(200) : ui_w - pad, &end);
        x = end + U(30);
    }
    swprintf(line, 64, L"%ls closes", ui_keyname);
    text(f_small, pad, bottom + U(31), ui_w - 2 * pad, U(27), 135, DT_RIGHT, line);
    frame_rect(0, 0, ui_w, ui_h, 96);
}

static void keep_on_screen(void) {
    if (ui_x > (int)g_bw - ui_w) ui_x = (int)g_bw - ui_w;
    if (ui_y > (int)g_bh - ui_h) ui_y = (int)g_bh - ui_h;
    if (ui_x < 0) ui_x = 0;
    if (ui_y < 0) ui_y = 0;
}

static void draw(void) {
    if (!ui_ready) return;
    ui_u = g_bh / 1080.f * ui_scale;
    for (int tries = 0; tries < 4; tries++) {
        render();
        float a = .98f * g_bw / ui_w, b = .96f * g_bh / ui_h, fit = a < b ? a : b;
        if (fit >= 1) break;
        ui_u *= fit * .995f;
    }
    keep_on_screen();
    GdiFlush();
    // premultiplied alpha: black shows the game through a little, anything brighter is solid
    for (int y = 0; y < ui_h && y < c_panel.h; y++) {
        uint32_t *row = c_panel.bits + (size_t)y * c_panel.w;
        for (int x = 0; x < ui_w && x < c_panel.w; x++) {
            uint32_t v = row[x] & 255, a = v > 18 ? 255 : 237 + v;
            row[x] = (row[x] & 0xffffff) | a << 24;
        }
    }
    ui_dirty = 0;
    ui_upload = 1;
}

// white arrow with a dark rim, 4 x 4 samples per pixel
static void make_arrow(void) {
    static const float pt[7][2] = {{0, 0}, {0, 21}, {5, 16.5f}, {8.5f, 24}, {12, 22.5f}, {8.5f, 15}, {15, 15}};
    float u = g_bh / 1080.f;
    if (!canvas_size(&c_arrow, (int)(19 * u) + 2, (int)(28 * u) + 2)) return;
    for (int py = 0; py < c_arrow.h; py++)
        for (int px = 0; px < c_arrow.w; px++) {
            int white = 0, dark = 0;
            for (int s = 0; s < 16; s++) {
                float x = (px + (s % 4 + .5f) / 4) / u - 2, y = (py + (s / 4 + .5f) / 4) / u - 2, d = 1e9f;
                int in = 0;
                for (int i = 0, j = 6; i < 7; j = i++) {
                    float ax = pt[j][0], ay = pt[j][1], bx = pt[i][0] - ax, by = pt[i][1] - ay;
                    float t = ((x - ax) * bx + (y - ay) * by) / (bx * bx + by * by);
                    t = t < 0 ? 0 : t > 1 ? 1 : t;
                    float e = hypotf(x - ax - t * bx, y - ay - t * by);
                    if (e < d) d = e;
                    if ((ay > y) != (pt[i][1] > y) && x < ax + bx * (y - ay) / by) in = !in;
                }
                if (in && d > 1.4f) white++;
                else if (in || d < .8f) dark++;
            }
            uint32_t grey = (white * 255 + dark * 20) / 16, a = (white + dark) * 255 / 16;
            c_arrow.bits[py * c_arrow.w + px] = a << 24 | grey * 0x010101;
        }
}

static void make_fps(const wchar_t *s) {
    float u = g_bh / 1080.f;
    if (f_fps) DeleteObject(f_fps);
    f_fps = font(13 * u, FW_BOLD, L"Segoe UI");
    if (!c_fps.dc && !canvas_size(&c_fps, 1, 1)) return;
    SIZE z = {0, 0};
    SelectObject(c_fps.dc, f_fps);
    GetTextExtentPoint32W(c_fps.dc, s, (int)wcslen(s), &z);
    int w = z.cx + 4, h = z.cy + 4;
    if (!canvas_size(&c_fps, w, h)) return;
    SelectObject(c_fps.dc, f_fps);
    memset(c_fps.bits, 0, (size_t)w * h * 4);
    SetBkMode(c_fps.dc, TRANSPARENT);
    SetTextColor(c_fps.dc, RGB(255, 255, 255));
    TextOutW(c_fps.dc, 2, 2, s, (int)wcslen(s));
    GdiFlush();
    // the letters are in the blue byte; each spreads into the alpha around it, a round spot of 5 pixels, for a dark outline
    static const int half[5] = {1, 2, 2, 2, 1};
    for (int i = 0; i < w * h; i++) {
        uint32_t lit = c_fps.bits[i] & 255;
        for (int row = 0; lit && row < 5; row++) {
            int y = i / w + row - 2, from = max(i % w - half[row], 0), to = min(i % w + half[row], w - 1);
            if (y < 0 || y >= h) continue;
            for (uint32_t *p = c_fps.bits + y * w + from; p <= c_fps.bits + y * w + to; p++)
                if (*p >> 24 < lit) *p = (*p & 0xffffff) | lit << 24;
        }
    }
}

// ---------------------------------------------------------------- Direct3D

#define DROP(type, p) do { if (p) { type##_Release(p); (p) = NULL; } } while (0)

static void drop_sprite(Sprite *s) {
    DROP(ID3D11ShaderResourceView, s->srv);
    DROP(ID3D11Texture2D, s->tex);
    s->w = s->h = 0;
}

static void drop_gpu(void) {
    drop_sprite(&s_panel);
    drop_sprite(&s_fps);
    drop_sprite(&s_arrow);
    DROP(ID3D11VertexShader, g_vs);
    DROP(ID3D11PixelShader, g_ps);
    DROP(ID3D11BlendState, g_blend);
    DROP(ID3D11RasterizerState, g_rast);
    DROP(ID3D11DepthStencilState, g_depth);
    DROP(ID3D11DeviceContext, g_ctx);
    DROP(ID3D11Device, g_dev);
}

static ID3DBlob *compile(pD3DCompile fn, const char *src, const char *entry, const char *model) {
    ID3DBlob *code = NULL;
    fn(src, strlen(src), NULL, NULL, NULL, entry, model, 0, 0, &code, NULL);
    return code;
}

static int make_gpu(void) {
    static const char src[] =
        "struct V{float4 p:SV_Position;float2 u:T;};"
        "V vs(uint i:SV_VertexID){V o;o.u=float2((i<<1)&2,i&2);o.p=float4(o.u*float2(2,-2)+float2(-1,1),0,1);return o;}"
        "Texture2D t;float4 ps(V v):SV_Target{uint w,h;t.GetDimensions(w,h);return t.Load(int3(v.u*float2(w,h),0));}";
    HMODULE m = LoadLibraryExW(L"d3dcompiler_47.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    pD3DCompile fn = m ? (pD3DCompile)(void *)GetProcAddress(m, "D3DCompile") : NULL;
    if (!fn) return 0;
    ID3DBlob *v = compile(fn, src, "vs", "vs_4_0"), *p = compile(fn, src, "ps", "ps_4_0");
    if (v) ID3D11Device_CreateVertexShader(g_dev, ID3D10Blob_GetBufferPointer(v), ID3D10Blob_GetBufferSize(v), NULL, &g_vs);
    if (p) ID3D11Device_CreatePixelShader(g_dev, ID3D10Blob_GetBufferPointer(p), ID3D10Blob_GetBufferSize(p), NULL, &g_ps);
    DROP(ID3D10Blob, v);
    DROP(ID3D10Blob, p);
    D3D11_BLEND_DESC b = {0};
    b.RenderTarget[0] = (D3D11_RENDER_TARGET_BLEND_DESC){TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA,
        D3D11_BLEND_OP_ADD, D3D11_BLEND_ZERO, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
    D3D11_RASTERIZER_DESC r = {.FillMode = D3D11_FILL_SOLID, .CullMode = D3D11_CULL_NONE, .DepthClipEnable = TRUE};
    D3D11_DEPTH_STENCIL_DESC d = {0};
    ID3D11Device_CreateBlendState(g_dev, &b, &g_blend);
    ID3D11Device_CreateRasterizerState(g_dev, &r, &g_rast);
    ID3D11Device_CreateDepthStencilState(g_dev, &d, &g_depth);
    return g_vs && g_ps && g_blend && g_rast && g_depth;
}

static void upload(Sprite *s, const Canvas *c, int w, int h) {
    if (w > c->w) w = c->w;
    if (h > c->h) h = c->h;
    if (w < 1 || h < 1) return;
    if (w != s->w || h != s->h) {
        drop_sprite(s);
        D3D11_TEXTURE2D_DESC d = {(UINT)w, (UINT)h, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, {1, 0},
                                  D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
        if (FAILED(ID3D11Device_CreateTexture2D(g_dev, &d, NULL, &s->tex))) return;
        ID3D11Device_CreateShaderResourceView(g_dev, (ID3D11Resource *)s->tex, NULL, &s->srv);
        s->w = w;
        s->h = h;
    }
    ID3D11DeviceContext_UpdateSubresource(g_ctx, (ID3D11Resource *)s->tex, 0, NULL, c->bits, c->w * 4, 0);
}

static void blit(const Sprite *s, int x, int y) {
    if (!s->srv) return;
    D3D11_VIEWPORT vp = {(float)x, (float)y, (float)s->w, (float)s->h, 0, 1};
    ID3D11DeviceContext_RSSetViewports(g_ctx, 1, &vp);
    ID3D11DeviceContext_PSSetShaderResources(g_ctx, 0, 1, &s->srv);
    ID3D11DeviceContext_Draw(g_ctx, 3, 0);
}

// draws the wanted sprites on the back buffer and leaves the game's pipeline as it was
static void composite(ID3D11Resource *bb) {
    ID3D11RenderTargetView *rtv = NULL;
    if (FAILED(ID3D11Device_CreateRenderTargetView(g_dev, bb, NULL, &rtv))) return;
    ID3D11DeviceContext *c = g_ctx;

    ID3D11InputLayout *il;
    D3D11_PRIMITIVE_TOPOLOGY topo;
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11GeometryShader *gs;
    ID3D11HullShader *hs;
    ID3D11DomainShader *ds;
    ID3D11ClassInstance *ci[5][256];
    UINT nci[5] = {256, 256, 256, 256, 256}, nvp = 16, mask, stencil;
    D3D11_VIEWPORT vp[16];
    ID3D11ShaderResourceView *srv;
    ID3D11RasterizerState *rs;
    ID3D11BlendState *bs;
    ID3D11DepthStencilState *dss;
    float factor[4];
    ID3D11RenderTargetView *rt[8];
    ID3D11DepthStencilView *dsv;
    ID3D11UnorderedAccessView *uav[8];
    ID3D11Buffer *so[4];
    ID3D11Predicate *pred;
    BOOL predv;

    ID3D11DeviceContext_IAGetInputLayout(c, &il);
    ID3D11DeviceContext_IAGetPrimitiveTopology(c, &topo);
    ID3D11DeviceContext_VSGetShader(c, &vs, ci[0], &nci[0]);
    ID3D11DeviceContext_PSGetShader(c, &ps, ci[1], &nci[1]);
    ID3D11DeviceContext_GSGetShader(c, &gs, ci[2], &nci[2]);
    ID3D11DeviceContext_HSGetShader(c, &hs, ci[3], &nci[3]);
    ID3D11DeviceContext_DSGetShader(c, &ds, ci[4], &nci[4]);
    ID3D11DeviceContext_RSGetViewports(c, &nvp, vp);
    ID3D11DeviceContext_RSGetState(c, &rs);
    ID3D11DeviceContext_PSGetShaderResources(c, 0, 1, &srv);
    ID3D11DeviceContext_OMGetBlendState(c, &bs, factor, &mask);
    ID3D11DeviceContext_OMGetDepthStencilState(c, &dss, &stencil);
    ID3D11DeviceContext_OMGetRenderTargetsAndUnorderedAccessViews(c, 8, rt, &dsv, 0, 8, uav);
    ID3D11DeviceContext_SOGetTargets(c, 4, so);
    ID3D11DeviceContext_GetPredication(c, &pred, &predv);

    ID3D11DeviceContext_SetPredication(c, NULL, FALSE);
    ID3D11DeviceContext_SOSetTargets(c, 0, NULL, NULL);
    ID3D11DeviceContext_IASetInputLayout(c, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(c, g_vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(c, g_ps, NULL, 0);
    ID3D11DeviceContext_GSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_HSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_RSSetState(c, g_rast);
    ID3D11DeviceContext_OMSetBlendState(c, g_blend, NULL, 0xffffffff);
    ID3D11DeviceContext_OMSetDepthStencilState(c, g_depth, 0);
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &rtv, NULL);

    if (ui_open) {
        blit(&s_panel, ui_x, ui_y);
        int rim = (int)(2 * g_bh / 1080.f);  // the arrow's tip sits this far inside its bitmap
        if (ui_vx >= 0 && (ui_raw || ui_di_seen)) blit(&s_arrow, (int)ui_vx - rim, (int)ui_vy - rim);
    }
    if (ui_corner && ui_shown > 0) {
        int m = (int)(12 * g_bh / 1080.f + .5f);
        int x = ui_corner == 2 || ui_corner == 4 ? (int)g_bw - s_fps.w - m : m;
        int y = ui_corner >= 3 ? (int)g_bh - s_fps.h - m : m;
        blit(&s_fps, x, y);
    }

    UINT nrt = 0, keep[8], so_at[4] = {(UINT)-1, (UINT)-1, (UINT)-1, (UINT)-1};
    for (UINT i = 0; i < 8; i++) {
        keep[i] = (UINT)-1;
        if (rt[i]) nrt = i + 1;
    }
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, &srv);
    ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(c, nrt, rt, dsv, nrt, 8 - nrt, uav + nrt, keep);
    ID3D11DeviceContext_IASetInputLayout(c, il);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, topo);
    ID3D11DeviceContext_VSSetShader(c, vs, ci[0], nci[0]);
    ID3D11DeviceContext_PSSetShader(c, ps, ci[1], nci[1]);
    ID3D11DeviceContext_GSSetShader(c, gs, ci[2], nci[2]);
    ID3D11DeviceContext_HSSetShader(c, hs, ci[3], nci[3]);
    ID3D11DeviceContext_DSSetShader(c, ds, ci[4], nci[4]);
    ID3D11DeviceContext_RSSetViewports(c, nvp, vp);
    ID3D11DeviceContext_RSSetState(c, rs);
    ID3D11DeviceContext_OMSetBlendState(c, bs, factor, mask);
    ID3D11DeviceContext_OMSetDepthStencilState(c, dss, stencil);
    ID3D11DeviceContext_SOSetTargets(c, 4, so, so_at);
    ID3D11DeviceContext_SetPredication(c, pred, predv);

    // the getters added a reference to everything they returned
    for (int s = 0; s < 5; s++)
        for (UINT i = 0; i < nci[s]; i++) DROP(ID3D11ClassInstance, ci[s][i]);
    for (int i = 0; i < 8; i++) {
        DROP(ID3D11RenderTargetView, rt[i]);
        DROP(ID3D11UnorderedAccessView, uav[i]);
    }
    for (int i = 0; i < 4; i++) DROP(ID3D11Buffer, so[i]);
    DROP(ID3D11DepthStencilView, dsv);
    DROP(ID3D11InputLayout, il);
    DROP(ID3D11VertexShader, vs);
    DROP(ID3D11PixelShader, ps);
    DROP(ID3D11GeometryShader, gs);
    DROP(ID3D11HullShader, hs);
    DROP(ID3D11DomainShader, ds);
    DROP(ID3D11RasterizerState, rs);
    DROP(ID3D11ShaderResourceView, srv);
    DROP(ID3D11BlendState, bs);
    DROP(ID3D11DepthStencilState, dss);
    DROP(ID3D11Predicate, pred);
    ID3D11RenderTargetView_Release(rtv);
}

// ---------------------------------------------------------------- mouse

static void put_cursor(float x, float y) {
    ui_vx = x < 0 ? 0 : x > g_bw - 1.f ? g_bw - 1.f : x;
    ui_vy = y < 0 ? 0 : y > g_bh - 1.f ? g_bh - 1.f : y;
}

static void add_motion(LONG dx, LONG dy) {
    float u = g_bh / 1080.f;
    if (ui_vx >= 0) put_cursor(ui_vx + dx * u, ui_vy + dy * u);
}

static void set_button(int down) {
    if (down && !ui_mdown) ui_mclick = 1;  // remembered, in case it is up again before the next frame
    ui_mdown = down;
}

static const UiButton *under_cursor(void) {
    int x = (int)ui_vx - ui_x, y = (int)ui_vy - ui_y;
    for (int i = 0; i < ui_nbtn; i++) {
        const RECT *r = &ui_btn[i].r;
        if (x >= r->left && x < r->right && y >= r->top && y < r->bottom) return &ui_btn[i];
    }
    return NULL;
}

static void drag_slider(void) {
    const MenuItem *t = &ui_it[ui_drag];
    float f = ui_track1 > ui_track0 ? (ui_vx - ui_x - ui_track0) / (ui_track1 - ui_track0) : 0;
    f = f < 0 ? 0 : f > 1 ? 1 : f;
    float v = ui_snap(t, t->lo + f * (t->hi - t->lo));
    if (v == shown_value(ui_drag)) return;
    if (t->flags & MENU_LAZY) hold(ui_drag, v, 0);
    else change(ui_drag, v);
}

static void panel_click(const UiButton *b) {
    if (b) {
        if (!b->enabled) return;
        UiButton hit = *b;  // a change can redraw the list
        if (hit.item == -2) { set_cur(-2); set_tab(hit.value); return; }
        set_cur(hit.item);
        ui_typed[0] = 0;
        if (hit.value == -1) {
            apply_pending();
            ui_drag = hit.item;
            ui_track0 = hit.r.left + U(6);
            ui_track1 = hit.r.right - U(6);
        } else {
            if (ui_pend == hit.item) ui_pend = -1;
            change(hit.item, hit.value >= 0 ? (float)hit.value
                             : ui_it[hit.item].type == MENU_ACTION ? 1 : current(hit.item) == 0);
        }
    } else if (ui_vx >= ui_x && ui_vx < ui_x + ui_w && ui_vy >= ui_y && ui_vy < ui_y + U(46)) {
        ui_moving = 1;
        ui_grab_x = (int)ui_vx - ui_x;
        ui_grab_y = (int)ui_vy - ui_y;
    }
}

static void mouse_step(HWND hwnd, int focus) {
    if (!ui_raw && !ui_di_seen && focus) {  // no mouse input from the game: follow the system cursor
        POINT at;
        RECT r;
        if (GetCursorPos(&at) && ScreenToClient(hwnd, &at) && GetClientRect(hwnd, &r) && r.right > 0 && r.bottom > 0)
            put_cursor((float)at.x * g_bw / r.right, (float)at.y * g_bh / r.bottom);
    }
    int down = ui_mdown || (focus && (GetAsyncKeyState(VK_LBUTTON) & 0x8000));  // the game's own mouse needs no focus
    int press = !ui_was_down && (down || ui_mclick);
    ui_was_down = down;
    ui_mclick = 0;

    const UiButton *b = under_cursor();
    int item = b && b->enabled ? b->item : -1, val = item == -1 ? 0 : b->value;
    if (ui_drag >= 0) item = ui_drag, val = -1;
    if (item != ui_hov_item || val != ui_hov_val) {
        ui_hov_item = item;
        ui_hov_val = val;
        ui_dirty = 1;
    }
    if (press) panel_click(b);
    if (ui_drag >= 0) drag_slider();
    if (ui_moving) {
        ui_x = (int)ui_vx - ui_grab_x;
        ui_y = (int)ui_vy - ui_grab_y;
        keep_on_screen();
    }
    if (!down) {
        if (ui_drag >= 0) {
            ui_drag = -1;
            ui_dirty = 1;
            apply_pending();
        }
        if (ui_moving) {
            ui_moving = 0;
            ui_fx = (float)ui_x / g_bw;
            ui_fy = (float)ui_y / g_bh;
            if (ui_moved) ui_moved(ui_fx, ui_fy);
        }
    }
}

// ---------------------------------------------------------------- the game's input

static int hidden_key(int vk) {
    return ui_open && (vk == ui_key || (vk >= VK_LEFT && vk <= VK_DOWN) || vk == VK_RETURN || vk == VK_BACK ||
                      (ui_typed[0] && is_typing_key(vk)));
}

void menu_raw_input(RAWINPUT *ri) {
    if (ri->header.dwType == RIM_TYPEMOUSE) {
        RAWMOUSE *m = &ri->data.mouse;
        ui_raw = 1;
        if (!ui_open) return;
        if (!(m->usFlags & MOUSE_MOVE_ABSOLUTE)) add_motion(m->lLastX, m->lLastY);
        if (m->usButtonFlags & RI_MOUSE_LEFT_BUTTON_DOWN) set_button(1);
        if (m->usButtonFlags & RI_MOUSE_LEFT_BUTTON_UP) set_button(0);
        m->lLastX = m->lLastY = 0;
        m->usButtonFlags = m->usButtonData = 0;
        m->ulRawButtons = 0;
    } else if (ri->header.dwType == RIM_TYPEKEYBOARD && hidden_key(ri->data.keyboard.VKey)) {
        ri->data.keyboard.VKey = 0xff;  // no key
        ri->data.keyboard.MakeCode = KEYBOARD_OVERRUN_MAKE_CODE;
    }
}

typedef HRESULT(WINAPI *CreateDeviceFn)(void *, REFGUID, void **, IUnknown *);
typedef HRESULT(WINAPI *StateFn)(void *, DWORD, void *);
typedef HRESULT(WINAPI *DataFn)(void *, DWORD, DIDEVICEOBJECTDATA *, DWORD *, DWORD);
enum { DEV_OTHER, DEV_MOUSE, DEV_KEYS };

// originals per patched vtable, and which devices are the mouse and the keyboard
static struct { void **vt; CreateDeviceFn create; } h_di[4];
static struct { void **vt; StateFn state; DataFn data; } h_dv[8];
static struct { void *dev; int kind; } h_dev[16];

static const GUID sys_mouse = {0x6f1d2b60, 0xd5a0, 0x11cf, {0xbf, 0xc7, 0x44, 0x45, 0x53, 0x54, 0, 0}};
static const GUID sys_keys = {0x6f1d2b61, 0xd5a0, 0x11cf, {0xbf, 0xc7, 0x44, 0x45, 0x53, 0x54, 0, 0}};

static int kind_of(void *dev) {
    for (int i = 0; i < 16; i++)
        if (h_dev[i].dev == dev) return h_dev[i].kind;
    return DEV_OTHER;
}

static int device_slot(void *self) {
    for (int i = 0; i < 8; i++)
        if (h_dv[i].vt == *(void ***)self) return i;
    return -1;
}

static int dik_hidden(DWORD k) {
    UINT sc = MapVirtualKeyW(ui_key, MAPVK_VK_TO_VSC_EX);
    DWORD own = (sc & 0x7f) | (sc & 0xff00 ? 0x80 : 0);
    return k == DIK_UP || k == DIK_DOWN || k == DIK_LEFT || k == DIK_RIGHT || k == own;
}

static HRESULT WINAPI hook_state(void *self, DWORD size, void *data) {
    int s = device_slot(self);
    if (s < 0) return E_FAIL;
    HRESULT hr = h_dv[s].state(self, size, data);
    if (FAILED(hr) || !data || !ui_open) return hr;
    int kind = kind_of(self);
    if (kind == DEV_MOUSE && (size == sizeof(DIMOUSESTATE) || size == sizeof(DIMOUSESTATE2))) {
        DIMOUSESTATE *m = data;  // the longer state starts the same way
        ui_di_seen = 1;
        if (!ui_raw) {  // otherwise Raw Input already moved the arrow
            add_motion(m->lX, m->lY);
            set_button((m->rgbButtons[0] & 0x80) != 0);
        }
        memset(data, 0, size);
    } else if (kind == DEV_KEYS && size == 256) {
        for (DWORD k = 0; k < 256; k++)
            if (dik_hidden(k)) ((BYTE *)data)[k] = 0;
    }
    return hr;
}

static HRESULT WINAPI hook_data(void *self, DWORD size, DIDEVICEOBJECTDATA *od, DWORD *count, DWORD flags) {
    int s = device_slot(self);
    if (s < 0) return E_FAIL;
    HRESULT hr = h_dv[s].data(self, size, od, count, flags);
    if (FAILED(hr) || !od || !count || !ui_open) return hr;
    int kind = kind_of(self);
    if (kind == DEV_OTHER) return hr;
    DWORD kept = 0;
    for (DWORD i = 0; i < *count; i++) {
        DIDEVICEOBJECTDATA *e = (DIDEVICEOBJECTDATA *)((char *)od + (size_t)i * size);
        if (kind == DEV_MOUSE) {
            ui_di_seen = 1;
            if (ui_raw || (flags & DIGDD_PEEK)) continue;
            if (e->dwOfs == 0) add_motion((LONG)e->dwData, 0);
            else if (e->dwOfs == 4) add_motion(0, (LONG)e->dwData);
            else if (e->dwOfs == 12) set_button((e->dwData & 0x80) != 0);
        } else if (!dik_hidden(e->dwOfs)) {
            memmove((char *)od + (size_t)kept++ * size, e, size);
        }
    }
    *count = kept;
    return hr;
}

static void patch(void **slot, void *fn) {
    DWORD old;
    if (!VirtualProtect(slot, sizeof *slot, PAGE_EXECUTE_READWRITE, &old)) return;
    *slot = fn;
    VirtualProtect(slot, sizeof *slot, old, &old);
}

static void hook_device(void *dev, int kind) {
    int at = -1;
    for (int i = 0; i < 16; i++) {
        if (h_dev[i].dev == dev) { at = i; break; }
        if (at < 0 && !h_dev[i].dev) at = i;
    }
    if (at >= 0) h_dev[at].dev = dev, h_dev[at].kind = kind;
    if (kind == DEV_OTHER || device_slot(dev) >= 0) return;
    void **vt = *(void ***)dev;
    for (int i = 0; i < 8; i++) {
        if (h_dv[i].vt) continue;
        h_dv[i].state = (StateFn)vt[9];
        h_dv[i].data = (DataFn)vt[10];
        h_dv[i].vt = vt;
        patch(&vt[9], (void *)hook_state);
        patch(&vt[10], (void *)hook_data);
        return;
    }
}

static HRESULT WINAPI hook_create(void *self, REFGUID guid, void **out, IUnknown *outer) {
    for (int i = 0; i < 4; i++) {
        if (h_di[i].vt != *(void ***)self) continue;
        HRESULT hr = h_di[i].create(self, guid, out, outer);
        if (SUCCEEDED(hr) && out && *out && guid) {
            int kind = !memcmp(guid, &sys_mouse, sizeof sys_mouse) ? DEV_MOUSE
                       : !memcmp(guid, &sys_keys, sizeof sys_keys) ? DEV_KEYS : DEV_OTHER;
            hook_device(*out, kind);
        }
        return hr;
    }
    return E_FAIL;
}

void menu_di8_created(void *directInput8) {
    if (!directInput8) return;
    void **vt = *(void ***)directInput8;
    for (int i = 0; i < 4; i++) {
        if (h_di[i].vt == vt) return;
        if (h_di[i].vt) continue;
        h_di[i].create = (CreateDeviceFn)vt[3];
        h_di[i].vt = vt;
        patch(&vt[3], (void *)hook_create);
        return;
    }
}


// ---------------------------------------------------------------- the interface

static int attach(ID3D11Device *dev, ID3D11DeviceContext *ctx, UINT bw, UINT bh) {
    ID3D11Device_AddRef(dev);
    ID3D11DeviceContext_AddRef(ctx);
    drop_gpu();
    g_dev = dev;
    g_ctx = ctx;
    g_bw = bw;
    g_bh = bh;
    if (!make_gpu() || !canvas_size(&c_panel, (int)bw, (int)bh)) return 0;
    make_arrow();
    upload(&s_arrow, &c_arrow, c_arrow.w, c_arrow.h);
    ui_fpstext[0] = 0;
    ui_x = (int)(ui_fx * bw + .5f);
    ui_y = (int)(ui_fy * bh + .5f);
    ui_dirty = 1;
    return 1;
}

int menu_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, UINT bw, UINT bh, DXGI_FORMAT format,
             const MenuItem *items, int n, const wchar_t *const *tabs, int ntabs,
             void (*header)(wchar_t *, int), void (*moved)(float, float),
             float px, float py, float scale, int dev_on) {
    ui_ready = 0;
    if (format != DXGI_FORMAT_R8G8B8A8_UNORM || !dev || !ctx || !bw || !bh) return 0;
    ui_it = items;
    ui_n = n;
    ui_tabs = tabs;
    ui_ntabs = ntabs;
    ui_tab = 1;
    ui_header = header;
    ui_moved = moved;
    ui_fx = px;
    ui_fy = py;
    ui_scale = scale > 0 ? scale : 1;
    ui_dev = dev_on != 0;
    ui_open = 0;
    ui_cur = ui_pend = ui_drag = -1;
    ui_ready = attach(dev, ctx, bw, bh);
    if (ui_ready) first_row();
    return ui_ready;
}

void menu_frame(ID3D11Resource *backbuffer, HWND hwnd) {
    static LARGE_INTEGER freq, last;
    static ULONGLONG drawn_at;
    LARGE_INTEGER t;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t);
    if (last.QuadPart) ui_ms[ui_msn++ % UI_GRAPH_N] = (float)((t.QuadPart - last.QuadPart) * 1000.0 / freq.QuadPart);
    last = t;
    if (!ui_ready) return;

    int focus = GetForegroundWindow() == hwnd;
    poll_keys(focus);
    if (ui_open) mouse_step(hwnd, focus);
    ULONGLONG now = GetTickCount64();
    if (ui_pend >= 0 && ui_pend_at && now >= ui_pend_at && ui_drag < 0) apply_pending();

    int fps_on = ui_corner && ui_shown > 0;
    if ((!ui_open && !fps_on) || !backbuffer) return;
    if (ui_open) {
        if (ui_cur >= 0 && !there(&ui_it[ui_cur], -1)) first_row();   // a pick took its row away
        if (!tab_there(ui_tab)) set_tab(1);
        if (ui_dirty || now - drawn_at >= 100) {  // header, info and graph change by themselves
            draw();
            drawn_at = now;
        }
        if (ui_upload) upload(&s_panel, &c_panel, ui_w, ui_h);
        ui_upload = 0;
    }
    if (fps_on) {
        wchar_t s[48];
        if (ui_shown > 1.2 * ui_game) swprintf(s, 48, L"%.0f / %.0f fps", ui_game, ui_shown);
        else swprintf(s, 48, L"%.0f fps", ui_shown);
        if (ui_latency > 0) swprintf(s + wcslen(s), 48 - wcslen(s), L"  %.0f ms", ui_latency);
        if (ui_by) swprintf(s + wcslen(s), 48 - wcslen(s), L"  %ls", ui_by);
        if (wcscmp(s, ui_fpstext) || !s_fps.srv) {
            wcscpy(ui_fpstext, s);
            make_fps(s);
            upload(&s_fps, &c_fps, c_fps.w, c_fps.h);
        }
    }
    composite(backbuffer);
}

void menu_set_fps(double game, double shown) { ui_game = game; ui_shown = shown; }
void menu_set_latency(double ms) { ui_latency = ms; }
void menu_set_by(const wchar_t *who) { ui_by = who; }
void menu_set_warning(const wchar_t *s) { if (s != ui_warn) { ui_warn = s; ui_dirty = 1; } }

void menu_set_key(int vk, const wchar_t *name) {
    ui_key = vk;
    if (name) swprintf(ui_keyname, 24, L"%.23ls", name);
    ui_dirty = 1;
}

void menu_set_fps_counter(int corner) { ui_corner = corner >= 1 && corner <= 4 ? corner : 0; }

void menu_set_scale(float s) {
    if (s > 0) ui_scale = s, ui_dirty = 1;
}

void menu_set_dev(int on) {
    ui_dev = on != 0;
    ui_dirty = 1;
    if (!ui_dev && (ui_cur == -2 || (ui_cur >= 0 && ui_it[ui_cur].page))) first_row();
}

int menu_dev_on(void) { return ui_dev; }

void menu_set_there(int (*f)(const MenuItem *, int)) { ui_there = f; ui_dirty = 1; }

void menu_touch(void) { ui_dirty = 1; }
