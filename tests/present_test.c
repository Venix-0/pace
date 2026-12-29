// Phase 0 of Pace-DXR (0.2, 0.4): what putting the frame on the screen costs, by each way there is. Copyright (c) 2026 Venix.
//   present_test.exe            Windows' own Direct3D 11 and its flip swapchain (what a Direct3D 11 game does at best)
//   present_test.exe 12         Windows' own Direct3D 11, each frame through a shared picture into a Direct3D 12 swapchain of this process
//   built with -include tests/spike_device.h -DSPIKE_ON12: on12, the frame is a wrapped buffer of the Direct3D 12 swapchain
//   built with the same and -DSPIKE_DXVK: DXVK and its swapchain
// The same frame each time: 1500 draws with a constant buffer each and an upscale-sized fill. No game: only the costs of the ways compare.
#ifndef COBJMACROS
#define COBJMACROS
#endif
#define WIDL_EXPLICIT_AGGREGATE_RETURNS
#include <windows.h>
#include <d3d11_4.h>
#include <d3d11on12.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <stdio.h>
#include <stdlib.h>
#define OK(x) do { HRESULT h_ = (x); if (FAILED(h_)) { printf("FAILED: %s -> %08lx\n", #x, (unsigned long)h_); exit(1); } } while (0)
enum { DRAWS = 1500, N = 3 };
static UINT w = 3440, h = 1440;
static double ms(void) { LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f); return t.QuadPart * 1000. / f.QuadPart; }
static ID3D11Device *dev; static ID3D11DeviceContext *ctx; static HWND win;
static ID3D11RenderTargetView *rt; static ID3D11VertexShader *vs; static ID3D11PixelShader *ps, *heavy; static ID3D11Buffer *cb;
static const char HL[] = "cbuffer C : register(b0) { float4 a; };\n"
    "float4 vs(uint i : SV_VertexID) : SV_Position { return float4(a.xy + float2(i & 1, i >> 1) * a.zw, .5, 1); }\n"
    "float4 ps() : SV_Target { return a.xyxy * .5 + .5; }\n"
    "float4 heavy(float4 p : SV_Position) : SV_Target { float s = 0; [loop] for (int i = 0; i < 60; i++) s += sin(p.x * .01 + i) * cos(p.y * .01 + s); return s * .01 + .5; }\n";
static void *code(const char *e, const char *t, SIZE_T *n) { ID3DBlob *b, *er = NULL; if (FAILED(D3DCompile(HL, sizeof HL - 1, "p", NULL, NULL, e, t, 0, 0, &b, &er))) { puts("shader"); exit(1); } *n = ID3D10Blob_GetBufferSize(b); return ID3D10Blob_GetBufferPointer(b); }
static void draw(int f) {
    D3D11_VIEWPORT v = {0, 0, (float)w, (float)h, 0, 1};
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rt, NULL); ID3D11DeviceContext_RSSetViewports(ctx, 1, &v);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &cb); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &cb);
    for (int i = 0; i < DRAWS; i++) {
        D3D11_MAPPED_SUBRESOURCE m; OK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m));
        float *a = m.pData; if (!i) { a[0] = a[1] = -1; a[2] = a[3] = 2; } else { a[0] = (float)((i * 37 + f) % 200) / 100 - 1; a[1] = (float)(i * 53 % 200) / 100 - 1; a[2] = a[3] = .02f; }
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)cb, 0);
        ID3D11DeviceContext_PSSetShader(ctx, i ? ps : heavy, NULL, 0); ID3D11DeviceContext_Draw(ctx, 4, 0);
    }
}
static LRESULT CALLBACK proc(HWND a, UINT m, WPARAM b, LPARAM c) { return DefWindowProcW(a, m, b, c); }
static int by(const void *a, const void *b) { double x = *(double *)a, y = *(double *)b; return (x > y) - (x < y); }
// ---- a Direct3D 12 swapchain in this process
static IDXGISwapChain3 *sc; static ID3D12Device *d12; static ID3D12CommandQueue *q12; static ID3D12CommandAllocator *al[N]; static ID3D12GraphicsCommandList *cl; static ID3D12Fence *fe; static UINT64 at, did[N];
static ID3D12Resource *bb12[N], *share12; static ID3D11Fence *fe11; static ID3D12Fence *sig12; static ID3D11DeviceContext4 *c4; static ID3D11Texture2D *share11; static HANDLE ev;
static ID3D11On12Device *on12; static ID3D11Resource *wrap[N]; static ID3D11RenderTargetView *wrt[N];
static void idle12(void) { ID3D12CommandQueue_Signal(q12, fe, ++at); ID3D12Fence_SetEventOnCompletion(fe, at, ev); WaitForSingleObject(ev, 2000); }
static void buffers12(void) {
    for (int i = 0; i < N; i++) {
        OK(IDXGISwapChain3_GetBuffer(sc, (UINT)i, &IID_ID3D12Resource, (void **)&bb12[i]));
        if (!on12) continue;
        D3D11_RESOURCE_FLAGS f = {D3D11_BIND_RENDER_TARGET, 0, 0, 0};
        OK(ID3D11On12Device_CreateWrappedResource(on12, (IUnknown *)bb12[i], &f, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT, &IID_ID3D11Resource, (void **)&wrap[i]));
        OK(ID3D11Device_CreateRenderTargetView(dev, wrap[i], NULL, &wrt[i]));
    }
}
static void drop12(void) { for (int i = 0; i < N; i++) { if (wrt[i]) ID3D11RenderTargetView_Release(wrt[i]); if (wrap[i]) ID3D11Resource_Release(wrap[i]); wrt[i] = NULL; wrap[i] = NULL; ID3D12Resource_Release(bb12[i]); } }
static void barrier(ID3D12Resource *r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b) { D3D12_RESOURCE_BARRIER x = {.Transition = {r, 0, a, b}}; ID3D12GraphicsCommandList_ResourceBarrier(cl, 1, &x); }
int main(int argc, char **argv) {
    int by12 = argc > 1 && !strcmp(argv[1], "12"), hidden = argc > 1 && !strcmp(argv[argc - 1], "hidden"), chain12 = by12;
    setvbuf(stdout, NULL, _IONBF, 0); SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc = {.lpfnWndProc = proc, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"present_test"}; RegisterClassW(&wc);
    win = CreateWindowExW(hidden ? WS_EX_TOOLWINDOW : 0, wc.lpszClassName, L"present_test", WS_POPUP | (hidden ? 0 : WS_VISIBLE), 0, 0, (int)w, (int)h, NULL, NULL, wc.hInstance, NULL);
    OK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx));
