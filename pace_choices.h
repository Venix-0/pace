// What the F11 menu's choices do (included by pace_core.c; pace_settings.h has the list and keeps them). Copyright (c) 2026 Venix.
#pragma once
#include "pace_antilag.h"
#include "pace_reflex.h"
#include "pace_autoscale.h"

static int g_vsync, g_cap, g_target, g_fg = 1;   // g_cap: most real frames a second, 0 what suits the screen; g_target: most shown ones, 0 the screen's; g_fg: generated frames per real one, 6 Auto
static float g_sharp_pct = 66, g_scale_pct;      // g_scale_pct: under 33 the mode's own size
static const char *const FG_WORD[7] = {"off", "2x", "3x", "4x", "5x", "6x", "Auto"};

// ---- The size Arma renders at
enum { M_OFF, M_NATIVE, M_QUALITY, M_BALANCED, M_PERF, M_ULTRA };
static const struct { const char *name; float share; } MODE[6] = {{"off", 1}, {"Native", 1}, {"Quality", 2 / 3.0f}, {"Balanced", 0.59f}, {"Performance", 0.5f}, {"Ultra", 1 / 3.0f}};
static int g_mode = M_QUALITY, g_size_ok;       // g_size_ok: Arma's own function for it was found (pace_render.c)
static volatile LONG64 g_ask;                    // a size to ask Arma for, width << 32 | height; 0 none
static DWORD g_main_thread, g_pump_thread;             // Arma's main thread; the last one seen fetching window messages

static int g_keep;                               // Auto render scale: the real fps to keep, 0 off
static double g_most_real;                       // the limit on real frames a second, 0 none
static AutoScale g_auto;
static AutoLook g_look;                         // its last look, every: 0 none yet
static double g_look_goal;                      // ms per real frame it wants
static float mode_share(void) { return g_mode >= M_QUALITY && g_scale_pct >= 33 ? g_scale_pct / 100 : MODE[g_mode].share; }
static float share(void) { return fmaxf(mode_share() * AUTO_SHARE[g_auto.step], fminf(mode_share(), 1 / 3.0f)); }   // the upscalers make at most 3x
static int auto_steps(void) { return mode_share() > 0.44f ? 3 : mode_share() > 0.38f ? 2 : 1; }
static int size_want(UINT *w, UINT *h) {   // also asked when Arma applies video settings of its own
    if (!g_size_ok || g_running != 1) return 0;
    *w = (UINT)lroundf((float)g_out_w * share());
    *h = (UINT)lroundf((float)g_out_h * share());
    return 1;
}
static void fsr_send(void) {   // below the screen's size FSR always runs; above it cannot
    g_fsr_on = g_render_w <= g_out_w && (g_fsr_wanted || g_render_w < g_out_w);
    if (!g_fsr_on) g_jx = g_jy = 0;
    pfg_set_upscaling(g_fsr_on, g_render_w, g_render_h);
}
static void mode_apply(void) {
    UINT w, h;
    g_fsr_wanted = g_mode != M_OFF;
    if (size_want(&w, &h)) {   // Arma rounds: asked for 2293 it renders 2292. Each asking stops the picture for a moment
        int there = abs((int)w - (int)g_render_w) < 8 && abs((int)h - (int)g_render_h) < 8;
        InterlockedExchange64(&g_ask, there ? 0 : (LONG64)w << 32 | h);
    }
    fsr_send();
}
static void auto_reset(void) { g_auto = (AutoScale){0}; g_look = (AutoLook){0}; }   // the mode's own size again; mode_apply asks for it
static void auto_scale(void) {   // after each frame
    static double told;
    static LARGE_INTEGER per;
    LARGE_INTEGER t;
    double busy, after, wait, every;
    if (!g_keep || g_mode == M_OFF || !g_size_ok || g_ask || !pfg_frame_load(&busy, &after, &wait, &every)) return;
    if (!per.QuadPart) QueryPerformanceFrequency(&per);
    QueryPerformanceCounter(&t);
    double now = (double)t.QuadPart * 1000 / (double)per.QuadPart, goal = 1000 / (g_most_real > 0 ? fmin(g_keep, g_most_real) : g_keep);
    g_look_goal = goal;
    if (g_auto.changed && told != g_auto.changed && now - g_auto.changed > 1000) {
        told = g_auto.changed;
        g_log("Pace: auto render scale: the longest frame at the change took %.0f ms", g_auto.longest);
    }
    if (!auto_frame(&g_auto, now, busy, after, wait, every, goal, auto_steps(), &g_look)) return;
    g_log("Pace: auto render scale: %.1f real fps, %.0f wanted, Arma waits %.1f ms of each frame, the graphics card needs %.1f ms after it: now %.0f %% of the mode's size",
          1000 / g_look.every, 1000 / goal, g_look.wait, g_look.after, 100 * share() / mode_share());
    mode_apply();
}
// On Arma's main thread, between frames: from inside Present Arma waits for its render thread, and that one for the end of Present
static void size_ask(void) {
    static LONG64 asked; static ULONGLONG since;
    LONG64 a = g_ask;
    if (a != asked) { asked = a; since = GetTickCount64(); }
    if (!a) return;
    UINT w = (UINT)(a >> 32), h = (UINT)a;
    if (arma_resize(w, h, g_render_w, g_render_h)) g_log("Pace: Arma is asked for %ux%u (%s)", w, h, MODE[g_mode].name);
    else if (GetTickCount64() - since < 2000) return;
    else g_log("Pace: Arma's engine was not found at %ux%u, so %ux%u is not set. Its own Sampling option still works", g_render_w, g_render_h, w, h);
    InterlockedCompareExchange64(&g_ask, 0, a);   // unless the menu asked for another meanwhile
    asked = 0;
}
static void size_frame(void) {   // after each frame: the size seen in it is the next one's
    static unsigned waits; static int met;
    UINT w = g_seen_w, h = g_seen_h;
    g_seen_w = g_seen_h = 0;
    if (!g_ask) waits = 0;
    else if (++waits == 600) {
        g_log("Pace: Arma's main thread (%lu) fetched no messages between frames (seen on %lu, Present on %lu): the render size is not set", g_main_thread, g_pump_thread, g_present_thread);
        g_ask = 0;
    }
    if (!w || (w == g_render_w && h == g_render_h)) return;
    g_render_w = w; g_render_h = h;
    float is = (float)w / (float)g_out_w;
    // Arma starts with its own Sampling: the menu's choice goes before it. Later the menu shows the mode that fits
    UINT ow, oh;
    if (g_size_ok && !met++) mode_apply();
    else if (g_auto.step && size_want(&ow, &oh) && abs((int)ow - (int)w) < 8) ;   // Auto render scale's own: the mode stays
    else if (w == g_out_w) g_mode = g_fsr_wanted ? M_NATIVE : M_OFF;
    else for (int i = M_QUALITY; g_scale_pct < 33 && i <= M_ULTRA; i++) if (fabsf(is - MODE[i].share) < 0.006f) g_mode = i;
    fsr_send();
    g_log("Pace: Arma renders %ux%u, %.0f %% of the screen's width; FSR %s", w, h, is * 100, g_fsr_on ? MODE[g_mode].name : w > g_out_w ? "off, it cannot make a picture smaller" : "off");
}

