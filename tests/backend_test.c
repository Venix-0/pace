// Copyright (c) 2026 Venix.
// The Tests page's "Check the renderer": on Windows' own Direct3D 11 every line of it passes and nothing of the game's changes. Built with
// -DSPIKE_DXVK -include tests/spike_device.h the game runs on DXVK: then nothing may be shared, since Direct3D 12 hangs on it.
#include "../pace_core.c"
static int bad, dxvk, windows;
static void tlog(const char *f, ...) {
    char t[600]; va_list a; va_start(a, f); vsnprintf(t, sizeof t, f, a); va_end(a);
    puts(t);
    if (strstr(t, "FAIL")) bad++;
    if (strstr(t, "not Windows' own")) dxvk = 1;
    if (strstr(t, "the game's device: d3d11.dll") && strstr(t, "from Windows")) windows = 1;
    if (strstr(t, "\\")) { puts("FAILED: a path in the log"); bad++; }
}
int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    g_log = tlog;
    HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &g_dev, NULL, &g_ctx);
    if (FAILED(hr)) hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &g_dev, NULL, &g_ctx);
    if (FAILED(hr)) { puts("no Direct3D 11 device"); return 1; }
    ID3D11Device_AddRef(g_dev);
    ULONG was = ID3D11Device_Release(g_dev);
    ULONGLONG t0 = GetTickCount64();
    backend_check();
    printf("%llu ms; %ls\n", GetTickCount64() - t0, g_backend_tip);
    ID3D11DeviceContext_ClearState(g_ctx); ID3D11DeviceContext_Flush(g_ctx);
    ID3D11Device_AddRef(g_dev);
    ULONG is = ID3D11Device_Release(g_dev);
    if (is != was) { printf("FAILED: %lu references to the game's device, %lu before\n", is, was); bad++; }
#ifdef SPIKE_DXVK
    int ok = !bad && dxvk && !windows && !g_backend_all;
#else
    int ok = !bad && !dxvk && windows && g_backend_all == 7;
#endif
    puts(ok ? "backend_test passed" : "backend_test FAILED");
    return !ok;
}
