/* pace_helper.exe: upscales the game's frames, adds generated ones and presents them. The contract is pace_link.h.
   Copyright (c) 2026 Venix */
#define WIDL_EXPLICIT_AGGREGATE_RETURNS   /* mingw's D3D12 header: return structs the way MSVC's ABI does */
#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _WINDOWS
#include <windows.h>
#include <shellapi.h>
#include <psapi.h>
#include <x86intrin.h>
#include <cpuid.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <string>
#ifdef PACE_VULKAN                         /* pace_helper_vk.exe: the same helper, but Vulkan makes and presents the pictures */
#include <initializer_list>
#include <vector>
#define VK_USE_PLATFORM_WIN32_KHR
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include "api/include/vk/ffx_api_vk.h"
#include "framegeneration/include/vk/ffx_api_framegeneration_vk.h"
#else
#include "api/include/dx12/ffx_api_dx12.h"
#include "framegeneration/include/dx12/ffx_api_framegeneration_dx12.h"
#endif
#include "api/include/ffx_api_loader.h"
#include "upscalers/include/ffx_upscale.h"
#include "framegeneration/include/ffx_framegeneration.h"
#include "../pace_link.h"

static const uint32_t SLOTS = 3;           /* command allocators per thread; the game is at most one frame ahead */
static const int MAX_CUT_LINES = 20;
#ifdef PACE_VULKAN                         /* files of its own, so that a helper that takes over does not write over what went wrong */
static const wchar_t LOG_NAME[] = L"\\pfg_helper_vk.log";
#define AMD_LOADER "amd_fidelityfx_loader_vk.dll"
#else
#define LOG_NAME L"\\pfg_helper.log"
#define AMD_LOADER "amd_fidelityfx_loader_dx12.dll"
#endif
static const int64_t TICK_MS = 500, HANG_TICKS = 10, LOG_TICKS = 60;

/* ------------------------------------------------------------------ shared state */

static Link *link_;
static HANDLE log_file = INVALID_HANDLE_VALUE, game, stop_event, ev_scene, ev_final, ev_presented;
static ID3D12Device *device;
static IDXGIAdapter3 *card;                /* may be missing */
static ID3D12Fence *f_scene, *f_final, *f_upscaled, *f_read;
static ID3D12Resource *t_final, *t_scene, *t_depth, *t_motion, *t_reactive, *t_up[2];
#ifndef PACE_VULKAN
static ID3D12Resource *t_hudless[2];
#endif
static FfxApiResource r_scene, r_depth, r_motion, r_reactive, r_up[2], r_hudless[2];
#ifdef PACE_VULKAN
static VkSwapchainKHR chain;
#else
static IDXGISwapChain4 *swapchain;
static ID3D12Resource *back[2];
#endif
static ffxFunctions ffx;
static ffxContext upscaler, generator, fg_swapchain;
static uint32_t out_w, out_h, max_w, max_h, max_generate, first_frame, shown_before;   /* shown_before: by earlier helpers */
#ifndef PACE_VULKAN
static bool noexcuse;
#endif
static int64_t qpc_freq;

struct Slot {
#ifdef PACE_VULKAN
    VkCommandBuffer list;
    VkSemaphore got;                       /* the swapchain's picture may be drawn into */
    bool timed;                            /* its timestamps were written */
#else
    ID3D12CommandAllocator *allocator;
#endif
    uint64_t value;                        /* the fence value that frees it */
};
struct Worker {                            /* one frame thread and its queue */
#ifdef PACE_VULKAN
    VkQueue queue;
    VkCommandPool pool;
    VkCommandBuffer list;                  /* the current slot's */
#else
    ID3D12CommandQueue *queue;
    ID3D12GraphicsCommandList *list;
#endif
    Slot slot[SLOTS];
    HANDLE fence_event, thread;
    std::atomic<uint32_t> begun;           /* frame + 1 it works on */
    /* written by its thread alone, read by the main thread for the log */
    std::atomic<uint64_t> frames, resets, failures;
} static up, pr;                           /* upscaling, presenting */

#ifdef PACE_VULKAN
static uint64_t up_times[2 * SLOTS];
#else
static ID3D12QueryHeap *up_queries;
static ID3D12Resource *up_readback;
static uint64_t *up_times;                 /* up_readback, mapped: two timestamps per slot */
#endif
static uint64_t up_ts_freq;
static std::atomic<uint64_t> up_gpu_us_sum, up_gpu_count, present_us_sum, latency_us_sum, latency_count;
static std::atomic<uint64_t> fg_reset_id;
static std::atomic<uint32_t> last_cut_frame;
static std::atomic<int> cut_lines;

static int64_t qpc() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
static uint32_t load(const volatile uint32_t &v) { return __atomic_load_n(&v, __ATOMIC_ACQUIRE); }
static void store(volatile uint32_t &v, uint32_t x) { __atomic_store_n(&v, x, __ATOMIC_RELEASE); }

/* ------------------------------------------------------------------ log and the ways out */

__attribute__((format(printf, 1, 2))) static void say(const char *fmt, ...)
{
    char line[700];
    SYSTEMTIME t;
    GetLocalTime(&t);
    int n = snprintf(line, sizeof line, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a;
    va_start(a, fmt);
    n += std::max(0, vsnprintf(line + n, sizeof line - n - 2, fmt, a));
    va_end(a);
    n = std::min(n, (int)sizeof line - 3);
    line[n++] = '\r';
    line[n++] = '\n';
    DWORD written;
    WriteFile(log_file, line, n, &written, nullptr);
}

static void tell_state(uint32_t state)
{
    if (link_) store(link_->state, state);
    if (ev_presented) SetEvent(ev_presented);
}

/* The game's GPU must not stay stuck behind work that will never be done. */
static void release_game()
{
    if (!link_ || !f_upscaled || !f_read) return;
    uint32_t scene = load(link_->scene_ready), final = load(link_->final_ready);
    if (f_upscaled->GetCompletedValue() < scene) f_upscaled->Signal(scene);
    if (f_read->GetCompletedValue() < final) f_read->Signal(final);
}

[[noreturn]] static void quit_now(int code)
{
    TerminateProcess(GetCurrentProcess(), code);   /* not ExitProcess: other vendors' DLLs could hang in it */
    __builtin_unreachable();
}

__attribute__((format(printf, 2, 3))) [[noreturn]] static void die(uint32_t state, const char *fmt, ...)
{
    static std::atomic<bool> dying;
    if (dying.exchange(true)) { Sleep(2000); quit_now(1); }   /* the other thread is already at it */
    char line[600];
    va_list a;
    va_start(a, fmt);
    vsnprintf(line, sizeof line, fmt, a);
    va_end(a);
    say("%s: %s", state == LINK_DEVICE_LOST ? "DEVICE LOST" : "FAILED", line);
    tell_state(state);
    if (state != LINK_DEVICE_LOST) release_game();
    quit_now(1);
}

static void must(HRESULT hr, const char *what)
{
    if (SUCCEEDED(hr)) return;
    HRESULT why = device ? device->GetDeviceRemovedReason() : S_OK;
    if (why != S_OK) die(LINK_DEVICE_LOST, "%s: 0x%08lx, reason 0x%08lx", what, hr, why);
    die(LINK_FAILED, "%s: 0x%08lx", what, hr);
}

static void must_win(bool ok, const char *what)
{
    if (!ok) must(HRESULT_FROM_WIN32(GetLastError()), what);
}

static LONG WINAPI crashed(EXCEPTION_POINTERS *e)
{
    /* neither call takes the loader lock, which the crash may have left held */
    wchar_t path[600] = L"?";
    MEMORY_BASIC_INFORMATION m = {};
    void *at = e->ExceptionRecord->ExceptionAddress;
    VirtualQuery(at, &m, sizeof m);
    K32GetMappedFileNameW(GetCurrentProcess(), at, path, 600);
    const wchar_t *name = wcsrchr(path, L'\\');
    say("CRASH: 0x%08lx in %ls+0x%llx, thread %lu", e->ExceptionRecord->ExceptionCode, name ? name + 1 : path,
        (unsigned long long)((char *)at - (char *)m.AllocationBase), GetCurrentThreadId());
    HRESULT why = device ? device->GetDeviceRemovedReason() : S_OK;   /* AMD's driver crashes on a lost device now and then */
    if (why != S_OK) say("DEVICE LOST: reason 0x%08lx", why);
    tell_state(why != S_OK ? LINK_DEVICE_LOST : LINK_FAILED);
    quit_now(1);
}

/* ------------------------------------------------------------------ waiting */

/* False: time to stop. The main thread raises stop_event for quit and for the game's end, and ends the process itself
   when nothing moves any more, so these waits do end. */
static bool wait_for(HANDLE h)
{
    if (load(link_->quit)) { SetEvent(stop_event); return false; }
    HANDLE both[] = {stop_event, h};
    DWORD r = WaitForMultipleObjects(2, both, FALSE, INFINITE);
    must_win(r != WAIT_FAILED, "WaitForMultipleObjects");
    return r == WAIT_OBJECT_0 + 1;
}

static bool wait_gpu(ID3D12Fence *fence, uint64_t value, HANDLE event)
{
    while (fence->GetCompletedValue() < value) {
        must(fence->SetEventOnCompletion(value, event), "SetEventOnCompletion");
        if (!wait_for(event)) return false;
    }
    return true;
}

__attribute__((target("mwaitx"))) static void doze(uint32_t cycles)
{
    alignas(64) static int nothing;
    _mm_monitorx(&nothing, 0, 0);
    _mm_mwaitx(2, 0xF0, cycles);
}

/* Timers end up to 0.6 ms late here, so the last bit is left to MWAITX, which halts the core for a given time.
   A processor without it aims the timer at the middle of that error instead. */
static void sleep_until(int64_t when)
{
    static HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    static const bool can_doze = [] {
        unsigned a, b, c = 0, d;
        return __get_cpuid(0x80000001, &a, &b, &c, &d) && (c >> 29 & 1);
    }();
    int64_t early = qpc_freq / (can_doze ? 1600 : 4000), left = when - qpc();
    if (left > early) {
        LARGE_INTEGER due;
        due.QuadPart = -((left - early) * 10000000 / qpc_freq);
        if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
            HANDLE both[] = {stop_event, timer};
            if (WaitForMultipleObjects(2, both, FALSE, 1100) == WAIT_OBJECT_0) return;
        }
    }
    if (can_doze)
        while ((left = when - qpc()) > 0 && left <= early) doze((uint32_t)std::min<int64_t>(left * 4000000000 / qpc_freq, 200000));
}

