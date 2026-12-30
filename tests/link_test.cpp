/* Plays the game's side of pace_link.h with Direct3D 11 and checks what pace_helper.exe makes of it.
   Copyright (c) 2026 Venix

   link_test <scenario 1..9 | all> [width height] [options]     exit code 0: all checks passed
     vk: pace_helper_vk.exe instead, without scenario 3 (NoExcuse has no Vulkan version)
     up=<0|1> fg=<0|1>: the upscaler and the frame generation to ask for, got=, fgot=: what must run, if another; aside: the window off the screen
     7, not in all: the generated pictures themselves; for a helper built with -DPACE_TEST_GENERATED
     measure options: gen=<0..6> vsync=<0|1> limit=<us> fps=<n> burn=<threads> load=<shader loops> secs=<n> scale=<render size in %> noexcuse */
#define WIDL_EXPLICIT_AGGREGATE_RETURNS
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#include <d3d11_4.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../pace_link.h"

static int width = 1280, height = 720, failed_checks;
static int want, expect = -1, want_fg, expect_fg = -1, aside, vk;
static std::wstring folder;
static int64_t freq;

static int64_t qpc() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
static double ms_since(int64_t t) { return (double)(qpc() - t) * 1000 / freq; }

static void check(bool ok, const char *what, double value = NAN)
{
    if (std::isnan(value)) printf("  %s  %s\n", ok ? "pass" : "FAIL", what);
    else printf("  %s  %s (%.2f)\n", ok ? "pass" : "FAIL", what, value);
    fflush(stdout);
    if (!ok) failed_checks++;
}

static void need(HRESULT hr, const char *what)
{
    if (SUCCEEDED(hr)) return;
    printf("the test itself failed: %s 0x%08lx\n", what, hr);
    exit(2);
}

/* ------------------------------------------------------------------ the picture: planes and boxes, ray cast */

static const char *SHADER = R"(
cbuffer C : register(b0) {
    float4 right, up, fwd, eye;      /* w of right, up: tan of half the field of view */
    row_major float4x4 prev;
    float2 size, jitter; float near_z, far_z; int samples, load;
};
struct Out { float4 color : SV_Target0; float depth : SV_Target1; float2 motion : SV_Target2; };
float4 vs(uint i : SV_VertexID) : SV_Position { return float4(i == 2 ? 3 : -1, i == 1 ? 3 : -1, 0, 1); }

float3 paint(float2 p, float3 base, float fade) {
    float2 c = floor(p), w = p - c;
    float check = fmod(abs(c.x + c.y), 2);
    float rnd = frac(sin(dot(c, float2(12.98, 78.23))) * 43758.5);
    float lines_ = step(0.42, max(abs(w.x - .5), abs(w.y - .5)));
    float3 col = base * lerp(0.45, 1, check) * (0.7 + 0.3 * rnd);
    col = lerp(col, float3(.95, .9, .8), lines_ * .7);
    return lerp(col, base * .7, fade);
}
float3 trace(float3 d, out float t) {
    t = 1e9; float3 col = lerp(float3(.75, .82, .9), float3(.25, .45, .8), saturate(d.y * 2));
    if (d.y < 0) { float h = -eye.y / d.y; t = h; float3 p = eye.xyz + d * h; col = paint(p.xz * .5, float3(.4, .6, .3), saturate(h / 120)); }
    for (int i = 0; i < 9; i++) {
        float3 c = float3((i % 3 - 1) * 9.0, 1.5 + (i % 2), 14 + (i / 3) * 12.0), e = float3(1.5, 1.5 + (i % 2), 1.5);
        float3 a = (c - e - eye.xyz) / d, b = (c + e - eye.xyz) / d, lo = min(a, b), hi = max(a, b);
        float n = max(lo.x, max(lo.y, lo.z)), f = min(hi.x, min(hi.y, hi.z));
        if (n < f && n > 0 && n < t) {
            t = n; float3 p = eye.xyz + d * n;
            float2 q = n == lo.x ? p.zy : n == lo.y ? p.xz : p.xy;
            col = paint(q * 1.3, float3(.8, .3 + .1 * (i % 5), .2 + .1 * (i % 4)), 0);
        }
    }
    return col;
}
Out ps(float4 pos : SV_Position) {
    Out o; float3 sum = 0; float t = 0; float3 d = 0;
    for (int i = 0; i < samples * samples; i++) {
        float2 s = pos.xy + (float2(i % samples, i / samples) + .5) / samples - .5 - jitter;
        float2 n = float2(s.x / size.x * 2 - 1, 1 - s.y / size.y * 2);
        d = normalize(fwd.xyz + right.xyz * n.x * right.w + up.xyz * n.y * up.w);
        sum += trace(d, t);
    }
    o.color = float4(sum / (samples * samples), 1);
    float waste = 0; for (int k = 0; k < load; k++) waste += sin(waste + k + pos.x);
    o.color.r += waste * 1e-9;
    float2 cur = pos.xy - jitter;
    float z = min(t * dot(d, fwd.xyz), far_z);
    o.depth = saturate(far_z / (far_z - near_z) * (1 - near_z / z));
    float4 c = mul(prev, float4(d * min(t, 1e6), 1));
    o.motion = float2((c.x / c.w + 1) / 2, (1 - c.y / c.w) / 2) * size - cur;
    return o;
}
)";

struct Constants { float right[4], up[4], fwd[4], eye[4], prev[16], size[2], jitter[2], near_z, far_z; int samples, load; };
struct Pose { double x, y, z, yaw, pitch; };

/* ------------------------------------------------------------------ the game */

struct Shared { ID3D11Texture2D *t; ID3D11RenderTargetView *rtv; };

struct Game {
    ID3D11Device5 *dev;
    ID3D11DeviceContext4 *ctx;
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11Buffer *cb;
    Shared scene, depth, motion, reactive, final, up[2], truth;
    ID3D11Texture2D *staging;
    ID3D11Fence *f_scene, *f_final, *f_upscaled, *f_read;
    HANDLE ev_scene, ev_final, ev_presented;
    Link *link;
    std::wstring prefix;
    HWND parent, child;
    PROCESS_INFORMATION helper;
    uint32_t n;            /* the next frame */
    uint32_t first;
    int jitter_index, load;
    Pose last;
} static g;

static void pump()
{
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
}

