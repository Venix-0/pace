/* NVIDIA's part of the helper: DLSS super resolution on RTX cards, through Streamline 2.14. Experimental: it has only run against
   tests/mock_streamline.cpp, never on an NVIDIA card. Frame generation stays AMD's. Included by pace_helper.cpp.
   Copyright (c) 2026 Venix. Written from NVIDIA's programming guides. Needs NVIDIA's sl.interposer.dll, sl.common.dll,
   sl.dlss.dll and nvngx_dlss.dll beside pace_helper.exe; they are loaded only when DLSS is chosen.

   Manual hooking: everything uses the plain D3D12 objects but the swapchain, which Streamline has to see. */
#include "sl.h"
#include "sl_consts.h"
#include "sl_dlss.h"
#include "sl_security.h"

static bool dlss;                          /* in use */
static struct {
    PFun_slInit *Init;
    PFun_slShutdown *Shutdown;
    PFun_slSetD3DDevice *SetD3DDevice;
    PFun_slIsFeatureSupported *IsFeatureSupported;
    PFun_slGetFeatureFunction *GetFeatureFunction;
    PFun_slUpgradeInterface *UpgradeInterface;
    PFun_slGetNewFrameToken *GetNewFrameToken;
    PFun_slSetConstants *SetConstants;
    PFun_slSetTagForFrame *SetTagForFrame;
    PFun_slEvaluateFeature *EvaluateFeature;
    PFun_slDLSSGetOptimalSettings *DLSSGetOptimalSettings;
    PFun_slDLSSSetOptions *DLSSSetOptions;
} nv;
static const sl::ViewportHandle VIEW(0);

static bool nv_ok(sl::Result r, const char *what)
{
    if (r == sl::Result::eOk || r == sl::Result::eWarnOutOfVRAM) return true;
    static std::atomic<int> lines;
    if (lines++ < 20) say("NVIDIA: %s failed, result %d", what, (int)r);
    return false;
}

static void nv_message(sl::LogType type, const char *text)
{
    static std::atomic<int> lines;
    if (type == sl::LogType::eInfo || lines++ >= 40) return;
    say("Streamline: %.*s", (int)strcspn(text, "\r\n"), text);
}

/* dlss stays false if anything is missing: FSR is used then. */
static void nv_open(LUID luid)
{
    std::wstring path = folder + L"sl.interposer.dll";
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) { say("NVIDIA: sl.interposer.dll is missing, no DLSS"); return; }
#ifndef PACE_TEST_NVIDIA
    if (!sl::security::verifyEmbeddedSignature(path.c_str())) { say("NVIDIA: sl.interposer.dll is not signed by NVIDIA, not used"); return; }
#endif
    HMODULE dll = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!dll) { say("NVIDIA: sl.interposer.dll could not be loaded, error %lu", GetLastError()); return; }
    bool all = true;
    auto core = [&](auto &f, const char *name) { f = (std::remove_reference_t<decltype(f)>)(void *)GetProcAddress(dll, name); all = all && f; };
    core(nv.Init, "slInit");
    core(nv.Shutdown, "slShutdown");
    core(nv.SetD3DDevice, "slSetD3DDevice");
    core(nv.IsFeatureSupported, "slIsFeatureSupported");
    core(nv.GetFeatureFunction, "slGetFeatureFunction");
    core(nv.UpgradeInterface, "slUpgradeInterface");
    core(nv.GetNewFrameToken, "slGetNewFrameToken");
    core(nv.SetConstants, "slSetConstants");
    core(nv.SetTagForFrame, "slSetTagForFrame");
    core(nv.EvaluateFeature, "slEvaluateFeature");
    if (!all) { say("NVIDIA: sl.interposer.dll lacks functions"); return; }

    static const sl::Feature features[] = {sl::kFeatureDLSS};
    const wchar_t *where = folder.c_str();
    sl::Preferences p;
    p.pathsToPlugins = &where;
    p.numPathsToPlugins = 1;
    p.logMessageCallback = nv_message;
    p.flags = sl::PreferenceFlags::eDisableCLStateTracking | sl::PreferenceFlags::eUseManualHooking   /* and no downloads */
            | sl::PreferenceFlags::eUseFrameBasedResourceTagging;
    p.featuresToLoad = features;
    p.numFeaturesToLoad = 1;
    p.engineVersion = "1.0";
    p.projectId = "5b0c7f0e-6c1d-4a59-9f0e-2d6b8e3a71c4";
    if (!nv_ok(nv.Init(p, sl::kSDKVersion), "slInit")) return;
    sl::AdapterInfo adapter;
    adapter.deviceLUID = (uint8_t *)&luid;
    adapter.deviceLUIDSizeInBytes = sizeof luid;
    if (nv_ok(nv.SetD3DDevice(device), "slSetD3DDevice")) {
        sl::Result r = nv.IsFeatureSupported(sl::kFeatureDLSS, adapter);
        if (r != sl::Result::eOk) say("NVIDIA: DLSS is not available here, result %d%s", (int)r, r == sl::Result::eErrorDriverOutOfDate ? ": the driver is too old" : "");
        auto feature = [&](auto &f, const char *name) {
            void *at = nullptr;
            f = nv.GetFeatureFunction(sl::kFeatureDLSS, name, at) == sl::Result::eOk ? (std::remove_reference_t<decltype(f)>)at : nullptr;
            return f != nullptr;
        };
        dlss = r == sl::Result::eOk && feature(nv.DLSSGetOptimalSettings, "slDLSSGetOptimalSettings") && feature(nv.DLSSSetOptions, "slDLSSSetOptions");
    }
    if (dlss) say("upscaler: DLSS");
    else { nv.Shutdown(); nv.Shutdown = nullptr; }
}