// ---- Low latency: one switch, by whose card it is. Frame generation by XeSS brings its own (in the helper) and wants no other
static int card_is(const wchar_t *a, const wchar_t *b) { const wchar_t *gpu = pfg_card_name(); return gpu && (wcsstr(gpu, a) || wcsstr(gpu, b)); }
static int amd(void) { return card_is(L"AMD", L"Radeon"); }
static int nvidia(void) { return card_is(L"NVIDIA", L"GeForce"); }
static int intel(void) { return card_is(L"Intel", L"Intel"); }
static unsigned latency_own(void) { return pfg_generation_left_out() ? 0 : pfg_generator(); }   // 1 Xe Low Latency; 0 the engine has none
static const char *latency_name(void) {
    return latency_own() || intel() ? "Xe Low Latency" : nvidia() ? "NVIDIA Reflex" : "Anti-Lag 2";
}
static int latency_ready(void) { return !latency_own() && (amd() ? al2_ready() : nvidia() && reflex_ready()); }   // the switch does something
static int latency_on(void) { return latency_own() || (g_antilag && latency_ready()); }
static HRESULT latency_tick(void) {
    int on = g_antilag && !latency_own();
    reflex_tick(on && nvidia());
    return al2_tick(on && !nvidia());
}

// ---- Arma's main thread fetches its window messages once or more between two frames: the place for what has to happen there
static void main_tick(void) {
    static unsigned last = ~0u, frames; static double held; static int failed;
    LARGE_INTEGER a, b, per;
    g_pump_thread = GetCurrentThreadId();
    if (g_pump_thread != g_main_thread || g_in_present) return;
    if (last != g_frame) {   // before the game reads its input for the next frame
        last = g_frame;
        QueryPerformanceCounter(&a);
        HRESULT hr = latency_tick();
        QueryPerformanceCounter(&b);
        pfg_input_mark();
        if (FAILED(hr) && !failed++) g_log("Pace: Anti-Lag 2 failed (0x%08lx)", (unsigned long)hr);
        if (g_antilag) { held += (double)(b.QuadPart - a.QuadPart); frames++; }
        if (frames == 600) {   // the only sign that it does something
            QueryPerformanceFrequency(&per);
            g_log("Pace: %s held a frame back for %.2f ms on average", latency_name(), held * 1000 / (double)per.QuadPart / frames);
            held = 0; frames = 0;
        }
    }
    size_ask();
}
static __typeof__(&PeekMessageA) win_peek;
static __typeof__(&GetRawInputData) win_raw;
static BOOL WINAPI on_peek(MSG *m, HWND wnd, UINT from, UINT to, UINT remove) {
    BOOL got = win_peek(m, wnd, from, to, remove);
    main_tick();
    return got;
}
static UINT WINAPI on_raw(HRAWINPUT in, UINT what, void *to, UINT *size, UINT head) {   // the open menu keeps the mouse and its keys from the game
    UINT n = win_raw(in, what, to, size, head);
    if (what == RID_INPUT && to && n != ~0u && n >= sizeof(RAWINPUTHEADER)) menu_raw_input(to);
    return n;
}

