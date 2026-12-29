/* Intel's frame generation, XeSS-FG, with the Xe Low Latency it insists on. Any card with Shader Model 6.4: one generated frame,
   more only on Intel's own. Experimental. Included by pace_helper.cpp. Copyright (c) 2026 Venix.
   Needs Intel's libxess_fg.dll and libxell.dll beside pace_helper.exe; they are loaded only when it is chosen.

   It brings a swapchain of its own that generates and paces inside Present. A frame's id, for both libraries, is its number + 1. */
#include "xess_fg/xefg_swapchain_d3d12.h"
#include "xell/xell_d3d12.h"
#ifdef PACE_TEST_GENERATED
#include "xess_fg/xefg_swapchain_debug.h"
#endif

static xefg_swapchain_handle_t xefg;       /* set: in use */
static xell_context_handle_t xell;
static uint32_t xefg_begun;                /* the id XeLL has been told of */
static struct {
    decltype(&xefgSwapChainGetVersion) GetVersion;
    decltype(&xefgSwapChainD3D12CreateContext) CreateContext;
    decltype(&xefgSwapChainSetLoggingCallback) SetLoggingCallback;
    decltype(&xefgSwapChainSetLatencyReduction) SetLatencyReduction;
    decltype(&xefgSwapChainGetProperties) GetProperties;
    decltype(&xefgSwapChainD3D12BuildPipelines) BuildPipelines;
    decltype(&xefgSwapChainD3D12InitFromSwapChainDesc) Init;
    decltype(&xefgSwapChainD3D12GetSwapChainPtr) GetSwapChainPtr;
    decltype(&xefgSwapChainTagFrameConstants) TagFrameConstants;
    decltype(&xefgSwapChainD3D12TagFrameResource) TagFrameResource;
    decltype(&xefgSwapChainSetPresentId) SetPresentId;
    decltype(&xefgSwapChainSetEnabled) SetEnabled;
    decltype(&xefgSwapChainSetNumInterpolatedFrames) SetNumInterpolatedFrames;
    decltype(&xefgSwapChainGetLastPresentStatus) GetLastPresentStatus;
    decltype(&xefgSwapChainDestroy) Destroy;
    decltype(&xellD3D12CreateContext) LLCreateContext;
    decltype(&xellSetSleepMode) LLSetSleepMode;
    decltype(&xellSleep) LLSleep;
    decltype(&xellAddMarkerData) LLAddMarkerData;
    decltype(&xellDestroyContext) LLDestroyContext;
} xf;

static bool xf_ok(int r, const char *what)   /* above 0: a warning */
{
    static std::atomic<int> lines;
    if (r && lines++ < 20) say("XeSS-FG: %s: result %d", what, r);
    return r >= 0;
}

static void xf_message(const char *text, xefg_swapchain_logging_level_t, void *)
{
    static std::atomic<int> lines;
    if (lines++ < 20) say("XeSS-FG: %.*s", (int)strcspn(text, "\r\n"), text);
}

static void xefg_close()   /* nothing may refer to the swapchain any more. Intel: XeLL goes last */
{
    if (xefg) xf_ok(xf.Destroy(xefg), "end");
    if (xell) xf.LLDestroyContext(xell);
    xefg = nullptr;
    xell = nullptr;
}

