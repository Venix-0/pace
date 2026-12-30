// The game's side of the link to pace_helper.exe: makes the pictures the helper needs, puts the upscaled one into the back
// buffer and paces the game. Copyright (c) 2026 Venix. The sharpening is AMD's; its licence is at HLSL_SHARPEN.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include "pace_bridge.h"
#include <d3d11_4.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void no_log(const char *fmt, ...) { (void)fmt; }
static void (*g_log)(const char *fmt, ...) = no_log;
static ID3D11Device *g_dev;
static ID3D11DeviceContext4 *g_ctx;
static HWND g_game_window;   // kept after pfg_stop for the fallback
static UINT g_w, g_h;
#include "pace_link_game.h"

#define DROP(p) do { if (p) { IUnknown_Release((IUnknown *)(p)); (p) = NULL; } } while (0)
#define RES(t) ((ID3D11Resource *)(t))

// ---- Shaders. Threads run over whole pictures; everything outside a gun or a lens leaves after one or two reads.
static const char HLSL_COMMON[] =
"cbuffer C : register(b0) { float4 row[3]; float2 jitter; uint2 render, last, output; uint mode; float sharp; float2 range; };\n"
"float lum(float3 c) { return dot(c, float3(.2126, .7152, .0722)); }\n"
"bool inside(int2 p) { return all(p >= 0) && all(p < int2(render)); }\n"
"int2 hold(int2 p, uint2 size) { return clamp(p, 0, int2(size) - 1); }\n"
"static const int2 AXIS[4] = { int2(1, 0), int2(0, 1), int2(1, 1), int2(1, -1) };\n";

static const char HLSL_MOTION[] =   // row: from (pixel, depth, 1) to the last frame's pixel x w, y w, w
"Texture2D<float> depth : register(t0); RWTexture2D<float> o_depth : register(u0); RWTexture2D<float2> o_motion : register(u1);\n"
"[numthreads(8,8,1)] void main(uint2 id : SV_DispatchThreadID) {\n"
"  if (any(id >= render)) return;\n"
"  uint2 p = min(id, last);\n"
"  float4 v = float4(p + .5 - jitter, saturate((depth[p] - range.x) * range.y), 1);\n"
"  float3 q = float3(dot(row[0], v), dot(row[1], v), dot(row[2], v));\n"
"  o_depth[id] = v.z;\n"
"  o_motion[id] = q.z > 0 ? q.xy / q.z - v.xy : 0;\n"
"}\n";

// A line, of a reticle or a dot, has something clearer on both sides of it, whatever its direction; the edge of a scope's rim or
// a shadow in the lens has that on one side only. So a pixel is held against the clearer of the two sides' worse one, in the best
// of four directions. clear(p): how much of the world comes through there, 0 to 1, or below 0 where something solid ends the view:
// over a sight's thin rim there is the sky, and the dark border of its glass is no line. next: the step after s
#define HLSL_BESIDE(name, clear, next) \
"float " name "(int2 p, int reach, uint2 size) {\n" \
"  float best = 0;\n" \
"  [unroll] for (int a = 0; a < 4; a++) {\n" \
"    float2 side = 0, open = 1;\n" \
"    [loop] for (int s = 1; s <= reach; s = " next ") {\n" \
"      float2 v = float2(" clear "(hold(p + s * AXIS[a], size)), " clear "(hold(p - s * AXIS[a], size)));\n" \
"      open *= v >= 0; side = max(side, v * open);\n" \
"    }\n" \
"    best = max(best, min(side.x, side.y));\n" \
"  }\n" \
"  return best;\n" \
"}\n"
#define HLSL_LENS   /* the scene through a scope's lens: what a white one gives more than a black one */ \
"float lens_clear(int2 p) { float4 w = white[p]; return w.a > .01 ? max(0, lum(w.rgb - black[p].rgb)) : 0; }\n" \
HLSL_BESIDE("lens_beside", "lens_clear", "s * 2")
#define HLSL_SEEN \
"bool seen(int2 p) { float d = gun_d[p]; return d < 1 && abs(saturate((d - range.x) * range.y) - scene_d[p]) < .015; }\n"
#define LINE ".25"   // so much less comes through a line than beside it

static const char HLSL_MARK[] =   // 1 a line, 2 glass that is seen, 4 a line of the gun's glass
"Texture2D<float4> gun_c : register(t0); Texture2D<float> gun_d : register(t1), scene_d : register(t2);\n"
"Texture2D<float4> white : register(t3), black : register(t4); RWTexture2D<uint> o : register(u0);\n"
HLSL_SEEN
"float gun_clear(int2 p) { float a = gun_c[p].a; return a > 1 ? -1 : 1 - a; }\n"
HLSL_BESIDE("gun_beside", "gun_clear", "s + 1") HLSL_LENS
"[numthreads(8,8,1)] void main(int2 id : SV_DispatchThreadID) {\n"
"  if (!inside(id)) return;\n"
"  uint m = 0;\n"
"  float a = gun_c[id].a;\n"
"  if (a > 1. / 255 && a <= 1 && seen(id)) m = a > " LINE " && gun_beside(id, 8, render) - (1 - a) > " LINE " ? 7 : 2;\n"
"  if (white[id].a > .01) {\n"
"    float beside = lens_beside(id, 8, render);\n"
"    if (beside > .002 && lens_clear(id) < .6 * beside) m |= 1;\n"
"  }\n"
"  o[id] = m;\n"
"}\n";

static const char HLSL_SPREAD[] =   // the pixels around a line: mode 0 two, 1 one and of the second ones a line's bright border
"Texture2D<uint> marks : register(t0); Texture2D<float4> scene : register(t1); RWTexture2D<uint> o : register(u0);\n"
"uint line_at(int2 p) { return inside(p) ? marks[p] & 1 : 0; }\n"
"float bright(int2 p) { return lum(scene[hold(p, render)].rgb); }\n"
"[numthreads(8,8,1)] void main(int2 id : SV_DispatchThreadID) {\n"
"  if (!inside(id)) return;\n"
"  uint m = marks[id];\n"
"  [unroll] for (int k = 0; k < 4; k++) {\n"
"    int2 to = k & 2 ? -AXIS[k & 1] : AXIS[k & 1];\n"
"    uint second = line_at(id + 2 * to);\n"
"    if (second && mode == 1) second = bright(id) > 1.1 * bright(id - to) + .01;\n"
"    m |= line_at(id + to) | second;\n"
"  }\n"
"  o[id] = m;\n"
"}\n";

static const char HLSL_FILL[] =   // a line gets the colours met first in eight directions, the nearer the more
"Texture2D<uint> marks : register(t0); Texture2D<float4> scene : register(t1);\n"
"RWTexture2D<float4> o_scene : register(u0); RWTexture2D<float> o_reactive : register(u1);\n"
"[numthreads(8,8,1)] void main(int2 id : SV_DispatchThreadID) {\n"
"  if (!inside(id)) return;\n"
"  uint m = marks[id];\n"
"  float4 found = 0;\n"
"  if (m & 1) for (int k = 0; k < 8; k++) {\n"
"    int2 to = k & 4 ? -AXIS[k & 3] : AXIS[k & 3], p = id + to;\n"
"    int far = 1;\n"
"    while (far < 8 && inside(p) && (marks[p] & 1)) { p += to; far++; }\n"
"    if (inside(p) && !(marks[p] & 1)) found += float4(scene[p].rgb, 1) / (far * far * dot(to, to));\n"
"  }\n"
"  if (found.a > 0) o_scene[id] = float4(found.rgb / found.a, scene[id].a);\n"
"  o_reactive[id] = found.a > 0 || (m & 2) ? .9 : 0;\n"   // .9 is the most AMD advises
"}\n";

// RCAS of FidelityFX Super Resolution 1 (FsrRcasF in ffx_fsr1.h), shortened to this case.
// Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation
// files(the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy,
// modify, merge, publish, distribute, sublicense, and / or sell copies of the Software, and to permit persons to whom the
// Software is furnished to do so, subject to the following conditions :
// The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
// WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.IN NO EVENT SHALL THE AUTHORS OR
// COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
// ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
static const char HLSL_SHARPEN[] =
"Texture2D<float4> src : register(t0); RWTexture2D<float4> o : register(u0);\n"
"float3 at(int2 p) { return src[hold(p, output)].rgb; }\n"
"[numthreads(8,8,1)] void main(int2 id : SV_DispatchThreadID) {\n"
"  if (any(id >= int2(output))) return;\n"
"  float3 b = at(id - int2(0, 1)), d = at(id - int2(1, 0)), e = src[id].rgb, f = at(id + int2(1, 0)), h = at(id + int2(0, 1));\n"
"  float3 mn4 = min(min(b, d), min(f, h)), mx4 = max(max(b, d), max(f, h));\n"
"  float3 hit_min = min(mn4, e) * rcp(4 * mx4), hit_max = (1 - max(mx4, e)) * rcp(4 * mn4 - 4);\n"
"  float3 lobes = max(-hit_min, hit_max);\n"
"  float lobe = max(-(.25 - 1. / 16), min(max(lobes.r, max(lobes.g, lobes.b)), 0)) * sharp;\n"
"  o[id] = float4((lobe * (b + d + h + f) + e) * rcp(4 * lobe + 1), 1);\n"
"}\n";

