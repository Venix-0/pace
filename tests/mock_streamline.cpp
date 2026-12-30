/* A stand-in for NVIDIA's sl.interposer.dll, to run the helper's DLSS code on a card that has none: it checks what it is given,
   "upscales" by repeating the picture and counts frames as shown. Complaints go to pfg_helper.log as "Streamline: MOCK". The helper
   must be built with -DPACE_TEST_NVIDIA. PACE_MOCK = all (default), sr (no frame generation), refuse (DLSS stops working after 200
   frames), pink (frame generation reports a fault after 200), none (does not start), crash (takes the helper down with it). Copyright (c) 2026 Venix */
#include <windows.h>
#include <d3d12.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <map>
#include <mutex>
#include "sl.h"
#include "sl_consts.h"
#include "sl_dlss.h"
#include "sl_dlss_g.h"
#include "sl_pcl.h"
#include "sl_reflex.h"
#define API extern "C" sl::Result
using sl::Result;

struct Token : sl::FrameToken { uint32_t n = 0; operator uint32_t() const override { return n; } };
static Token tokens[8];
static std::recursive_mutex lock;
static sl::PFun_LogMessageCallback *report;
static char mode[16] = "all";
static std::map<uint32_t, uint32_t> constants[2], tags[2];   /* by frame: given, which buffer types */
static sl::DLSSOptions sr;
static sl::DLSSGOptions fg;
static bool fg_set, reflex, dead, given[2];   /* given: DLSS, frame generation */
static uint32_t evaluated, presents, marks_frame = ~0u, marks, slept = ~0u;
static DWORD present_thread;

static void wrong(const char *f, uint32_t n, uint32_t x = 0)
{
    char s[200], t[240];
    snprintf(s, sizeof s, f, x);
    snprintf(t, sizeof t, "MOCK frame %u: %s", n, s);
    if (report) report(sl::LogType::eError, t);
}
static void on_present_thread(uint32_t n)
{
    if (!present_thread) present_thread = GetCurrentThreadId();
    if (present_thread != GetCurrentThreadId()) wrong("a presenting call from another thread", n);
}

