// Phase 0 of Pace-DXR: another maker for the game's device, put in where Pace already catches the game's call. Copyright (c) 2026 Venix.
// Only for tests, by -include tests/spike_device.h and one of:
//   -DSPIKE_ON12   Windows' own Direct3D 11 on top of Direct3D 12 (D3D11On12CreateDevice)
//   -DSPIKE_DXVK   DXVK's pair out of spike\ beside the program, by full path, while Windows' own pair is already loaded and bound
#pragma once
#define COBJMACROS
#define CINTERFACE
#include <windows.h>
#include <d3d11on12.h>
#include <d3d11_4.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <stdio.h>
static HMODULE spike_system(const wchar_t *name) { wchar_t p[MAX_PATH]; GetSystemDirectoryW(p, MAX_PATH - 20); lstrcatW(p, L"\\"); lstrcatW(p, name); return LoadLibraryW(p); }
static ID3D12CommandQueue *spike_queue; static ID3D12Device *spike_12;
__attribute__((unused)) static void spike_where(const char *what, const void *object) {   // whose code an object runs
    HMODULE m = NULL; char p[MAX_PATH] = "?";
    if (object) GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)(**(void ***)object), &m);
    if (m) GetModuleFileNameA(m, p, MAX_PATH);
    char *b = strrchr(p, '\\');   // its folder's name and its own, no more
    if (b) { while (b > p && b[-1] != '\\') b--; }
    printf("spike: %s from %s\n", what, b ? b : p);
}
#ifdef SPIKE_DXVK
static HMODULE spike_dxgi, spike_d3d11;
static void *spike_import(HMODULE m, const char *dll, const char *name, void *ours) {   // as hook_import of pace_window.h
    char *base = (char *)m; IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(base + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress); d->Name; d++) {
        if (_stricmp(base + d->Name, dll) || !d->OriginalFirstThunk) continue;
        IMAGE_THUNK_DATA *n = (IMAGE_THUNK_DATA *)(base + d->OriginalFirstThunk); void **e = (void **)(base + d->FirstThunk);
        for (; n->u1.AddressOfData; n++, e++) {
            if (IMAGE_SNAP_BY_ORDINAL(n->u1.Ordinal) || strcmp(((IMAGE_IMPORT_BY_NAME *)(base + n->u1.AddressOfData))->Name, name)) continue;
            void *was = *e; DWORD o; VirtualProtect(e, sizeof *e, PAGE_READWRITE, &o); *e = ours; VirtualProtect(e, sizeof *e, o, &o); return was;
        }
    }
    return NULL;
}
static int spike_load(void) {
    if (spike_d3d11) return 1;
    wchar_t p[MAX_PATH], q[MAX_PATH]; GetModuleFileNameW(NULL, p, MAX_PATH - 20); wchar_t *b = wcsrchr(p, L'\\'); lstrcpyW(b + 1, L"spike\\"); lstrcpyW(q, p);
    lstrcatW(p, L"dxgi.dll"); lstrcatW(q, L"d3d11.dll");
    spike_dxgi = LoadLibraryExW(p, NULL, LOAD_WITH_ALTERED_SEARCH_PATH); HMODULE m = spike_dxgi ? LoadLibraryExW(q, NULL, LOAD_WITH_ALTERED_SEARCH_PATH) : NULL;
    if (!m) { printf("spike: DXVK did not load, %lu\n", GetLastError()); return 0; }
    void *want = (void *)GetProcAddress(spike_dxgi, "CreateDXGIFactory1"), *had = spike_import(m, "dxgi.dll", "CreateDXGIFactory1", want);
    printf("spike: DXVK's d3d11.dll was bound to %s CreateDXGIFactory1%s\n", had == want ? "its own" : had ? "Windows' own" : "no", had && had != want ? "; now to its own" : "");
    spike_d3d11 = m;
    return 1;
}
__attribute__((unused)) static HRESULT WINAPI spike_factory(REFIID id, void **out) {
    if (!spike_load()) return CreateDXGIFactory(id, out);
    return ((HRESULT(WINAPI *)(REFIID, void **))(void *)GetProcAddress(spike_dxgi, "CreateDXGIFactory"))(id, out);
}
#endif
__attribute__((unused)) static HRESULT WINAPI spike_device(IDXGIAdapter *ad, D3D_DRIVER_TYPE type, HMODULE sw, UINT flags, const D3D_FEATURE_LEVEL *fl, UINT nfl, UINT sdk, ID3D11Device **dev, D3D_FEATURE_LEVEL *got, ID3D11DeviceContext **ctx) {
#ifdef SPIKE_DXVK
    if (!spike_load()) return E_FAIL;
    if (type != D3D_DRIVER_TYPE_UNKNOWN) type = D3D_DRIVER_TYPE_HARDWARE;
    HRESULT hr = ((PFN_D3D11_CREATE_DEVICE)(void *)GetProcAddress(spike_d3d11, "D3D11CreateDevice"))(ad, type, sw, flags, fl, nfl, sdk, dev, got, ctx);
#else
    (void)type; (void)sw; (void)sdk;
    PFN_D3D12_CREATE_DEVICE make12 = (PFN_D3D12_CREATE_DEVICE)(void *)GetProcAddress(spike_system(L"d3d12.dll"), "D3D12CreateDevice");
    PFN_D3D11ON12_CREATE_DEVICE make = (PFN_D3D11ON12_CREATE_DEVICE)(void *)GetProcAddress(spike_system(L"d3d11.dll"), "D3D11On12CreateDevice");
    ID3D12Device *d = NULL; ID3D12CommandQueue *q = NULL; D3D12_COMMAND_QUEUE_DESC qd = {0};
    HRESULT hr = make12 && make ? make12((IUnknown *)ad, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&d) : E_NOTIMPL;
    if (SUCCEEDED(hr)) hr = ID3D12Device_CreateCommandQueue(d, &qd, &IID_ID3D12CommandQueue, (void **)&q);
    if (SUCCEEDED(hr)) hr = make((IUnknown *)d, flags & ~(UINT)D3D11_CREATE_DEVICE_DEBUG, fl, nfl, (IUnknown *const *)&q, 1, 0, dev, ctx, got);
    spike_queue = q; spike_12 = d;
#endif
    printf("spike: device 0x%08lx\n", (unsigned long)hr);
    if (SUCCEEDED(hr) && dev && *dev) spike_where("device", *dev);
    return hr;
}
__attribute__((unused)) static HRESULT WINAPI spike_device_and_chain(IDXGIAdapter *ad, D3D_DRIVER_TYPE type, HMODULE sw, UINT flags, const D3D_FEATURE_LEVEL *fl, UINT nfl, UINT sdk, const DXGI_SWAP_CHAIN_DESC *sd, IDXGISwapChain **sc,
                                                                      ID3D11Device **dev, D3D_FEATURE_LEVEL *got, ID3D11DeviceContext **ctx) {
    ID3D11Device *own = NULL; IDXGIDevice *xd = NULL; IDXGIAdapter *a = NULL; IDXGIFactory *f = NULL;
    HRESULT hr = spike_device(ad, type, sw, flags, fl, nfl, sdk, dev ? dev : &own, got, ctx);
    if (FAILED(hr) || !sd || !sc) return hr;
    DXGI_SWAP_CHAIN_DESC d = *sd; ID3D11Device *it = dev ? *dev : own;
    hr = ID3D11Device_QueryInterface(it, &IID_IDXGIDevice, (void **)&xd);
    if (SUCCEEDED(hr)) hr = IDXGIDevice_GetAdapter(xd, &a);
    if (SUCCEEDED(hr)) hr = IDXGIAdapter_GetParent(a, &IID_IDXGIFactory, (void **)&f);
    if (SUCCEEDED(hr)) hr = IDXGIFactory_CreateSwapChain(f, (IUnknown *)it, &d, sc);
    return hr;
}
#ifndef SPIKE_CORE   // SPIKE_CORE: Pace's own hooks call these (pace_core.c), the test's calls stay the game's
#define D3D11CreateDevice spike_device
#define D3D11CreateDeviceAndSwapChain spike_device_and_chain
#endif