// The gun and the scope's reticle over the upscaled picture, on the output pixels. What Arma does to colours after drawing them is
// not in our own drawings, so the render picture says how a place looks and the drawing at output size only what is finer.
static const char HLSL_OVER[] =
"Texture2D<float4> under : register(t0), out_c : register(t1); Texture2D<float> out_d : register(t2);\n"
"Texture2D<float4> gun_c : register(t3); Texture2D<float> gun_d : register(t4), scene_d : register(t5);\n"
"Texture2D<float4> whole : register(t6), filled : register(t7); Texture2D<uint> marks : register(t8);\n"   // whole: from before the fill
"Texture2D<float4> white : register(t9), black : register(t10); RWTexture2D<float4> o : register(u0);\n"   // nothing bound reads as 0: no lens
HLSL_SEEN HLSL_LENS
"float out_clear(int2 p) { float a = out_c[p].a; return a > 1 ? -1 : 1 - a; }\n"
HLSL_BESIDE("out_beside", "out_clear", "s + 1")
"float depth_at(int2 p) { return out_d[hold(p, output)]; }\n"
"float blur(float2 e) { return exp(-1.5 * dot(e, e)); }\n"   // e in render pixels, the same for both pictures
"float4 opaque(int2 id, float2 q) {\n"   // q: this pixel's place in the render picture
"  float2 per = float2(output) / render;\n"
"  float d = out_d[id], least = 1, off[9]; int i;\n"
// depth is a plane on the screen for every flat surface: the flatter side of each direction gives it, and only what lies on it counts
"  float2 up = float2(depth_at(id + int2(1, 0)), depth_at(id + int2(0, 1))) - d, down = d - float2(depth_at(id - int2(1, 0)), depth_at(id - int2(0, 1)));\n"
"  float2 slope = clamp(abs(up) < abs(down) ? up : down, -.001, .001);\n"
"  [loop] for (i = 0; i < 9; i++) {\n"
"    int2 p = int2(floor(q)) + int2(i % 3, i / 3) - 1;\n"
"    off[i] = inside(p) && gun_c[p].a > 1 && seen(p) ? abs(gun_d[p] - d - dot(slope, (p + .5 - q) * per)) : 1;\n"
"    least = min(least, off[i]);\n"
"  }\n"
"  if (least >= 1) return 0;\n"
"  float near = 1.5 * least + .5 * dot(abs(slope), per) + 4. / 16777216;\n"
"  float3 shown = 0, drawn = 0, fine = 0; float n = 0, m = 0; float2 low = 99, high = -99;\n"
"  [loop] for (i = 0; i < 9; i++) if (off[i] <= near) {\n"
"    int2 p = int2(floor(q)) + int2(i % 3, i / 3) - 1;\n"
"    float3 s = whole[p].rgb, h = gun_c[p].rgb;\n"
"    float2 both = log2(float2(lum(s), lum(h)) + 1. / 1024);\n"
"    float t = blur(p + .5 - q);\n"
"    shown += t * s; drawn += t * h; n += t;\n"
"    low = min(low, both); high = max(high, both);\n"
"  }\n"
"  [loop] for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) {\n"
"    float4 c = out_c[hold(id + int2(x, y), output)];\n"
"    if (c.a <= 1 || abs(depth_at(id + int2(x, y)) - d - dot(slope, float2(x, y))) > near) continue;\n"
"    float t = blur(float2(x, y) / per);\n"
"    fine += t * c.rgb; m += t;\n"
"  }\n"
"  fine /= m; drawn /= n;\n"
"  float2 span = high - low;\n"   // how much of a contrast Arma leaves
"  float keep = span.y > .1 ? saturate(span.x / span.y) : 1;\n"
"  keep *= saturate(1 - 3 * abs(log2((lum(fine) + 1e-4) / (lum(drawn) + 1e-4))));\n"   // some shaders read the wrong place at output size: not from those
"  return float4(shown / n * pow(clamp((out_c[id].rgb + 1e-4) / (fine + 1e-4), .25, 4), keep), 1);\n"
"}\n"
"float4 glass(int2 id, float2 q, float4 c) {\n"   // its lines; the smooth part is in the upscaled picture already
"  float beside = out_beside(id, 16, output), cover = (beside - (1 - c.a)) / max(beside, 1e-3);\n"
"  if (beside - (1 - c.a) <= " LINE ") return 0;\n"
"  float3 shown = 1e-3, drawn = 1e-3;\n"
"  [loop] for (int y = -3; y <= 3; y++) for (int x = -3; x <= 3; x++) {\n"
"    int2 p = int2(floor(q)) + int2(x, y);\n"
"    if (!inside(p) || !(marks[p] & 4)) continue;\n"
"    float4 g = gun_c[p];\n"
"    shown += g.a * max(0, whole[p].rgb - filled[p].rgb * (1 - g.a)); drawn += g.a * g.rgb;\n"
"  }\n"
"  return float4(saturate(c.rgb / c.a * shown / drawn) * cover, cover);\n"
"}\n"
"[numthreads(8,8,1)] void main(int2 id : SV_DispatchThreadID) {\n"
"  if (any(id >= int2(output))) return;\n"
"  float4 c = out_c[id], g = 0;\n"
"  float2 q = (id + .5) * render / output + jitter;\n"
"  float dark = 1;\n"
"  if (white[id].a > .01) {\n"
"    float beside = lens_beside(id, 16, output), mine = lens_clear(id);\n"
"    if (mine < .95 * beside) dark = max(0, mine / beside);\n"
"  }\n"
"  if (c.a > 1) g = opaque(id, q);\n"
"  else if (c.a > " LINE ") g = glass(id, q, c);\n"
"  if (g.a > 0 || dark < 1) o[id] = float4((under[id].rgb * (1 - g.a) + g.rgb) * dark, 1);\n"
"}\n";

enum { S_MOTION, S_SHARPEN, S_MARK, S_SPREAD, S_FILL, S_OVER, S_COUNT };
static const struct { const char *name, *code; } SHADER[S_COUNT] = {
    {"motion", HLSL_MOTION}, {"sharpening", HLSL_SHARPEN}, {"scope lines", HLSL_MARK}, {"scope spread", HLSL_SPREAD}, {"scope fill", HLSL_FILL}, {"gun and lens", HLSL_OVER}};
typedef struct {   // the shaders' cbuffer C
    float row[12], jitter[2];
    UINT render[2], last[2], output[2], mode;
    float sharp, range[2];   // the depth the world starts at, 1 / how much of 0..1 it has
} Constants;
_Static_assert(sizeof(Constants) % 16 == 0 && offsetof(Constants, last) == 64, "cbuffer layout");

// ---- Pictures. P_UP0 and P_UP1 stay next to each other
enum { P_FINAL, P_SCENE, P_DEPTH, P_MOTION, P_REACTIVE, P_UP0, P_UP1, P_SHARED,   // the link's
       P_WORK = P_SHARED, P_WHOLE, P_MARKS, P_SPREAD, P_COUNT };                  // the next back buffer; SCENE before the fill; line marks
static ID3D11Texture2D *g_t[P_COUNT];
static HANDLE g_t_h[P_SHARED];
static ID3D11ShaderResourceView *g_srv[P_COUNT];
static ID3D11UnorderedAccessView *g_uav[P_COUNT];
static DXGI_FORMAT g_fmt;
static ID3D11Texture2D *g_depth;   // the game's, copied: it may be bound as depth target
static ID3D11ShaderResourceView *g_depth_srv;
static int g_depth_ok;   // it holds this frame's
static D3D11_TEXTURE2D_DESC g_depth_desc;
static ID3D11ComputeShader *g_shader[S_COUNT];
static ID3D11Buffer *g_shader_in;
static int g_layers_ok, g_reactive_clean;

// ---- The frame
static int g_active;
static uint32_t g_frame;              // the one being made; its fence value is g_frame + 1
static int g_scene, g_had_scene;      // this frame has been through pfg_take_scene_from; so had the last one
static int g_begun, g_writable, g_first;   // the jitter was asked for or the scene came; the helper is done with the pictures; a new helper's first
static int g_upscale, g_upscale_next, g_upscale_changed;
static UINT g_render_w, g_render_h, g_rw_next, g_rh_next;
static float g_jx, g_jy;
static double g_camera[16], g_camera_was[16];
static int g_vpd_set;
static float g_range[2] = {0, 1};
static volatile LONG64 g_mark;
static int (*g_motion)(ID3D11Resource *, float, float);
static ID3D11ShaderResourceView *g_gun[4], *g_lens[4];
static HWND g_child;
static wchar_t g_gpu[128];

// ---- Settings
static int g_fill = 2, g_latency_cap = 1, g_steady, g_vsync = 1;
static uint32_t g_limit;
static UINT g_expect_w, g_expect_h, g_too_big;   // the render size the helper makes room for; scene frames in a row that were larger
static float g_sharp, g_cap;

// ---- Figures
static double g_scene_ms, g_pre_ms, g_wait_ms;
static unsigned g_time_frames, g_queued, g_queue_frames, g_timeouts;

static double ms_now(void) {
    static double per;
    LARGE_INTEGER t;
    if (per == 0) { QueryPerformanceFrequency(&t); per = 1000.0 / (double)t.QuadPart; }
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * per;
}
static void once(int *said, const char *what) {
    if (!*said) g_log("Pace: %s", what);
    *said = 1;
}
static DXGI_FORMAT plain(DXGI_FORMAT f) {   // without sRGB or typeless; the pictures hold display values and are written by compute shaders
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default: return f;
    }
}
static D3D11_TEXTURE2D_DESC texture_desc(ID3D11Resource *r) {
    D3D11_TEXTURE2D_DESC d;
    ID3D11Texture2D_GetDesc((ID3D11Texture2D *)r, &d);
    return d;
}
static void copy(ID3D11Resource *to, ID3D11Resource *from) { ID3D11DeviceContext4_CopyResource(g_ctx, to, from); }
static void copy_part(int to, UINT x, UINT y, ID3D11Resource *from, UINT fx, UINT fy, UINT w, UINT h) {
    D3D11_BOX b = {fx, fy, 0, fx + w, fy + h, 1};
    ID3D11DeviceContext4_CopySubresourceRegion(g_ctx, RES(g_t[to]), 0, x, y, 0, from, 0, &b);
}

