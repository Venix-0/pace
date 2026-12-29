// AMD Anti-Lag 2 for the game's D3D11 device: C form of ffx_antilag2_dx11.h from AMD's Anti-Lag 2.0 SDK
// (github.com/GPUOpen-LibrariesAndSDKs/AntiLag2-SDK).
//
// Copyright (c) 2024 Advanced Micro Devices, Inc. All rights reserved.
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
// documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
// rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
// persons to whom the Software is furnished to do so, subject to the following conditions: The above copyright notice and
// this permission notice shall be included in all copies or substantial portions of the Software. THE SOFTWARE IS
// PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
// MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
// HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
// ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

typedef struct { unsigned size, version, mode; const char *ctl; unsigned ctl_len, max_fps; } Al2Data;
typedef struct Al2Api Al2Api;
// slot 2 is the C++ destructor
typedef struct { ULONG (*AddRef)(Al2Api *); ULONG (*Release)(Al2Api *); void *dtor; HRESULT (*Update)(Al2Api *, Al2Data *); } Al2Vtbl;
struct Al2Api { const Al2Vtbl *v; };
static Al2Api *g_al2;
static int g_antilag, g_al2_state;   // the panel's toggle; what the driver was last told

// 1 if the driver offers it. Tried again until AMD's D3D11 driver is loaded, then once.
static int al2_ready(void) {
    static int tried;
    if (tried) return g_al2 != NULL;
    HMODULE m = GetModuleHandleA("amdxx64.dll");
    if (!m) return 0;
    tried = 1;
    HRESULT (*create)(void *, Al2Api **) = (HRESULT (*)(void *, Al2Api **))(void *)GetProcAddress(m, "AmdDxExtCreate11");
    Al2Api *a = (Al2Api *)(uintptr_t)0xbf380ebc5ab4d0a6ull;   // which interface is asked for
    if (!create || create(NULL, &a) != S_OK) return 0;
    Al2Data off = { sizeof off, 1, 2, NULL, 0, 0 };
    if (a->v->Update(a, &off) != S_OK) { a->v->Release(a); return 0; }
    g_al2 = a;
    return 1;
}
// once a frame, right before the game reads input: the driver holds the CPU back here
static HRESULT al2_tick(void) {
    int on = g_antilag && pfg_generator() != 1;   // XeSS's frame generation brings Xe Low Latency and wants no other
    if ((!on && !g_al2_state) || !al2_ready()) return S_OK;
    if (on != g_al2_state) {
        static const char ctl[] = "delag_next_osd_supported_in_dxxp = 1";
        Al2Data d = { sizeof d, 1, on ? 1 : 2, ctl, sizeof ctl - 1, 0 };
        g_al2->v->Update(g_al2, &d);
        g_al2_state = on;
    }
    HRESULT hr = g_al2->v->Update(g_al2, NULL);
    return hr == S_FALSE ? S_OK : hr;
}