// ---- Limits. For even frames every real frame needs the same number of shown ones: at most the screen's rate / that number
static void limit_send(void) {
    double hz = pfg_refresh(), cap = g_cap;
    int per = g_fg + 1, ne = ne_in();
    if (!g_cap && g_fg && !ne) cap = floor(hz / per);
    if (ne && g_fg && g_fg < 6 && g_target && (!cap || g_target / per < cap)) cap = g_target / per;
    g_most_real = cap;
    pfg_set_steady(g_pacing && g_fg);
    // NoExcuse does not listen to the helper's limit and makes frames queue with its own: it is kept in the game then
    pfg_set_base_cap(ne && cap ? 1000 / (float)cap : 0);
    pfg_set_shown_limit(cap ? (unsigned)ceil(1e6 / (cap * per)) : 0);
    if (cap) g_log("Pace: at most %.0f real frames a second, %.0f shown (screen %.1f Hz, frame generation %s)", cap, cap * per, hz, FG_WORD[g_fg]);
    else g_log("Pace: no limit on real frames (screen %.1f Hz, frame generation %s)", hz, FG_WORD[g_fg]);
}

// ---- The frame generation engine: 0 AMD's own DLL (2x), 1 NoExcuse-FG (up to 6x), 2 XeSS. The first two share the name
// the helper loads, one is copied over it. A marker file says that it is NoExcuse, also for its .bat files. That choice waits in
// panel.ini ("engine") until no helper runs: until its restart, or the next start of the game. XeSS is g_gen
static int g_gen;   // 0 the DLL of AMD's name, 1 XeSS
static const wchar_t *const ENGINE[2] = {L"amd_fidelityfx_framegeneration_dx12.dll.amd-original", L"amd_fidelityfx_framegeneration_dx12.dll.noexcuse"}, MARKER[] = L"fg_mfg_on.txt";
static struct { int known, ne, file[3], xess, vulkan; } g_eng;   // what is on the disk: the open menu asks many times a frame
static void engine_look(void) {
    g_eng.ne = have(MARKER);
    for (int i = 0; i < 2; i++) g_eng.file[i] = have(ENGINE[i]);
    g_eng.xess = have(L"libxess.dll");
    g_eng.file[2] = have(L"libxess_fg.dll") && have(L"libxell.dll");
    g_eng.vulkan = have(VULKAN_EXE) && have(L"amd_fidelityfx_loader_vk.dll") && have(L"amd_fidelityfx_upscaler_vk.dll") && have(L"amd_fidelityfx_framegeneration_vk.dll");
    g_eng.known = 1;
}
static int ne_placed(void) { if (!g_eng.known) engine_look(); return g_eng.ne; }   // NoExcuse's DLL has AMD's name
static int ne_in(void) { return ne_placed() && !pfg_generator() && !pfg_vulkan(); }   // and is the one that runs
static int engine_file(int which) { ne_placed(); return g_eng.file[which]; }
static int engine_chosen(void) { return g_gen ? g_gen + 1 : (int)ini_num(&g_ini, "engine", (float)ne_placed()); }
static const char *const ENGINE_NAME[3] = {"AMD's own DLL", "NoExcuse", "XeSS"};
static const char *engine_name(void) { return ENGINE_NAME[pfg_vulkan() ? 0 : min(engine_chosen(), 2)]; }
static int upscaler_ready(int which) { ne_placed(); return which <= 0 || g_eng.xess; }   // its file is there
static int ne_can(void) {   // its file is there and the card is one it knows (RX 6000 and later)
    static const wchar_t *const OLD[] = {L"RX 4", L"RX 5", L"Vega", L"R9 ", L"R7 "};
    const wchar_t *gpu = pfg_card_name();
    if (!engine_file(1) || !amd()) return 0;
    for (int i = 0; i < 5; i++) if (wcsstr(gpu, OLD[i])) return 0;
    return 1;
}
static int ne_ready(void) { return ne_can() && pfg_generates() && !pfg_vulkan(); }   // it can take over
// NoExcuse reads its file when it starts. Its own limit makes finished frames queue in Present (6x at 45 fps: 98 ms of delay, 28
// without), so only Auto gets one, to aim at
static void ne_config(void) {
    static const char *const RATIO[7] = {"Off", "2", "3", "4", "5", "6", "AUTO"};
    int most = g_fg == 6 ? g_target : 0;
    ini_put(&g_ne, "MvJitterCancel", "0");   // our motion has no jitter in it
    ini_put(&g_ne, "TargetBaseFps", "0");    // limit_send
    if (g_fg) ini_put(&g_ne, "FrameGenMode", RATIO[g_fg]);
    if (g_fg && g_fg < 6) ini_put(&g_ne, "FrameGenMultiplier", RATIO[g_fg]);
    ini_put(&g_ne, "AutoVrrCap", g_fg < 6 ? "2" : most ? "0" : "1");
    if (g_fg == 6) ini_put(&g_ne, "DfgAuto", most ? "0" : "1");
    if (most) { ini_put_num(&g_ne, "ManualVrrHz", most); ini_put_num(&g_ne, "DfgTargetFps", most); }
    ini_save(&g_ne);
}
static int engine_put(int ne) {   // no helper runs. 0: it stays as it was
    wchar_t from[MAX_PATH], to[MAX_PATH];
    int ok = 0;
    mod_file(ENGINE[ne], from);
    mod_file(L"amd_fidelityfx_framegeneration_dx12.dll", to);
    for (int i = 0; i < 20 && !(ok = CopyFileW(from, to, FALSE)) && GetLastError() == ERROR_SHARING_VIOLATION; i++) Sleep(50);   // a virus scanner reads it
    if (!ok) { g_log("Pace: %ls cannot be put in place (%lu) - the frame generation engine stays", from, GetLastError()); return 0; }
    if (ne) {
        file_write(MARKER, "");
        DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", to, MAX_PATH);   // NoExcuse looks there for AMD's FSR 4.0.2
        if (n && n < MAX_PATH - 40) {
            CreateDirectoryW(lstrcatW(to, L"\\RDNA3-MLFG"), NULL);
            CopyFileW(mod_file(L"fsr402_core.dll", from), lstrcatW(to, L"\\fsr402_core.dll"), TRUE);   // only where it is missing
        }
        ne_config();
    } else DeleteFileW(mod_file(MARKER, to));
    engine_look();
    g_log("Pace: frame generation by %s", ENGINE_NAME[ne]);
    return 1;
}