// ---- Compute passes, and the game's compute state around them
enum { CS_SRVS = 11, CS_UAVS = 2 };
static struct {
    ID3D11ComputeShader *cs;
    ID3D11ClassInstance *inst[256];
    UINT insts, first, count;
    ID3D11ShaderResourceView *srv[CS_SRVS];
    ID3D11UnorderedAccessView *uav[CS_UAVS];
    ID3D11Buffer *cb;
} g_kept;
static void state_keep(void) {
    g_kept.insts = 256;
    ID3D11DeviceContext4_CSGetShader(g_ctx, &g_kept.cs, g_kept.inst, &g_kept.insts);
    ID3D11DeviceContext4_CSGetShaderResources(g_ctx, 0, CS_SRVS, g_kept.srv);
    ID3D11DeviceContext4_CSGetUnorderedAccessViews(g_ctx, 0, CS_UAVS, g_kept.uav);
    ID3D11DeviceContext4_CSGetConstantBuffers1(g_ctx, 0, 1, &g_kept.cb, &g_kept.first, &g_kept.count);
    ID3D11DeviceContext4_CSSetConstantBuffers(g_ctx, 0, 1, &g_shader_in);
}
static void state_back(void) {
    static const UINT keep[CS_UAVS] = {~0u, ~0u};   // the counters of append buffers
    ID3D11DeviceContext4_CSSetShader(g_ctx, g_kept.cs, g_kept.inst, g_kept.insts);
    ID3D11DeviceContext4_CSSetUnorderedAccessViews(g_ctx, 0, CS_UAVS, g_kept.uav, keep);
    ID3D11DeviceContext4_CSSetShaderResources(g_ctx, 0, CS_SRVS, g_kept.srv);
    if (g_kept.cb) ID3D11DeviceContext4_CSSetConstantBuffers1(g_ctx, 0, 1, &g_kept.cb, &g_kept.first, &g_kept.count);
    else ID3D11DeviceContext4_CSSetConstantBuffers(g_ctx, 0, 1, &g_kept.cb);
    DROP(g_kept.cs);
    DROP(g_kept.cb);
    for (UINT i = 0; i < g_kept.insts; i++) DROP(g_kept.inst[i]);
    for (int i = 0; i < CS_SRVS; i++) DROP(g_kept.srv[i]);
    for (int i = 0; i < CS_UAVS; i++) DROP(g_kept.uav[i]);
}
static void pass(int shader, ID3D11UnorderedAccessView *u0, ID3D11UnorderedAccessView *u1, UINT w, UINT h, UINT n, ID3D11ShaderResourceView *const *srv) {
    ID3D11UnorderedAccessView *u[CS_UAVS] = {u0, u1};
    ID3D11DeviceContext4_CSSetShader(g_ctx, g_shader[shader], NULL, 0);
    ID3D11DeviceContext4_CSSetUnorderedAccessViews(g_ctx, 0, CS_UAVS, u, NULL);
    ID3D11DeviceContext4_CSSetShaderResources(g_ctx, 0, n, srv);
    ID3D11DeviceContext4_Dispatch(g_ctx, (w + 7) / 8, (h + 7) / 8, 1);
}
#define SRVS(...) (sizeof((ID3D11ShaderResourceView *[]){__VA_ARGS__}) / sizeof(void *)), (ID3D11ShaderResourceView *[]){__VA_ARGS__}

