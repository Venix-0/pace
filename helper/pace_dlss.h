/* NVIDIA's part of the helper, through Streamline 2.14: DLSS on every RTX card, DLSS frame generation with Reflex on RTX 40 and
   later, with MFG-Unlocker on all of them. Experimental: it has only run against tests/mock_streamline.cpp, never on an NVIDIA card. Included by pace_helper.cpp.
   Copyright (c) 2026 Venix. Written from NVIDIA's programming guides. Needs NVIDIA's sl.interposer.dll and sl.common.dll beside
   pace_helper.exe, for DLSS sl.dlss.dll and nvngx_dlss.dll, for frame generation sl.dlss_g.dll, nvngx_dlssg.dll, sl.reflex.dll and
   sl.pcl.dll; they are loaded only when one of the two is chosen.

   Manual hooking: everything uses the plain D3D12 objects but the presenting queue and the swapchain, which Streamline has to
   see. Two viewports, because upscaling and presenting are on two threads and each gives a frame's constants once. */
#include "sl.h"
#include "sl_consts.h"
#include "sl_dlss.h"
#include "sl_dlss_g.h"
#include "sl_pcl.h"
#include "sl_reflex.h"
#include "sl_security.h"
#include <mutex>

static bool dlss, dlss_g;                  /* in use */
static bool dlss_g_vsync;
static struct {
    PFun_slInit *Init;
    PFun_slShutdown *Shutdown;
    PFun_slSetD3DDevice *SetD3DDevice;
    PFun_slIsFeatureSupported *IsFeatureSupported;
    PFun_slSetFeatureLoaded *SetFeatureLoaded;
    PFun_slGetFeatureFunction *GetFeatureFunction;
    PFun_slUpgradeInterface *UpgradeInterface;
    PFun_slGetNewFrameToken *GetNewFrameToken;
    PFun_slSetConstants *SetConstants;
    PFun_slSetTagForFrame *SetTagForFrame;
    PFun_slEvaluateFeature *EvaluateFeature;
    PFun_slDLSSGetOptimalSettings *DLSSGetOptimalSettings;
    PFun_slDLSSSetOptions *DLSSSetOptions;
    PFun_slDLSSGSetOptions *DLSSGSetOptions;
    PFun_slDLSSGGetState *DLSSGGetState;
    PFun_slReflexSetOptions *ReflexSetOptions;
    PFun_slReflexSleep *ReflexSleep;
    PFun_slPCLSetMarker *PCLSetMarker;
} nv;
static std::mutex nv_lock;                 /* around the calls that are not thread safe */
static const sl::ViewportHandle VIEW_FG(0), VIEW_SR(1);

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

/* MFG-Unlocker by dashdogy (MIT licence, github.com/dashdogy/MFG-Unlocker), if its DLL is there: DLSS frame generation on RTX 20 and
   30, more than 2x on RTX 40. It changes NVIDIA's DLLs in this process while they load, so it has to come before them, and follows
   what is asked of Streamline. Its menu and its part for games without DLSS stay off: the window here never gets a key. */
static void nv_unlock(const wchar_t *gpu)
{
    std::wstring dll = folder + L"MFGUnlocker.dll", ini = folder + L"MFG-Unlocker";
    if (GetFileAttributesW(dll.c_str()) == INVALID_FILE_ATTRIBUTES || wcsstr(gpu, L"GeForce RTX 50")) return;   /* those need no help */
    CreateDirectoryW(ini.c_str(), nullptr);
    ini += L"\\RTX40MFG-UI.ini";
    static const wchar_t *const quiet[][3] = {{L"Overlay", L"FirstLaunchMenuShown", L"1"}, {L"Overlay", L"MenuOnOutputFrames", L"0"},
                                              {L"Overlay", L"ToggleKey", L"135"}, {L"SceneFeed", L"Enabled", L"0"}};   /* 135: F24 */
    for (auto &q : quiet) WritePrivateProfileStringW(q[0], q[1], q[2], ini.c_str());
    if (LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)) say("NVIDIA: MFG-Unlocker is loaded");
    else say("NVIDIA: MFGUnlocker.dll could not be loaded, error %lu", GetLastError());
}