/* Streamline has to see the presents: it frees its memory by them. */
static void nv_wrap(void **object, const char *what)
{
    if (!nv_ok(nv.UpgradeInterface(object), what)) die(LINK_FAILED, "Streamline did not take the %s", what);
}

/* ------------------------------------------------------------------ constants */

/* Streamline multiplies row vectors, so its matrices are ours transposed. */
static void nv_matrix(const double *m, sl::float4x4 &out)
{
    for (int i = 0; i < 4; i++) out[i] = sl::float4((float)m[i], (float)m[4 + i], (float)m[8 + i], (float)m[12 + i]);
}
static void nv_multiply(const double *a, const double *b, double *out)
{
    for (int i = 0; i < 16; i++) {
        out[i] = 0;
        for (int k = 0; k < 4; k++) out[i] += a[i / 4 * 4 + k] * b[k * 4 + i % 4];
    }
}
static void nv_projection(const Lens &c, double *to_clip, double *from_clip)   /* view space: x right, y up, z forward */
{
    double a = c.far_z / (c.far_z - c.near_z), b = -c.near_z * a;
    const double p[16] = {c.sx, 0, c.ox, 0,  0, c.sy, c.oy, 0,  0, 0, a, b,  0, 0, 1, 0};
    const double q[16] = {1 / c.sx, 0, 0, -c.ox / c.sx,  0, 1 / c.sy, 0, -c.oy / c.sy,  0, 0, 0, 1,  0, 0, 1 / b, -a / b};
    memcpy(to_clip, p, sizeof p);
    memcpy(from_clip, q, sizeof q);
}
static void nv_view(const Lens &c, double *to_view, double *to_world)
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
static sl::Constants nv_constants(const LinkFrame &f, const Camera &cam)
{
    double clip[2][16], unclip[2][16], view[2][16], unview[2][16], a[16], b[16], c[16];
    for (int i = 0; i < 2; i++) {
        nv_projection(i ? cam.last : cam.lens, clip[i], unclip[i]);
        nv_view(i ? cam.last : cam.lens, view[i], unview[i]);
    }
    sl::Constants k;
    nv_matrix(clip[0], k.cameraViewToClip);
    nv_matrix(unclip[0], k.clipToCameraView);
    for (int i = 0; i < 2; i++) {          /* this frame's clip space to the last one's, and back */
        nv_multiply(unview[i], unclip[i], a);
        nv_multiply(view[1 - i], a, b);
        nv_multiply(clip[1 - i], b, c);
        nv_matrix(c, i ? k.prevClipToClip : k.clipToPrevClip);
    }
    for (int i = 0; i < 4; i++) k.clipToLensClip[i] = sl::float4(i == 0, i == 1, i == 2, i == 3);
    k.jitterOffset = {sane_jitter(f.jitter_x), sane_jitter(f.jitter_y)};
    k.mvecScale = {1.f / (float)f.render_w, 1.f / (float)f.render_h};
    k.cameraPinholeOffset = {0, 0};
    k.cameraPos = {cam.pos[0], cam.pos[1], cam.pos[2]};
    k.cameraUp = {cam.up[0], cam.up[1], cam.up[2]};
    k.cameraRight = {cam.right[0], cam.right[1], cam.right[2]};
    k.cameraFwd = {cam.forward[0], cam.forward[1], cam.forward[2]};
    k.cameraNear = cam.near_z;
    k.cameraFar = cam.far_z;
    k.cameraFOV = cam.fov;
    k.cameraAspectRatio = (float)out_w / (float)out_h;
    k.depthInverted = sl::eFalse;
    k.cameraMotionIncluded = sl::eTrue;
    k.motionVectors3D = sl::eFalse;
    k.reset = cam.reset ? sl::eTrue : sl::eFalse;
    return k;
}