/* ------------------------------------------------------------------ camera and history */

struct Lens { double r[3], u[3], f[3], sx, sy, ox, oy, near_z, far_z, eye[3]; };

struct Camera {
    float near_z, far_z, fov;
    float pos[3], right[3], up[3], forward[3];
    float dt_ms;
    bool reset;
    Lens lens, last;                       /* this frame's and the last one's */
};
struct History {                           /* the last frame whose pictures the next one may build on */
    bool valid;
    uint32_t n, w, h, upscaled;
    int64_t time;
    double pos[3];
};

static double dot(const double *a, const double *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

/* Takes a view-projection apart: its x, y and w rows are the camera's right, up and forward axes, scaled. */
static bool take_apart(const float *m, Lens &c)
{
    double x[3], y[3], z[3], w[3];
    for (int i = 0; i < 16; i++) if (!std::isfinite(m[i])) return false;
    for (int i = 0; i < 3; i++) { x[i] = m[i]; y[i] = m[4 + i]; z[i] = m[8 + i]; w[i] = m[12 + i]; }
    double l = sqrt(dot(w, w));
    if (!(l > 1e-6 && l < 1e6)) return false;
    for (int i = 0; i < 3; i++) c.f[i] = w[i] / l;
    double ef = -m[15] / l;
    c.ox = dot(x, c.f);
    c.oy = dot(y, c.f);
    for (int i = 0; i < 3; i++) { c.r[i] = x[i] - c.ox * c.f[i]; c.u[i] = y[i] - c.oy * c.f[i]; }
    c.sx = sqrt(dot(c.r, c.r));
    c.sy = sqrt(dot(c.u, c.u));
    if (!(c.sx > 1e-6 && c.sy > 1e-6)) return false;
    for (int i = 0; i < 3; i++) { c.r[i] /= c.sx; c.u[i] /= c.sy; }
    double er = -(m[3] + c.ox * ef) / c.sx, eu = -(m[7] + c.oy * ef) / c.sy;
    for (int i = 0; i < 3; i++) c.eye[i] = er * c.r[i] + eu * c.u[i] + ef * c.f[i];
    c.sx /= l; c.sy /= l; c.ox /= l; c.oy /= l;
    /* depth = a + b / distance */
    double zf = dot(z, c.f), a = zf / l, b = (zf * ef + m[11]) / l;
    c.near_z = -b / a;
    c.far_z = a - 1 > 1e-7 ? b / (1 - a) : 1e6;
    return c.near_z > 0 && c.far_z > c.near_z && c.sy < 1e4;
}

/* How far the far scene moved between two frames, as a part of the picture: the median of five points, so that a zoom counts too. */
static double far_moved(const Lens &c, const float *prev)
{
    static const double at[5][2] = {{0, 0}, {-.5, -.5}, {.5, -.5}, {-.5, .5}, {.5, .5}};
    double moved[5], *out = moved;
    for (auto &p : at) {
        double q[3], a = (p[0] - c.ox) / c.sx, b = (p[1] - c.oy) / c.sy;
        for (int i = 0; i < 3; i++) q[i] = c.eye[i] + c.far_z * (c.f[i] + a * c.r[i] + b * c.u[i]);
        double x = prev[0] * q[0] + prev[1] * q[1] + prev[2] * q[2] + prev[3];
        double y = prev[4] * q[0] + prev[5] * q[1] + prev[6] * q[2] + prev[7];
        double w = prev[12] * q[0] + prev[13] * q[1] + prev[14] * q[2] + prev[15];
        *out++ = w > 0 ? std::min(1.0, hypot(x / w - p[0], y / w - p[1]) / 2) : 1.0;
    }
    std::sort(moved, moved + 5);
    return moved[2];
}

static Camera look(History &h, uint32_t n, const LinkFrame &f, int64_t now)
{
    Camera cam = {0.1f, 10000, 1, {}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, 16, true, {}, {}};
    Lens c = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, 1, 1, 0, 0, 0.1, 10000, {}}, p;
    const char *cut = nullptr;
    double moved = 0;
    cam.lens = cam.last = c;
    if (!take_apart(f.view, c)) cut = "bad camera";
    else {
        cam.lens = cam.last = c;
        cam.near_z = (float)c.near_z;
        cam.far_z = (float)c.far_z;
        cam.fov = (float)(2 * atan(1 / c.sy));
        for (int i = 0; i < 3; i++) { cam.right[i] = (float)c.r[i]; cam.up[i] = (float)c.u[i]; cam.forward[i] = (float)c.f[i]; }
        if (f.flags & LINK_CUT) cut = "cut by the game";
        else if (!take_apart(f.prev_view, p)) cut = "bad last camera";
        else {
            moved = far_moved(c, f.prev_view);
            cam.last = p;
            if (moved > 0.35) cut = "camera cut";
            /* the matrices are relative to the eye: the path through the world is the sum of the steps */
            else for (int i = 0; i < 3; i++) h.pos[i] += c.eye[i] - p.eye[i];
        }
    }
    for (int i = 0; i < 3; i++) cam.pos[i] = (float)h.pos[i];
    double ms = (double)(now - h.time) * 1000 / qpc_freq;
    cam.reset = cut || !h.valid || n != h.n + 1 || f.render_w != h.w || f.render_h != h.h
             || (f.flags & LINK_UPSCALE) != h.upscaled || ms > 250;
    cam.dt_ms = h.valid ? (float)std::clamp(ms, 1.0, 250.0) : 16;
    h.valid = true;
    h.n = n; h.w = f.render_w; h.h = f.render_h; h.upscaled = f.flags & LINK_UPSCALE; h.time = now;
    if (cut && last_cut_frame.exchange(n + 1) != n + 1 && cut_lines++ < MAX_CUT_LINES)
        say("frame %u: %s, history dropped (far scene moved %.0f %% of the picture)", n, cut, moved * 100);
    return cam;
}