/* What cannot run stays false: FSR and AMD's frame generation are used then. */
static void nv_open(LUID luid, bool upscale, bool generate)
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
    core(nv.SetFeatureLoaded, "slSetFeatureLoaded");
    core(nv.GetFeatureFunction, "slGetFeatureFunction");
    core(nv.UpgradeInterface, "slUpgradeInterface");
    core(nv.GetNewFrameToken, "slGetNewFrameToken");
    core(nv.SetConstants, "slSetConstants");
    core(nv.SetTagForFrame, "slSetTagForFrame");
    core(nv.EvaluateFeature, "slEvaluateFeature");
    if (!all) { say("NVIDIA: sl.interposer.dll lacks functions"); return; }

    static const sl::Feature features[] = {sl::kFeatureDLSS, sl::kFeatureDLSS_G, sl::kFeatureReflex, sl::kFeaturePCL};
    const int first = upscale ? 0 : 1, end = generate ? 4 : 1;   /* only what is chosen: the other's files may be missing */
    const wchar_t *where = folder.c_str();
    sl::Preferences p;
    p.pathsToPlugins = &where;
    p.numPathsToPlugins = 1;
    p.logMessageCallback = nv_message;
    p.flags = sl::PreferenceFlags::eDisableCLStateTracking | sl::PreferenceFlags::eUseManualHooking   /* and no downloads */
            | sl::PreferenceFlags::eUseFrameBasedResourceTagging;
    p.featuresToLoad = features + first;
    p.numFeaturesToLoad = end - first;
    p.engineVersion = "1.0";
    p.projectId = "5b0c7f0e-6c1d-4a59-9f0e-2d6b8e3a71c4";
    if (!nv_ok(nv.Init(p, sl::kSDKVersion), "slInit")) return;
    sl::AdapterInfo adapter;
    adapter.deviceLUID = (uint8_t *)&luid;
    adapter.deviceLUIDSizeInBytes = sizeof luid;
    bool has[4] = {}, set = nv_ok(nv.SetD3DDevice(device), "slSetD3DDevice");
    static const char *const names[] = {"DLSS", "frame generation", "Reflex", "PCL"};
    for (int i = first; i < end; i++) {
        sl::Result r = nv.IsFeatureSupported(features[i], adapter);
        has[i] = set && r == sl::Result::eOk;
        if (!has[i]) say("NVIDIA: %s is not available here, result %d%s", names[i], (int)r,
                         r == sl::Result::eErrorOSDisabledHWS ? ": turn on hardware-accelerated GPU scheduling in Windows" :
                         r == sl::Result::eErrorDriverOutOfDate ? ": the driver is too old" : "");
    }
    auto feature = [&](auto &f, sl::Feature id, const char *name) {
        void *at = nullptr;
        f = nv.GetFeatureFunction(id, name, at) == sl::Result::eOk ? (std::remove_reference_t<decltype(f)>)at : nullptr;
        return f != nullptr;
    };
    dlss = has[0] && feature(nv.DLSSGetOptimalSettings, sl::kFeatureDLSS, "slDLSSGetOptimalSettings")
        && feature(nv.DLSSSetOptions, sl::kFeatureDLSS, "slDLSSSetOptions");
    dlss_g = has[1] && has[2] && has[3] && feature(nv.DLSSGSetOptions, sl::kFeatureDLSS_G, "slDLSSGSetOptions")
        && feature(nv.DLSSGGetState, sl::kFeatureDLSS_G, "slDLSSGGetState")
        && feature(nv.ReflexSetOptions, sl::kFeatureReflex, "slReflexSetOptions")
        && feature(nv.ReflexSleep, sl::kFeatureReflex, "slReflexSleep")
        && feature(nv.PCLSetMarker, sl::kFeaturePCL, "slPCLSetMarker");
    if (dlss_g) {   /* frame generation refuses to run without it */
        sl::ReflexOptions o;
        o.mode = sl::ReflexMode::eLowLatency;
        dlss_g = nv_ok(nv.ReflexSetOptions(o), "slReflexSetOptions");
    }
    if (dlss) say("upscaler: DLSS");
    if (generate && !dlss_g) nv.SetFeatureLoaded(sl::kFeatureDLSS_G, false);   /* or it would still take over the swapchain */
    if (!dlss && !dlss_g) { nv.Shutdown(); nv.Shutdown = nullptr; }
}

