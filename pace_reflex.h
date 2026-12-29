// NVIDIA Reflex for the game's D3D11 device, through the driver's own nvapi64.dll: nothing to install. The numbers and the structure
// are from NVIDIA's NVAPI headers (github.com/NVIDIA/nvapi, MIT licence). The same place and the same switch as Anti-Lag 2.
// Never run on an NVIDIA card yet. Copyright (c) 2026 Venix.
#pragma once

typedef struct { UINT32 version; BYTE low_latency, boost; UINT32 min_interval_us; BYTE markers, min_queue_time, rsvd[30]; } RxMode;
_Static_assert(sizeof(RxMode) == 44, "NV_SET_SLEEP_MODE_PARAMS_V1");
enum { RX_INIT = 0x0150e828, RX_SET_SLEEP_MODE = (int)0xac1ca9e0, RX_SLEEP = (int)0x852cd1d2 };
typedef void *(*rx_query_fn)(UINT32 id);
static struct { rx_query_fn query; int (*set)(IUnknown *, RxMode *); int (*sleep)(IUnknown *); ID3D11Device *on; volatile LONG state; } g_rx;   // on: the device it is on for; state: 0 not looked, 2 looking, 1 there, -1 not

static int rx_mode(ID3D11Device *dev, int on) {   // 0: done
    RxMode m = {.version = sizeof m | 1 << 16, .low_latency = (BYTE)on};
    return g_rx.set((IUnknown *)dev, &m);
}
static int reflex_ready(void) {   // the card and the driver can. Asked once a device is there, by the menu's thread or the game's, whichever comes first
    if (g_rx.state || !g_dev || InterlockedCompareExchange(&g_rx.state, 2, 0)) return g_rx.state == 1;
    if (!g_rx.query) {
        HMODULE m = LoadLibraryExW(L"nvapi64.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (m) g_rx.query = (rx_query_fn)(void *)GetProcAddress(m, "nvapi_QueryInterface");
    }
    int (*init)(void) = g_rx.query ? (int (*)(void))g_rx.query((UINT32)RX_INIT) : NULL;
    if (init) { g_rx.set = (int (*)(IUnknown *, RxMode *))g_rx.query((UINT32)RX_SET_SLEEP_MODE); g_rx.sleep = (int (*)(IUnknown *))g_rx.query((UINT32)RX_SLEEP); }
    int r = !init || !g_rx.set || !g_rx.sleep ? -1 : init();
    if (!r) r = rx_mode(g_dev, 0);
    g_log(r ? "Pace: NVIDIA Reflex is not there (%d)" : "Pace: NVIDIA Reflex is there", r);
    InterlockedExchange(&g_rx.state, r ? -1 : 1);
    return !r;
}
static void reflex_tick(int wanted) {   // once a frame, right before the game reads input
    if (!g_dev || (!wanted && !g_rx.on) || !reflex_ready()) return;
    int r = 0;
    if (g_rx.on && (!wanted || g_rx.on != g_dev)) { if (g_rx.on == g_dev) rx_mode(g_dev, 0); g_rx.on = NULL; }
    if (wanted && !g_rx.on && !(r = rx_mode(g_dev, 1))) g_rx.on = g_dev;
    if (g_rx.on) r = g_rx.sleep((IUnknown *)g_dev);
    if (!r) return;
    g_log("Pace: NVIDIA Reflex failed (%d) and stays off", r);
    if (g_rx.on) rx_mode(g_dev, 0);
    g_rx.on = NULL;
    InterlockedExchange(&g_rx.state, -1);
}