/* A camera as matrices, clip = M x column, and their inverses. */
#ifndef PACE_VULKAN                       /* for Intel's frame generation */
static void projection_matrix(const Lens &c, double *to_clip, double *from_clip)   /* view space: x right, y up, z forward */
{
    double a = c.far_z / (c.far_z - c.near_z), b = -c.near_z * a;
    const double p[16] = {c.sx, 0, c.ox, 0,  0, c.sy, c.oy, 0,  0, 0, a, b,  0, 0, 1, 0};
    const double q[16] = {1 / c.sx, 0, 0, -c.ox / c.sx,  0, 1 / c.sy, 0, -c.oy / c.sy,  0, 0, 0, 1,  0, 0, 1 / b, -a / b};
    memcpy(to_clip, p, sizeof p);
    memcpy(from_clip, q, sizeof q);
}
static void view_matrix(const Lens &c, double *to_view, double *to_world)
{
    const double *axis[3] = {c.r, c.u, c.f};
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < 3; k++) to_view[4 * i + k] = to_world[4 * k + i] = axis[i][k];
        to_view[4 * i + 3] = -dot(axis[i], c.eye);
        to_world[4 * i + 3] = c.eye[i];
        to_view[12 + i] = to_world[12 + i] = 0;
    }
    to_view[15] = to_world[15] = 1;
}
#endif

static bool size_ok(const LinkFrame &f)
{
    return f.render_w >= 16 && f.render_h >= 16 && f.render_w <= max_w && f.render_h <= max_h;
}

static float sane_jitter(float j) { return std::isfinite(j) && fabsf(j) <= 2 ? j : 0; }
#ifdef PACE_VULKAN
static std::wstring prefix, folder;
#include "pace_vulkan.h"
#endif

/* The next frame to work on, taken from a counter of the game. A counter that jumps or goes back is garbage. */
static bool next_frame(uint32_t &next, uint32_t ready, History &h, bool presenting)
{
    uint32_t behind = ready - next;
    if (!behind || behind > 0x7fffffff) return false;
    if (behind >= LINK_FRAMES) {           /* normal for scenes after a menu; the oldest record may be in use again */
        static int lines;
        if (presenting && lines++ < 5) say("the frame count jumped from %u to %u", next, ready);
        next = ready - 1;
        /* the skipped ones count as done: the game's GPU may be waiting for them, and frame next for the game's GPU */
#ifdef PACE_VULKAN
        submit(presenting ? pr : up, VK_NULL_HANDLE, {}, {{presenting ? v_read : v_upscaled, next}}, "signal for skipped frames");
#else
        must((presenting ? pr : up).queue->Signal(presenting ? f_read : f_upscaled, next), "queue Signal for skipped frames");
#endif
        h.valid = false;
    }
    return true;
}

/* ------------------------------------------------------------------ upscaling */

#ifndef PACE_VULKAN
static void barrier(ID3D12GraphicsCommandList *list, ID3D12Resource *r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
{
    D3D12_RESOURCE_BARRIER b = {};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to};
    list->ResourceBarrier(1, &b);
}

static Slot *begin_list(Worker &w, uint32_t n, ID3D12Fence *fence)
{
    Slot &s = w.slot[n % SLOTS];
    if (!wait_gpu(fence, s.value, w.fence_event)) return nullptr;
    must(s.allocator->Reset(), "allocator Reset");
    must(w.list->Reset(s.allocator, nullptr), "command list Reset");
    return &s;
}

static std::wstring prefix, folder;
#include "pace_xess.h"
#include "pace_xefg.h"
#endif
#include "pace_pacing.h"

static void open_fsr();

static bool fsr_upscale(const LinkFrame &f, const Camera &cam, uint32_t n)
{
    ffxDispatchDescUpscale d = {};
    d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    d.commandList = up.list;
    d.color = r_scene;
    d.depth = r_depth;
    d.motionVectors = r_motion;
    d.reactive = r_reactive;
    d.output = r_up[n & 1];
    d.jitterOffset = {sane_jitter(f.jitter_x), sane_jitter(f.jitter_y)};
    d.motionVectorScale = {1, 1};
    d.renderSize = {f.render_w, f.render_h};
    d.upscaleSize = {out_w, out_h};
    d.frameTimeDelta = cam.dt_ms;
    d.preExposure = 1;
    d.reset = cam.reset;
    d.cameraNear = cam.near_z;
    d.cameraFar = cam.far_z;
    d.cameraFovAngleVertical = cam.fov;
    d.viewSpaceToMetersFactor = 1;
    d.flags = FFX_UPSCALE_FLAG_NON_LINEAR_COLOR_SRGB;
    ffxReturnCode_t r = ffx.Dispatch(&upscaler, &d.header);
    static bool said;
    if (r != FFX_API_RETURN_OK && !said) { said = true; say("FSR: error %u", r); }
    return r == FFX_API_RETURN_OK;
}