static bool xefg_load()
{
    HMODULE dll[2];
    static const wchar_t *const names[2] = {L"libxell.dll", L"libxess_fg.dll"};
    for (int i = 0; i < 2; i++) {
        dll[i] = LoadLibraryExW((folder + names[i]).c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!dll[i]) { say("XeSS-FG: %ls could not be loaded, error %lu", names[i], GetLastError()); return false; }
    }
    bool all = true;
    auto get = [&](auto &f, int from, const char *name) { f = (std::remove_reference_t<decltype(f)>)(void *)GetProcAddress(dll[from], name); all = all && f; };
    get(xf.GetVersion, 1, "xefgSwapChainGetVersion");
    get(xf.CreateContext, 1, "xefgSwapChainD3D12CreateContext");
    get(xf.SetLoggingCallback, 1, "xefgSwapChainSetLoggingCallback");
    get(xf.SetLatencyReduction, 1, "xefgSwapChainSetLatencyReduction");
    get(xf.GetProperties, 1, "xefgSwapChainGetProperties");
    get(xf.BuildPipelines, 1, "xefgSwapChainD3D12BuildPipelines");
    get(xf.Init, 1, "xefgSwapChainD3D12InitFromSwapChainDesc");
    get(xf.GetSwapChainPtr, 1, "xefgSwapChainD3D12GetSwapChainPtr");
    get(xf.TagFrameConstants, 1, "xefgSwapChainTagFrameConstants");
    get(xf.TagFrameResource, 1, "xefgSwapChainD3D12TagFrameResource");
    get(xf.SetPresentId, 1, "xefgSwapChainSetPresentId");
    get(xf.SetEnabled, 1, "xefgSwapChainSetEnabled");
    get(xf.SetNumInterpolatedFrames, 1, "xefgSwapChainSetNumInterpolatedFrames");
    get(xf.GetLastPresentStatus, 1, "xefgSwapChainGetLastPresentStatus");
    get(xf.Destroy, 1, "xefgSwapChainDestroy");
    get(xf.LLCreateContext, 0, "xellD3D12CreateContext");
    get(xf.LLSetSleepMode, 0, "xellSetSleepMode");
    get(xf.LLSleep, 0, "xellSleep");
    get(xf.LLAddMarkerData, 0, "xellAddMarkerData");
    get(xf.LLDestroyContext, 0, "xellDestroyContext");
    if (!all) say("XeSS-FG: Intel's DLLs lack functions");
    return all;
}

/* The swapchain and everything behind it. false: nothing is left of it, another engine can take the window. */
static bool xefg_open(HWND window, const DXGI_SWAP_CHAIN_DESC1 &d, IDXGIFactory2 *factory)
{
    if (!xefg_load()) return false;
    if (!xf_ok(xf.CreateContext(device, &xefg), "create the context")) { xefg = nullptr; return false; }
    xf.SetLoggingCallback(xefg, XEFG_SWAPCHAIN_LOGGING_LEVEL_WARNING, xf_message, nullptr);
    xell_sleep_params_t sleep = {};
    sleep.bLowLatencyMode = 1;             /* without it no frame is generated */
    xefg_swapchain_properties_t can = {};
    xefg_swapchain_d3d12_init_params_t p = {};
    /* The interface is interpolated with the rest, as Intel advises; the HUD-less picture still helps. */
    p.uiMode = XEFG_SWAPCHAIN_UI_MODE_AUTO;
    bool ok = xf_ok(xf.LLCreateContext(device, &xell), "create Xe Low Latency") && xf_ok(xf.LLSetSleepMode(xell, &sleep), "turn Xe Low Latency on")
           && xf_ok(xf.SetLatencyReduction(xefg, xell), "take Xe Low Latency") && xf_ok(xf.GetProperties(xefg, &can), "ask what it can") && can.maxSupportedInterpolations;
    p.maxInterpolatedFrames = max_generate = std::min(can.maxSupportedInterpolations, LINK_FG_AUTO - 1u);
    ok = ok && xf_ok(xf.BuildPipelines(xefg, nullptr, true, p.initFlags), "build the shaders")
            && xf_ok(xf.Init(xefg, window, &d, nullptr, pr.queue, factory, &p), "make the swapchain")
            && xf_ok(xf.GetSwapChainPtr(xefg, IID_PPV_ARGS(&swapchain)), "hand out the swapchain");
    if (!ok) {
        swapchain = nullptr;
        max_generate = 0;
        xefg_close();
        return false;
    }
#ifdef PACE_TEST_GENERATED   /* link_test 7 looks at them */
    auto debug = (decltype(&xefgSwapChainEnableDebugFeature))(void *)GetProcAddress(GetModuleHandleW(L"libxess_fg.dll"), "xefgSwapChainEnableDebugFeature");
    xf_ok(debug(xefg, XEFG_SWAPCHAIN_DEBUG_FEATURE_SHOW_ONLY_INTERPOLATION, 1, nullptr), "show only generated frames");
#endif
    xefg_swapchain_version_t v = {};
    xf.GetVersion(&v);
    say("frame generation: XeSS-FG %u.%u.%u, up to %ux", v.major, v.minor, v.patch, max_generate + 1);
    return true;
}

