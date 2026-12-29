/* Intel's part of the helper: XeSS super resolution, on any card with Shader Model 6.4. Experimental. Included by pace_helper.cpp.
   Copyright (c) 2026 Venix. Needs Intel's libxess.dll beside pace_helper.exe; it is loaded only when XeSS is chosen. */
#include "xess/xess_d3d12.h"

static xess_context_handle_t xess;         /* set: in use */
static uint32_t xess_flags;
static struct {
    decltype(&xessGetVersion) GetVersion;
    decltype(&xessD3D12CreateContext) D3D12CreateContext;
    decltype(&xessD3D12BuildPipelines) D3D12BuildPipelines;
    decltype(&xessD3D12Init) D3D12Init;
    decltype(&xessD3D12Execute) D3D12Execute;
    decltype(&xessGetOptimalInputResolution) GetOptimalInputResolution;
    decltype(&xessSetLoggingCallback) SetLoggingCallback;
    decltype(&xessDestroyContext) DestroyContext;
} xe;

static bool xe_ok(xess_result_t r, const char *what)   /* above 0: a warning */
{
    static std::atomic<int> lines;
    if (r != XESS_RESULT_SUCCESS && lines++ < 20) say("XeSS: %s: result %d", what, (int)r);
    return r >= 0;
}

static void xe_message(const char *text, xess_logging_level_t)
{
    static std::atomic<int> lines;
    if (lines++ < 20) say("XeSS: %.*s", (int)strcspn(text, "\r\n"), text);
}

static void xess_open()
{
    HMODULE dll = LoadLibraryExW((folder + L"libxess.dll").c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!dll) { say("XeSS: libxess.dll could not be loaded, error %lu", GetLastError()); return; }
    bool all = true;
    auto get = [&](auto &f, const char *name) { f = (std::remove_reference_t<decltype(f)>)(void *)GetProcAddress(dll, name); all = all && f; };
    get(xe.GetVersion, "xessGetVersion");
    get(xe.D3D12CreateContext, "xessD3D12CreateContext");
    get(xe.D3D12BuildPipelines, "xessD3D12BuildPipelines");
    get(xe.D3D12Init, "xessD3D12Init");
    get(xe.D3D12Execute, "xessD3D12Execute");
    get(xe.GetOptimalInputResolution, "xessGetOptimalInputResolution");
    get(xe.SetLoggingCallback, "xessSetLoggingCallback");
    get(xe.DestroyContext, "xessDestroyContext");
    if (!all) { say("XeSS: libxess.dll lacks functions"); return; }
    if (!xe_ok(xe.D3D12CreateContext(device, &xess), "create the context")) { xess = nullptr; return; }
    xe.SetLoggingCallback(xess, XESS_LOGGING_LEVEL_WARNING, xe_message);
    xess_flags = XESS_INIT_FLAG_LDR_INPUT_COLOR | (t_reactive ? XESS_INIT_FLAG_RESPONSIVE_PIXEL_MASK : 0);
    /* now, not at the first frame: the game takes a helper that is silent for 3 s for hung */
    if (!xe_ok(xe.D3D12BuildPipelines(xess, nullptr, true, xess_flags), "build the shaders")) { xe.DestroyContext(xess); xess = nullptr; return; }
    xess_version_t v = {};
    xe.GetVersion(&v);
    say("upscaler: XeSS %u.%u.%u", v.major, v.minor, v.patch);
}

/* The quality whose range holds the render size, and of those the one made for the nearest. */
static bool xess_quality(uint32_t w, uint32_t h)
{
    static const struct { xess_quality_settings_t q; const char *name; } all[] = {
        {XESS_QUALITY_SETTING_AA, "Native"}, {XESS_QUALITY_SETTING_ULTRA_QUALITY_PLUS, "Ultra Quality Plus"}, {XESS_QUALITY_SETTING_ULTRA_QUALITY, "Ultra Quality"},
        {XESS_QUALITY_SETTING_QUALITY, "Quality"}, {XESS_QUALITY_SETTING_BALANCED, "Balanced"}, {XESS_QUALITY_SETTING_PERFORMANCE, "Performance"},
        {XESS_QUALITY_SETTING_ULTRA_PERFORMANCE, "Ultra Performance"}};
    static int now = -1;
    const xess_2d_t out = {out_w, out_h};
    int best = -1;
    uint32_t least = ~0u;
    for (int i = 0; i < 7; i++) {
        xess_2d_t s, lo, hi;
        if (xe.GetOptimalInputResolution(xess, &out, all[i].q, &s, &lo, &hi) < 0) continue;
        uint32_t off = (uint32_t)abs((int)w - (int)s.x);
        if (w < lo.x || w > hi.x || h < lo.y || h > hi.y) off += 100000;
        if (off < least) { least = off; best = i; }
    }
    if (best < 0) return false;
    if (best != now) {
        uint64_t last = 0;                 /* nothing of it may be on the graphics card any more */
        for (Slot &s : up.slot) last = std::max(last, s.value);
        if (!wait_gpu(f_upscaled, last, up.fence_event)) return false;
        xess_d3d12_init_params_t p = {};
        p.outputResolution = out;
        p.qualitySetting = all[best].q;
        p.initFlags = xess_flags;
        now = -1;
        if (!xe_ok(xe.D3D12Init(xess, &p), "set the size")) return false;
        now = best;
    }
    say("XeSS: %ux%u to %ux%u, %s%s", w, h, out_w, out_h, all[best].name, least >= 100000 ? " (the size is outside its range)" : "");
    return true;
}

static bool xess_upscale(ID3D12GraphicsCommandList *list, const LinkFrame &f, const Camera &cam, ID3D12Resource *out)   /* out: in UNORDERED_ACCESS */
{
    static uint32_t w, h;
    if (f.render_w != w || f.render_h != h) {
        w = h = 0;
        if (!xess_quality(f.render_w, f.render_h)) return false;
        w = f.render_w;
        h = f.render_h;
    }
    ID3D12Resource *in[] = {t_scene, t_motion, t_depth, t_reactive};
    for (ID3D12Resource *t : in) if (t) barrier(list, t, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    xess_d3d12_execute_params_t p = {};
    p.pColorTexture = t_scene;
    p.pVelocityTexture = t_motion;         /* render pixels, was minus is: as XeSS wants it */
    p.pDepthTexture = t_depth;
    p.pResponsivePixelMaskTexture = t_reactive;
    p.pOutputTexture = out;
    p.jitterOffsetX = std::clamp(sane_jitter(f.jitter_x), -.5f, .5f);
    p.jitterOffsetY = std::clamp(sane_jitter(f.jitter_y), -.5f, .5f);
    p.exposureScale = 1;
    p.resetHistory = cam.reset;
    p.inputWidth = w;
    p.inputHeight = h;
    bool ok = xe_ok(xe.D3D12Execute(xess, list, &p), "upscale");
    for (ID3D12Resource *t : in) if (t) barrier(list, t, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON);
    return ok;
}