/* Streamline has to see the presents even when only DLSS runs: it frees its memory by them. */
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
static sl::Constants nv_constants(const LinkFrame &f, const Camera &cam)
{
    double clip[2][16], unclip[2][16], view[2][16], unview[2][16], a[16], b[16], c[16];
    for (int i = 0; i < 2; i++) {
        projection_matrix(i ? cam.last : cam.lens, clip[i], unclip[i]);
        view_matrix(i ? cam.last : cam.lens, view[i], unview[i]);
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
    if (!name || !nv_ok(nv.DLSSSetOptions(VIEW_SR, best), "slDLSSSetOptions")) return false;
    say("DLSS: %ux%u to %ux%u, %s%s", w, h, out_w, out_h, name, least >= 100000 ? " (the size is outside its range)" : "");
    return true;
}

static bool dlss_upscale(ID3D12GraphicsCommandList *list, uint32_t n, const LinkFrame &f, const Camera &cam, ID3D12Resource *out)   /* out: in UNORDERED_ACCESS */
{
    static uint32_t w, h;
    std::lock_guard<std::mutex> hold(nv_lock);
    if (f.render_w != w || f.render_h != h) {
        w = h = 0;
        if (!dlss_mode(f.render_w, f.render_h)) return false;
        w = f.render_w;
        h = f.render_h;
    }
    sl::FrameToken *token;
    if (!nv_ok(nv.GetNewFrameToken(token, &n), "slGetNewFrameToken") || !nv_ok(nv.SetConstants(nv_constants(f, cam), *token, VIEW_SR), "slSetConstants")) return false;
    sl::Resource scene(sl::ResourceType::eTex2d, t_scene, D3D12_RESOURCE_STATE_COMMON), depth(sl::ResourceType::eTex2d, t_depth, D3D12_RESOURCE_STATE_COMMON),
        motion(sl::ResourceType::eTex2d, t_motion, D3D12_RESOURCE_STATE_COMMON), reactive(sl::ResourceType::eTex2d, t_reactive, D3D12_RESOURCE_STATE_COMMON),
        to(sl::ResourceType::eTex2d, out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    sl::Extent render = {0, 0, f.render_w, f.render_h}, full = {0, 0, out_w, out_h};
    const auto now = sl::ResourceLifecycle::eValidUntilEvaluate;
    sl::ResourceTag tags[] = {{&scene, sl::kBufferTypeScalingInputColor, now, &render}, {&to, sl::kBufferTypeScalingOutputColor, now, &full},
                              {&depth, sl::kBufferTypeDepth, now, &render}, {&motion, sl::kBufferTypeMotionVectors, now, &render},
                              {&reactive, sl::kBufferTypeBiasCurrentColorHint, now, &render}};
    const sl::BaseStructure *view = &VIEW_SR;
    return nv_ok(nv.SetTagForFrame(*token, VIEW_SR, tags, t_reactive ? 5 : 4, list), "slSetTagForFrame")
        && nv_ok(nv.EvaluateFeature(sl::kFeatureDLSS, *token, &view, 1, list), "slEvaluateFeature");
}

/* ------------------------------------------------------------------ frame generation and Reflex; all from the presenting thread */

static void nv_mark(uint32_t n, sl::PCLMarker marker)
{
    sl::FrameToken *token;
    if (nv.GetNewFrameToken(token, &n) == sl::Result::eOk) nv.PCLSetMarker(marker, *token);
}

/* Reflex waits here until the game should start frame n. */
static void nv_begin(uint32_t n)
{
    static bool any;
    static uint32_t begun;
    if (any && begun == n) return;
    any = true;
    begun = n;
    sl::FrameToken *token;
    if (nv.GetNewFrameToken(token, &n) != sl::Result::eOk) return;
    nv.ReflexSleep(*token);
    nv.PCLSetMarker(sl::PCLMarker::eSimulationStart, *token);
}

/* The inputs of frame n. The game overwrites depth and motion before Present is through with them: Streamline copies those. */
static bool dlss_g_inputs(ID3D12GraphicsCommandList *list, uint32_t n, const LinkFrame &f, const Camera &cam, ID3D12Resource *without_hud)
{
    sl::FrameToken *token;
    if (!nv_ok(nv.GetNewFrameToken(token, &n), "slGetNewFrameToken") || !nv_ok(nv.SetConstants(nv_constants(f, cam), *token, VIEW_FG), "slSetConstants")) return false;
    sl::Resource depth(sl::ResourceType::eTex2d, t_depth, D3D12_RESOURCE_STATE_COMMON), motion(sl::ResourceType::eTex2d, t_motion, D3D12_RESOURCE_STATE_COMMON),
        hudless(sl::ResourceType::eTex2d, without_hud, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    sl::Extent render = {0, 0, f.render_w, f.render_h}, full = {0, 0, out_w, out_h};
    sl::ResourceTag tags[] = {{&depth, sl::kBufferTypeDepth, sl::ResourceLifecycle::eOnlyValidNow, &render},
                              {&motion, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eOnlyValidNow, &render},
                              {&hudless, sl::kBufferTypeHUDLessColor, sl::ResourceLifecycle::eValidUntilPresent, &full}};
    return nv_ok(nv.SetTagForFrame(*token, VIEW_FG, tags, 3, list), "slSetTagForFrame");
}

/* Works from the next Present on. shortcut: with frame generation off Streamline's swapchain stays, which costs a copy; make a
   plain one then if that shows. */
static bool dlss_g_set(uint32_t generate)
{
    static uint32_t last = ~0u;
    if (generate == last) return true;
    sl::DLSSGOptions o;
    o.mode = generate ? sl::DLSSGMode::eOn : sl::DLSSGMode::eOff;
    o.numFramesToGenerate = std::max(generate, 1u);
    o.flags = sl::DLSSGFlags::eRetainResourcesWhenOff;
    std::lock_guard<std::mutex> hold(nv_lock);
    if (!nv_ok(nv.DLSSGSetOptions(VIEW_FG, o), "slDLSSGSetOptions")) return false;
    last = generate;
    return true;
}

/* After Present: what it showed. */
static void dlss_g_after(bool on)
{
    sl::DLSSGState s;
    bool known;
    {
        std::lock_guard<std::mutex> hold(nv_lock);
        known = nv.DLSSGGetState(VIEW_FG, s, nullptr) == sl::Result::eOk;
    }
    store(link_->shown, link_->shown + (known && on ? std::max(s.numFramesActuallyPresented, 1u) : 1));
    if (known && on && s.status != sl::DLSSGStatus::eOk) {   /* it paints the picture pink then */
        say("NVIDIA's frame generation stops: status %u", (unsigned)s.status);
        max_generate = 0;
        store(link_->max_generate, 0);
    }
}