static Shared texture(DXGI_FORMAT format, UINT bind, const wchar_t *suffix)
{
    Shared s = {};
    D3D11_TEXTURE2D_DESC d = {(UINT)width, (UINT)height, 1, 1, format, {1, 0}, D3D11_USAGE_DEFAULT, bind | D3D11_BIND_SHADER_RESOURCE, 0, 0};
    if (suffix) d.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
    need(g.dev->CreateTexture2D(&d, nullptr, &s.t), "CreateTexture2D");
    if (bind & D3D11_BIND_RENDER_TARGET) need(g.dev->CreateRenderTargetView(s.t, nullptr, &s.rtv), "CreateRenderTargetView");
    if (suffix) {
        IDXGIResource1 *r;
        HANDLE h;
        need(s.t->QueryInterface(IID_PPV_ARGS(&r)), "IDXGIResource1");
        need(r->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, (g.prefix + suffix).c_str(), &h), "CreateSharedHandle");
        r->Release();   /* the handle stays open: it carries the name */
    }
    return s;
}

/* A helper that dies without closing its device leaves every fence it had open at UINT64_MAX, for good: they must be new then. */
static void make_fences()
{
    static HANDLE names[4];
    ID3D11Fence **f[4] = {&g.f_scene, &g.f_final, &g.f_upscaled, &g.f_read};
    const wchar_t *suffix[4] = {LINK_F_SCENE, LINK_F_FINAL, LINK_F_UPSCALED, LINK_F_READ};
    for (int i = 0; i < 4; i++) {
        if (*f[i]) { (*f[i])->Release(); CloseHandle(names[i]); }
        need(g.dev->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(f[i])), "CreateFence");
        need((*f[i])->CreateSharedHandle(nullptr, GENERIC_ALL, (g.prefix + suffix[i]).c_str(), &names[i]), "fence CreateSharedHandle");
    }
}

static bool fences_dead() { return g.f_upscaled->GetCompletedValue() == UINT64_MAX; }

static void make_child()
{
    if (g.child) DestroyWindow(g.child);
    g.child = CreateWindowExW(0, L"link_test", L"", WS_CHILD | WS_VISIBLE, 0, 0, width, height, g.parent, nullptr, nullptr, nullptr);
    pump();
}

static void make_game()
{
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    freq = f.QuadPart;
    g.prefix = L"Local\\pace_test_" + std::to_wstring(GetCurrentProcessId());
    WNDCLASSW wc = {};
    wc.lpfnWndProc = DefWindowProcW;
    wc.lpszClassName = L"link_test";
    RegisterClassW(&wc);
    RECT r = {0, 0, width, height};
    DWORD style = width >= GetSystemMetrics(SM_CXSCREEN) ? WS_POPUP : WS_OVERLAPPEDWINDOW;
    AdjustWindowRect(&r, style, FALSE);
    g.parent = CreateWindowExW(WS_EX_NOACTIVATE, L"link_test", L"link_test", style, aside ? -8000 : 0, 0, r.right - r.left, r.bottom - r.top, nullptr, nullptr, nullptr, nullptr);
    ShowWindow(g.parent, SW_SHOWNOACTIVATE);
    make_child();

    IDXGIFactory6 *factory;
    IDXGIAdapter1 *adapter;
    need(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)), "CreateDXGIFactory2");
    need(factory->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)), "EnumAdapterByGpuPreference");
    DXGI_ADAPTER_DESC1 ad;
    adapter->GetDesc1(&ad);
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_1;
    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    need(D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &dev, nullptr, &ctx), "D3D11CreateDevice");
    need(dev->QueryInterface(IID_PPV_ARGS(&g.dev)), "ID3D11Device5");
    need(ctx->QueryInterface(IID_PPV_ARGS(&g.ctx)), "ID3D11DeviceContext4");

    ID3DBlob *v, *p, *e = nullptr;
    HRESULT hr = D3DCompile(SHADER, strlen(SHADER), nullptr, nullptr, nullptr, "ps", "ps_5_0", 0, 0, &p, &e);
    if (FAILED(hr) && e) printf("%s\n", (char *)e->GetBufferPointer());
    need(hr, "compile ps");
    need(D3DCompile(SHADER, strlen(SHADER), nullptr, nullptr, nullptr, "vs", "vs_5_0", 0, 0, &v, nullptr), "compile vs");
    need(g.dev->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &g.ps), "ps");
    need(g.dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &g.vs), "vs");
    D3D11_BUFFER_DESC bd = {(sizeof(Constants) + 15) & ~15u, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    need(g.dev->CreateBuffer(&bd, nullptr, &g.cb), "constants");

    const DXGI_FORMAT C = DXGI_FORMAT_R8G8B8A8_UNORM;
    g.final = texture(C, D3D11_BIND_RENDER_TARGET, LINK_T_FINAL);
    g.scene = texture(C, D3D11_BIND_RENDER_TARGET, LINK_T_SCENE);
    g.depth = texture(DXGI_FORMAT_R32_FLOAT, D3D11_BIND_RENDER_TARGET, LINK_T_DEPTH);
    g.motion = texture(DXGI_FORMAT_R16G16_FLOAT, D3D11_BIND_RENDER_TARGET, LINK_T_MOTION);
    g.reactive = texture(DXGI_FORMAT_R8_UNORM, D3D11_BIND_RENDER_TARGET, LINK_T_REACTIVE);
    g.up[0] = texture(C, D3D11_BIND_UNORDERED_ACCESS, LINK_T_UP0);
    g.up[1] = texture(C, D3D11_BIND_UNORDERED_ACCESS, LINK_T_UP1);
    g.truth = texture(C, D3D11_BIND_RENDER_TARGET, nullptr);
    float zero[4] = {};
    g.ctx->ClearRenderTargetView(g.reactive.rtv, zero);
    D3D11_TEXTURE2D_DESC sd = {(UINT)width, (UINT)height, 1, 1, C, {1, 0}, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0};
    need(g.dev->CreateTexture2D(&sd, nullptr, &g.staging), "staging");
    make_fences();
    g.ev_scene = CreateEventW(nullptr, FALSE, FALSE, (g.prefix + LINK_EV_SCENE).c_str());
    g.ev_final = CreateEventW(nullptr, FALSE, FALSE, (g.prefix + LINK_EV_FINAL).c_str());
    g.ev_presented = CreateEventW(nullptr, FALSE, FALSE, (g.prefix + LINK_EV_PRESENTED).c_str());
    HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Link), (g.prefix + LINK_MAP).c_str());
    g.link = (Link *)MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    Link &l = *g.link;
    l.magic = LINK_MAGIC;
    l.version = LINK_VERSION;
    l.game_pid = GetCurrentProcessId();
    l.width = width;
    l.height = height;
    l.format = C;
    l.want_upscaler = want;
    l.want_generator = want_fg;
    l.adapter_lo = ad.AdapterLuid.LowPart;
    l.adapter_hi = ad.AdapterLuid.HighPart;
}