static int make_shaders(void) {
    HMODULE m = LoadLibraryExA("d3dcompiler_47.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    pD3DCompile compile = m ? (pD3DCompile)(void *)GetProcAddress(m, "D3DCompile") : NULL;
    if (!compile) { g_log("Pace: d3dcompiler_47.dll not found"); return 0; }
    for (int i = 0; i < S_COUNT; i++) {
        static char text[sizeof HLSL_COMMON + sizeof HLSL_OVER];
        ID3DBlob *code = NULL, *err = NULL;
        int n = snprintf(text, sizeof text, "%s%s", HLSL_COMMON, SHADER[i].code);
        HRESULT hr = compile(text, (SIZE_T)n, SHADER[i].name, NULL, NULL, "main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
        if (SUCCEEDED(hr)) hr = ID3D11Device_CreateComputeShader(g_dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &g_shader[i]);
        if (FAILED(hr)) g_log("Pace: the %s shader could not be built (0x%08lx) %s", SHADER[i].name, hr, err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "");
        DROP(code);
        DROP(err);
    }
    FreeLibrary(m);
    g_layers_ok = g_shader[S_MARK] && g_shader[S_SPREAD] && g_shader[S_FILL] && g_shader[S_OVER];
    return g_shader[S_MOTION] != NULL;
}
static int make_pictures(void) {
    static const struct { const wchar_t *name; DXGI_FORMAT f; UINT bind; } P[P_COUNT] = {   // UNKNOWN: the back buffer's
        [P_FINAL] = {LINK_T_FINAL, DXGI_FORMAT_UNKNOWN, 0},
        [P_SCENE] = {LINK_T_SCENE, DXGI_FORMAT_UNKNOWN, D3D11_BIND_UNORDERED_ACCESS},
        [P_DEPTH] = {LINK_T_DEPTH, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_UNORDERED_ACCESS},
        [P_MOTION] = {LINK_T_MOTION, DXGI_FORMAT_R16G16_FLOAT, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET},
        [P_REACTIVE] = {LINK_T_REACTIVE, DXGI_FORMAT_R8_UNORM, D3D11_BIND_UNORDERED_ACCESS},
        [P_UP0] = {LINK_T_UP0, DXGI_FORMAT_UNKNOWN, D3D11_BIND_UNORDERED_ACCESS},
        [P_UP1] = {LINK_T_UP1, DXGI_FORMAT_UNKNOWN, D3D11_BIND_UNORDERED_ACCESS},
        [P_WORK] = {NULL, DXGI_FORMAT_UNKNOWN, D3D11_BIND_UNORDERED_ACCESS},
        [P_WHOLE] = {NULL, DXGI_FORMAT_UNKNOWN, 0},
        [P_MARKS] = {NULL, DXGI_FORMAT_R8_UINT, D3D11_BIND_UNORDERED_ACCESS},
        [P_SPREAD] = {NULL, DXGI_FORMAT_R8_UINT, D3D11_BIND_UNORDERED_ACCESS}};
    for (int i = 0; i < P_COUNT; i++) {
        DXGI_FORMAT f = P[i].f ? P[i].f : g_fmt;
        D3D11_TEXTURE2D_DESC d = {g_w, g_h, 1, 1, f, {1, 0}, D3D11_USAGE_DEFAULT, P[i].bind | D3D11_BIND_SHADER_RESOURCE, 0, 0};
        if (P[i].name) g_t[i] = link_texture(P[i].name, f, P[i].bind, &g_t_h[i]);
        else ID3D11Device_CreateTexture2D(g_dev, &d, NULL, &g_t[i]);
        int ok = g_t[i] && SUCCEEDED(ID3D11Device_CreateShaderResourceView(g_dev, RES(g_t[i]), NULL, &g_srv[i])) &&
                 (!(P[i].bind & D3D11_BIND_UNORDERED_ACCESS) || SUCCEEDED(ID3D11Device_CreateUnorderedAccessView(g_dev, RES(g_t[i]), NULL, &g_uav[i])));
        if (ok) continue;
        g_log("Pace: picture %d (format %d) could not be made", i, f);
        if (i < P_SHARED) return 0;
        g_layers_ok = 0;   // P_WORK: also no sharpening
    }
    D3D11_BUFFER_DESC b = {sizeof(Constants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    return SUCCEEDED(ID3D11Device_CreateBuffer(g_dev, &b, NULL, &g_shader_in));
}
// A driver builds a shader's machine code when it is first used; that would be a stutter at the first aim through a scope
static void warm_up(void) {
    Constants c = {0};
    ID3D11DeviceContext4_UpdateSubresource(g_ctx, RES(g_shader_in), 0, NULL, &c, 0, 0);
    state_keep();
    for (int i = 0; i < S_COUNT; i++) if (g_shader[i]) pass(i, NULL, NULL, 1, 1, CS_SRVS, (ID3D11ShaderResourceView *[CS_SRVS]){0});
    state_back();
}

// ---- Windows of ours over the game's client area
static LRESULT CALLBACK child_proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (m == WM_ERASEBKGND) return 1;
    return DefWindowProcW(w, m, a, b);
}
static HWND child_window(void) {
    WNDCLASSW c = {.lpfnWndProc = child_proc, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"pace_picture"};
    RECT r;
    RegisterClassW(&c);   // fails when it is there already
    if (!GetClientRect(g_game_window, &r)) return NULL;
    HWND w = CreateWindowExW(WS_EX_NOPARENTNOTIFY | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, c.lpszClassName, L"", WS_CHILD | WS_DISABLED,
                             0, 0, r.right, r.bottom, g_game_window, NULL, c.hInstance, NULL);
    if (w) SetWindowPos(w, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    else g_log("Pace: no window for the picture (%lu)", GetLastError());
    return w;
}
static void close_window(HWND *w) {
    if (*w) DestroyWindow(*w);
    *w = NULL;
}

// ---- Waiting on the game's thread
static void wait_until(double t) {   // a timer good to about half a millisecond, then a short spin
    static HANDLE timer;
    double left = t - ms_now();
    if (left <= 0) return;
    if (!timer) timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    LARGE_INTEGER due = {.QuadPart = -(LONGLONG)((left - 0.9) * 10000)};
    if (due.QuadPart < 0 && timer && SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) WaitForSingleObject(timer, INFINITE);
    while (ms_now() < t) YieldProcessor();
}
static HANDLE g_ev_gpu;
static void wait_own_gpu(uint32_t count) {   // until the game's GPU has done the frames before count; 100 ms, or a stopped GPU hangs the game
    double end = ms_now() + 100, left;
    if (ID3D11Fence_GetCompletedValue(g_f[F_FINAL]) >= count || FAILED(ID3D11Fence_SetEventOnCompletion(g_f[F_FINAL], count, g_ev_gpu))) return;
    while (ID3D11Fence_GetCompletedValue(g_f[F_FINAL]) < count && (left = end - ms_now()) > 0) WaitForSingleObject(g_ev_gpu, (DWORD)left + 1);
}

// ---- When the game's GPU was done with each frame, for Auto render scale: the game's thread only waits for the frame before, so
// it does not see this. A thread that sleeps until the fence gets there; started when first asked for
static struct { HANDLE thread, reached; volatile LONG on, end; volatile LONG64 at[8]; } g_done;   // at: ms_now * 1000, by the fence's value
static DWORD WINAPI done_watch(void *unused) {
    (void)unused;
    UINT64 seen = 0;
    while (WaitForSingleObject(g_done.reached, INFINITE) == WAIT_OBJECT_0 && !g_done.end) {
        LONG64 now = (LONG64)(ms_now() * 1000);
        UINT64 v = ID3D11Fence_GetCompletedValue(g_f[F_FINAL]);
        if (v == UINT64_MAX) break;   // the graphics card is lost
        if (v > seen + 8 || v < seen) seen = v - 1;
        while (seen < v) InterlockedExchange64(&g_done.at[++seen % 8], now);
    }
    return 0;
}
static void done_ask(uint32_t count) {   // before the GPU gets there
    if (!g_done.on) return;
    if (!g_done.thread) {
        g_done.end = 0;
        g_done.reached = CreateEventW(NULL, FALSE, FALSE, NULL);
        g_done.thread = CreateThread(NULL, 0, done_watch, NULL, 0, NULL);
        if (g_done.thread) SetThreadPriority(g_done.thread, THREAD_PRIORITY_HIGHEST);
    }
    InterlockedExchange64(&g_done.at[count % 8], 0);
    ID3D11Fence_SetEventOnCompletion(g_f[F_FINAL], count, g_done.reached);
}
static void done_close(void) {   // before the fences go
    g_done.end = 1;
    if (g_done.thread) { SetEvent(g_done.reached); WaitForSingleObject(g_done.thread, INFINITE); CloseHandle(g_done.thread); }
    if (g_done.reached) CloseHandle(g_done.reached);
    g_done.thread = g_done.reached = NULL;
}

// ---- The just-in-time start. A frame that is ready before the helper takes it is old by the time it is shown: start it that
// much later instead. The helper takes frames at a beat of its own (the screen, a limit, its GPU work); 'early' is how long
// before that a frame would have been ready had it not been held. The hold is the longest one for which the last frames
// together would have come late by no more than JIT_LATE of the time, less a margin: a game with even frames gets nearly
// all of 'early', a jumpy one what its slow frames leave.
enum { JIT_N = 24, JIT_MIN = 10 };
static const double JIT_LATE = 0.003, JIT_MARGIN = 0.5, JIT_RISE = 0.05;   // of the beat; ms; of the beat per frame
typedef struct { double early[JIT_N], beat, hold; unsigned n; int idle; } Jit;
static int by_size(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
// For the frame just handed over: work, its own time; wait, how long the helper then made us wait; held, how much later than
// the end of the last such wait it was started. Returns how much later than now to start the next one. All in ms.
static double jit_hold(Jit *j, double work, double wait, double held) {
    int late = wait <= 0.1;
    double early = wait + held;
    if (!late) { j->beat = early + work; j->idle = 0; }
    else {   // by how much was not seen, but the beat tells
        if (++j->idle > 3) j->beat = 0;   // the helper is not the slower one (any more)
        early = fmax(0, fmin(held, j->beat - work));
    }
    j->early[j->n++ % JIT_N] = early;
    if (j->n < JIT_MIN) return 0;
    double v[JIT_N];
    unsigned n = j->n < JIT_N ? j->n : JIT_N;
    memcpy(v, j->early, n * sizeof *v);
    qsort(v, n, sizeof *v, by_size);
    double hold = v[0], spare = JIT_LATE * j->beat * n;
    for (unsigned i = 1; i < n; i++) {
        double step = (v[i] - v[i - 1]) * i;
        if (step > spare) { hold += spare / i; break; }
        spare -= step;
        hold = v[i];
    }
    hold = fmin(hold - JIT_MARGIN, j->hold + JIT_RISE * j->beat);
    if (late) hold = fmin(hold, early);
    j->hold = fmax(0, hold);
    return late ? fmax(0, j->hold - (held - early)) : j->hold;   // the beat went on while this one was late
}

// When the helper keeps a beat that is known (a limit, the screen with vsync) the game can keep it itself. The wait only shows
// how long a frame lies in front of the helper; one more lies inside it, waiting for its turn on the screen, and this gets
// rid of that one too: a game a hair slower than the beat never piles anything up. A frame that takes longer than the beat
// cannot be made up for then, so this is only for a game that nearly always keeps it, and only once the frames have been
// seen to come at that beat, or up to 1.2 % slower, as NoExcuse's do: the helper need not hold to what was set at all.
enum { LEAD_MIN = 16 };
static const double LEAD_SLOWER = 1.003, LEAD_DRAIN = 1.5, LEAD_STEP = 0.07;   // all of the beat: the game's; what may have piled up; at most per frame
typedef struct { double beat, kept, work[JIT_N], end[JIT_N], drain, since; unsigned n; int on; } Lead;
static double lead_beat(Lead *l, double beat, double work, double now) {   // beat: the known one, 0 none. The least time from this start to the next, 0: as fast as it can
    double over = 0;
    if (beat != l->beat) { l->beat = beat; l->n = 0; l->on = 0; }
    unsigned n = l->n + 1 < JIT_N ? l->n + 1 : JIT_N, was = (unsigned)l->on;
    l->work[l->n % JIT_N] = work;
    l->end[l->n++ % JIT_N] = now;
    if (beat <= 0 || n < LEAD_MIN) return 0;
    double seen = (now - l->end[(l->n - n) % JIT_N]) / (n - 1);
    if (!was) l->kept = seen > beat * 0.995 && seen < beat * 1.012 ? fmax(beat, seen) : 0;
    for (unsigned i = 0; i < n; i++) over += fmax(0, l->work[i] - l->kept);
    l->on = l->kept > 0 && over <= JIT_LATE * l->kept * n * (was ? 1.5 : 1);
    if (!l->on) return 0;
    if (!was && (l->since == 0 || now - l->since > 10000)) { l->drain = LEAD_DRAIN * l->kept; l->since = now; }
    double step = fmin(l->drain, LEAD_STEP * l->kept);
    l->drain -= step;
    return l->kept * LEAD_SLOWER + step;
}
static double g_refresh;   // ms, of the screen the game is on; 0 unknown
static double screen_rate(HWND window) {   // Hz, 0 unknown
    static DISPLAYCONFIG_PATH_INFO p[32];
    static DISPLAYCONFIG_MODE_INFO m[64];
    UINT32 np = 32, nm = 64;
    MONITORINFOEXW mi = {.cbSize = sizeof mi};
    double rate = 0;
    if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), (MONITORINFO *)&mi) ||
        QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, p, &nm, m, NULL) != ERROR_SUCCESS) return 0;
    for (UINT32 i = 0; i < np; i++) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME s = {.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof s, p[i].sourceInfo.adapterId, p[i].sourceInfo.id}};
        DISPLAYCONFIG_RATIONAL hz = p[i].targetInfo.refreshRate;
        if (DisplayConfigGetDeviceInfo(&s.header) == ERROR_SUCCESS && !lstrcmpW(s.viewGdiDeviceName, mi.szDevice) && hz.Numerator && hz.Denominator)
            rate = (double)hz.Numerator / hz.Denominator;
    }
    return rate;
}
static void find_refresh(void) { double hz = screen_rate(g_game_window); g_refresh = hz > 0 ? 1000 / hz : 0; }
static double helper_beat(void) {   // ms per real frame, 0 unknown
    double shown = g_link->limit_us / 1000.0;
    if (g_link->vsync) shown = fmax(shown, g_refresh);
    return g_link->generate < LINK_FG_AUTO ? shown * (g_link->generate + 1) : 0;
}

// ---- Pacing: what pfg_hand_over remembers from frame to frame
static struct {
    double start, due, given;    // when this frame was started, and should have been; when the last one was handed over
    double held;                 // how much later than the last wait's end this frame was started
    Jit jit;
    Lead lead;
    double jit_hold, jit_wait;   // sums for the log
    unsigned jit_frames;
    double busy, after, every, wait, was_start, was_given, was_every;   // for pfg_frame_load: the frame before this one
} g_pace;
static struct { double work, work_vary, shown, shown_vary, last_work, last_shown; unsigned n, steps; } g_sum;
static double g_stat[3];
static void pacing_log(double work, double shown) {
    if (work > 250 || shown > 250) { g_sum.last_work = 0; return; }
    if (g_sum.last_work > 0) {
        g_sum.work_vary += fabs(work - g_sum.last_work);
        g_sum.shown_vary += fabs(shown - g_sum.last_shown);
        g_sum.steps++;
    }
    g_sum.last_work = work; g_sum.last_shown = shown;
    g_sum.work += work; g_sum.shown += shown;
    if (++g_sum.n < 128) return;
    double n = g_sum.n, s = g_sum.steps ? g_sum.steps : 1;
    g_stat[0] = g_sum.work / n; g_stat[1] = g_sum.shown / n; g_stat[2] = g_sum.shown_vary / s;
    g_log("Pace: frame time %.1f ms (changes by %.1f), handed over every %.1f ms (changes by %.1f), %.1f fps",
          g_stat[0], g_sum.work_vary / s, g_stat[1], g_stat[2], 1000 / g_stat[1]);
    memset(&g_sum, 0, sizeof g_sum);
}

