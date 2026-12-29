/* The link between the game side (dinput8.dll, Direct3D 11) and pace_helper.exe (Direct3D 12). Copyright (c) 2026 Venix.

   The game side creates everything; the helper opens it by name. A name is the prefix given on the helper's command line
   plus one of the suffixes below. Frames are numbered from 0 and never skip. For every fence, value n + 1 means "frame n".

   A scene frame:  game writes SCENE, DEPTH, MOTION, REACTIVE -> signals F_SCENE n+1, sets scene_ready = n+1, LINK_EV_SCENE
                   helper upscales into UP0/UP1 [n & 1]        -> signals F_UPSCALED n+1
                   game's GPU waits for that, draws the UI, copies the finished picture to FINAL
                                                               -> signals F_FINAL n+1, sets final_ready = n+1, LINK_EV_FINAL
                   helper reads its inputs                     -> signals F_READ n+1 (the game may overwrite them)
                   helper presents                             -> sets presented = n+1, LINK_EV_PRESENTED
   A frame without LINK_UPSCALE skips the second line: scene_ready is not raised for it and F_UPSCALED is not waited for.
   Every counter has one writer; read with acquire, written with release. */
#pragma once
#include <stdint.h>

#define LINK_MAGIC 0x45434150u   /* "PACE" */
#define LINK_VERSION 4u
#define LINK_FRAMES 4u           /* the ring of frame records */

#define LINK_MAP L"_link"
#define LINK_EV_SCENE L"_ev_scene"          /* auto-reset: scene_ready moved, or quit */
#define LINK_EV_FINAL L"_ev_final"          /* auto-reset: final_ready or a setting moved, or quit */
#define LINK_EV_PRESENTED L"_ev_presented"  /* auto-reset: presented or state moved */
#define LINK_F_SCENE L"_f_scene"
#define LINK_F_FINAL L"_f_final"
#define LINK_F_UPSCALED L"_f_upscaled"
#define LINK_F_READ L"_f_read"
#define LINK_T_FINAL L"_t_final"        /* output size, Link::format: the picture with the UI */
#define LINK_T_SCENE L"_t_scene"        /* output size, Link::format: without the UI; render size in the top-left corner */
#define LINK_T_DEPTH L"_t_depth"        /* R32_FLOAT, 0 near .. 1 far, render size in the top-left corner */
#define LINK_T_MOTION L"_t_motion"      /* R16G16_FLOAT, render pixels: where the pixel was last frame minus where it is; no jitter in it */
#define LINK_T_REACTIVE L"_t_reactive"  /* R8_UNORM, render size in the top-left corner; may be missing */
#define LINK_T_UP0 L"_t_up0"            /* output size, Link::format, UAV: the upscaled picture of even frames */
#define LINK_T_UP1 L"_t_up1"            /* ... of odd frames */

enum { LINK_STARTING, LINK_READY, LINK_FAILED, LINK_DEVICE_LOST };   /* Link::state */
enum { LINK_UPSCALE = 1,   /* SCENE is render size with jitter: upscale it */
       LINK_CUT = 2,       /* no history: use nothing of earlier frames */
       LINK_NO_SCENE = 4   /* menu or loading: SCENE is a copy of FINAL, no camera, depth and motion are stale */ };
enum { LINK_FSR, LINK_XESS, LINK_DLSS };   /* Link::want_upscaler, upscaler */
enum { LINK_GEN_AMD, LINK_GEN_XESS, LINK_GEN_DLSS, LINK_GEN_NONE };   /* Link::want_generator, generator; the first is whichever DLL has AMD's name: AMD's own or NoExcuse; only wanted: NONE, nothing is loaded for it */
enum { LINK_FG_OFF = 0, LINK_FG_AUTO = 6 };   /* Link::generate; 1..5 = that many generated frames per real one */

typedef struct {   /* one frame, written before scene_ready / final_ready is raised for it */
    uint32_t flags, render_w, render_h;
    float jitter_x, jitter_y;      /* sub-pixel offset of the picture, render pixels, x right, y down */
    uint32_t pad;
    int64_t input_time;            /* QueryPerformanceCounter when the game read its input for this frame; 0 unknown */
    float view[16], prev_view[16]; /* this and last frame's view-projection, both relative to this frame's eye; row-major,
                                      clip = M x [x y z 1], depth 0 near .. 1 far */
} LinkFrame;

typedef struct {
    /* the game, before the helper starts */
    uint32_t magic, version, game_pid, width, height, format;   /* format: DXGI_FORMAT of the pictures */
    uint32_t adapter_lo; int32_t adapter_hi;
    uint64_t window;               /* the HWND to present to */
    uint32_t first_frame;          /* the first frame this helper handles (not 0 after a restart) */
    uint32_t want_upscaler;        /* FSR takes over if it cannot run */
    uint32_t want_generator;       /* the first takes over if it cannot run */
    uint32_t want_render_w, want_render_h;   /* the largest render size to make room for; 0 the output size */
    uint32_t pad0[17];
    /* the game, at any time */
    volatile uint32_t scene_ready, final_ready, quit;
    volatile uint32_t generate, vsync, limit_us;   /* limit_us: shortest time between two shown frames, 0 none */
    volatile uint32_t steady;      /* even pacing */
    uint32_t pad1[25];
    /* the helper */
    volatile uint32_t state, max_generate;   /* max_generate, before LINK_READY: 1 AMD's own frame generation, 6 NoExcuse, 1..5 XeSS and DLSS,
                                                0 none; XeSS and DLSS may drop to 0 later */
    volatile uint32_t presented;             /* frames given to the screen queue */
    volatile uint32_t shown;                 /* pictures shown so far, generated ones included */
    volatile uint32_t latency_us;            /* input_time to the real frame reaching the screen, averaged over half a second; 0 unknown */
    volatile uint32_t upscale_gpu_us;        /* the upscaler's GPU time, same average */
    volatile uint32_t upscaler;              /* the one in use; may drop to LINK_FSR at any time */
    volatile uint32_t generator;             /* the one in use */
    volatile uint32_t most_render_w, most_render_h;   /* before LINK_READY: larger frames are neither upscaled nor generated from */
    volatile uint32_t vary_us;               /* by how much the time between two shown real frames changes, averaged over half a second */
    uint32_t pad2[21];
    LinkFrame frame[LINK_FRAMES];            /* frame n in [n % LINK_FRAMES] */
} Link;

#ifdef __cplusplus
static_assert(sizeof(LinkFrame) == 160 && sizeof(Link) == 1024, "link layout");
#else
_Static_assert(sizeof(LinkFrame) == 160 && sizeof(Link) == 1024, "link layout");
#endif