static bool upscale(uint32_t n, const LinkFrame &f, History &h)
{
    static double gpu_us;
    static int gpu_frames, refused;
    static int64_t gpu_since = qpc();
    Slot *s = begin_list(up, n, f_upscaled);
    if (!s) return false;
    uint32_t i = (uint32_t)(s - up.slot);
    if (s->value && up_times[2 * i + 1] > up_times[2 * i]) {
        double us = (double)(up_times[2 * i + 1] - up_times[2 * i]) * 1e6 / (double)up_ts_freq;
        gpu_us += us;
        gpu_frames++;
        up_gpu_us_sum += (uint64_t)us;
        up_gpu_count++;
    }
    up_times[2 * i] = up_times[2 * i + 1] = 0;
    int64_t now = qpc();
    if (now - gpu_since > qpc_freq / 2) {
        store(link_->upscale_gpu_us, gpu_frames ? (uint32_t)(gpu_us / gpu_frames) : 0);
        gpu_us = gpu_frames = 0;
        gpu_since = now;
    }

#ifndef PACE_VULKAN
    ID3D12Resource *out = t_up[n & 1];
#endif
    bool ok = size_ok(f);
    if (ok) {
        Camera cam = look(h, n, f, now);
#ifdef PACE_VULKAN
        begin_upscaling(i, n);
        ok = xess ? xess_upscale(up.list, f, cam, v_t_up[n & 1]) : fsr_upscale(f, cam, n);
        end_upscaling(i, n);
#else
        up.list->EndQuery(up_queries, D3D12_QUERY_TYPE_TIMESTAMP, 2 * i);
        barrier(up.list, out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        ok = xess ? xess_upscale(up.list, f, cam, out) : fsr_upscale(f, cam, n);
        barrier(up.list, out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
        up.list->EndQuery(up_queries, D3D12_QUERY_TYPE_TIMESTAMP, 2 * i + 1);
        up.list->ResolveQueryData(up_queries, D3D12_QUERY_TYPE_TIMESTAMP, 2 * i, 2, up_readback, 16 * i);
#endif
        if (ok) refused = 0;
        else if (++refused == 1) say("frame %u: the upscaler refused it", n);
        if (cam.reset) up.resets++;
    } else {
        static int lines;
        if (lines++ < 5) say("frame %u: bad render size %ux%u, not upscaled", n, f.render_w, f.render_h);
        h.valid = false;
    }
#ifdef PACE_VULKAN
    VkResult closed = vkEndCommandBuffer(up.list);
    if (ok) must_vk(closed, "upscaling command buffer");
    else { up.failures++; h.valid = false; }
    /* frame n - 2 was the last to use this output; only frames of this helper ever signal F_READ */
    submit(up, ok ? up.list : VK_NULL_HANDLE, {{v_scene, (uint64_t)n + 1}, {n - first_frame >= 2 ? v_read : VK_NULL_HANDLE, (uint64_t)n - 1}}, {{v_upscaled, (uint64_t)n + 1}}, "submit the upscaling");
#else
    HRESULT closed = up.list->Close();
    if (ok) must(closed, "upscaling command list Close");
    else { up.failures++; h.valid = false; }

    if (ok) {
        must(up.queue->Wait(f_scene, (uint64_t)n + 1), "queue Wait for SCENE");
        /* frame n - 2 was the last to use this output; only frames of this helper ever signal F_READ */
        if (n - first_frame >= 2) must(up.queue->Wait(f_read, (uint64_t)n - 1), "queue Wait for READ");
        ID3D12CommandList *lists[] = {up.list};
        up.queue->ExecuteCommandLists(1, lists);
    }
    must(up.queue->Signal(f_upscaled, (uint64_t)n + 1), "queue Signal UPSCALED");
#endif
    s->value = (uint64_t)n + 1;
    if (refused >= 10 && !xess) die(LINK_FAILED, "the upscaler refused 10 frames in a row");
    if (refused >= 10) {
        say("XeSS refused 10 frames in a row, FSR takes over");
        xess = nullptr;                    /* not destroyed: frames of it may still be on the graphics card */
        refused = 0;
        open_fsr();
        store(link_->upscaler, LINK_FSR);
    }
    up.frames++;
    return true;
}

static DWORD WINAPI scene_thread(void *)
{
    uint32_t next = first_frame;
    History h = {};
    while (wait_for(ev_scene))
        while (next_frame(next, load(link_->scene_ready), h, false)) {
            LinkFrame f = link_->frame[next % LINK_FRAMES];
            if (f.flags & LINK_UPSCALE) {
                up.begun = next + 1;
                if (!upscale(next, f, h)) return 0;
            }
            next++;
        }
    return 0;
}

/* ------------------------------------------------------------------ presenting */

static ffxReturnCode_t generate_frames(ffxDispatchDescFrameGeneration *d, void *)
{
    d->reset = d->frameID == fg_reset_id;
    ffxReturnCode_t r = ffx.Dispatch(&generator, &d->header);
    if (r != FFX_API_RETURN_OK) pr.failures++;
    return r;
}

static bool configure_generation(bool on, uint64_t id, const FfxApiResource &hudless)
{
    ffxConfigureDescFrameGeneration c = {};
    c.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
#ifdef PACE_VULKAN
    c.swapChain = (void *)chain;
#else
    c.swapChain = swapchain;
#endif
    c.frameGenerationCallback = generate_frames;
    c.frameGenerationEnabled = on;
#ifdef PACE_TEST_GENERATED                 /* link_test 7 looks at them */
    c.onlyPresentGenerated = true;
#endif
    c.HUDLessColor = hudless;
    c.generationRect = {0, 0, (int32_t)out_w, (int32_t)out_h};
    c.frameID = id;
    return ffx.Configure(&generator, &c.header) == FFX_API_RETURN_OK;
}

static bool prepare_generation(decltype(Worker::list) list, uint64_t id, const LinkFrame &f, const Camera &cam)
{
    ffxDispatchDescFrameGenerationPrepareV2 d = {};
    d.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2;
    d.frameID = id;
    d.commandList = list;
    d.renderSize = {f.render_w, f.render_h};
    d.jitterOffset = {sane_jitter(f.jitter_x), sane_jitter(f.jitter_y)};
    d.motionVectorScale = {1, 1};
    d.frameTimeDelta = cam.dt_ms;
    d.reset = cam.reset;
    d.cameraNear = cam.near_z;
    d.cameraFar = cam.far_z;
    d.cameraFovAngleVertical = cam.fov;
    d.viewSpaceToMetersFactor = 1;
    d.depth = r_depth;
    d.motionVectors = r_motion;
    for (int i = 0; i < 3; i++) {
        d.cameraPosition[i] = cam.pos[i];
        d.cameraUp[i] = cam.up[i];
        d.cameraRight[i] = cam.right[i];
        d.cameraForward[i] = cam.forward[i];
    }
    ffxReturnCode_t r = ffx.Dispatch(&generator, &d.header);
    static int lines;
    if (r != FFX_API_RETURN_OK && lines++ == 0) say("frame generation: FFX error %u", r);
    return r == FFX_API_RETURN_OK;
}

struct Settings { uint32_t generate, vsync, limit_us, steady; };

static Settings read_settings()
{
    static Settings last = {~0u, ~0u, ~0u, ~0u};
    Settings s = {load(link_->generate), load(link_->vsync), load(link_->limit_us), load(link_->steady)};
    if (memcmp(&s, &last, sizeof s)) {
        say("settings: generate %u, vsync %u, limit %u us, even pacing %u", s.generate, s.vsync, s.limit_us, s.steady);
        last = s;
    }
    s.generate = s.generate > LINK_FG_AUTO ? 0 : std::min(s.generate, max_generate);
    if (s.limit_us > 1000000) s.limit_us = 0;
    return s;
}

#ifndef PACE_VULKAN
/* The present counters of these swapchains are those of the real one. Seen on AMD's and NoExcuse's: with generation on, Present
   returns when the pictures of the frame before are out, its own follow; with it off its own is out too. Intel's says how many
   it will show, so its count is kept here. */
static void count_shown(bool on, uint32_t pictures, int64_t now, int64_t input)
{
    struct Shown { uint32_t last_picture, pictures; int64_t input, interval; };   /* last_picture: the present count of the real frame */
    static Shown ring[8];
    static uint32_t at, last_count, last_seen, samples;
    static int64_t last_now, since = qpc();
    static double sum;
    static bool was_on;
    UINT count = last_count;
    if (xefg) count += pictures;
    else must(swapchain->GetLastPresentCount(&count), "GetLastPresentCount");
    store(link_->shown, link_->shown + (count - last_count));
    if (!xefg && on && was_on && count > last_count) pictures = count - last_count;   /* NoExcuse may choose the number itself */
    ring[++at % 8] = {on && !xefg ? count + pictures : count, pictures, input, last_now ? (now - last_now) / pictures : 0};
    last_count = count;
    last_now = now;
    was_on = on;

    /* Statistics tell when some recent picture reached the screen. When that was a generated one, its real frame follows
       at the pacing's even distance. */
    DXGI_FRAME_STATISTICS s = {};
    if (SUCCEEDED(swapchain->GetFrameStatistics(&s)) && s.PresentCount != last_seen && s.SyncQPCTime.QuadPart) {
        last_seen = s.PresentCount;
        for (uint32_t i = at - 7; i != at + 1; i++) {
            const Shown &r = ring[i % 8];
            uint32_t later = r.last_picture - s.PresentCount;
            if (later >= std::max(r.pictures, 1u)) continue;
            int64_t took = s.SyncQPCTime.QuadPart + later * r.interval - r.input;
            if (r.input && took > 0 && took < qpc_freq) { sum += (double)took; samples++; }
            break;
        }
    }
    if (now - since > qpc_freq / 2) {
        uint32_t us = samples ? (uint32_t)(sum / samples * 1e6 / qpc_freq) : 0;
        store(link_->latency_us, us);
        if (us) { latency_us_sum += us; latency_count++; }
        sum = samples = 0;
        since = now;
    }
}

#endif

static double steady_ms_sum;

static void count_steps(int64_t shown, double held)
{
    static int64_t last_shown, last_step, since;
    static double sum;
    static uint32_t n;
    int64_t step = shown - last_shown;
    if (step > qpc_freq / 4) step = 0;
    if (step && last_step) { sum += (double)std::abs(step - last_step); n++; }
    last_shown = shown;
    last_step = step;
    steady_ms_sum += held;
    if (shown - since < qpc_freq / 2) return;
    store(link_->vary_us, n ? (uint32_t)(sum / n * 1e6 / qpc_freq) : 0);
    since = shown;
    sum = n = 0;
}

#ifdef PACE_VULKAN
static bool present(uint32_t n, const LinkFrame &f, History &h);
#else
static bool present(uint32_t n, const LinkFrame &f, History &h)
{
    static SteadyPace steady;
    double per_ms = (double)qpc_freq / 1000, came = (double)qpc() / per_ms;
    static uint64_t id;
    static bool was_on;
    static int64_t next_present;
    Settings set = read_settings();
    bool upscaled = f.flags & LINK_UPSCALE;
    bool on = set.generate && !(f.flags & LINK_NO_SCENE) && size_ok(f)
           && (upscaled || (f.render_w == out_w && f.render_h == out_h));
    Slot *s = begin_list(pr, n, f_read);
    if (!s) return false;

    if (xefg) { xefg_begin(n + 1); xefg_mark(n + 1, XELL_SIMULATION_END); xefg_mark(n + 1, XELL_RENDERSUBMIT_START); }
    ID3D12GraphicsCommandList *list = pr.list;
    ID3D12Resource *buffer = back[swapchain->GetCurrentBackBufferIndex() & 1];
    barrier(list, buffer, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_DEST);
    list->CopyResource(buffer, t_final);
    barrier(list, buffer, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PRESENT);
    if (on) {
        ID3D12Resource *hudless = t_hudless[++id & 1];
        barrier(list, hudless, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
        list->CopyResource(hudless, upscaled ? t_up[n & 1] : t_scene);
        barrier(list, hudless, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        Camera cam = look(h, n, f, qpc());
        if (cam.reset) { fg_reset_id = id; pr.resets++; }
        bool taken = xefg ? xefg_inputs(list, n + 1, f, cam, hudless) : prepare_generation(list, id, f, cam);
        if (!taken && pr.failures++ == 0) say("frame %u: frame generation refused its inputs", n);
        if (xefg) on = taken;
    }
    must(list->Close(), "presenting command list Close");
    must(pr.queue->Wait(f_final, (uint64_t)n + 1), "queue Wait for FINAL");
    ID3D12CommandList *lists[] = {list};
    pr.queue->ExecuteCommandLists(1, lists);
    must(pr.queue->Signal(f_read, (uint64_t)n + 1), "queue Signal READ");
    s->value = (uint64_t)n + 1;

    if (xefg) {
        xefg_mark(n + 1, XELL_RENDERSUBMIT_END);
        if (!xefg_set(on ? set.generate : 0) && pr.failures++ == 0) say("frame %u: frame generation refused its settings", n);
    } else if ((on || was_on) && !configure_generation(on, id, on ? r_hudless[id & 1] : FfxApiResource{}))
        if (pr.failures++ == 0) say("frame %u: frame generation refused its settings", n);
    was_on = on;

    uint32_t pictures = on ? set.generate + 1 : 1;
    double held = set.steady && on ? steady.hold(came) : 0;
    if (held > 0) sleep_until((int64_t)((came + held) * per_ms));
    if (set.limit_us && !noexcuse) {
        int64_t period = (int64_t)set.limit_us * pictures * qpc_freq / 1000000, now = qpc();
        if (next_present - now > period) next_present = now;
        if (next_present > now) sleep_until(next_present);
        next_present = std::max(next_present, now) + period;
    }
    if (xefg) { xefg_mark(n + 1, XELL_PRESENT_START); xf_ok(xf.SetPresentId(xefg, n + 1), "take the frame's id"); }
    int64_t before = qpc();
    must(swapchain->Present(set.vsync ? 1 : 0, set.vsync ? 0 : DXGI_PRESENT_ALLOW_TEARING), "Present");
    int64_t after = qpc();
    steady.last_shown = (double)before / per_ms;
    count_steps(before, held);
    present_us_sum += (after - before) * 1000000 / qpc_freq;
    if (xefg) {
        xefg_mark(n + 1, XELL_PRESENT_END);
        count_shown(on, xefg_shown(), before, f.input_time);
        xefg_begin(n + 2);
    } else count_shown(on, pictures, before, f.input_time);
    store(link_->presented, n + 1);
    SetEvent(ev_presented);
    pr.frames++;
    return true;
}

#endif

static DWORD WINAPI final_thread(void *)
{
    uint32_t next = first_frame;
    History h = {};
    while (wait_for(ev_final))
        while (next_frame(next, load(link_->final_ready), h, true)) {
            LinkFrame f = link_->frame[next % LINK_FRAMES];
            pr.begun = next + 1;
            if (!present(next, f, h)) return 0;
            next++;
        }
    return 0;
}

/* ------------------------------------------------------------------ start */

static int64_t step_time;
static double video_memory()   /* this process', MB */
{
    DXGI_QUERY_VIDEO_MEMORY_INFO memory = {};
    if (card) card->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memory);
    return (double)memory.CurrentUsage / (1 << 20);
}
static void step(const char *what)
{
    int64_t now = qpc();
    say("start: %s, %.0f ms, video memory %.0f MB", what, (double)(now - step_time) * 1000 / qpc_freq, video_memory());
    step_time = now;
}

static HANDLE open_event(const wchar_t *suffix, const char *what)
{
    HANDLE h = OpenEventW(SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, (prefix + suffix).c_str());
    must_win(h, what);
    return h;
}

template <class T> static T *open_shared(const wchar_t *suffix, const char *what, bool needed = true)
{
    HANDLE h = nullptr;
    T *object = nullptr;
    HRESULT hr = device->OpenSharedHandleByName((prefix + suffix).c_str(), GENERIC_ALL, &h);
    if (FAILED(hr) && !needed) return nullptr;
    must(hr, what);
    must(device->OpenSharedHandle(h, IID_PPV_ARGS(&object)), what);
    CloseHandle(h);
    return object;
}

static void check_texture(ID3D12Resource *t, DXGI_FORMAT format, const char *what)
{
    D3D12_RESOURCE_DESC d = t->GetDesc();
    if (d.Format != format || d.Width < out_w || d.Height < out_h || d.SampleDesc.Count != 1)
        die(LINK_FAILED, "texture %s: format %d, %llux%u", what, d.Format, (unsigned long long)d.Width, d.Height);
}

#ifndef PACE_VULKAN
static void make_worker(Worker &w, D3D12_COMMAND_QUEUE_PRIORITY priority)
{
    D3D12_COMMAND_QUEUE_DESC q = {D3D12_COMMAND_LIST_TYPE_DIRECT, priority, D3D12_COMMAND_QUEUE_FLAG_NONE, 0};
    must(device->CreateCommandQueue(&q, IID_PPV_ARGS(&w.queue)), "CreateCommandQueue");
    for (Slot &s : w.slot)
        must(device->CreateCommandAllocator(q.Type, IID_PPV_ARGS(&s.allocator)), "CreateCommandAllocator");
    must(device->CreateCommandList(0, q.Type, w.slot[0].allocator, nullptr, IID_PPV_ARGS(&w.list)), "CreateCommandList");
    must(w.list->Close(), "command list Close");
    w.fence_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    must_win(w.fence_event, "CreateEvent");
}
#endif

static void open_link(const wchar_t *log_folder)
{
    HANDLE map = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, (prefix + LINK_MAP).c_str());
    DWORD map_error = GetLastError();
    if (map) {
        link_ = (Link *)MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Link));
        map_error = GetLastError();
    }
    first_frame = link_ ? link_->first_frame : 0;
    log_file = CreateFileW((std::wstring(log_folder) + LOG_NAME).c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, link_ && !first_frame ? CREATE_ALWAYS : OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (!link_) die(LINK_FAILED, "open the link: error %lu", map_error);
    ev_presented = open_event(LINK_EV_PRESENTED, "open the presented event");
    if (link_->magic != LINK_MAGIC || link_->version != LINK_VERSION)
        die(LINK_FAILED, "the link says magic %08x version %u, wanted %08x %u", link_->magic, link_->version, LINK_MAGIC, LINK_VERSION);
    out_w = link_->width;
    out_h = link_->height;
    say("pace_helper, frame %u on, %ux%u, format %u", first_frame, out_w, out_h, link_->format);
    if (link_->format != DXGI_FORMAT_R8G8B8A8_UNORM || out_w < 16 || out_h < 16 || out_w > 16384 || out_h > 16384)
        die(LINK_FAILED, "picture format or size not supported");
    game = OpenProcess(SYNCHRONIZE, FALSE, link_->game_pid);
    must_win(game, "open the game process");
    ev_scene = open_event(LINK_EV_SCENE, "open the scene event");
    ev_final = open_event(LINK_EV_FINAL, "open the final event");
}

static void open_device()
{
    IDXGIFactory4 *factory;
    IDXGIAdapter1 *adapter;
    must(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)), "CreateDXGIFactory2");
    must(factory->EnumAdapterByLuid({link_->adapter_lo, link_->adapter_hi}, IID_PPV_ARGS(&adapter)), "EnumAdapterByLuid");
    must(D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)), "D3D12CreateDevice");
    DXGI_ADAPTER_DESC1 d;
    must(adapter->GetDesc1(&d), "adapter GetDesc1");
    if (FAILED(adapter->QueryInterface(IID_PPV_ARGS(&card)))) card = nullptr;
    adapter->Release();
    factory->Release();
}