// ---- Camera
static void about_eye(const double vp[16], const double prev[16], double out[16], double prev_out[16]) {
    const double *x = vp, *y = vp + 4, *w = vp + 12;
    double yw[3], wx[3], xy[3], e[3] = {0}, size = 1;
    for (int i = 0, j = 1, k = 2; i < 3; i++, j = (j + 1) % 3, k = (k + 1) % 3) {
        yw[i] = y[j] * w[k] - y[k] * w[j];
        wx[i] = w[j] * x[k] - w[k] * x[j];
        xy[i] = x[j] * y[k] - x[k] * y[j];
    }
    double det = x[0] * yw[0] + x[1] * yw[1] + x[2] * yw[2];
    for (int r = 0; r < 4; r++) if (r != 2) size *= sqrt(vp[4 * r] * vp[4 * r] + vp[4 * r + 1] * vp[4 * r + 1] + vp[4 * r + 2] * vp[4 * r + 2]);
    if (fabs(det) > 1e-6 * size)
        for (int i = 0; i < 3; i++) e[i] = -(x[3] * yw[i] + y[3] * wx[i] + w[3] * xy[i]) / det;
    if (!isfinite(e[0] + e[1] + e[2])) e[0] = e[1] = e[2] = 0;
    for (int i = 0; i < 2; i++) {
        const double *m = i ? prev : vp;
        double *o = i ? prev_out : out;
        for (int r = 0; r < 16; r += 4) {
            double t = m[r] * e[0] + m[r + 1] * e[1] + m[r + 2] * e[2] + m[r + 3];
            o[r] = m[r]; o[r + 1] = m[r + 1]; o[r + 2] = m[r + 2]; o[r + 3] = t;
        }
    }
}
void pfg_multiply(const double a[16], const double b[16], double out[16]) {   // out: another one
    for (int i = 0; i < 16; i++) out[i] = a[i & 12] * b[i & 3] + a[(i & 12) + 1] * b[4 + (i & 3)] + a[(i & 12) + 2] * b[8 + (i & 3)] + a[(i & 12) + 3] * b[12 + (i & 3)];
}
static double cofactor(const double m[16], int r, int c) {   // rows and columns counted on around the edge: no sign but the checkerboard's
#define E(i, j) m[((r + i) & 3) * 4 + ((c + j) & 3)]
    double d = E(1, 1) * (E(2, 2) * E(3, 3) - E(2, 3) * E(3, 2)) + E(1, 2) * (E(2, 3) * E(3, 1) - E(2, 1) * E(3, 3)) + E(1, 3) * (E(2, 1) * E(3, 2) - E(2, 2) * E(3, 1));
#undef E
    return (r + c) & 1 ? -d : d;
}
int pfg_invert(const double m[16], double out[16]) {
    for (int i = 0; i < 16; i++) out[i] = cofactor(m, i & 3, i >> 2);
    double det = m[0] * out[0] + m[1] * out[4] + m[2] * out[8] + m[3] * out[12];
    if (!(fabs(det) > 1e-12) || !isfinite(det)) return 0;
    for (int i = 0; i < 16; i++) out[i] /= det;
    return 1;
}
// From this frame's (pixel, depth, 1) to the last one's (x w, y w, w), both without jitter: one matrix, because two steps in
// float lose up to 1.7 pixels
static int motion_rows(const double now[16], const double prev[16], float row[12]) {
    double back[16], m[16];
    double sx = g_render_w / 2.0, sy = g_render_h / 2.0;
    if (!pfg_invert(now, back)) return 0;
    pfg_multiply(prev, back, m);
    for (int r = 0; r < 3; r++) {
        double c[4];
        for (int k = 0; k < 4; k++) c[k] = r == 0 ? (m[k] + m[12 + k]) * sx : r == 1 ? (m[12 + k] - m[4 + k]) * sy : m[12 + k];
        double line[4] = {c[0] / sx, -c[1] / sy, c[2], c[3] - c[0] + c[1]};
        for (int k = 0; k < 4; k++) row[4 * r + k] = (float)line[k];
    }
    return 1;
}
void pfg_near_eye(const double *vp, const double *prev, float *vp_out, float *prev_out) {
    double a[16], b[16];
    about_eye(vp, prev, a, b);
    for (int i = 0; i < 16; i++) { vp_out[i] = (float)a[i]; prev_out[i] = (float)b[i]; }
}

// ---- Jitter
static double halton(unsigned i, unsigned base) {
    double f = 1, r = 0;
    for (; i; i /= base) r += (f /= base) * (i % base);
    return r;
}
void pfg_jitter_ahead(int d, float *x, float *y) {
    *x = *y = 0;
    if (!pfg_running() || !g_upscale) return;
    unsigned n = (unsigned)lround(8.0 * g_w * g_h / ((double)g_render_w * g_render_h));
    unsigned i = 1 + (g_frame + (unsigned)d) % n;
    *x = (float)(halton(i, 2) - 0.5);
    *y = (float)(halton(i, 3) - 0.5);
}
void pfg_next_jitter(float *x, float *y) {
    pfg_jitter_ahead(0, &g_jx, &g_jy);
    g_begun = 1;
    *x = g_jx; *y = g_jy;
}
void pfg_use_jitter(float x, float y) { g_jx = x; g_jy = y; }