static bool helper_alive(DWORD wait = 0) { return WaitForSingleObject(g.helper.hProcess, wait) == WAIT_TIMEOUT; }

static bool start_helper()
{
    Link &l = *g.link;
    if (g.helper.hProcess) { CloseHandle(g.helper.hProcess); CloseHandle(g.helper.hThread); }
    l.window = (uint64_t)(uintptr_t)g.child;
    l.first_frame = g.first = g.n;
    l.quit = 0;
    l.state = LINK_STARTING;
    std::wstring exe = folder + (vk ? L"pace_helper_vk.exe" : L"pace_helper.exe"), cmd = L"\"" + exe + L"\" \"" + g.prefix + L"\" \"" + folder.substr(0, folder.size() - 1) + L"\"";
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, L"C:\\", &si, &g.helper)) return false;
    int64_t t = qpc();
    while (l.state == LINK_STARTING && helper_alive() && ms_since(t) < 20000) { pump(); WaitForSingleObject(g.ev_presented, 20); }
    printf("  helper start: %.0f ms, state %u, max_generate %u\n", ms_since(t), l.state, l.max_generate);
    return l.state == LINK_READY;
}

static bool stop_helper()
{
    int64_t t = qpc();
    g.link->quit = 1;
    SetEvent(g.ev_scene);
    SetEvent(g.ev_final);
    while (helper_alive(5) && ms_since(t) < 5000) pump();
    DWORD code = 99;
    GetExitCodeProcess(g.helper.hProcess, &code);
    printf("  helper end: %.0f ms, exit code %lu\n", ms_since(t), code);
    return code == 0;
}

static double halton(int i, int b) { double f = 1, r = 0; while (i) { f /= b; r += f * (i % b); i /= b; } return r; }

static void axes(const Pose &p, double r[3], double u[3], double f[3])
{
    double cy = cos(p.yaw), sy = sin(p.yaw), cp = cos(p.pitch), sp = sin(p.pitch);
    f[0] = sy * cp; f[1] = sp; f[2] = cy * cp;
    r[0] = cy; r[1] = 0; r[2] = -sy;
    u[0] = -sy * sp; u[1] = cp; u[2] = -cy * sp;
}

static const double NEAR_Z = 0.1, FAR_Z = 1000, TAN_Y = 0.6;

/* The view-projection of one pose, relative to the eye of another. */
static void view_projection(const Pose &p, const Pose &origin, float *m)
{
    double r[3], u[3], f[3], d[3] = {origin.x - p.x, origin.y - p.y, origin.z - p.z}, a = FAR_Z / (FAR_Z - NEAR_Z);
    axes(p, r, u, f);
    double tx = TAN_Y * width / height;
    double rd = 0, ud = 0, fd = 0;
    for (int i = 0; i < 3; i++) { rd += r[i] * d[i]; ud += u[i] * d[i]; fd += f[i] * d[i]; }
    for (int i = 0; i < 3; i++) { m[i] = (float)(r[i] / tx); m[4 + i] = (float)(u[i] / TAN_Y); m[8 + i] = (float)(f[i] * a); m[12 + i] = (float)f[i]; }
    m[3] = (float)(rd / tx); m[7] = (float)(ud / TAN_Y); m[11] = (float)((fd - NEAR_Z) * a); m[15] = (float)fd;
}

static void draw(const Pose &p, const Pose &last, int w, int h, const float *jitter, int samples, int load, bool truth)
{
    Constants c = {};
    double r[3], u[3], f[3];
    axes(p, r, u, f);
    for (int i = 0; i < 3; i++) { c.right[i] = (float)r[i]; c.up[i] = (float)u[i]; c.fwd[i] = (float)f[i]; }
    c.right[3] = (float)(TAN_Y * width / height);
    c.up[3] = (float)TAN_Y;
    c.eye[0] = (float)p.x; c.eye[1] = (float)p.y; c.eye[2] = (float)p.z;
    view_projection(last, p, c.prev);
    c.size[0] = (float)w; c.size[1] = (float)h;
    c.jitter[0] = jitter[0]; c.jitter[1] = jitter[1];
    c.near_z = (float)NEAR_Z; c.far_z = (float)FAR_Z;
    c.samples = samples; c.load = load;
    g.ctx->UpdateSubresource(g.cb, 0, nullptr, &c, 0, 0);
    D3D11_VIEWPORT v = {0, 0, (float)w, (float)h, 0, 1};
    ID3D11RenderTargetView *rt[3] = {truth ? g.truth.rtv : g.scene.rtv, truth ? nullptr : g.depth.rtv, truth ? nullptr : g.motion.rtv};
    g.ctx->RSSetViewports(1, &v);
    g.ctx->OMSetRenderTargets(3, rt, nullptr);
    g.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g.ctx->VSSetShader(g.vs, nullptr, 0);
    g.ctx->PSSetShader(g.ps, nullptr, 0);
    g.ctx->PSSetConstantBuffers(0, 1, &g.cb);
    g.ctx->Draw(3, 0);
    rt[0] = rt[1] = rt[2] = nullptr;
    g.ctx->OMSetRenderTargets(3, rt, nullptr);
}

/* the interface */
static void draw_bar(ID3D11RenderTargetView *to)
{
    D3D11_RECT bar = {width / 4, height - height / 10, width * 3 / 4, height - height / 20};
    float yellow[4] = {1, .8f, .1f, 1};
    g.ctx->ClearView(to, yellow, &bar, 1);
}

static bool wait_presented(uint32_t value)
{
    int64_t t = qpc();
    while ((int32_t)(g.link->presented - value) < 0) {
        if (g.link->state != LINK_READY || !helper_alive() || ms_since(t) > 8000) {
            printf("  no progress: frame %u, presented %u, state %u, helper alive %d\n", value, g.link->presented, g.link->state, helper_alive());
            return false;
        }
        WaitForSingleObject(g.ev_presented, 100);
    }
    return true;
}

static std::atomic<int64_t> scene_time;   /* for the measurement: when scene_ready was raised */
static LinkFrame *(*spoil)(LinkFrame *);  /* for the garbage scenario */