API slInit(const sl::Preferences &p, uint64_t version)
{
    GetEnvironmentVariableA("PACE_MOCK", mode, sizeof mode);
    report = p.logMessageCallback;
    if (!strcmp(mode, "crash")) TerminateProcess(GetCurrentProcess(), 3);
    if (!strcmp(mode, "none")) return Result::eErrorNoSupportedAdapterFound;
    if (version != sl::kSDKVersion || !p.projectId || !(p.flags & sl::PreferenceFlags::eUseManualHooking)
        || (p.flags & sl::PreferenceFlags::eAllowOTA) || p.renderAPI != sl::RenderAPI::eD3D12) wrong("slInit's preferences", 0);
    uint32_t has = 0;
    for (uint32_t i = 0; i < p.numFeaturesToLoad; i++) {
        sl::Feature f = p.featuresToLoad[i];
        has |= f == sl::kFeatureDLSS ? 1 : f == sl::kFeatureDLSS_G ? 2 : f == sl::kFeatureReflex ? 4 : f == sl::kFeaturePCL ? 8 : 16;
    }
    if (has != 1 && has != 14 && has != 15) wrong("the features, %u", 0, has);
    given[0] = has & 1;
    given[1] = has & 2;
    return Result::eOk;
}
API slShutdown() { char s[160]; snprintf(s, sizeof s, "MOCK shut down: %u upscaled, %u presented, last multiplier %u", evaluated, presents, fg.mode == sl::DLSSGMode::eOn ? fg.numFramesToGenerate + 1 : 1); if (report) report(sl::LogType::eWarn, s); dead = true; return Result::eOk; }
API slSetD3DDevice(void *d) { return d ? Result::eOk : Result::eErrorInvalidParameter; }
API slIsFeatureSupported(sl::Feature f, const sl::AdapterInfo &a)
{
    if (!a.deviceLUID || a.deviceLUIDSizeInBytes != 8) wrong("the adapter", 0);
    if (!given[f != sl::kFeatureDLSS]) wrong("asked for feature %u, which was not loaded", 0, f);
    return f == sl::kFeatureDLSS_G && !strcmp(mode, "sr") ? Result::eErrorOSDisabledHWS : Result::eOk;
}
API slSetFeatureLoaded(sl::Feature f, bool on) { if (f != sl::kFeatureDLSS_G || on) wrong("slSetFeatureLoaded", 0); return Result::eOk; }
API slUpgradeInterface(void **p) { return p && *p ? Result::eOk : Result::eErrorMissingInputParameter; }
API slGetNewFrameToken(sl::FrameToken *&t, const uint32_t *n)
{
    std::lock_guard<std::recursive_mutex> l(lock);
    static uint32_t at;
    if (!n) { wrong("a token without a frame number", 0); return Result::eErrorInvalidParameter; }
    if (*n != tokens[at].n) tokens[at = (at + 1) % 8].n = *n;
    t = &tokens[at];
    return Result::eOk;
}
API slSetConstants(const sl::Constants &c, const sl::FrameToken &t, const sl::ViewportHandle &v)
{
    std::lock_guard<std::recursive_mutex> l(lock);
    uint32_t n = t, id = v;
    if (id > 1) { wrong("viewport %u", n, id); return Result::eErrorInvalidParameter; }
    if (constants[id][n]++) wrong("constants twice for viewport %u", n, id);
    const float *f = &c.cameraViewToClip[0].x;   /* everything from the first matrix to the aspect ratio is plain floats */
    for (size_t i = 0; f + i <= &c.cameraAspectRatio; i++)
        if (!isfinite(f[i]) || f[i] == sl::INVALID_FLOAT) { wrong("constant %u is missing or broken", n, (uint32_t)i); break; }
    if (c.reset == sl::eInvalid || c.depthInverted == sl::eInvalid || c.cameraMotionIncluded == sl::eInvalid || c.motionVectors3D == sl::eInvalid) wrong("a yes/no constant is missing", n);
    if (fabsf(c.jitterOffset.x) > 1 || fabsf(c.jitterOffset.y) > 1 || !(c.cameraNear < c.cameraFar)) wrong("jitter or near and far", n);
    if (constants[id].size() > 64) constants[id].erase(constants[id].begin());
    return Result::eOk;
}
static ID3D12Resource *color_in, *color_out;
static sl::Extent in_size, out_size;
API slSetTagForFrame(const sl::FrameToken &t, const sl::ViewportHandle &v, const sl::ResourceTag *r, uint32_t count, sl::CommandBuffer *list)
{
    std::lock_guard<std::recursive_mutex> l(lock);
    uint32_t n = t, id = v;
    if (!list) wrong("tags without a command list", n);
    for (uint32_t i = 0; i < count; i++) {
        ID3D12Resource *b = r[i].resource ? (ID3D12Resource *)r[i].resource->native : nullptr;
        if (!b) { wrong("buffer %u is empty", n, r[i].type); return Result::eErrorInvalidParameter; }
        D3D12_RESOURCE_DESC d = b->GetDesc();
        if (!r[i].extent.width || r[i].extent.width > d.Width || r[i].extent.height > d.Height) wrong("buffer %u's size", n, r[i].type);
        if (id == 0 && r[i].type != sl::kBufferTypeHUDLessColor && r[i].lifecycle != sl::ResourceLifecycle::eOnlyValidNow) wrong("buffer %u will be overwritten", n, r[i].type);
        if (r[i].type == sl::kBufferTypeScalingInputColor) { color_in = b; in_size = r[i].extent; }
        if (r[i].type == sl::kBufferTypeScalingOutputColor) { color_out = b; out_size = r[i].extent; }
        tags[id & 1][n] |= 1u << (r[i].type & 31);
    }
    if (tags[id & 1].size() > 64) tags[id & 1].erase(tags[id & 1].begin());
    return Result::eOk;
}
static bool has(int id, uint32_t n, std::initializer_list<uint32_t> types)
{
    for (uint32_t t : types) if (!(tags[id][n] >> (t & 31) & 1)) { wrong("buffer %u is not there", n, t); return false; }
    if (!constants[id][n]) { wrong("no constants for viewport %u", n, id); return false; }
    return true;
}
API slEvaluateFeature(sl::Feature f, const sl::FrameToken &t, const sl::BaseStructure **in, uint32_t inputs, sl::CommandBuffer *cmd)
{
    std::lock_guard<std::recursive_mutex> l(lock);
    uint32_t n = t;
    if (dead || f != sl::kFeatureDLSS || inputs != 1 || !in[0]) { wrong("a wrong slEvaluateFeature", n); return Result::eErrorInvalidParameter; }
    if (!has(1, n, {sl::kBufferTypeScalingInputColor, sl::kBufferTypeScalingOutputColor, sl::kBufferTypeDepth, sl::kBufferTypeMotionVectors})) return Result::eErrorMissingInputParameter;
    if (sr.mode == sl::DLSSMode::eOff || sr.outputWidth != out_size.width || sr.outputHeight != out_size.height) wrong("DLSS options do not fit", n);
    if (++evaluated > 200 && !strcmp(mode, "refuse")) return Result::eErrorNGXFailed;
    auto list = (ID3D12GraphicsCommandList *)cmd;
    D3D12_RESOURCE_BARRIER b[2] = {};
    b[0].Transition = {color_out, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_DEST};
    b[1].Transition = {color_in, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE};
    list->ResourceBarrier(2, b);
    D3D12_TEXTURE_COPY_LOCATION to = {color_out, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}}, from = {color_in, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
    for (UINT y = 0; y < out_size.height; y += in_size.height)
        for (UINT x = 0; x < out_size.width; x += in_size.width) {
            D3D12_BOX box = {0, 0, 0, std::min(in_size.width, out_size.width - x), std::min(in_size.height, out_size.height - y), 1};
            list->CopyTextureRegion(&to, x, y, 0, &from, &box);
        }
    for (auto &x : b) std::swap(x.Transition.StateBefore, x.Transition.StateAfter);
    list->ResourceBarrier(2, b);
    return Result::eOk;
}