// ---- A frame
static void begin_writes(void) {   // the shared pictures are the helper's until it has read the last frame
    if (g_writable) return;
    g_writable = 1;
    g_queue_frames++;
    if (ID3D11Fence_GetCompletedValue(g_f[F_READ]) >= g_frame) return;
    ID3D11DeviceContext4_Wait(g_ctx, g_f[F_READ], g_frame);
    g_queued++;
}
static LinkFrame *frame_record(uint32_t flags, UINT w, UINT h) {
    LinkFrame *f = &g_link->frame[g_frame % LINK_FRAMES];
    if (g_first) flags |= LINK_CUT;
    *f = (LinkFrame){.flags = flags, .render_w = w, .render_h = h, .jitter_x = g_jx, .jitter_y = g_jy, .input_time = InterlockedExchange64(&g_mark, 0)};
    return f;
}
static void use_sr(void) { g_upscale = g_upscale_next; g_render_w = g_rw_next; g_render_h = g_rh_next; g_upscale_changed = 0; }
static void forget(void) {   // nothing of earlier frames counts any more
    g_had_scene = 0;
    memset(&g_pace, 0, sizeof g_pace);
    memset(&g_sum, 0, sizeof g_sum);
}
static void next_frame(void) {
    g_had_scene = g_scene;
    g_frame++;
    g_scene = g_begun = g_writable = g_first = g_vpd_set = 0;
    g_jx = g_jy = 0;
    memset(g_gun, 0, sizeof g_gun);
    memset(g_lens, 0, sizeof g_lens);
    if (g_upscale_changed) use_sr();
}
static void copy_scene(ID3D11Resource *input) {   // jitter to the left or up leaves the last column or row undrawn
    UINT w = g_render_w, h = g_render_h, c = g_jx < 0 && w > 1, r = g_jy < 0 && h > 1;
    copy_part(P_SCENE, 0, 0, input, 0, 0, w, h);
    if (c) copy_part(P_SCENE, w - 1, 0, input, w - 2, 0, 1, h);
    if (r) copy_part(P_SCENE, 0, h - 1, input, 0, h - 2, w, 1);
    if (c && r) copy_part(P_SCENE, w - 1, h - 1, input, w - 2, h - 2, 1, 1);
}
static int copy_depth(ID3D11Resource *depth) {
    static int said;
    D3D11_TEXTURE2D_DESC d = {0};
    if (depth) d = texture_desc(depth);
    if (d.Format != DXGI_FORMAT_R24G8_TYPELESS || d.SampleDesc.Count != 1 || d.ArraySize != 1 || d.MipLevels != 1 || d.Width < g_render_w || d.Height < g_render_h) {
        once(&said, "this depth buffer cannot be used: no motion from the camera");
        return 0;
    }
    if (!g_depth || d.Width != g_depth_desc.Width || d.Height != g_depth_desc.Height) {
        D3D11_TEXTURE2D_DESC n = {d.Width, d.Height, 1, 1, d.Format, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
        D3D11_SHADER_RESOURCE_VIEW_DESC v = {.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS, .ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D, .Texture2D.MipLevels = 1};
        DROP(g_depth);
        DROP(g_depth_srv);
        if (FAILED(ID3D11Device_CreateTexture2D(g_dev, &n, NULL, &g_depth))) return 0;
        if (FAILED(ID3D11Device_CreateShaderResourceView(g_dev, RES(g_depth), &v, &g_depth_srv))) { DROP(g_depth); return 0; }
        g_depth_desc = d;
    }
    copy(RES(g_depth), depth);
    return 1;
}
static void fill_scope(void) {
    int marks = P_MARKS;
    copy_part(P_WHOLE, 0, 0, RES(g_t[P_SCENE]), 0, 0, g_render_w, g_render_h);
    state_keep();
    pass(S_MARK, g_uav[P_MARKS], NULL, g_render_w, g_render_h, SRVS(g_gun[0], g_gun[1], g_srv[P_DEPTH], g_lens[0], g_lens[1]));
    if (g_fill < 2) pass(S_SPREAD, g_uav[marks = P_SPREAD], NULL, g_render_w, g_render_h, SRVS(g_srv[P_MARKS], g_srv[P_WHOLE]));
    pass(S_FILL, g_uav[P_SCENE], g_gun[0] ? g_uav[P_REACTIVE] : NULL, g_render_w, g_render_h, SRVS(g_srv[marks], g_srv[P_WHOLE]));
    state_back();
    if (g_gun[0]) g_reactive_clean = 0;
}
// The upscaled picture into the back buffer. Through a picture of ours: the back buffer needs no view, and no more than
// compute state is touched. UP keeps the sharpened one without the gun, which frame generation then finds as UI does.
static void show_upscaled(ID3D11Resource *backbuffer, int layers) {
    int up = P_UP0 + (g_frame & 1), sharpen = g_sharp > 0 && g_shader[S_SHARPEN] && g_uav[P_WORK];
    if (sharpen || layers) {
        state_keep();
        if (sharpen) {
            pass(S_SHARPEN, g_uav[P_WORK], NULL, g_w, g_h, SRVS(g_srv[up]));
            copy(RES(g_t[up]), RES(g_t[P_WORK]));
        } else copy(RES(g_t[P_WORK]), RES(g_t[up]));
        if (layers)
            pass(S_OVER, g_uav[P_WORK], NULL, g_w, g_h,
                 SRVS(g_srv[up], g_gun[2], g_gun[3], g_gun[0], g_gun[1], g_srv[P_DEPTH], g_srv[P_WHOLE], g_srv[P_SCENE], g_srv[P_MARKS], g_lens[2], g_lens[3]));
        state_back();
    }
    copy(backbuffer, RES(g_t[sharpen || layers ? P_WORK : up]));
}
void pfg_take_scene_from(ID3D11Resource *input, ID3D11Resource *backbuffer, ID3D11Resource *depth, const float vp[16]) {
    static int said_input, said_camera;
    if (!pfg_running() || g_scene) return;
    double t0 = ms_now(), now[16], rel[16], prev_rel[16];
    D3D11_TEXTURE2D_DESC in = texture_desc(input);
    if (plain(in.Format) != g_fmt || in.SampleDesc.Count != 1 || in.Width < g_render_w || in.Height < g_render_h) {
        once(&said_input, "the game's picture has another format or size than expected: not used");
        return;
    }
    if (g_render_w > g_link->most_render_w || g_render_h > g_link->most_render_h) { g_too_big++; return; }   // shown as the game made it
    g_too_big = 0;
    g_scene = g_begun = 1;
    begin_writes();
    copy_scene(input);

    for (int i = 0; i < 16; i++) now[i] = g_vpd_set ? g_camera[i] : vp ? vp[i] : 0;
    about_eye(now, g_had_scene ? g_camera_was : now, rel, prev_rel);
    memcpy(g_camera_was, now, sizeof now);
    Constants c = {.jitter = {g_jx, g_jy}, .render = {g_render_w, g_render_h}, .last = {g_render_w - 1 - (g_jx < 0 && g_render_w > 1), g_render_h - 1 - (g_jy < 0 && g_render_h > 1)},
                   .output = {g_w, g_h}, .mode = (UINT)g_fill, .sharp = g_sharp, .range = {g_range[0], 1 / (g_range[1] - g_range[0])}};
    if (!motion_rows(rel, prev_rel, c.row)) {
        once(&said_camera, "the camera's matrix cannot be used: no motion from the camera");
        memset(c.row, 0, sizeof c.row);
        c.row[0] = c.row[5] = c.row[11] = 1;
    }
    ID3D11DeviceContext4_UpdateSubresource(g_ctx, RES(g_shader_in), 0, NULL, &c, 0, 0);
    g_depth_ok = copy_depth(depth);
    if (g_depth_ok) {
        state_keep();
        pass(S_MOTION, g_uav[P_DEPTH], g_uav[P_MOTION], g_render_w, g_render_h, SRVS(g_depth_srv));
        state_back();
    } else {
        static const float zero[4] = {0}, far_away[4] = {1};
        ID3D11DeviceContext4_ClearUnorderedAccessViewFloat(g_ctx, g_uav[P_DEPTH], far_away);
        ID3D11DeviceContext4_ClearUnorderedAccessViewFloat(g_ctx, g_uav[P_MOTION], zero);
    }
    if (g_motion) g_motion(depth, g_jx, g_jy);

    int layers = g_upscale && g_layers_ok && (g_gun[0] || g_lens[0]);
    if (!g_reactive_clean && !(layers && g_gun[0])) {
        ID3D11DeviceContext4_ClearUnorderedAccessViewFloat(g_ctx, g_uav[P_REACTIVE], (float[4]){0});
        g_reactive_clean = 1;
    }
    if (layers) fill_scope();
    LinkFrame *f = frame_record((g_upscale ? LINK_UPSCALE : 0) | (g_had_scene ? 0 : LINK_CUT), g_render_w, g_render_h);
    for (int i = 0; i < 16; i++) { f->view[i] = (float)rel[i]; f->prev_view[i] = (float)prev_rel[i]; }

    if (g_upscale) {
        ID3D11DeviceContext4_Signal(g_ctx, g_f[F_SCENE], g_frame + 1);
        ID3D11DeviceContext4_Flush(g_ctx);
        __atomic_store_n(&g_link->scene_ready, g_frame + 1, __ATOMIC_RELEASE);
        SetEvent(g_ev_scene);
        ID3D11DeviceContext4_Wait(g_ctx, g_f[F_UPSCALED], g_frame + 1);
        show_upscaled(backbuffer, layers);
    }
    g_scene_ms += ms_now() - t0;
}
void pfg_take_scene(ID3D11Resource *backbuffer, ID3D11Resource *depth, const float vp[16]) { pfg_take_scene_from(backbuffer, backbuffer, depth, vp); }

static void give_frame(void) {
    __atomic_store_n(&g_link->final_ready, g_frame + 1, __ATOMIC_RELEASE);
    SetEvent(g_ev_final);
}
void pfg_hand_over(ID3D11Resource *backbuffer) {
    if (!pfg_running()) return;
    double t0 = ms_now();
    begin_writes();
    copy(RES(g_t[P_FINAL]), backbuffer);
    if (!g_scene) {
        copy(RES(g_t[P_SCENE]), backbuffer);
        g_jx = g_jy = 0;
        frame_record(LINK_NO_SCENE, g_w, g_h);
    }
    ID3D11DeviceContext4_Signal(g_ctx, g_f[F_FINAL], g_frame + 1);
    done_ask(g_frame + 1);
    ID3D11DeviceContext4_Flush(g_ctx);

    double ready = ms_now(), work = ready - g_pace.start;
    int follows = g_scene && g_had_scene;   // so g_pace is this frame's
    give_frame();
    double given = ms_now();
    if (follows) pacing_log(work, given - g_pace.given);
    double every = follows ? given - g_pace.given : 0;
    g_pace.given = given;

    if (g_latency_cap) wait_own_gpu(g_frame);
    double done = g_done.on && g_latency_cap ? (double)InterlockedCompareExchange64(&g_done.at[g_frame % 8], 0, 0) / 1000 : 0;   // the frame before
    g_pace.every = done > 0 ? g_pace.was_every : 0;
    g_pace.busy = done - g_pace.was_start; g_pace.after = done - g_pace.was_given;
    g_pace.wait = g_pace.every - (g_pace.was_given - g_pace.was_start);
    g_pace.was_start = g_pace.start; g_pace.was_given = given; g_pace.was_every = every;
    int on_time = link_wait_presented(g_frame);
    if (!on_time) g_timeouts++;

    double now = ms_now(), start = now;
    if (g_scene && g_cap > 0) start = fmax(now, g_pace.due + g_cap);
    if (follows && g_latency_cap && on_time) {
        double own = given - g_pace.start;
        double later = jit_hold(&g_pace.jit, own, now - given, g_pace.held), least = lead_beat(&g_pace.lead, helper_beat(), own, now);
        if (least > 0) later = fmax(later, g_pace.due + least - now);
        start = fmax(start, now + later);
        g_pace.jit_hold += later; g_pace.jit_wait += now - given;
        if (++g_pace.jit_frames == 600) {
            if (g_pace.jit_hold > 0) g_log("Pace: frames started %.1f ms later, just in time; they still waited %.1f ms", g_pace.jit_hold / 600, g_pace.jit_wait / 600);
            g_pace.jit_hold = g_pace.jit_wait = g_pace.jit_frames = 0;
        }
    } else {
        memset(&g_pace.jit, 0, sizeof g_pace.jit);
        memset(&g_pace.lead, 0, sizeof g_pace.lead);
    }
    wait_until(start);
    next_frame();
    double end = ms_now();
    g_pace.start = end;
    g_pace.due = start;
    g_pace.held = end - now;
    g_pre_ms += end - t0;
    g_wait_ms += end - ready;
    g_time_frames++;
}

// ---- Start, stop, restart
void pfg_stop(void) {
    if (!g_dev) return;
    g_active = 0;
    if (g_helper) link_end_helper();
    done_close();
    link_close();
    close_window(&g_child);
    for (int i = 0; i < P_COUNT; i++) { DROP(g_uav[i]); DROP(g_srv[i]); DROP(g_t[i]); }
    for (int i = 0; i < P_SHARED; i++) {
        if (g_t_h[i]) CloseHandle(g_t_h[i]);
        g_t_h[i] = NULL;
    }
    for (int i = 0; i < S_COUNT; i++) DROP(g_shader[i]);
    DROP(g_shader_in);
    DROP(g_depth);
    DROP(g_depth_srv);
    if (g_ev_gpu) CloseHandle(g_ev_gpu);
    g_ev_gpu = NULL;
    if (g_ctx) ID3D11DeviceContext4_Flush(g_ctx);
    DROP(g_ctx);
    DROP(g_dev);
    g_lost = g_vulkan = 0;
}
static uint32_t g_want_upscaler, g_want_generator, g_want_generate;   // LINK_FSR.., LINK_GEN_AMD.., for the next helper
static void wants_send(void) {   // frame generation that is off is not even loaded: 300 MB of video memory and its threads' time
    g_link->want_upscaler = g_want_upscaler;
    g_link->want_generator = !g_want_generate ? LINK_GEN_NONE : g_vulkan ? LINK_GEN_AMD : g_want_generator;   // Intel's needs Direct3D 12
    g_link->want_render_w = g_expect_w; g_link->want_render_h = g_expect_h;
    g_link->most_render_w = g_link->most_render_h = 0;
    g_too_big = 0;
}
static void window_new(void) {   // Windows refuses a second process' swapchain on a window
    close_window(&g_child);
    g_child = child_window();
    g_link->window = (uint64_t)(UINT_PTR)(g_child ? g_child : g_game_window);
}
// ---- Which helper: pace_helper_vk.exe shows with Vulkan, pace_helper.exe with Direct3D 12 ("Classic"). Vulkan gets one try: when it
// does not start, hangs or ends on its own, Classic takes over for good
static void vulkan_why(char *o, DWORD n) {   // the last line of its log
    wchar_t p[MAX_PATH];
    char t[2048];
    DWORD got = 0;
    _snwprintf(p, MAX_PATH - 1, L"%ls\\pfg_helper_vk.log", g_log_dir); p[MAX_PATH - 1] = 0;
    HANDLE f = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        if (GetFileSize(f, NULL) >= sizeof t) SetFilePointer(f, -(LONG)(sizeof t - 1), NULL, FILE_END);
        if (!ReadFile(f, t, sizeof t - 1, &got, NULL)) got = 0;
        CloseHandle(f);
    }
    while (got && (unsigned char)t[got - 1] <= ' ') got--;
    t[got] = 0;
    char *line = strrchr(t, '\n');
    lstrcpynA(o, got ? line ? line + 1 : t : "it wrote no log", (int)n);
}
static void vulkan_off(const char *what) {
    char why[300];
    vulkan_why(why, sizeof why);
    g_log("Pace: Vulkan present %s: back to Classic. The last line of pfg_helper_vk.log: %s", what, why);
    *g_vulkan_exe = 0;
}
static int run_helper(uint32_t frame) {
    for (;;) {
        g_vulkan = *g_vulkan_exe != 0;
        pace_engine_swap();
        wants_send();
        if (g_vulkan) { wchar_t p[MAX_PATH]; _snwprintf(p, MAX_PATH - 1, L"%ls\\pfg_helper_vk.log", g_log_dir); p[MAX_PATH - 1] = 0; DeleteFileW(p); }   // vulkan_why wants this try's
        if (link_run_helper(frame)) return 1;
        if (!g_vulkan) return 0;
        vulkan_off("did not start");
        window_new();   // it may have shown something already
    }
}
static int start(DXGI_FORMAT format, const wchar_t *exe, const wchar_t *log_dir, uint32_t generate) {
    IDXGIDevice *xd = NULL;
    IDXGIAdapter *ad = NULL;
    DXGI_ADAPTER_DESC desc;
    HRESULT hr = ID3D11Device_QueryInterface(g_dev, &IID_IDXGIDevice, (void **)&xd);
    if (SUCCEEDED(hr)) hr = IDXGIDevice_GetAdapter(xd, &ad);
    if (SUCCEEDED(hr)) hr = IDXGIAdapter_GetDesc(ad, &desc);
    DROP(ad);
    DROP(xd);
    if (FAILED(hr)) { g_log("Pace: no graphics card found (0x%08lx)", hr); return 0; }
    lstrcpynW(g_gpu, desc.Description, 128);
    g_fmt = plain(format);
    g_ev_gpu = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!g_ev_gpu || !link_open(&desc, g_fmt, exe, log_dir) || !make_shaders() || !make_pictures()) return 0;
    warm_up();
    find_refresh();
    g_want_generate = generate;
    g_link->steady = (uint32_t)g_steady; g_link->vsync = (uint32_t)g_vsync; g_link->limit_us = g_limit; g_link->generate = generate;
    return run_helper(0);
}
int pfg_start(ID3D11Device *dev, ID3D11DeviceContext *ctx, HWND game_window, UINT w, UINT h, DXGI_FORMAT back_buffer_format,
              const wchar_t *helper_exe, const wchar_t *log_dir, uint32_t generate, void (*log)(const char *fmt, ...)) {
    pfg_stop();
    pfg_plain_close();
    g_log = log ? log : no_log;
    if (FAILED(ID3D11DeviceContext_QueryInterface(ctx, &IID_ID3D11DeviceContext4, (void **)&g_ctx))) { g_log("Pace: this Windows is too old (no shared fences)"); return 0; }
    g_dev = dev;
    ID3D11Device_AddRef(dev);
    g_game_window = game_window; g_w = w; g_h = h;
    g_frame = g_timeouts = 0;
    pfg_set_upscaling(0, 0, 0);
    use_sr();
    forget();
    g_scene = g_begun = g_writable = g_vpd_set = g_reactive_clean = 0;
    g_first = 1;
    if (!start(back_buffer_format, helper_exe, log_dir, generate)) { pfg_stop(); return 0; }
    return g_active = 1;
}
int pfg_restart(void) {
    if (!g_active) return 0;
    if (g_lost && g_vulkan) vulkan_off("failed");
    link_end_helper();
    window_new();
    forget();
    g_scene = 0;   // the old helper had it
    g_first = g_writable = 1;
    if (run_helper(g_frame)) return 1;
    pfg_stop();
    return -1;
}
int pfg_running(void) { return g_active && !g_lost; }
int pfg_can_restart(void) { return pfg_running(); }
int pfg_helper_lost(void) { return g_active && g_lost; }

