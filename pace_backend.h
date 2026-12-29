// The F11 menu's "Check the renderer" (included by pace_core.c), research for Pace-DXR. Copyright (c) 2026 Venix.
// Writes into Pace's log whose Direct3D the game runs on and what it can share with Direct3D 12. Changes nothing: all it makes it lets go
#pragma once
#include <d3d11_4.h>
#include <d3d11on12.h>
#include <d3d12.h>

static wchar_t g_backend_tip[200] = L"Writes into Pace's log whose Direct3D the game runs on, and whether pictures and fences reach Direct3D 12. Changes nothing.";
static void backend_module(const char *what, HMODULE m) {   // its folder only when it is Windows' or the game's: no names of the player's
    wchar_t p[MAX_PATH] = L"", sys[MAX_PATH]; char name[MAX_PATH];
    if (!m) { g_log("Pace: renderer: %s: not loaded", what); return; }
    GetModuleFileNameW(m, p, MAX_PATH - 1);
    module_name(m, name);
    UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    size_t k = wcslen(g_dir);
    const char *where = n && !_wcsnicmp(p, sys, n) ? "Windows" : k && !_wcsnicmp(p, g_dir, k) ? "the game's folder" : "somewhere else";
    // the file's version out of its resource
    unsigned v[4] = {0};
    HRSRC r = FindResourceW(m, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(16));   // VS_VERSION_INFO, RT_VERSION
    const DWORD *d = r ? LockResource(LoadResource(m, r)) : NULL;
    for (DWORD i = 0, words = r ? SizeofResource(m, r) / 4 : 0; d && i + 4 <= words; i++)
        if (d[i] == 0xFEEF04BD) { v[0] = HIWORD(d[i + 2]); v[1] = LOWORD(d[i + 2]); v[2] = HIWORD(d[i + 3]); v[3] = LOWORD(d[i + 3]); break; }
    g_log("Pace: renderer: %s: %s %u.%u.%u.%u from %s", what, name, v[0], v[1], v[2], v[3], where);
}
static int g_backend_bad, g_backend_all;
static int backend_row(const char *what, HRESULT hr) {
    g_backend_all++; g_backend_bad += FAILED(hr);
    g_log("Pace: renderer: %s  %s (0x%08lx)", SUCCEEDED(hr) ? "PASS" : "FAIL", what, (unsigned long)hr);
    return SUCCEEDED(hr);
}
static HMODULE backend_system(const wchar_t *name) {
    wchar_t p[MAX_PATH];
    UINT n = GetSystemDirectoryW(p, MAX_PATH - 20);
    if (!n) return NULL;
    _snwprintf(p + n, 20, L"\\%ls", name);
    return LoadLibraryW(p);
}
static HRESULT backend_shared(ID3D12Device *d12, DXGI_FORMAT f) {   // made by the game's device, opened by Direct3D 12
    D3D11_TEXTURE2D_DESC d = {64, 64, 1, 1, f, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE};
    ID3D11Texture2D *t = NULL; IDXGIResource1 *r = NULL; HANDLE h = NULL; ID3D12Resource *o = NULL;
    HRESULT hr = ID3D11Device_CreateTexture2D(g_dev, &d, NULL, &t);
    if (SUCCEEDED(hr)) hr = ID3D11Texture2D_QueryInterface(t, &IID_IDXGIResource1, (void **)&r);
    if (SUCCEEDED(hr)) hr = IDXGIResource1_CreateSharedHandle(r, NULL, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, NULL, &h);
    if (SUCCEEDED(hr)) hr = ID3D12Device_OpenSharedHandle(d12, h, &IID_ID3D12Resource, (void **)&o);
    if (o) ID3D12Resource_Release(o);
    if (h) CloseHandle(h);
    if (r) IDXGIResource1_Release(r);
    if (t) ID3D11Texture2D_Release(t);
    return hr;
}
static HRESULT backend_fence(ID3D12Device *d12) {   // signalled by the game's device, seen by Direct3D 12
    ID3D11Device5 *d5 = NULL; ID3D11DeviceContext4 *c4 = NULL; ID3D11Fence *f = NULL; ID3D12Fence *o = NULL; HANDLE h = NULL, ev = NULL;
    HRESULT hr = ID3D11Device_QueryInterface(g_dev, &IID_ID3D11Device5, (void **)&d5);
    if (SUCCEEDED(hr)) hr = ID3D11DeviceContext_QueryInterface(g_ctx, &IID_ID3D11DeviceContext4, (void **)&c4);
    if (SUCCEEDED(hr)) hr = ID3D11Device5_CreateFence(d5, 0, D3D11_FENCE_FLAG_SHARED, &IID_ID3D11Fence, (void **)&f);
    if (SUCCEEDED(hr)) hr = ID3D11Fence_CreateSharedHandle(f, NULL, GENERIC_ALL, NULL, &h);
    if (SUCCEEDED(hr)) hr = ID3D12Device_OpenSharedHandle(d12, h, &IID_ID3D12Fence, (void **)&o);
    if (SUCCEEDED(hr)) hr = ID3D11DeviceContext4_Signal(c4, f, 1);
    if (SUCCEEDED(hr)) {
        ID3D11DeviceContext_Flush(g_ctx);
        ev = CreateEventW(NULL, FALSE, FALSE, NULL);
        ID3D12Fence_SetEventOnCompletion(o, 1, ev);
        if (WaitForSingleObject(ev, 1000)) hr = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    }
    if (o) ID3D12Fence_Release(o);
    if (ev) CloseHandle(ev);
    if (h) CloseHandle(h);
    if (f) ID3D11Fence_Release(f);
    if (c4) ID3D11DeviceContext4_Release(c4);
    if (d5) ID3D11Device5_Release(d5);
    return hr;
}
static HRESULT backend_on12(ID3D12Device *d12) {   // Windows' Direct3D 11 on top of Direct3D 12: a second device, the game's stays
    PFN_D3D11ON12_CREATE_DEVICE make = (PFN_D3D11ON12_CREATE_DEVICE)(void *)GetProcAddress(backend_system(L"d3d11.dll"), "D3D11On12CreateDevice");
    D3D12_COMMAND_QUEUE_DESC qd = {0}; ID3D12CommandQueue *q = NULL; ID3D11Device *d = NULL;
    HRESULT hr = make ? ID3D12Device_CreateCommandQueue(d12, &qd, &IID_ID3D12CommandQueue, (void **)&q) : E_NOTIMPL;
    if (SUCCEEDED(hr)) hr = make((IUnknown *)d12, 0, NULL, 0, (IUnknown *const *)&q, 1, 0, &d, NULL, NULL);
    if (d) ID3D11Device_Release(d);
    if (q) ID3D12CommandQueue_Release(q);
    return hr;
}
static void backend_check(void) {
    static const struct { const char *what; DXGI_FORMAT f; } PIC[] = {{"a picture (R8G8B8A8) reaches Direct3D 12", DXGI_FORMAT_R8G8B8A8_UNORM}, {"depth (R32F) reaches Direct3D 12", DXGI_FORMAT_R32_FLOAT},
        {"motion (R16G16F) reaches Direct3D 12", DXGI_FORMAT_R16G16_FLOAT}, {"a mask (R8) reaches Direct3D 12", DXGI_FORMAT_R8_UNORM}};
    if (!g_dev || !g_ctx) return;
    HMODULE own = module_of(**(void ***)g_dev), sys = backend_system(L"d3d11.dll");
    backend_module("the game's device", own);
    backend_module("dxgi", GetModuleHandleW(L"dxgi.dll")); backend_module("Direct3D 12", GetModuleHandleW(L"d3d12.dll")); backend_module("Vulkan", GetModuleHandleW(L"vulkan-1.dll"));
    backend_module("AMD's Direct3D 11 driver (Anti-Lag 2)", GetModuleHandleW(L"amdxx64.dll")); backend_module("NVAPI (Reflex)", GetModuleHandleW(L"nvapi64.dll"));
    if (own != sys) {
        g_log("Pace: renderer: not Windows' own Direct3D 11: nothing shared is tried, Direct3D 12 can hang on opening it (docs/research.md, 0.3)");
        _snwprintf(g_backend_tip, 199, L"The game does not run on Windows' own Direct3D 11. Pace's log says on what.");
        menu_touch();
        return;
    }
    IDXGIDevice *x = NULL; IDXGIAdapter *a = NULL; ID3D12Device *d12 = NULL;
    PFN_D3D12_CREATE_DEVICE make = (PFN_D3D12_CREATE_DEVICE)(void *)GetProcAddress(backend_system(L"d3d12.dll"), "D3D12CreateDevice");
    HRESULT hr = ID3D11Device_QueryInterface(g_dev, &iid_dxgi_device, (void **)&x);
    if (SUCCEEDED(hr)) hr = IDXGIDevice_GetAdapter(x, &a);
    if (SUCCEEDED(hr)) hr = make ? make((IUnknown *)a, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&d12) : E_NOTIMPL;
    g_backend_bad = g_backend_all = 0;
    if (backend_row("a Direct3D 12 device on the game's graphics card", hr)) {
        for (size_t i = 0; i < sizeof PIC / sizeof *PIC; i++) backend_row(PIC[i].what, backend_shared(d12, PIC[i].f));
        backend_row("a fence reaches Direct3D 12", backend_fence(d12));
        backend_row("Direct3D 11 on top of Direct3D 12", backend_on12(d12));
    }
    if (d12) ID3D12Device_Release(d12);
    if (a) IDXGIAdapter_Release(a);
    if (x) IDXGIDevice_Release(x);
    _snwprintf(g_backend_tip, 199, L"%d of %d passed on Windows' own Direct3D 11. Pace's log has the list.", g_backend_all - g_backend_bad, g_backend_all);
    menu_touch();
}
