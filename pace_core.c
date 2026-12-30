// Pace inside the game (arma3_x64.exe, Direct3D 11). Copyright (c) 2026 Venix.
//   pace_window.h    device, swapchain, Present          pace_store.h     the folder and the files in it
//   pace_calls.h     Direct3D's calls                    pace_settings.h  the F11 menu's list, what is kept
//   pace_camera.h    where the camera is                 pace_choices.h   what the choices do
//   pace_setup.h     the first start's settings       pace_report.h    the test report
//   pace_motion.h, pace_culling.h, pace_weapon.h, pace_lowres.h   what is done at the calls
// Beside it: pace_render.c (Arma's render size), pace_panel.c (draws the menu), pace_bridge.c (hands the frames to pace_helper.exe).
#define COBJMACROS
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi.h>
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pace_bridge.h"
#include "pace_panel.h"

int arma_init(const unsigned char *image, int (*want)(UINT *w, UINT *h), void (*log)(const char *fmt, ...));   // pace_render.c
int arma_resize(UINT w, UINT h, UINT now_w, UINT now_h);
unsigned arma_kept(void);

static wchar_t g_dir[MAX_PATH];                // the game's folder
static void (*g_log)(const char *fmt, ...);
static ID3D11Device *g_dev;
static ID3D11DeviceContext *g_ctx;
static IDXGISwapChain *g_chain;
static unsigned g_frame;
static int g_ready, g_running;               // Pace is to run; 0 not started, 1 running, 2 off until the game restarts
static UINT g_out_w, g_out_h, g_render_w, g_render_h;    // the picture's size; the size Arma renders the scene at
static UINT g_seen_w, g_seen_h;                // this frame's largest depth with the screen's shape: the next frame's render size
static int g_fsr_on, g_fsr_wanted = 1;             // FSR runs; is wanted (below native it always runs)
static float g_jx, g_jy;                       // this frame's jitter: render pixels, x right, y down
static float g_mip_extra;                      // the menu's Texture detail
static int g_camjit = 1;                       // 0: the camera is not nudged at all (steadier, softer edges)
static int g_pacing = 1;                       // Even pacing
static int g_restart;                           // a new helper after this frame: for a pick that needs one, or because it was lost
static __thread int g_in_present;           // inside the game's Present on this thread
static DWORD g_present_thread;
static HWND g_window;                        // the game's window
static const GUID iid_resource = {0xdc8e63f3, 0xd12b, 0x4952, {0xb4, 0x7b, 0x5e, 0x45, 0x02, 0x6a, 0x86, 0x2d}};
static const GUID iid_device = {0xdb6f6ddb, 0xac77, 0x4e88, {0x82, 0x53, 0x81, 0x9d, 0xf9, 0xbb, 0xf1, 0x40}};
static const GUID iid_dxgi_device = {0x54ec77fa, 0x1377, 0x44e6, {0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c}};
static const GUID iid_adapter3 = {0x645967a4, 0x1392, 0x4310, {0xa7, 0x98, 0x80, 0x53, 0xce, 0x3e, 0x93, 0xfd}};
static int g_shot_wanted;                       // "Save FSR picture" was clicked
static ULONGLONG g_shot_due;
static void shot_frame(ID3D11Resource *bb);
static void pace_off(void);
static void calls_hook(void);
static float setup_value(int id, float otherwise);
static wchar_t g_report_tip[200] = L"Play a minute, then click: writes Pace\\report.txt for testers. No names, no folders.";
static int report_save(const char *why); static void report_click(void);
static int ne_in(void); static const char *engine_name(void);

#include "pace_store.h"
#include "pace_camera.h"
#include "pace_calls.h"
#include "pace_choices.h"
#include "pace_settings.h"
#include "pace_setup.h"
#include "pace_report.h"
#include "pace_shot.h"

static void menu_show(ID3D11Resource *bb) {   // the menu goes onto the finished frame, before the helper gets it
    static ULONGLONG since; static unsigned frames, shown;
    ULONGLONG now = GetTickCount64();
    unsigned all = pfg_frames_shown();
    frames++;
    if (now - since >= 500) {
        double s = (double)(now - since) / 1000;
        if (since) { report_rate(frames / s, (all - shown) / s); menu_set_fps(frames / s, (all - shown) / s); menu_set_latency(g_latshow ? pfg_input_latency_ms() : 0); }
        since = now; frames = 0; shown = all;
    }
    menu_set_warning(g_fg == 5 ? L"Warning: 6x can significantly reduce native fps and add lots of latency." : NULL);
    texts_update();
    menu_frame(bb, g_window);
}

#include "pace_window.h"

// ---- Start: from this DLL's DllMain on Arma's main thread. Its imports are there; it has no window and no Direct3D device yet.
// As dinput8.dll none of its own code has run, from the Workshop it is reading its configs
void *pace_hook_directinput(HMODULE game, void *ours) { return hook_import(game, "dinput8.dll", "DirectInput8Create", ours); }
int pace_install(HMODULE game, const wchar_t *dir, void (*log)(const char *fmt, ...)) {
    g_log = log;
    _snwprintf(g_dir, MAX_PATH - 1, L"%ls", dir);
    if (!folder_find()) { log("Pace: Pace\\pace_helper.exe is not in the game's folder - off"); return 0; }
    d3d_device = (device_fn)hook_import(game, "d3d11.dll", "D3D11CreateDevice", (void *)on_device);
    d3d_device_and_chain = (device_chain_fn)hook_import(game, "d3d11.dll", "D3D11CreateDeviceAndSwapChain", (void *)on_device_and_chain);
    dxgi_factory = (dxgi_factory_fn)hook_import(game, "dxgi.dll", "CreateDXGIFactory", (void *)on_factory);
    if ((!d3d_device && !d3d_device_and_chain) || !dxgi_factory) { log("Pace: this game does not start Direct3D 11 as Arma 3 does - off"); return 0; }
    menu_boot();
    g_ready = 1;
    g_main_thread = GetCurrentThreadId();
    win_peek = (__typeof__(win_peek))hook_import(game, "user32.dll", "PeekMessageA", (void *)on_peek);
    win_raw = (__typeof__(win_raw))hook_import(game, "user32.dll", "GetRawInputData", (void *)on_raw);
    if (!win_peek || !win_raw) log("Pace: the game's %s not found: %s", win_peek ? "mouse input is" : "message loop is", win_peek ? "the open menu cannot keep the mouse from it" : "no render size from the menu, no Anti-Lag 2");
    g_size_ok = win_peek && arma_init((const unsigned char *)game, size_want, log);
    log("Pace: ready. FSR %s, frame generation %s (%s), sharpness %.0f, V-Sync %s, culling %s", MODE[g_mode].name, FG_WORD[g_fg], engine_name(), g_sharp_pct, g_vsync ? "on" : "off", CULL_WORD[g_cull]);
    return 1;
}
void pace_directinput(void *made) { if (g_ready) menu_di8_created(made); }   // the open menu keeps its keys from the game