/* One whole frame of the game. */
static bool frame(const Pose &p, int rw, int rh, uint32_t flags)
{
    uint32_t n = g.n;
    if (n > g.first && !wait_presented(n - 1)) return false;
    pump();
    LinkFrame &f = g.link->frame[n % LINK_FRAMES];
    f.flags = flags;
    f.render_w = rw;
    f.render_h = rh;
    f.input_time = qpc();
    float j[2] = {0, 0};
    if (flags & LINK_UPSCALE) {
        int phases = std::max(8, (int)(8.0 * width / rw * width / rw));
        j[0] = (float)(halton(g.jitter_index % phases + 1, 2) - .5);
        j[1] = (float)(halton(g.jitter_index % phases + 1, 3) - .5);
        g.jitter_index++;
    }
    f.jitter_x = j[0];
    f.jitter_y = j[1];
    view_projection(p, p, f.view);
    view_projection(g.last, p, f.prev_view);
    if (spoil) spoil(&f);

    if (n > g.first) g.ctx->Wait(g.f_read, n);
    if (flags & LINK_NO_SCENE) {
        float grey[4] = {.2f, .2f, .3f, 1};
        g.ctx->ClearRenderTargetView(g.final.rtv, grey);
        g.ctx->CopyResource(g.scene.t, g.final.t);
    } else draw(p, g.last, rw, rh, j, 1, g.load, false);
    if (flags & LINK_UPSCALE) {
        g.ctx->Signal(g.f_scene, (uint64_t)n + 1);
        g.ctx->Flush();
        scene_time = qpc();
        __atomic_store_n(&g.link->scene_ready, n + 1, __ATOMIC_RELEASE);
        SetEvent(g.ev_scene);
        g.ctx->Wait(g.f_upscaled, (uint64_t)n + 1);
        g.ctx->CopyResource(g.final.t, g.up[n & 1].t);
    } else if (!(flags & LINK_NO_SCENE)) g.ctx->CopyResource(g.final.t, g.scene.t);
    draw_bar(g.final.rtv);
    g.ctx->Signal(g.f_final, (uint64_t)n + 1);
    g.ctx->Flush();
    __atomic_store_n(&g.link->final_ready, n + 1, __ATOMIC_RELEASE);
    SetEvent(g.ev_final);
    g.last = p;
    g.n++;
    return true;
}

/* ------------------------------------------------------------------ pictures */

typedef std::vector<uint8_t> Picture;

static Picture read_back(ID3D11Texture2D *t)
{
    Picture p((size_t)width * height * 4);
    g.ctx->CopyResource(g.staging, t);
    D3D11_MAPPED_SUBRESOURCE m;
    need(g.ctx->Map(g.staging, 0, D3D11_MAP_READ, 0, &m), "Map");
    for (int y = 0; y < height; y++) memcpy(&p[(size_t)y * width * 4], (uint8_t *)m.pData + (size_t)y * m.RowPitch, (size_t)width * 4);
    g.ctx->Unmap(g.staging, 0);
    return p;
}

static double psnr(const Picture &a, const Picture &b, int dx = 0, int dy = 0)
{
    double sum = 0;
    size_t count = 0;
    for (int y = 4; y < height - 4; y++)
        for (int x = 4; x < width - 4; x++) {
            const uint8_t *p = &a[((size_t)y * width + x) * 4], *q = &b[((size_t)(y + dy) * width + x + dx) * 4];
            for (int c = 0; c < 3; c++) { double d = (double)p[c] - q[c]; sum += d * d; }
            count += 3;
        }
    return 10 * log10(255 * 255 / std::max(1e-9, sum / (double)count));
}

static double mean_difference(const Picture &a, const Picture &b)
{
    double sum = 0;
    for (size_t i = 0; i < a.size(); i++) if (i % 4 != 3) sum += abs(a[i] - b[i]);
    return sum / ((double)a.size() * 3 / 4);
}

static double brightness(const Picture &a)
{
    double sum = 0;
    for (size_t i = 0; i < a.size(); i++) if (i % 4 != 3) sum += a[i];
    return sum / ((double)a.size() * 3 / 4);
}

static Pose path(double t) { return {sin(t * .4) * 3, 2 + .4 * sin(t * .7), t * 1.5, .25 * sin(t * .5), -.06}; }

/* The part of the last helper. */
static std::string read_log()
{
    std::string s;
    FILE *f = _wfopen((folder + (vk ? L"pfg_helper_vk.log" : L"pfg_helper.log")).c_str(), L"rb");
    if (!f) return s;
    char b[4096];
    size_t n;
    while ((n = fread(b, 1, sizeof b, f)) > 0) s.append(b, n);
    fclose(f);
    size_t last = s.rfind("pace_helper, frame");
    return last == std::string::npos ? s : s.substr(last);
}

/* ------------------------------------------------------------------ scenarios */

static void picture_test(const char *name, int rw, int rh, double wanted)
{
    printf(" %s, %dx%d\n", name, rw, rh);
    const float none[2] = {};
    for (int i = 0; i < 120; i++) if (!frame(path(i / 60.0), rw, rh, LINK_UPSCALE)) { check(false, "frames run"); return; }
    Picture up = read_back(g.up[(g.n - 1) & 1].t);
    draw(g.last, g.last, width, height, none, 8, 0, true);
    Picture truth = read_back(g.truth.t);
    double q = psnr(up, truth), shifted = 0;
    for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) if (dx || dy) shifted = std::max(shifted, psnr(up, truth, dx, dy));
    check(brightness(up) > 40, "not black, mean brightness", brightness(up));
    check(q > wanted, "moving: PSNR against the true picture, dB", q);
    check(q > shifted + 1, "moving: not shifted, best PSNR of the eight 1-pixel shifts, dB", shifted);
    for (int i = 0; i < 100; i++) if (!frame(g.last, rw, rh, LINK_UPSCALE)) { check(false, "frames run"); return; }
    draw(g.last, g.last, width, height, none, 8, 0, true);
    truth = read_back(g.truth.t);
    double worst = 0;
    Picture before = read_back(g.up[(g.n - 1) & 1].t);
    check(psnr(before, truth) > wanted, "still: PSNR, dB", psnr(before, truth));
    for (int i = 0; i < 8; i++) {
        if (!frame(g.last, rw, rh, LINK_UPSCALE)) { check(false, "frames run"); return; }
        Picture now = read_back(g.up[(g.n - 1) & 1].t);
        worst = std::max(worst, mean_difference(before, now));
        before = now;
    }
    check(worst < 1.0, "still: mean change from frame to frame, of 255", worst);
}

/* What the test's own window shows, without looking at the rest of the desktop. */
static Picture window_picture()
{
    Picture got((size_t)width * height * 4);
    Sleep(100);
    HDC screen = GetDC(g.child), dc = CreateCompatibleDC(screen);
    BITMAPINFO bi = {};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void *bits;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    SelectObject(dc, bmp);
    PrintWindow(g.child, dc, 2 /* PW_RENDERFULLCONTENT */);
    GdiFlush();
    memcpy(&got[0], bits, got.size());
    for (size_t i = 0; i < got.size(); i += 4) std::swap(got[i], got[i + 2]);
    DeleteDC(dc);
    DeleteObject(bmp);
    ReleaseDC(g.child, screen);
    return got;
}