/* ------------------------------------------------------------------ DLSS */

/* The mode whose range holds the render size, and of those the one made for the nearest. */
static bool dlss_mode(uint32_t w, uint32_t h)
{
    static const struct { sl::DLSSMode mode; const char *name; } modes[] = {
        {sl::DLSSMode::eDLAA, "DLAA"}, {sl::DLSSMode::eMaxQuality, "Quality"}, {sl::DLSSMode::eBalanced, "Balanced"},
        {sl::DLSSMode::eMaxPerformance, "Performance"}, {sl::DLSSMode::eUltraPerformance, "Ultra Performance"}};
    sl::DLSSOptions o, best;
    const char *name = nullptr;
    uint32_t least = ~0u;
    o.outputWidth = out_w;
    o.outputHeight = out_h;
    o.colorBuffersHDR = sl::eFalse;        /* display values */
    for (auto &m : modes) {
        sl::DLSSOptimalSettings s;
        o.mode = m.mode;
        if (nv.DLSSGetOptimalSettings(o, s) != sl::Result::eOk || !s.optimalRenderWidth) continue;
        uint32_t off = (uint32_t)abs((int)w - (int)s.optimalRenderWidth);
        if (w < s.renderWidthMin || w > s.renderWidthMax || h < s.renderHeightMin || h > s.renderHeightMax) off += 100000;
        if (off < least) { least = off; best = o; name = m.name; }
    }
    if (!name || !nv_ok(nv.DLSSSetOptions(VIEW, best), "slDLSSSetOptions")) return false;
    say("DLSS: %ux%u to %ux%u, %s%s", w, h, out_w, out_h, name, least >= 100000 ? " (the size is outside its range)" : "");
    return true;
}

static bool dlss_upscale(ID3D12GraphicsCommandList *list, uint32_t n, const LinkFrame &f, const Camera &cam, ID3D12Resource *out)   /* out: in UNORDERED_ACCESS */
{
    static uint32_t w, h;
    if (f.render_w != w || f.render_h != h) {
        w = h = 0;
        if (!dlss_mode(f.render_w, f.render_h)) return false;
        w = f.render_w;
        h = f.render_h;
    }
    sl::FrameToken *token;
    if (!nv_ok(nv.GetNewFrameToken(token, &n), "slGetNewFrameToken") || !nv_ok(nv.SetConstants(nv_constants(f, cam), *token, VIEW), "slSetConstants")) return false;
    sl::Resource scene(sl::ResourceType::eTex2d, t_scene, D3D12_RESOURCE_STATE_COMMON), depth(sl::ResourceType::eTex2d, t_depth, D3D12_RESOURCE_STATE_COMMON),
        motion(sl::ResourceType::eTex2d, t_motion, D3D12_RESOURCE_STATE_COMMON), reactive(sl::ResourceType::eTex2d, t_reactive, D3D12_RESOURCE_STATE_COMMON),
        to(sl::ResourceType::eTex2d, out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    sl::Extent render = {0, 0, f.render_w, f.render_h}, full = {0, 0, out_w, out_h};
    const auto now = sl::ResourceLifecycle::eValidUntilEvaluate;
    sl::ResourceTag tags[] = {{&scene, sl::kBufferTypeScalingInputColor, now, &render}, {&to, sl::kBufferTypeScalingOutputColor, now, &full},
                              {&depth, sl::kBufferTypeDepth, now, &render}, {&motion, sl::kBufferTypeMotionVectors, now, &render},
                              {&reactive, sl::kBufferTypeBiasCurrentColorHint, now, &render}};
    const sl::BaseStructure *view = &VIEW;
    return nv_ok(nv.SetTagForFrame(*token, VIEW, tags, t_reactive ? 5 : 4, list), "slSetTagForFrame")
        && nv_ok(nv.EvaluateFeature(sl::kFeatureDLSS, *token, &view, 1, list), "slEvaluateFeature");
}
