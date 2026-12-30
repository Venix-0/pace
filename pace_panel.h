// The F11 panel's settings: pace_core.c (pace_settings.h) lists them, pace_panel.c draws and drives whatever is in the list.
#ifndef PACE_PANEL_H
#define PACE_PANEL_H
enum { MENU_HEAD, MENU_CHOICE, MENU_SLIDER, MENU_TOGGLE, MENU_ACTION, MENU_INFO, MENU_GRAPH };
#define MENU_LAZY 1      // applied when the mouse button is let go / after a pause of the keys (changes that cost something)
#define MENU_RESTART 2   // read by frame generation / FSR when they start: the row says so
#define MENU_FOOT 4      // in the bottom line
typedef struct MenuItem {
    const char *key;              // its name in panel.ini and in the tests
    const wchar_t *label, *tip;
    int page;                     // 0: the everyday settings; 1..: a Dev tab
    int type, flags;
    const wchar_t *const *names;  // MENU_CHOICE
    int n;
    float lo, hi, step, def;      // MENU_SLIDER (def: for all)
    const wchar_t *fmt, *special; // the value's format; the text at lo (NULL: the number)
    float (*get)(int id);
    void (*set)(int id, float v);
    int (*on)(int id, int k);     // takes a pick: k a choice, -1 the row (NULL: yes)
    void (*info)(int id, wchar_t *out, int n);
    int id;
} MenuItem;

int menu_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, UINT w, UINT h, DXGI_FORMAT format, const MenuItem *items, int n, const wchar_t *const *tabs, int ntabs,
                 void (*header)(wchar_t *out, int n), void (*moved)(float x, float y), float x, float y, float scale, int dev_mode);
void menu_frame(ID3D11Resource *backbuffer, HWND game);
void menu_set_key(int vk, const wchar_t *name);
void menu_set_scale(float s);
void menu_set_there(int (*there)(const MenuItem *t, int k));   // whether a row (k: -1) or a choice of it is to be seen at all; NULL: all
void menu_touch(void);                            // something it shows has changed
void menu_set_dev(int on);
int menu_dev_on(void);
void menu_set_fps_counter(int corner);            // 0 off
void menu_set_fps(double real, double shown);
void menu_set_latency(double ms);                 // 0: not shown
void menu_set_by(const wchar_t *who);             // after them, a text that stays; NULL: nothing
void menu_set_warning(const wchar_t *text);       // NULL: none
void menu_raw_input(RAWINPUT *in);                // takes out what the open menu used
void menu_di8_created(void *directinput);
#endif