static void window_test()
{
    for (int i = 0; i < 10; i++) if (!frame(g.last, width, height, LINK_UPSCALE)) return;
    wait_presented(g.n);
    double q = psnr(window_picture(), read_back(g.final.t));
    check(q > 30, "the window shows FINAL, PSNR dB", q);
}

static void scenario1()
{
    printf("1: upscaling\n");
    if (!start_helper()) { check(false, "helper starts"); return; }
    check((int)g.link->upscaler == (expect < 0 ? want : expect), "the upscaler in use", g.link->upscaler);
    picture_test("native size", width, height, want ? 33 : 34);   /* XeSS in motion: 34.0, FSR 4: 36.1 */
    window_test();
    if (want) picture_test("Quality", width * 2 / 3, height * 2 / 3, 31);
    picture_test("half size", width / 2, height / 2, 31);
    if (want) picture_test("a third", width / 3, height / 3, 27);
    check(stop_helper(), "helper ends with 0");
}

/* Runs frames at about 90 a second and reports the pictures shown. */
static bool run(int count, int rw, int rh, uint32_t flags, uint32_t *shown = nullptr, double fps = 90)
{
    static double t;
    uint32_t before = g.link->shown;
    for (int i = 0; i < count; i++) {
        int64_t start = qpc();
        t += 1 / fps;
        if (!frame(flags & LINK_NO_SCENE ? g.last : path(t), rw, rh, flags)) return false;
        while (ms_since(start) < 1000 / fps - 2) Sleep(1);
    }
    if (!wait_presented(g.n)) return false;
    if (shown) *shown = g.link->shown - before;
    return true;
}

static void set(uint32_t generate, uint32_t vsync, uint32_t limit)
{
    g.link->generate = generate;
    g.link->vsync = vsync;
    g.link->limit_us = limit;
    SetEvent(g.ev_final);
}

static void scenario2()
{
    printf("2: settings\n");
    if (!start_helper()) { check(false, "helper starts"); return; }
    check((int)g.link->generator == (expect_fg < 0 ? want_fg : expect_fg), "the frame generation in use", g.link->generator);
    uint32_t shown = 0;
    bool ok = true;
    set(0, 0, 0);
    ok &= run(100, width, height, LINK_UPSCALE, &shown);
    check(ok && shown == 100, "generate 0: pictures shown for 100 frames", shown);
    set(1, 0, 0);
    ok &= run(100, width, height, LINK_UPSCALE, &shown);
    check(ok && shown >= 196 && shown <= 202, "generate 1: pictures shown for 100 frames", shown);
    ok &= run(50, width, height, 0, &shown);
    check(ok && shown >= 96 && shown <= 102, "generate 1 without upscaling: pictures shown for 50 frames", shown);
    ok &= run(30, width, height, LINK_NO_SCENE, &shown);
    check(ok && shown >= 30 && shown <= 32, "menu: pictures shown for 30 frames", shown);
    ok &= run(30, width / 2, height / 2, LINK_UPSCALE);
    ok &= run(30, width * 2 / 3, height * 2 / 3, LINK_UPSCALE);
    ok &= run(1, width, height, LINK_UPSCALE | LINK_CUT);
    g.last.yaw += .56;   /* a fast turn, 29 % of the picture: no cut */
    ok &= run(10, width, height, LINK_UPSCALE);
    g.last.yaw += 2;   /* a cut nobody announces */
    ok &= run(30, width, height, LINK_UPSCALE);
    set(1, 1, 0);
    ok &= run(60, width, height, LINK_UPSCALE, &shown);
    check(ok, "vsync on, menu, sizes and cuts: frames run");
    set(0, 0, 10000);
    int64_t t = qpc();
    ok &= run(101, width, height, LINK_UPSCALE, &shown, 1000);
    check(ok && fabs(ms_since(t) / 100 - 10) < .3, "limit 10 ms, generate 0: ms per picture", ms_since(t) / 100);
    set(1, 0, 8000);
    ok &= run(5, width, height, LINK_UPSCALE);
    t = qpc();
    ok &= run(100, width, height, LINK_UPSCALE, &shown, 1000);
    check(ok && fabs(ms_since(t) / 200 - 8) < .3, "limit 8 ms, generate 1: ms per picture", ms_since(t) / 200);
    set(0, 0, 0);
    ok &= run(50, width, height, LINK_UPSCALE, &shown);
    check(ok && shown >= 50 && shown <= 52, "generate 0 again: pictures shown for 50 frames", shown);
    if (vk) check(!g.link->latency_us, "latency: not known with Vulkan");
    else check(g.link->latency_us > 1000 && g.link->latency_us < 60000, "latency, ms", g.link->latency_us / 1000.0);
    check(g.link->upscale_gpu_us > 20 && g.link->upscale_gpu_us < 20000, "upscaler GPU time, ms", g.link->upscale_gpu_us / 1000.0);
    check(stop_helper(), "helper ends with 0");
    std::string log = read_log();
    size_t cut = log.find("camera cut");
    check(cut != std::string::npos && log.find("camera cut", cut + 1) == std::string::npos, "the unannounced cut is in the log, the fast turn is not");
    check(log.find(" 0 failures") != std::string::npos, "no failures in the log");
}

static void use_dll(bool nx, int multiplier)
{
    std::wstring dll = folder + L"amd_fidelityfx_framegeneration_dx12.dll", ini = folder + L"rdna3_mlfg.ini";
    if (!CopyFileW((dll + (nx ? L".noexcuse" : L".amd-original")).c_str(), dll.c_str(), FALSE)) { printf("copying the DLL failed: %lu\n", GetLastError()); exit(2); }
    if (nx) {
        std::wstring m = multiplier > 6 ? L"AUTO" : std::to_wstring(multiplier);
        WritePrivateProfileStringW(L"Settings", L"FrameGenMode", m.c_str(), ini.c_str());
        WritePrivateProfileStringW(L"Settings", L"FrameGenMultiplier", multiplier > 6 ? L"2" : m.c_str(), ini.c_str());
    }
}