static Result optimal(const sl::DLSSOptions &o, sl::DLSSOptimalSettings &s)
{
    float r = o.mode == sl::DLSSMode::eDLAA ? 1 : o.mode == sl::DLSSMode::eMaxQuality ? 2.f / 3 : o.mode == sl::DLSSMode::eBalanced ? .58f : o.mode == sl::DLSSMode::eMaxPerformance ? .5f : 1.f / 3;
    s.optimalRenderWidth = (uint32_t)(o.outputWidth * r + .5f); s.optimalRenderHeight = (uint32_t)(o.outputHeight * r + .5f);
    s.renderWidthMin = r == 1 ? o.outputWidth : r < .4f ? s.optimalRenderWidth : o.outputWidth / 2; s.renderHeightMin = r == 1 ? o.outputHeight : r < .4f ? s.optimalRenderHeight : o.outputHeight / 2;
    s.renderWidthMax = r < .4f ? s.optimalRenderWidth : o.outputWidth; s.renderHeightMax = r < .4f ? s.optimalRenderHeight : o.outputHeight;
    return Result::eOk;
}
static Result sr_options(const sl::ViewportHandle &v, const sl::DLSSOptions &o) { if ((uint32_t)v != 1) wrong("DLSS options for viewport %u", 0, v); sr = o; return Result::eOk; }
static Result fg_options(const sl::ViewportHandle &v, const sl::DLSSGOptions &o)
{
    on_present_thread(0);
    if ((uint32_t)v || o.numFramesToGenerate < 1 || o.numFramesToGenerate > 5) wrong("frame generation options, %u frames", 0, o.numFramesToGenerate);
    fg = o; fg_set = true;
    return Result::eOk;
}
static Result fg_state(const sl::ViewportHandle &, sl::DLSSGState &s, const sl::DLSSGOptions *)
{
    if (!strcmp(mode, "late")) TerminateProcess(GetCurrentProcess(), 4);   /* the swapchain is there by now */
    bool on = fg_set && fg.mode == sl::DLSSGMode::eOn;
    s.numFramesToGenerateMax = 5;
    s.numFramesActuallyPresented = on ? fg.numFramesToGenerate + 1 : 1;
    s.status = on && !strcmp(mode, "pink") && presents > 200 ? sl::DLSSGStatus::eFailCommonConstantsInvalid : sl::DLSSGStatus::eOk;
    return Result::eOk;
}
static Result reflex_options(const sl::ReflexOptions &o) { reflex = o.mode != sl::ReflexMode::eOff; return Result::eOk; }
static Result reflex_sleep(const sl::FrameToken &t) { on_present_thread(t); slept = t; return Result::eOk; }
static Result marker(sl::PCLMarker m, const sl::FrameToken &t)
{
    using M = sl::PCLMarker;
    static const M order[] = {M::eSimulationStart, M::eSimulationEnd, M::eRenderSubmitStart, M::eRenderSubmitEnd, M::ePresentStart, M::ePresentEnd};
    uint32_t n = t, k = 0;
    on_present_thread(n);
    if (n != marks_frame) { if (marks_frame != ~0u && marks != 6) wrong("the frame before has %u markers", n, marks); if (slept != n) wrong("no Reflex sleep", n); marks = 0; marks_frame = n; }
    while (k < 6 && order[k] != m) k++;
    if (k != marks) wrong("marker %u is out of order", n, k);
    marks = k + 1;
    if (m == M::ePresentStart) {
        std::lock_guard<std::recursive_mutex> l(lock);
        presents++;
        if (!fg_set) wrong("Present without frame generation options", n);
        if (fg.mode == sl::DLSSGMode::eOn) {
            has(0, n, {sl::kBufferTypeDepth, sl::kBufferTypeMotionVectors, sl::kBufferTypeHUDLessColor});
            if (!reflex) wrong("Reflex is off", n);
        }
    }
    return Result::eOk;
}
API slGetFeatureFunction(sl::Feature, const char *name, void *&f)
{
    static const struct { const char *name; void *f; } all[] = {{"slDLSSGetOptimalSettings", (void *)optimal}, {"slDLSSSetOptions", (void *)sr_options}, {"slDLSSGSetOptions", (void *)fg_options},
        {"slDLSSGGetState", (void *)fg_state}, {"slReflexSetOptions", (void *)reflex_options}, {"slReflexSleep", (void *)reflex_sleep}, {"slPCLSetMarker", (void *)marker}};
    for (auto &a : all) if (!strcmp(a.name, name)) { f = a.f; return Result::eOk; }
    return Result::eErrorMissingOrInvalidAPI;
}