static void open_textures()
{
    f_scene = open_shared<ID3D12Fence>(LINK_F_SCENE, "open the fence SCENE");
    f_final = open_shared<ID3D12Fence>(LINK_F_FINAL, "open the fence FINAL");
    f_upscaled = open_shared<ID3D12Fence>(LINK_F_UPSCALED, "open the fence UPSCALED");
    f_read = open_shared<ID3D12Fence>(LINK_F_READ, "open the fence READ");
    t_final = open_shared<ID3D12Resource>(LINK_T_FINAL, "open the texture FINAL");
    t_scene = open_shared<ID3D12Resource>(LINK_T_SCENE, "open the texture SCENE");
    t_depth = open_shared<ID3D12Resource>(LINK_T_DEPTH, "open the texture DEPTH");
    t_motion = open_shared<ID3D12Resource>(LINK_T_MOTION, "open the texture MOTION");
    t_reactive = open_shared<ID3D12Resource>(LINK_T_REACTIVE, "open the texture REACTIVE", false);
    t_up[0] = open_shared<ID3D12Resource>(LINK_T_UP0, "open the texture UP0");
    t_up[1] = open_shared<ID3D12Resource>(LINK_T_UP1, "open the texture UP1");
    for (ID3D12Fence *f : {f_scene, f_final, f_upscaled, f_read})
        if (f->GetCompletedValue() == UINT64_MAX) die(LINK_FAILED, "the fences died with an earlier helper, the game must make new ones");
    DXGI_FORMAT format = (DXGI_FORMAT)link_->format;
    check_texture(t_final, format, "FINAL");
    check_texture(t_scene, format, "SCENE");
    check_texture(t_up[0], format, "UP0");
    check_texture(t_up[1], format, "UP1");
    max_w = out_w;
    max_h = out_h;
    for (ID3D12Resource *t : {t_depth, t_motion, t_reactive}) {
        if (!t) continue;
        D3D12_RESOURCE_DESC d = t->GetDesc();
        max_w = std::min(max_w, (uint32_t)d.Width);
        max_h = std::min(max_h, d.Height);
    }
#ifndef PACE_VULKAN
    r_scene = ffxApiGetResourceDX12(t_scene);
    r_depth = ffxApiGetResourceDX12(t_depth);
    r_motion = ffxApiGetResourceDX12(t_motion);
    r_reactive = ffxApiGetResourceDX12(t_reactive);
    for (int i = 0; i < 2; i++) r_up[i] = ffxApiGetResourceDX12(t_up[i], FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
#endif
}

static void amd_dlls()
{
    HMODULE dll = LoadLibraryExW((folder + L"" AMD_LOADER).c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    must_win(dll, "load " AMD_LOADER);
    ffxLoadFunctions(&ffx, dll);
    if (!ffx.CreateContext || !ffx.DestroyContext || !ffx.Configure || !ffx.Query || !ffx.Dispatch)
        die(LINK_FAILED, AMD_LOADER " lacks functions");
}

static void say_version(ffxContext *context, const char *what)
{
    ffxQueryGetProviderVersion v = {};
    v.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
    if (ffx.Query(context, &v.header) == FFX_API_RETURN_OK && v.versionName) say("%s: version %s", what, v.versionName);
}

#ifdef PACE_VULKAN
static ffxCreateBackendVKDesc backend;
static void *const ffx_device = &vk_context;
#else
static ffxCreateBackendDX12Desc backend;
#define ffx_device device
#endif

/* The largest render size to ask AMD's DLLs for. Their versions 4 take the same memory whatever it is, 3.1 keeps its pictures at this
   size. Upscaling is 4.1 on the RX 6000 series and later (its INT8 model before the 9000 series, AMD's DLL chooses), frame
   generation 4 on the 9000 series only; other cards get 3.1. */
static FfxApiDimensions2D render_room(uint64_t create)
{
    uint64_t n = 16, ids[16];
    const char *names[16];
    ffxQueryDescGetVersions q = {};
    q.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
    q.createDescType = create;
    q.device = ffx_device;
    q.outputCount = &n;
    q.versionIds = ids;
    q.versionNames = names;
    bool known = ffx.Query(nullptr, &q.header) == FFX_API_RETURN_OK && n;
    uint64_t use = 0;                      /* the first is the one it takes by itself */
#ifdef PACE_TEST_FSR31                     /* as on an older card; 2: an RX 6000 or 7000, only frame generation is 3.1 */
    bool older = PACE_TEST_FSR31 != 2 || create == FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
    while (older && known && use + 1 < n && strncmp(names[use], "3.1", 3)) use++;
    static ffxOverrideVersion force[2];
    ffxOverrideVersion &o = force[create == FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION];
    o = {{FFX_API_DESC_TYPE_OVERRIDE_VERSION, nullptr}, known ? ids[use] : 0};
    backend.header.pNext = &o.header;
#endif
    if (!known || strncmp(names[use], "3.", 2)) return {out_w, out_h};
    if (!load(link_->most_render_w)) {     /* once the game has been told they stay */
        if (link_->want_render_w) max_w = std::clamp(link_->want_render_w, 16u, max_w);
        if (link_->want_render_h) max_h = std::clamp(link_->want_render_h, 16u, max_h);
    }
    return {max_w, max_h};
}

static void open_fsr()
{
    static ffxCreateContextDescUpscaleVersion version = {{FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION, &backend.header}, FFX_UPSCALER_VERSION};
    static ffxCreateContextDescUpscale d = {};
    d.header = {FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE, &version.header};
    d.flags = FFX_UPSCALE_ENABLE_AUTO_EXPOSURE | FFX_UPSCALE_ENABLE_NON_LINEAR_COLORSPACE;
    d.maxUpscaleSize = {out_w, out_h};
    d.maxRenderSize = render_room(FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE);
    ffxReturnCode_t r = ffx.CreateContext(&upscaler, &d.header, nullptr);
    if (r != FFX_API_RETURN_OK) die(LINK_FAILED, "create the upscaler: FFX error %u", r);
    say_version(&upscaler, "upscaler");
}

static void open_upscaler()
{
    if (link_->want_upscaler == LINK_XESS) xess_open();
    if (!xess) open_fsr();
    store(link_->upscaler, xess ? LINK_XESS : LINK_FSR);

#ifdef PACE_VULKAN
    VkQueryPoolCreateInfo q = {};
    q.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    q.queryType = VK_QUERY_TYPE_TIMESTAMP;
    q.queryCount = 2 * SLOTS;
    must_vk(vkCreateQueryPool(vk, &q, nullptr, &up_pool), "vkCreateQueryPool");
#else
    D3D12_QUERY_HEAP_DESC q = {D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 2 * SLOTS, 0};
    must(device->CreateQueryHeap(&q, IID_PPV_ARGS(&up_queries)), "CreateQueryHeap");
    must(up.queue->GetTimestampFrequency(&up_ts_freq), "GetTimestampFrequency");
    D3D12_HEAP_PROPERTIES readback = {D3D12_HEAP_TYPE_READBACK, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 0, 0};
    D3D12_RESOURCE_DESC b = {D3D12_RESOURCE_DIMENSION_BUFFER, 0, 16 * SLOTS, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_NONE};
    must(device->CreateCommittedResource(&readback, D3D12_HEAP_FLAG_NONE, &b, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&up_readback)), "create the timestamp buffer");
    must(up_readback->Map(0, nullptr, (void **)&up_times), "map the timestamp buffer");
#endif
}

#ifdef PACE_VULKAN
#include "pace_vulkan_screen.h"
#else
static bool is_noexcuse()
{
    std::wstring path = folder + L"amd_fidelityfx_framegeneration_dx12.dll";
    DWORD size = GetFileVersionInfoSizeW(path.c_str(), nullptr);
    std::string info(size, 0);
    struct { WORD language, codepage; } *tr;
    wchar_t *name, key[64];
    UINT length;
    if (!size || !GetFileVersionInfoW(path.c_str(), 0, size, &info[0]) || !VerQueryValueW(&info[0], L"\\VarFileInfo\\Translation", (void **)&tr, &length)
        || length < sizeof *tr) return false;
    swprintf(key, 64, L"\\StringFileInfo\\%04x%04x\\ProductName", tr->language, tr->codepage);
    return VerQueryValueW(&info[0], key, (void **)&name, &length) && length && wcsstr(name, L"NoExcuse");
}

/* AMD's frame generation, or NoExcuse's under the same name, with its swapchain. */
static bool amd_swapchain(HWND window, DXGI_SWAP_CHAIN_DESC1 &d, IDXGIFactory2 *factory)
{
    static ffxCreateContextDescFrameGenerationVersion version = {{FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION, &backend.header}, FFX_FRAMEGENERATION_VERSION};
    static ffxCreateContextDescFrameGeneration g = {};
    g.header = {FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION, &version.header};
    g.displaySize = {out_w, out_h};
    g.maxRenderSize = render_room(FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION);
    g.backBufferFormat = FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
    ffxReturnCode_t r = ffx.CreateContext(&generator, &g.header, nullptr);
    if (r == FFX_API_RETURN_OK) {
        step("frame generation");
        static ffxCreateContextDescFrameGenerationSwapChainVersionDX12 sv = {{FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_DX12, nullptr}, FFX_FRAMEGENERATION_SWAPCHAIN_DX12_VERSION};
        static ffxCreateContextDescFrameGenerationSwapChainForHwndDX12 s = {};
        s.header = {FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_FOR_HWND_DX12, &sv.header};
        s.swapchain = &swapchain;
        s.hwnd = window;
        s.desc = &d;
        s.dxgiFactory = factory;
        s.gameQueue = pr.queue;
        r = ffx.CreateContext(&fg_swapchain, &s.header, nullptr);
        if (r != FFX_API_RETURN_OK) ffx.DestroyContext(&generator, nullptr);
        else {
            /* AMD's pacing threads spin for a whole core by default. Sleeping up to two timer ticks before the moment paces
               as evenly for half of that; one tick, the least possible, makes it miss and stall.
               The second value: by how much of their variance the frames are shown sooner than their average says. With AMD's 0.1
               the pacing holds the game at its own average after a slow stretch and never gets out: at 28 fps 6 % of the frame
               rate and 22 ms of delay (start_test 19). Even frames have no variance and stay as they are. */
            FfxApiSwapchainFramePacingTuning t = {0.1f, 0.6f, true, 2, true};
            ffxConfigureDescFrameGenerationSwapChainKeyValueDX12 k = {{FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_KEYVALUE_DX12, nullptr},
                                                                      FFX_API_CONFIGURE_FG_SWAPCHAIN_KEY_FRAMEPACINGTUNING, 0, &t};
            if (ffx.Configure(&fg_swapchain, &k.header) != FFX_API_RETURN_OK) say("the pacing threads keep spinning: tuning refused");
        }
    }
    if (r != FFX_API_RETURN_OK) {
        say("no frame generation: FFX error %u", r);
        generator = nullptr;
        return false;
    }
    noexcuse = is_noexcuse();
    max_generate = noexcuse ? 6 : 1;
    say_version(&generator, noexcuse ? "frame generation (NoExcuse)" : "frame generation (AMD)");
    return true;
}

/* Without a working frame generation DLL the pictures still have to reach the screen, through a plain swapchain. */
static void open_swapchain()
{
    HWND window = (HWND)(uintptr_t)link_->window;
    IDXGIFactory2 *factory;
    must(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)), "CreateDXGIFactory2");
    DXGI_SWAP_CHAIN_DESC1 d = {};
    d.Width = out_w;
    d.Height = out_h;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 2;
    d.Scaling = DXGI_SCALING_STRETCH;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    d.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    store(link_->generator, LINK_GEN_AMD);

    if (link_->want_generator == LINK_GEN_XESS && xefg_open(window, d, factory)) store(link_->generator, LINK_GEN_XESS);
    else if (link_->want_generator == LINK_GEN_NONE || !amd_swapchain(window, d, factory)) {
        IDXGISwapChain1 *plain;
        must(factory->CreateSwapChainForHwnd(pr.queue, window, &d, nullptr, nullptr, &plain), "CreateSwapChainForHwnd");
        must(plain->QueryInterface(IID_PPV_ARGS(&swapchain)), "IDXGISwapChain4");
        plain->Release();
    }
    HRESULT hr = factory->MakeWindowAssociation(window, DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);
    if (FAILED(hr)) say("MakeWindowAssociation: 0x%08lx", hr);
    factory->Release();
    for (int i = 0; i < 2; i++) must(swapchain->GetBuffer(i, IID_PPV_ARGS(&back[i])), "GetBuffer");
}