static void scenario3()
{
    printf("3: NoExcuse\n");
    for (int m : {2, 4, 7}) {
        printf(m > 6 ? " auto\n" : " %dx\n", m);
        use_dll(true, m);
        if (!start_helper()) { check(false, "helper starts"); break; }
        check(g.link->max_generate == 6, "max_generate is 6");
        set(m - 1, 0, 0);
        uint32_t shown = 0;
        bool ok = run(400, width / 2, height / 2, LINK_UPSCALE, &shown, 60);
        check(ok && shown > (m > 6 ? 440u : 396u * m) && shown <= 402u * std::min(m, 6), "pictures shown for 400 frames", shown);
        ok = run(20, width, height, LINK_NO_SCENE) && run(60, width, height, LINK_UPSCALE, nullptr, 60);
        check(ok, "menu and back");
        printf("  latency %.1f ms\n", g.link->latency_us / 1000.0);
        check(stop_helper(), "helper ends with 0");
        check(read_log().find(" 0 failures") != std::string::npos, "no failures in the log");
    }
    use_dll(false, 0);
    WritePrivateProfileStringW(L"Settings", L"FrameGenMode", L"2", (folder + L"rdna3_mlfg.ini").c_str());
    WritePrivateProfileStringW(L"Settings", L"FrameGenMultiplier", L"2", (folder + L"rdna3_mlfg.ini").c_str());
}

static void usage(DWORD &handles, double &mb)
{
    PROCESS_MEMORY_COUNTERS_EX m = {};
    m.cb = sizeof m;
    GetProcessHandleCount(g.helper.hProcess, &handles);
    GetProcessMemoryInfo(g.helper.hProcess, (PROCESS_MEMORY_COUNTERS *)&m, sizeof m);
    mb = (double)m.PrivateUsage / 1048576;
}

static void scenario4()
{
    printf("4: restarts and growth\n");
    set(1, 0, 0);
    for (int i = 0; i < 5; i++) {
        make_child();
        if (!start_helper()) { check(false, "helper starts"); return; }
        check(run(60, width / 2, height / 2, LINK_UPSCALE), "60 frames, from frame", g.first);
        check(stop_helper(), "helper ends with 0");
        check(!fences_dead() && g.f_upscaled->GetCompletedValue() == g.n && g.f_read->GetCompletedValue() == g.n, "the fences live on");
    }
    make_child();
    if (!start_helper()) { check(false, "helper starts"); return; }
    DWORD h0, h1;
    double m0, m1;
    bool ok = run(600, width / 2, height / 2, LINK_UPSCALE, nullptr, 1000);
    usage(h0, m0);
    ok &= run(4000, width / 2, height / 2, LINK_UPSCALE, nullptr, 1000);
    usage(h1, m1);
    check(ok, "4600 frames run");
    printf("  handles %lu -> %lu, private memory %.1f -> %.1f MB\n", h0, h1, m0, m1);
    check(h1 <= h0 + 5, "handle growth over 4000 frames", (double)h1 - h0);
    check(m1 < m0 + 5, "memory growth over 4000 frames, MB", m1 - m0);
    check(stop_helper(), "helper ends with 0");
}

static bool garbage_run(const char *what, LinkFrame *(*how)(LinkFrame *))
{
    spoil = how;
    bool ok = run(40, width / 2, height / 2, LINK_UPSCALE);
    spoil = nullptr;
    ok &= run(20, width / 2, height / 2, LINK_UPSCALE);
    check(ok && helper_alive(), what);
    return ok;
}

static void garbage_start(const char *what, uint32_t &field, uint32_t value)
{
    uint32_t old = field;
    field = value;
    bool ready = start_helper();
    DWORD code = 0;
    WaitForSingleObject(g.helper.hProcess, 3000);
    GetExitCodeProcess(g.helper.hProcess, &code);
    check(!ready && g.link->state == LINK_FAILED && code == 1, what);
    field = old;
}

static void scenario5()
{
    printf("5: deaths and garbage\n");
    set(1, 0, 0);
    make_child();
    if (!start_helper()) { check(false, "helper starts"); return; }
    run(60, width / 2, height / 2, LINK_UPSCALE);
    TerminateProcess(g.helper.hProcess, 7);
    WaitForSingleObject(g.helper.hProcess, 2000);
    Sleep(100);
    printf("  fences after the kill: %s\n", fences_dead() ? "dead (UINT64_MAX)" : "alive");
    if (fences_dead()) check(!start_helper() && g.link->state == LINK_FAILED, "a new helper refuses dead fences");
    make_fences();
    make_child();
    check(start_helper() && run(60, width / 2, height / 2, LINK_UPSCALE), "a new helper after the old one was killed");

    garbage_run("NaN matrices", [](LinkFrame *f) { for (int i = 0; i < 16; i += 3) f->view[i] = NAN; f->jitter_x = INFINITY; return f; });
    garbage_run("NaN last camera", [](LinkFrame *f) { f->prev_view[5] = NAN; return f; });
    garbage_run("zero matrices", [](LinkFrame *f) { memset(f->view, 0, sizeof f->view); return f; });
    garbage_run("huge render size", [](LinkFrame *f) { f->render_w = 0x40000000; return f; });
    garbage_run("no render size", [](LinkFrame *f) { f->render_w = f->render_h = 0; return f; });
    garbage_run("random numbers everywhere", [](LinkFrame *f) {
        uint32_t *p = (uint32_t *)f, keep = f->flags;
        for (size_t i = 0; i < sizeof *f / 4; i++) p[i] = (uint32_t)rand() << 17 ^ (uint32_t)rand();
        f->flags = keep;
        return f;
    });
    set(77, 5, 0xffffffff);
    check(run(30, width / 2, height / 2, LINK_UPSCALE), "senseless settings");
    set(1, 0, 0);
    uint32_t real = g.link->scene_ready;
    g.link->scene_ready = real - 1000;
    SetEvent(g.ev_scene);
    Sleep(50);
    g.link->scene_ready = real;
    check(run(30, width / 2, height / 2, LINK_UPSCALE), "a frame count that went back");

    /* a crash inside the helper: a thread that starts at address 16 */
    HANDLE t = CreateRemoteThread(g.helper.hProcess, nullptr, 0, (LPTHREAD_START_ROUTINE)(uintptr_t)16, nullptr, 0, nullptr);
    check(t && WaitForSingleObject(g.helper.hProcess, 2000) == WAIT_OBJECT_0 && g.link->state == LINK_FAILED, "a crash ends the helper with LINK_FAILED");
    check(read_log().find("CRASH: 0xc0000005") != std::string::npos, "the crash is in the log");

    Sleep(100);
    printf("  fences after the crash: %s\n", fences_dead() ? "dead (UINT64_MAX)" : "alive");
    make_fences();
    make_child();
    garbage_start("wrong magic", g.link->magic, 0x12345678);
    garbage_start("wrong version", g.link->version, 99);
    garbage_start("wrong size", g.link->width, 0xffffffff);
    garbage_start("wrong format", g.link->format, 3);
    garbage_start("wrong adapter", g.link->adapter_lo, 0x7fffffff);
    garbage_start("no such game process", g.link->game_pid, 0xfffffff0);
    Sleep(100);
    printf("  fences after failed starts: %s\n", fences_dead() ? "dead (UINT64_MAX)" : "alive");
    make_fences();

    /* the game killed: this program again, as a game of its own */
    wchar_t self[1024];
    GetModuleFileNameW(nullptr, self, 1024);
    std::wstring cmd = L"\"" + std::wstring(self) + L"\" victim" + (vk ? L" vk" : L"");
    SECURITY_ATTRIBUTES sa = {sizeof sa, nullptr, TRUE};
    HANDLE rd, wr;
    CreatePipe(&rd, &wr, &sa, 0);
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(self, &cmd[0], nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) { check(false, "start the victim"); return; }
    CloseHandle(wr);
    DWORD pid = 0;
    std::string text;
    char ch;
    DWORD got;
    while (ReadFile(rd, &ch, 1, &got, nullptr) && got) {
        text += ch;
        if (ch != '\n') continue;
        size_t at = text.find("helper pid ");
        if (at != std::string::npos) { pid = strtoul(text.c_str() + at + 11, nullptr, 10); break; }
    }
    HANDLE h = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;
    Sleep(500);
    bool running = h && WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    TerminateProcess(pi.hProcess, 1);
    int64_t since = qpc();
    bool gone = h && WaitForSingleObject(h, 5000) == WAIT_OBJECT_0;
    check(running && gone && ms_since(since) < 2000, "the game killed: ms until the helper is gone", ms_since(since));
}