/* ------------------------------------------------------------------ one frame; all from the presenting thread */

static void xefg_mark(uint32_t id, xell_latency_marker_type_t marker) { xf_ok(xf.LLAddMarkerData(xell, id, marker), "marker"); }

/* XeLL waits here until the game should start frame id. */
static void xefg_begin(uint32_t id)
{
    if (xefg_begun == id) return;
    xefg_begun = id;
    xf_ok(xf.LLSleep(xell, id), "sleep");
    xefg_mark(id, XELL_SIMULATION_START);
}

/* The game overwrites depth and motion before Present is through with them: the library copies those. */
static bool xefg_inputs(ID3D12GraphicsCommandList *list, uint32_t id, const LinkFrame &f, const Camera &cam, ID3D12Resource *without_hud)
{
    xefg_swapchain_frame_constant_data_t k = {};
    double to_clip[16], from_clip[16], to_view[16], to_world[16];
    Lens lens = cam.lens;
    for (int i = 0; i < 3; i++) lens.eye[i] = cam.pos[i];   /* the frame's own eye moves along with it, the world must not */
    projection_matrix(lens, to_clip, from_clip);
    view_matrix(lens, to_view, to_world);
    for (int i = 0; i < 16; i++) {         /* row vectors, as in DirectXMath: ours transposed */
        k.projectionMatrix[i] = (float)to_clip[i % 4 * 4 + i / 4];
        k.viewMatrix[i] = (float)to_view[i % 4 * 4 + i / 4];
    }
    k.jitterOffsetX = std::clamp(sane_jitter(f.jitter_x), -.5f, .5f);
    k.jitterOffsetY = std::clamp(sane_jitter(f.jitter_y), -.5f, .5f);
    k.motionVectorScaleX = k.motionVectorScaleY = 1;   /* render pixels, was minus is */
    k.resetHistory = cam.reset;
    if (!xf_ok(xf.TagFrameConstants(xefg, id, &k), "take the camera")) return false;
    const xefg_swapchain_2d_t none = {0, 0}, render = {f.render_w, f.render_h}, full = {out_w, out_h};
    const xefg_swapchain_d3d12_resource_data_t in[] = {
        {XEFG_SWAPCHAIN_RES_DEPTH, XEFG_SWAPCHAIN_RV_ONLY_NOW, none, render, t_depth, D3D12_RESOURCE_STATE_COMMON},
        {XEFG_SWAPCHAIN_RES_MOTION_VECTOR, XEFG_SWAPCHAIN_RV_ONLY_NOW, none, render, t_motion, D3D12_RESOURCE_STATE_COMMON},
        {XEFG_SWAPCHAIN_RES_HUDLESS_COLOR, XEFG_SWAPCHAIN_RV_UNTIL_NEXT_PRESENT, none, full, without_hud, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE}};
    for (auto &r : in) if (!xf_ok(xf.TagFrameResource(xefg, list, id, &r), "take a picture")) return false;
    return true;
}

static bool xefg_set(uint32_t generate)    /* from the next Present on */
{
    static uint32_t on = 0, number = ~0u;
    if (generate && generate != number) {
        if (!xf_ok(xf.SetNumInterpolatedFrames(xefg, generate), "set the multiplier")) return false;
        number = generate;
    }
    if (on != (generate != 0)) {
        if (!xf_ok(xf.SetEnabled(xefg, generate != 0), "turn on or off")) return false;
        on = generate != 0;
    }
    return true;
}

static uint32_t xefg_shown()               /* by the last Present */
{
    static int bad;
    xefg_swapchain_present_status_t s = {};
    if (xf.GetLastPresentStatus(xefg, &s) < 0) return 1;
    bad = s.isFrameGenEnabled && s.frameGenResult < 0 ? bad + 1 : 0;
    if (bad == 1) { pr.failures++; xf_ok(s.frameGenResult, "generate a frame"); }
    if (bad == 60) {
        say("XeSS-FG failed 60 times in a row: no frame generation any more");
        max_generate = 0;
        store(link_->max_generate, 0);
    }
    return std::max(s.framesPresented, 1u);
}