static void make_buffers()
{
    D3D12_HEAP_PROPERTIES local = {D3D12_HEAP_TYPE_DEFAULT, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 0, 0};
    D3D12_RESOURCE_DESC d = {};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = out_w;
    d.Height = out_h;
    d.DepthOrArraySize = d.MipLevels = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    for (int i = 0; i < 2 && max_generate; i++) {
        must(device->CreateCommittedResource(&local, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&t_hudless[i])),
             "create the HUD-less picture");
        r_hudless[i] = ffxApiGetResourceDX12(t_hudless[i]);
    }
}

#endif

static void raise_priority()
{
    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
    PROCESS_POWER_THROTTLING_STATE p = {PROCESS_POWER_THROTTLING_CURRENT_VERSION,
                                        PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION, 0};
    if (!SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &p, sizeof p)) say("power throttling stays on: error %lu", GetLastError());
}

static HANDLE start_thread(LPTHREAD_START_ROUTINE run, int priority)
{
    HANDLE t = CreateThread(nullptr, 0, run, nullptr, 0, nullptr);
    must_win(t, "CreateThread");
    SetThreadPriority(t, priority);
    return t;
}

/* ------------------------------------------------------------------ the main thread: watching, logging, ending */

static void say_stats(uint64_t tsc_start, int64_t qpc_start)
{
    static uint64_t last[10] = {0, shown_before}, last_cycles[2], last_cpu;
    static int64_t last_time = qpc_start;
    int64_t now = qpc();
    double cycles_per_ms = (double)(__rdtsc() - tsc_start) * qpc_freq / 1000 / (double)(now - qpc_start);
    uint64_t v[10] = {pr.frames, load(link_->shown), up.frames, up_gpu_us_sum, up_gpu_count, present_us_sum, latency_us_sum, latency_count,
                      up.resets + pr.resets, up.failures + pr.failures}, d[10], cycles[2];
    for (int i = 0; i < 10; i++) { d[i] = v[i] - last[i]; last[i] = v[i]; }
    d[1] = (uint32_t)d[1];
    Worker *w[2] = {&up, &pr};
    for (int i = 0; i < 2; i++) {
        uint64_t c = 0;
        QueryThreadCycleTime(w[i]->thread, &c);
        cycles[i] = c - last_cycles[i];
        last_cycles[i] = c;
    }
    FILETIME a, b, k, u;
    GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u);
    uint64_t cpu = ((uint64_t)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((uint64_t)u.dwHighDateTime << 32 | u.dwLowDateTime);
    double s = (double)(now - last_time) / qpc_freq, frames = std::max<double>((double)d[0], 1), scenes = std::max<double>((double)d[2], 1);
    say("%.0f s: %llu frames, %llu shown; upscaler GPU %.2f ms; CPU ms per frame: upscaling %.3f, presenting %.3f, all threads %.2f; "
        "in Present %.2f ms; latency %.1f ms; %llu resets, %llu failures; even pacing %.2f ms; video memory %.0f MB", s, (unsigned long long)d[0], (unsigned long long)d[1],
        (double)d[3] / 1000 / std::max<double>((double)d[4], 1), (double)cycles[0] / cycles_per_ms / scenes, (double)cycles[1] / cycles_per_ms / frames,
        (double)(cpu - last_cpu) / 1e4 / frames, (double)d[5] / 1000 / frames, (double)d[6] / 1000 / std::max<double>((double)d[7], 1),
        (unsigned long long)d[8], (unsigned long long)d[9], steady_ms_sum / frames, video_memory());
    steady_ms_sum = 0;
    last_cpu = cpu;
    last_time = now;
}