// ---- Settings and figures
void pfg_input_mark(void) {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    InterlockedExchange64(&g_mark, t.QuadPart);
}
void pfg_set_upscaling(int on, UINT render_w, UINT render_h) {
    g_upscale_next = on && render_w && render_h && render_w <= g_w && render_h <= g_h;
    g_rw_next = g_upscale_next ? render_w : g_w;
    g_rh_next = g_upscale_next ? render_h : g_h;
    g_upscale_changed = 1;
    if (!g_begun) use_sr();
}
void pfg_set_camera(const double vp[16]) { memcpy(g_camera, vp, sizeof g_camera); g_vpd_set = 1; }
void pfg_set_depth_range(float from, float to) { if (from >= 0 && to <= 1 && to - from > .5f) { g_range[0] = from; g_range[1] = to; } }
void pfg_depth_range(float *from, float *to) { *from = g_range[0]; *to = g_range[1]; }
ID3D11ShaderResourceView *pfg_scene_depth(void) { return g_depth_ok ? g_depth_srv : NULL; }
void pfg_set_passes(int (*p)(ID3D11Resource *, float, float)) { g_motion = p; }
ID3D11Texture2D *pfg_motion_texture(void) { return g_t[P_MOTION]; }
ID3D11Texture2D *pfg_scene_texture(void) { return g_t[P_SCENE]; }
ID3D11UnorderedAccessView *pfg_depth_target(void) { return g_uav[P_DEPTH]; }
void pfg_weapon_layer(ID3D11ShaderResourceView *render_colour, ID3D11ShaderResourceView *render_depth, ID3D11ShaderResourceView *out_colour, ID3D11ShaderResourceView *out_depth) {
    g_gun[0] = render_colour; g_gun[1] = render_depth; g_gun[2] = out_colour; g_gun[3] = out_depth;
}
void pfg_scope_layer(ID3D11ShaderResourceView *white_render, ID3D11ShaderResourceView *black_render, ID3D11ShaderResourceView *white_out, ID3D11ShaderResourceView *black_out) {
    g_lens[0] = white_render; g_lens[1] = black_render; g_lens[2] = white_out; g_lens[3] = black_out;
}
void pfg_set_scope_outline(int m) { g_fill = m >= 0 && m <= 2 ? m : 2; }
void pfg_set_sharpness(float s) { g_sharp = s > 0 ? fminf(s, 1) : 0; }
static void link_set(volatile uint32_t *field, uint32_t v) {
    if (*field == v) return;
    *field = v;
    SetEvent(g_ev_final);
}
void pfg_set_generated(uint32_t n) { g_want_generate = n; if (g_link) link_set(&g_link->generate, n < g_link->max_generate ? n : g_link->max_generate); }
void pfg_set_vsync(int on) { g_vsync = on != 0; if (g_link) link_set(&g_link->vsync, (uint32_t)g_vsync); }
void pfg_set_shown_limit(uint32_t us) { g_limit = us; if (g_link) link_set(&g_link->limit_us, us); }
void pfg_set_base_cap(float ms) { g_cap = ms > 0 ? ms : 0; }
void pfg_set_short_queue(int on) { g_latency_cap = on != 0; }
void pfg_set_steady(int on) { g_steady = on != 0; if (g_link) link_set(&g_link->steady, (uint32_t)g_steady); }
void pfg_pacing_stats(double *work, double *shown, double *vary) { *work = g_stat[0]; *shown = g_stat[1]; *vary = pfg_running() && g_link->vary_us ? g_link->vary_us / 1000.0 : g_stat[2]; }
int pfg_frame_load(double *busy, double *after, double *wait, double *every) {
    g_done.on = 1;
    *busy = g_pace.busy; *wait = g_pace.wait; *every = g_pace.every;
    *after = g_pace.after - (g_link ? g_link->upscale_gpu_us / 1000.0 : 0);
    return pfg_running() && g_pace.every > 0;
}
double pfg_screen_rate(HWND window) { return screen_rate(window); }
double pfg_refresh(void) { return g_refresh > 0 ? 1000 / g_refresh : 0; }
unsigned pfg_most_generated(void) { return g_link ? g_link->max_generate : 0; }
void pfg_set_upscaler(unsigned which) { g_want_upscaler = which; }
const wchar_t *pfg_upscaler_name(void) {
    static const wchar_t *const N[] = {L"AMD FSR", L"Intel XeSS"};
    return pfg_running() ? N[min(g_link->upscaler, 1u)] : L"-";
}
void pfg_set_generator(unsigned which) { g_want_generator = which; }
void pfg_set_vulkan(const wchar_t *exe) { lstrcpynW(g_vulkan_exe, exe ? exe : L"", MAX_PATH); }
int pfg_vulkan(void) { return g_vulkan; }
int pfg_generation_left_out(void) { return pfg_running() && g_link->want_generator == LINK_GEN_NONE; }
void pfg_expect_size(UINT w, UINT h) { g_expect_w = w; g_expect_h = h; }
int pfg_outgrown(void) { return g_too_big >= 60; }
unsigned pfg_generator(void) { return pfg_running() && !pfg_generation_left_out() ? min(g_link->generator, 1u) : g_vulkan ? 0 : g_want_generator; }
unsigned pfg_upscales(void) { return pfg_running() ? 2 : 0; }
unsigned pfg_generates(void) { return pfg_running() && (g_link->max_generate || pfg_generation_left_out()) ? 2 : 0; }
unsigned pfg_frames_made(void) { return g_frame; }
unsigned pfg_frames_shown(void) { return g_link ? g_link->shown : 0; }
unsigned pfg_late_frames(void) { return g_timeouts; }
double pfg_input_latency_ms(void) { return pfg_running() ? g_link->latency_us / 1000.0 : 0; }
const wchar_t *pfg_card_name(void) { return g_gpu; }
void pfg_own_time(double *hudless_ms, double *present_ms, double *of_it_waiting_ms, unsigned *frames) {
    *hudless_ms = g_scene_ms; *present_ms = g_pre_ms; *of_it_waiting_ms = g_wait_ms; *frames = g_time_frames;
    g_scene_ms = g_pre_ms = g_wait_ms = g_time_frames = 0;
}
void pfg_queue_waits(unsigned *queued, unsigned *frames) {
    *queued = g_queued; *frames = g_queue_frames;
    g_queued = g_queue_frames = 0;
}