#ifdef SPIKE_ON12
    OK(ID3D11Device_QueryInterface(dev, &IID_ID3D11On12Device, (void **)&on12)); d12 = spike_12; q12 = spike_queue; chain12 = 1;
#endif
    ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    IDXGIDevice1 *xd; IDXGIAdapter *ad; IDXGIFactory2 *fa; OK(ID3D11Device_QueryInterface(dev, &IID_IDXGIDevice1, (void **)&xd)); OK(IDXGIDevice1_GetAdapter(xd, &ad)); OK(IDXGIAdapter_GetParent(ad, &IID_IDXGIFactory2, (void **)&fa));
    if (by12) { OK(D3D12CreateDevice((IUnknown *)ad, D3D_FEATURE_LEVEL_12_0, &IID_ID3D12Device, (void **)&d12)); D3D12_COMMAND_QUEUE_DESC qd = {0}; OK(ID3D12Device_CreateCommandQueue(d12, &qd, &IID_ID3D12CommandQueue, (void **)&q12)); }
    DXGI_SWAP_CHAIN_DESC1 sd = {.Width = w, .Height = h, .Format = DXGI_FORMAT_R8G8B8A8_UNORM, .SampleDesc = {1, 0}, .BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT, .BufferCount = N, .SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD, .Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING};
    IDXGISwapChain1 *s1; OK(IDXGIFactory2_CreateSwapChainForHwnd(fa, chain12 ? (IUnknown *)q12 : (IUnknown *)dev, win, &sd, NULL, NULL, &s1)); OK(IDXGISwapChain1_QueryInterface(s1, &IID_IDXGISwapChain3, (void **)&sc));
    SIZE_T n; void *p = code("vs", "vs_5_0", &n); OK(ID3D11Device_CreateVertexShader(dev, p, n, NULL, &vs)); p = code("ps", "ps_5_0", &n); OK(ID3D11Device_CreatePixelShader(dev, p, n, NULL, &ps)); p = code("heavy", "ps_5_0", &n); OK(ID3D11Device_CreatePixelShader(dev, p, n, NULL, &heavy));
    D3D11_BUFFER_DESC bd = {16, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0}; OK(ID3D11Device_CreateBuffer(dev, &bd, NULL, &cb));
    if (chain12) {
        OK(ID3D12Device_CreateFence(d12, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fe));
        for (int i = 0; i < N; i++) OK(ID3D12Device_CreateCommandAllocator(d12, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&al[i]));
        OK(ID3D12Device_CreateCommandList(d12, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, al[0], NULL, &IID_ID3D12GraphicsCommandList, (void **)&cl)); ID3D12GraphicsCommandList_Close(cl);
        buffers12();
    }
    if (by12) {
        ID3D11Device5 *d5; HANDLE a, b; IDXGIResource1 *r; OK(ID3D11Device_QueryInterface(dev, &IID_ID3D11Device5, (void **)&d5)); OK(ID3D11DeviceContext_QueryInterface(ctx, &IID_ID3D11DeviceContext4, (void **)&c4));
        D3D11_TEXTURE2D_DESC td = {w, h, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE};
        OK(ID3D11Device_CreateTexture2D(dev, &td, NULL, &share11)); OK(ID3D11Texture2D_QueryInterface(share11, &IID_IDXGIResource1, (void **)&r)); OK(IDXGIResource1_CreateSharedHandle(r, NULL, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, NULL, &a)); OK(ID3D12Device_OpenSharedHandle(d12, a, &IID_ID3D12Resource, (void **)&share12));
        OK(ID3D11Device5_CreateFence(d5, 0, D3D11_FENCE_FLAG_SHARED, &IID_ID3D11Fence, (void **)&fe11)); OK(ID3D11Fence_CreateSharedHandle(fe11, NULL, GENERIC_ALL, NULL, &b)); OK(ID3D12Device_OpenSharedHandle(d12, b, &IID_ID3D12Fence, (void **)&sig12));
        OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)share11, NULL, &rt));
    }
    static double all[600], pres[600]; int k = 0; double last = 0, slowest = 0;
    for (int f = 0; f < 700; f++) {
        MSG m; while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        if (f == 350) {   // another size, as the game does it
            double t = ms(); if (!by12) {
                if (rt && !chain12) { ID3D11RenderTargetView_Release(rt); rt = NULL; }
                ID3D11DeviceContext_ClearState(ctx); ID3D11DeviceContext_Flush(ctx);
                if (chain12) { idle12(); drop12(); ID3D11DeviceContext_Flush(ctx); idle12(); }
                w = 2560; HRESULT hr = IDXGISwapChain3_ResizeBuffers(sc, 0, w, h, DXGI_FORMAT_UNKNOWN, sd.Flags); printf("another size: 0x%08lx in %.1f ms\n", (unsigned long)hr, ms() - t); if (FAILED(hr)) return 1;
                if (chain12) buffers12();
            }
            last = 0;
        }
        double t0 = ms(); UINT i = chain12 ? IDXGISwapChain3_GetCurrentBackBufferIndex(sc) : 0;
        if (chain12) { if (ID3D12Fence_GetCompletedValue(fe) < did[i]) { ID3D12Fence_SetEventOnCompletion(fe, did[i], ev); WaitForSingleObject(ev, 2000); } }
        if (on12) { ID3D11On12Device_AcquireWrappedResources(on12, &wrap[i], 1); rt = wrt[i]; }
        else if (!chain12 && !rt) { ID3D11Texture2D *b; OK(IDXGISwapChain3_GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&b)); OK(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)b, NULL, &rt)); ID3D11Texture2D_Release(b); }
        draw(f);
        double t1 = ms();
        if (on12) { ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, NULL, NULL); ID3D11On12Device_ReleaseWrappedResources(on12, &wrap[i], 1); ID3D11DeviceContext_Flush(ctx); }
        else if (by12) {
            ID3D11DeviceContext4_Signal(c4, fe11, (UINT64)f + 1); ID3D11DeviceContext_Flush(ctx); ID3D12CommandQueue_Wait(q12, sig12, (UINT64)f + 1);
            ID3D12CommandAllocator_Reset(al[i]); ID3D12GraphicsCommandList_Reset(cl, al[i], NULL); barrier(bb12[i], D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_DEST);
            ID3D12GraphicsCommandList_CopyResource(cl, bb12[i], share12); barrier(bb12[i], D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PRESENT); ID3D12GraphicsCommandList_Close(cl);
            ID3D12CommandQueue_ExecuteCommandLists(q12, 1, (ID3D12CommandList *const *)&cl);
        }
        OK(IDXGISwapChain3_Present(sc, 0, DXGI_PRESENT_ALLOW_TEARING));
        if (chain12) { ID3D12CommandQueue_Signal(q12, fe, ++at); did[i] = at; }
        double t2 = ms();
        if (f >= 50 && last && k < 600) { all[k] = t2 - last; pres[k++] = t1 - t0; if (t2 - t1 > slowest) slowest = t2 - t1; }
        last = t2;
    }
    double s = 0, r = 0; for (int i = 0; i < k; i++) { s += all[i]; r += pres[i]; }
    qsort(all, (size_t)k, sizeof *all, by); qsort(pres, (size_t)k, sizeof *pres, by);
    printf("%s%s: frame %.2f ms (middle %.2f, 99 of 100 under %.2f), %d draws %.2f ms of the thread (middle %.2f), slowest present %.2f ms\n", on12 ? "On12" : by12 ? "own 11, 12 swapchain" :
#ifdef SPIKE_DXVK
           "DXVK"
#else
           "own 11"
#endif
           , hidden ? ", hidden window" : "", s / k, all[k / 2], all[k * 99 / 100], DRAWS, r / k, pres[k / 2], slowest);
    HMODULE a = GetModuleHandleW(L"amdxx64.dll"), b = GetModuleHandleW(L"nvapi64.dll"); printf("in the process: AMD's Direct3D 11 driver %s, NVAPI %s\n", a ? "yes" : "no", b ? "yes" : "no");
    return 0;
}