/* Everything that must move while frames are under way. */
static bool frames_pending(uint64_t &progress)
{
    uint64_t a = f_upscaled->GetCompletedValue(), b = f_read->GetCompletedValue(), c = load(link_->presented);
    progress = a + b + c + up.begun + pr.begun;
    return a < up.begun || b < pr.begun || c < pr.begun;
}

static DWORD WINAPI end_in_time(void *)
{
    WaitForSingleObject(GetCurrentProcess(), 1800);
    say("the shutdown took too long, ending the process");
    quit_now(1);
}

static bool gpu_idle(Worker &w)
{
#ifdef PACE_VULKAN
    return vkQueueWaitIdle(w.queue) == VK_SUCCESS;
#else
    ID3D12Fence *fence;
    if (FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)))) return false;
    bool idle = SUCCEEDED(w.queue->Signal(fence, 1)) && SUCCEEDED(fence->SetEventOnCompletion(1, nullptr));   /* no event: it waits here, end_in_time bounds it */
    fence->Release();
    return idle;
#endif
}

static void shut_down(bool game_gone)
{
    start_thread(end_in_time, THREAD_PRIORITY_HIGHEST);
    if (game_gone) {   /* our queues may wait for work the game never finished */
        f_scene->Signal(load(link_->scene_ready));
        f_final->Signal(load(link_->final_ready));
    }
    HANDLE threads[] = {up.thread, pr.thread};
    WaitForMultipleObjects(2, threads, TRUE, 1500);
    if (generator) configure_generation(false, 0, {});
#ifdef PACE_VULKAN
    presents_done();
#else
    if (fg_swapchain) {
        ffxDispatchDescFrameGenerationSwapChainWaitForPresentsDX12 w = {{FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_WAIT_FOR_PRESENTS_DX12, nullptr}};
        ffx.Dispatch(&fg_swapchain, &w.header);
    }
#endif
    bool idle = gpu_idle(up) && gpu_idle(pr);
    release_game();
    if (idle) {
#ifdef PACE_VULKAN
        close_vulkan();
        IUnknown *rest[] = {t_final, t_scene, t_depth, t_motion, t_reactive, t_up[0], t_up[1], f_scene, f_final, f_upscaled, f_read};
#else
        if (xefg) {   /* it may still present */
            for (ID3D12Resource *&b : back) { b->Release(); b = nullptr; }
            swapchain->Release();
            swapchain = nullptr;
            xefg_close();
        }
        if (generator) ffx.DestroyContext(&generator, nullptr);
        for (ID3D12Resource *b : back) if (b) b->Release();
        if (fg_swapchain) ffx.DestroyContext(&fg_swapchain, nullptr);
        if (swapchain) swapchain->Release();
        if (upscaler) ffx.DestroyContext(&upscaler, nullptr);
        if (xess) xe.DestroyContext(xess);
        /* a process that ends with its device open takes the game's fences along: they would stay at UINT64_MAX */
        for (Worker *w : {&up, &pr}) {
            w->list->Release();
            for (Slot &s : w->slot) s.allocator->Release();
            w->queue->Release();
        }
        IUnknown *rest[] = {up_queries, up_readback, t_hudless[0], t_hudless[1], t_final, t_scene, t_depth, t_motion, t_reactive,
                            t_up[0], t_up[1], f_scene, f_final, f_upscaled, f_read};
#endif
        for (IUnknown *u : rest) if (u) u->Release();
        ULONG left = device->Release();
        if (left) say("the device still has %lu references", left);
    }
    say(idle ? "ended in order" : "ended, the GPU was not idle in time");
    quit_now(0);
}