// ---- The renderer: who shows the finished picture. 0 Classic: pace_helper.exe with Direct3D 12. 1: pace_helper_vk.exe with Vulkan, which
// has only AMD's 2x. Arma itself draws with Direct3D 11 either way
static int g_renderer, g_vulkan_new;   // g_vulkan_new: frames since the helper with Vulkan started, 0 when that is over
static wchar_t g_rend_tip[200] = L"Classic is the usual way. Vulkan: experimental, FSR 2x or XeSS upscaling, no fps gain expected.";
static int vulkan_there(void) { ne_placed(); return g_eng.vulkan; }
static const wchar_t *renderer_name(void) { return !pfg_running() ? L"DX11 vanilla" : pfg_vulkan() ? L"Vulkan present (proxy)" : L"DX12 present (Classic)"; }   // what runs, not what was picked
static void renderer_send(void) {   // for the next helper
    wchar_t p[MAX_PATH];
    if (g_renderer && !vulkan_there()) g_log("Pace: Vulkan present is chosen, but %ls or AMD's three Vulkan DLLs are not in the Pace folder: Classic", VULKAN_EXE);
    pfg_set_vulkan(g_renderer && vulkan_there() ? mod_file(VULKAN_EXE, p) : NULL);
}
static void renderer_settle(void) {   // a helper has started: with Vulkan or, when that failed, the usual one. Then the next start does not try it again
    if (g_renderer && !pfg_vulkan()) {
        g_renderer = 0;
        lstrcpynW(g_rend_tip, L"Vulkan did not work here, so Classic is back. pace.log says why.", 200);
        settings_keep();
    }
}
static void vulkan_mark(int on) {   // in panel.ini while the first 300 frames are not through: a game that died in them starts with Classic
    g_vulkan_new = on;
    ini_put(&g_ini, "vulkan_try", on ? "1" : NULL);
    ini_save(&g_ini);
}
static void vulkan_frame(void) { if (g_vulkan_new && pfg_running() && ++g_vulkan_new > 300) vulkan_mark(0); }
void pace_engine_swap(void) {   // no helper runs; the next one is about to start
    int want = (int)ini_num(&g_ini, "engine", -1);
    if (want >= 0 && (want == ne_placed() || engine_put(want))) { ini_put(&g_ini, "engine", NULL); ini_save(&g_ini); }
    if (pfg_vulkan()) { vulkan_mark(1); return; }
    if (g_vulkan_new) vulkan_mark(0);
    int fg = (int)ini_num(&g_ini, "fg_classic", -1);   // choices_send
    if (fg < 0) return;
    g_fg = min(fg, 6);
    pfg_set_generated((uint32_t)g_fg);
    ini_put(&g_ini, "fg_classic", NULL);
    ne_config();
    settings_keep();
}
static void engine_pick(int which) {
    int runs = pfg_generator() ? (int)pfg_generator() + 1 : ne_placed(), was = engine_chosen();
    g_gen = which >= 2 ? which - 1 : 0;
    pfg_set_generator((unsigned)g_gen);
    ini_put(&g_ini, "engine", which >= 2 || which == ne_placed() ? NULL : which ? "1" : "0");   // NULL also takes back a choice that still waits
    if (which == runs || which == was || pfg_generation_left_out()) return;   // off: when it is turned on
    g_restart = pfg_can_restart();
    g_log("Pace: frame generation by %s %s", ENGINE_NAME[which], g_restart ? "now" : "from the next start of the game");
}
static void fg_apply(int was) {
    pfg_set_generated((uint32_t)g_fg);
    // AMD's own shows 2x, XeSS what the card allows; NoExcuse more on a Radeon
    if (g_fg > 1 && (pfg_generation_left_out() ? !g_gen && !ne_in() && ne_ready() : g_gen ? (unsigned)g_fg > pfg_most_generated() && ne_ready() : ne_in() || ne_ready())) engine_pick(1);
    ne_config();
    if (g_fg != was && (ne_in() || (g_fg && pfg_generation_left_out()))) g_restart = pfg_can_restart();   // to read its file; to load it at all
    limit_send();
}