// ---- What a system DLL's file holds where addr is in memory
static HMODULE file_bytes(const void *addr, void *out, DWORD n, uint64_t *image_base, DWORD *image_size) {
    HMODULE m = NULL, found = NULL;
    wchar_t path[MAX_PATH];
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS64 nt;
    DWORD got;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, addr, &m)) return NULL;
    DWORD len = GetModuleFileNameW(m, path, MAX_PATH);
    if (!len || len == MAX_PATH) return NULL;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    uint64_t rva = (uint64_t)((const char *)addr - (const char *)m);
    if (ReadFile(f, &dos, sizeof dos, &got, NULL) && got == sizeof dos && dos.e_magic == IMAGE_DOS_SIGNATURE &&
        SetFilePointer(f, dos.e_lfanew, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER && ReadFile(f, &nt, sizeof nt, &got, NULL) && got == sizeof nt &&
        nt.Signature == IMAGE_NT_SIGNATURE && nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
        SetFilePointer(f, dos.e_lfanew + (LONG)offsetof(IMAGE_NT_HEADERS64, OptionalHeader) + nt.FileHeader.SizeOfOptionalHeader, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER) {
        IMAGE_SECTION_HEADER s;
        for (int i = 0; i < nt.FileHeader.NumberOfSections && ReadFile(f, &s, sizeof s, &got, NULL) && got == sizeof s; i++) {
            if (rva < s.VirtualAddress || rva + n > (uint64_t)s.VirtualAddress + s.SizeOfRawData) continue;
            if (SetFilePointer(f, (LONG)(s.PointerToRawData + (rva - s.VirtualAddress)), NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER &&
                ReadFile(f, out, n, &got, NULL) && got == n) found = m;
            break;
        }
    }
    CloseHandle(f);
    if (image_base) *image_base = nt.OptionalHeader.ImageBase;
    if (image_size) *image_size = nt.OptionalHeader.SizeOfImage;
    return found;
}
void *pfg_system_entry(void **vtable, size_t slot) {
    uint64_t v, base;
    DWORD size;
    HMODULE m = vtable ? file_bytes(&vtable[slot], &v, sizeof v, &base, &size) : NULL;
    return m && v > base && v - base < size ? (char *)m + (v - base) : NULL;
}
void *pfg_if_clean(void *fn) {
    unsigned char b[12];
    return fn && file_bytes(fn, b, sizeof b, NULL, NULL) && !memcmp(fn, b, sizeof b) ? fn : NULL;
}

// ---- With the bridge off the game presents to a hidden window; this shows its frames
static struct { ID3D11Device *dev; IDXGISwapChain *sc; HWND wnd; UINT w, h; DXGI_FORMAT fmt; SIZE client; int retry; } g_fb;
void pfg_plain_close(void) {
    DROP(g_fb.sc);
    DROP(g_fb.dev);
    close_window(&g_fb.wnd);
    g_fb.retry = 0;
}
static int fallback_open(HRESULT(STDMETHODCALLTYPE *create)(IDXGIFactory *, IUnknown *, DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **)) {
    IDXGIDevice *xd = NULL;
    IDXGIAdapter *ad = NULL;
    IDXGIFactory *fac = NULL;
    HRESULT hr = ID3D11Device_QueryInterface(g_fb.dev, &IID_IDXGIDevice, (void **)&xd);
    if (SUCCEEDED(hr)) hr = IDXGIDevice_GetAdapter(xd, &ad);
    if (SUCCEEDED(hr)) hr = IDXGIAdapter_GetParent(ad, &IID_IDXGIFactory, (void **)&fac);
    if (SUCCEEDED(hr)) hr = (g_fb.wnd = child_window()) ? S_OK : E_FAIL;
    if (SUCCEEDED(hr)) {
        if (!create) create = fac->lpVtbl->CreateSwapChain;
        for (int flip = 1; flip >= 0; flip--) {   // blit: for formats a flip chain does not take
            DXGI_SWAP_CHAIN_DESC d = {{g_fb.w, g_fb.h, {0, 0}, g_fb.fmt, 0, 0}, {1, 0}, DXGI_USAGE_RENDER_TARGET_OUTPUT, flip ? 3 : 1, g_fb.wnd, TRUE,
                                      flip ? DXGI_SWAP_EFFECT_FLIP_DISCARD : DXGI_SWAP_EFFECT_DISCARD, 0};
            if (SUCCEEDED(hr = create(fac, (IUnknown *)g_fb.dev, &d, &g_fb.sc))) break;
            g_fb.sc = NULL;
        }
        if (SUCCEEDED(hr)) IDXGIFactory_MakeWindowAssociation(fac, g_fb.wnd, DXGI_MWA_NO_WINDOW_CHANGES);
    }
    DROP(fac);
    DROP(ad);
    DROP(xd);
    if (FAILED(hr)) g_log("Pace: no picture without the helper (0x%08lx), trying again", hr);
    return SUCCEEDED(hr);
}
IDXGISwapChain *pfg_plain_frame(ID3D11Resource *src, HRESULT(STDMETHODCALLTYPE *create)(IDXGIFactory *, IUnknown *, DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **)) {
    if (!src || !g_game_window) return NULL;
    D3D11_TEXTURE2D_DESC d = texture_desc(src);
    if (d.SampleDesc.Count > 1) return NULL;
    if (g_fb.retry > 0 && --g_fb.retry) return NULL;
    ID3D11Device *dev = NULL;
    ID3D11Resource_GetDevice(src, &dev);
    if (!g_fb.sc || dev != g_fb.dev || d.Width != g_fb.w || d.Height != g_fb.h || plain(d.Format) != g_fb.fmt) {
        pfg_plain_close();
        g_fb.dev = dev;
        ID3D11Device_AddRef(dev);
        g_fb.w = d.Width; g_fb.h = d.Height; g_fb.fmt = plain(d.Format);
        g_fb.client = (SIZE){0, 0};
        if (!fallback_open(create)) { pfg_plain_close(); g_fb.retry = 120; }
    }
    ID3D11Texture2D *to = NULL;
    RECT r;
    if (g_fb.sc && GetClientRect(g_game_window, &r) && (r.right != g_fb.client.cx || r.bottom != g_fb.client.cy)) {
        SetWindowPos(g_fb.wnd, HWND_TOP, 0, 0, r.right, r.bottom, SWP_NOACTIVATE);   // the picture is stretched to it
        g_fb.client = (SIZE){r.right, r.bottom};
    }
    int ok = g_fb.sc && SUCCEEDED(IDXGISwapChain_GetBuffer(g_fb.sc, 0, &IID_ID3D11Texture2D, (void **)&to));
    if (ok) {
        ID3D11DeviceContext *ctx;
        ID3D11Device_GetImmediateContext(dev, &ctx);
        ID3D11DeviceContext_CopyResource(ctx, RES(to), src);
        DROP(ctx);
        DROP(to);
    }
    DROP(dev);
    return ok ? g_fb.sc : NULL;
}