static void watch(uint64_t tsc_start, int64_t qpc_start)
{
    HANDLE ends[] = {stop_event, game};
    uint64_t seen = 0;
    int64_t still = 0, ticks = 0;
    for (;;) {
        DWORD r = WaitForMultipleObjects(2, ends, FALSE, TICK_MS);
        if (r != WAIT_TIMEOUT || load(link_->quit)) {
            say(r == WAIT_OBJECT_0 + 1 ? "the game has ended" : "the game asks to quit");
            SetEvent(stop_event);
            say_stats(tsc_start, qpc_start);
            shut_down(r == WAIT_OBJECT_0 + 1);
        }
        must(device->GetDeviceRemovedReason(), "device check");
        uint64_t progress;
        bool pending = frames_pending(progress);
        still = pending && progress == seen ? still + 1 : 0;
        seen = progress;
        if (still >= HANG_TICKS)
            die(LINK_FAILED, "nothing finished for 5 s: upscaling frame %u, F_UPSCALED %llu; presenting frame %u, F_READ %llu, presented %u",
                up.begun - 1, (unsigned long long)f_upscaled->GetCompletedValue(), pr.begun - 1, (unsigned long long)f_read->GetCompletedValue(), load(link_->presented));
        if (++ticks % LOG_TICKS == 0) say_stats(tsc_start, qpc_start);
    }
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    qpc_freq = f.QuadPart;
    int64_t qpc_start = step_time = qpc();
    uint64_t tsc_start = __rdtsc();
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    SetUnhandledExceptionFilter(crashed);
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc != 3) return 1;
    prefix = argv[1];
    folder.resize(32768);
    folder.resize(GetModuleFileNameW(nullptr, &folder[0], 32768));
    folder.resize(folder.rfind(L'\\') + 1);

#ifdef PACE_VULKAN
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);   /* or a scaled screen's window has the wrong size here */
#endif
    open_link(argv[2]);
    raise_priority();
    must_win(stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr), "CreateEvent");
    open_device();
    step("device");
    open_textures();
    step("shared textures");
#ifdef PACE_VULKAN
    open_vulkan();
    import_all();
    step("Vulkan");
    make_worker(up, Q_UPSCALE);
    make_worker(pr, Q_PRESENT);
    backend = {{FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK, nullptr}, vk_context};
#else
    make_worker(up, D3D12_COMMAND_QUEUE_PRIORITY_HIGH);
    make_worker(pr, D3D12_COMMAND_QUEUE_PRIORITY_NORMAL);
    backend = {{FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12, nullptr}, device};
#endif
    amd_dlls();
    step("AMD's DLLs");
    open_upscaler();
    step("upscaler");
    open_swapchain();
    make_buffers();
    step("swapchain");
    SetUnhandledExceptionFilter(crashed);   /* again: a DLL may have put its own in place */

    up.thread = start_thread(scene_thread, THREAD_PRIORITY_HIGHEST);
    pr.thread = start_thread(final_thread, THREAD_PRIORITY_HIGHEST);
    /* frames before the first are over, whatever the last helper left undone */
    if (f_upscaled->GetCompletedValue() < first_frame) must(f_upscaled->Signal(first_frame), "Signal UPSCALED");
    if (f_read->GetCompletedValue() < first_frame) must(f_read->Signal(first_frame), "Signal READ");
    store(link_->presented, first_frame);
    shown_before = load(link_->shown);
    store(link_->max_generate, max_generate);
    store(link_->most_render_w, max_w);
    store(link_->most_render_h, max_h);
    if (max_w < out_w || max_h < out_h) say("room for render sizes up to %ux%u", max_w, max_h);
    say("ready after %.0f ms", (double)(qpc() - qpc_start) * 1000 / qpc_freq);
    tell_state(LINK_READY);
    watch(tsc_start, qpc_start);
}