// ---- All of it to a helper that has just started
static void choices_send(void) {
    int most = (int)pfg_most_generated();   // Auto may be saved and an engine in place that cannot
    if (pfg_vulkan() && g_fg > most) { ini_put_num(&g_ini, "fg_classic", g_fg); g_fg = most; settings_keep(); }   // Classic gets it back
    g_fg = min(g_fg, most);
    pfg_set_generated((uint32_t)g_fg);
    pfg_set_sharpness(g_sharp_pct / 100);
    pfg_set_vsync(g_vsync);
    limit_send();
    mode_apply();
}
static void room_send(UINT w, UINT h) {   // for what the mode wants, and what Arma renders now. Without a way to ask Arma its own Sampling decides
    if (g_size_ok) { w = max(w, (UINT)lroundf((float)g_out_w * mode_share())); h = max(h, (UINT)lroundf((float)g_out_h * mode_share())); }
    else { w = g_out_w; h = g_out_h; }
    pfg_expect_size(min(w + 8, g_out_w), min(h + 8, g_out_h));   // Arma rounds
}
static void helper_switch(void) {
    g_restart = 0;
    room_send(g_render_w, g_render_h);
    int r = pfg_restart();
    if (r < 0) { g_log("Pace: the new helper did not start - off until the game restarts"); pace_off(); }
    if (r <= 0) return;
    renderer_settle();
    choices_send();
}