static int victim()
{
    make_game();
    set(1, 0, 0);
    if (!start_helper()) return 1;
    run(60, width / 2, height / 2, LINK_UPSCALE);
    printf("helper pid %lu\n", g.helper.dwProcessId);
    fflush(stdout);
    for (;;) if (!run(10, width / 2, height / 2, LINK_UPSCALE)) return 1;
}

/* ------------------------------------------------------------------ the measurement */

static std::atomic<bool> measuring;
static std::vector<double> waits;

static DWORD WINAPI measure_thread(void *)
{
    HANDLE e = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    uint64_t v = g.f_upscaled->GetCompletedValue();
    while (measuring) {
        g.f_upscaled->SetEventOnCompletion(++v, e);
        if (WaitForSingleObject(e, 1000) == WAIT_OBJECT_0 && scene_time) waits.push_back(ms_since(scene_time));
    }
    return 0;
}

static DWORD WINAPI burn_thread(void *)
{
    volatile double x = 1;
    while (measuring) for (int i = 0; i < 10000; i++) x = x * 1.0000001 + .1;
    return 0;
}

static double cpu_ms(HANDLE process)
{
    FILETIME a, b, k, u;
    GetProcessTimes(process, &a, &b, &k, &u);
    return (double)(((uint64_t)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((uint64_t)u.dwHighDateTime << 32 | u.dwLowDateTime)) / 1e4;
}

struct Options { int gen = 1, vsync = 0, limit = 0, burn = 12, load = 0, secs = 20, scale = 67; double fps = 70; bool nx = false; };

static void scenario6(const Options &o)
{
    printf("6: %dx%d at %d %%, %s, generate %d, vsync %d, limit %d us, game at %.0f fps, %d burning threads, load %d\n", width, height, o.scale,
           o.nx ? "NoExcuse" : "AMD", o.gen, o.vsync, o.limit, o.fps, o.burn, o.load);
    if (o.nx) use_dll(true, o.gen + 1);
    g.load = o.load;
    make_child();
    set(o.gen, o.vsync, o.limit);
    if (!start_helper()) { check(false, "helper starts"); if (o.nx) use_dll(false, 0); return; }
    int rw = width * o.scale / 100 & ~1, rh = height * o.scale / 100 & ~1;
    Pose still = path(1);
    g.last = still;
    bool ok = true;
    for (int i = 0; i < 100 && ok; i++) ok = frame(still, rw, rh, LINK_UPSCALE);
    wait_presented(g.n);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    measuring = true;
    waits.clear();
    waits.reserve(100000);
    std::vector<HANDLE> threads;
    threads.push_back(CreateThread(nullptr, 0, measure_thread, nullptr, 0, nullptr));
    SetThreadPriority(threads[0], THREAD_PRIORITY_TIME_CRITICAL);
    for (int i = 0; i < o.burn; i++) threads.push_back(CreateThread(nullptr, 0, burn_thread, nullptr, 0, nullptr));
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    uint32_t shown = g.link->shown, frames = g.n;
    double cpu = cpu_ms(g.helper.hProcess), latency = 0;
    int samples = 0;
    int64_t start = qpc(), next = start;
    while (ok && ms_since(start) < o.secs * 1000) {
        ok = frame(still, rw, rh, LINK_UPSCALE);
        next = std::max(next + (int64_t)((double)freq / o.fps), qpc() - freq / 100);
        int64_t left = next - qpc();
        if (left > 0) {
            LARGE_INTEGER due;
            due.QuadPart = -left;
            SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
            WaitForSingleObject(timer, 100);
        }
        if (g.link->latency_us) { latency += g.link->latency_us / 1000.0; samples++; }
    }
    double secs = ms_since(start) / 1000;
    cpu = cpu_ms(g.helper.hProcess) - cpu;
    shown = g.link->shown - shown;
    frames = g.n - frames;
    measuring = false;
    WaitForMultipleObjects((DWORD)threads.size(), threads.data(), TRUE, 3000);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    check(ok && !waits.empty(), "frames run");
    if (ok && !waits.empty()) {
        std::sort(waits.begin(), waits.end());
        double sum = 0;
        for (double w : waits) sum += w;
        printf("  scene_ready to F_UPSCALED: average %.2f ms, median %.2f, 99th percentile %.2f, worst %.2f\n", sum / (double)waits.size(), waits[waits.size() / 2],
               waits[waits.size() * 99 / 100], waits.back());
        printf("  %.1f real frames/s, %.1f pictures/s, latency %.1f ms, upscaler GPU %.2f ms, helper CPU %.2f ms per frame = %.1f %% of a core\n",
               frames / secs, shown / secs, samples ? latency / samples : 0, g.link->upscale_gpu_us / 1000.0, cpu / frames, cpu / secs / 10);
    }
    check(stop_helper(), "helper ends with 0");
    if (o.nx) use_dll(false, 0);
}

/* The window holds the picture generated between the last two frames: it must be the one from halfway between them. */
static void scenario7()
{
    printf("7: generated pictures\n");
    set(1, 0, 0);
    if (!start_helper()) { check(false, "helper starts"); return; }
    const float none[2] = {};
    for (double fps : {60., 30.}) {
        int i = 0;
        for (; i < 90; i++) {
            if (!frame(path(i / fps), width * 2 / 3, height * 2 / 3, LINK_UPSCALE)) { check(false, "frames run"); return; }
            Sleep(12);
        }
        wait_presented(g.n);
        Picture shown = window_picture();
        double q[3];
        for (int k = 0; k < 3; k++) {      /* the frame before, halfway, the last one */
            Pose p = path((i - 2 + k * .5) / fps);
            draw(p, p, width, height, none, 8, 0, true);
            draw_bar(g.truth.rtv);
            q[k] = psnr(shown, read_back(g.truth.t));
        }
        printf(" camera path at %.0f frames a second: PSNR against the frame before %.1f, halfway %.1f, the last one %.1f dB\n", fps, q[0], q[1], q[2]);
        check(q[1] > (want_fg ? 33 : 32), "the picture halfway, PSNR dB", q[1]);   /* XeSS 33.6 and 34.2, with the motion reversed 32.3 and 32.7; AMD 32.8 and 33.5, reversed 30.5 and 30.1 */
        check(q[1] > std::max(q[0], q[2]) + 2, "nearer to halfway than to either frame, by dB", q[1] - std::max(q[0], q[2]));
        size_t at = ((size_t)(height - height * 3 / 40) * width + width / 2) * 4;
        check(abs(shown[at] - 255) < 12 && abs(shown[at + 1] - 204) < 12 && abs(shown[at + 2] - 26) < 12, "the interface's bar is there, red", shown[at]);
    }
    check(stop_helper(), "helper ends with 0");
}

/* V-Sync and frame generation switched while the game runs: with Vulkan every change of V-Sync is another swapchain. */
static void scenario8(const char *steps)
{
    printf("8: V-Sync switched, %s\n", steps);
    if (!start_helper()) { check(false, "helper starts"); return; }
    for (const char *c = steps; *c; c++) {   /* each: 0 neither, 1 generation, 2 V-Sync, 3 both */
        int k = *c - '0';
        uint32_t shown = 0;
        set(k & 1, k >> 1, 0);
        bool ok = run(10, width, height, LINK_UPSCALE) && run(40, width, height, LINK_UPSCALE, &shown);
        char what[80];
        snprintf(what, sizeof what, "generate %d, V-Sync %d: pictures shown for 40 frames", k & 1, k >> 1);
        check(ok && shown >= (k & 1 ? 76u : 38u) && shown <= (k & 1 ? 82u : 42u), what, shown);
        if (!ok) return;
    }
    check(stop_helper(), "helper ends with 0");
    check(read_log().find(" 0 failures") != std::string::npos, "no failures in the log");
}

/* Other programs' windows come and go while pictures are generated. AMD's swapchain for Vulkan stopped for good here. */
static HANDLE another_game()
{
    wchar_t self[1024];
    GetModuleFileNameW(nullptr, self, 1024);
    std::wstring cmd = L"\"" + std::wstring(self) + L"\" passer" + (vk ? L" vk" : L"");
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;     /* none: what it says is not of interest */
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(self, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return nullptr;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

static int passer()
{
    make_game();
    if (!start_helper()) return 1;
    set(1, 0, 0);
    return run(50, width, height, LINK_UPSCALE) && stop_helper() ? 0 : 1;
}

static void scenario9()
{
    printf("9: other windows come and go\n");
    if (!start_helper()) { check(false, "helper starts"); return; }
    set(1, 0, 0);
    bool ok = true, others = true;
    for (int i = 0; i < 8 && ok; i++) {
        HANDLE other = another_game();
        while (ok && WaitForSingleObject(other, 0) == WAIT_TIMEOUT) ok = run(20, width / 2, height / 2, LINK_UPSCALE, nullptr, 1000);
        DWORD code = 1;
        GetExitCodeProcess(other, &code);
        others &= !ok || !code;
        CloseHandle(other);
    }
    check(ok, "frames run, up to frame", g.n);
    check(others, "the others' frames too");
    check(stop_helper(), "helper ends with 0");
}

int main(int argc, char **argv)
{
    wchar_t path_[1024];
    GetModuleFileNameW(nullptr, path_, 1024);
    folder = path_;
    folder.resize(folder.rfind(L'\\') + 1);
    std::string what = argc > 1 ? argv[1] : "all";
    Options o;
    int numbers = 0;
    for (int i = 2; i < argc; i++) {
        char *eq = strchr(argv[i], '=');
        double v = eq ? atof(eq + 1) : 0;
        std::string k(argv[i], eq ? eq - argv[i] : strlen(argv[i]));
        if (k == "gen") o.gen = (int)v; else if (k == "vsync") o.vsync = (int)v; else if (k == "limit") o.limit = (int)v;
        else if (k == "burn") o.burn = (int)v; else if (k == "load") o.load = (int)v; else if (k == "secs") o.secs = (int)v;
        else if (k == "scale") o.scale = (int)v; else if (k == "fps") o.fps = v; else if (k == "noexcuse") o.nx = true;
        else if (k == "up") want = (int)v; else if (k == "got") expect = (int)v; else if (k == "aside") aside = 1; else if (k == "vk") vk = 1;
        else if (k == "fg") want_fg = (int)v; else if (k == "fgot") expect_fg = (int)v;
        else if (atoi(argv[i]) > 0) (numbers++ ? height : width) = atoi(argv[i]);
        else { printf("unknown option %s\n", argv[i]); return 2; }
    }
    if (what == "victim") return victim();
    if (what == "passer") return passer();
    make_game();
    if (what == "1" || what == "all") scenario1();
    if (what == "2" || what == "all") scenario2();
    if (what == "3" || (what == "all" && !vk)) scenario3();
    if (what == "4" || what == "all") scenario4();
    if (what == "5" || what == "all") scenario5();
    if (what == "6" || what == "all") scenario6(o);
    if (what == "7") scenario7();
    if (what == "8" || what == "all") scenario8("0202313120312");
    if (what == "9" || what == "all") scenario9();
    if (what[0] == '8' && what[1] == ':') scenario8(what.c_str() + 2);
    printf(failed_checks ? "%d checks FAILED\n" : "all checks passed\n", failed_checks);
    return failed_checks ? 1 : 0;
}
