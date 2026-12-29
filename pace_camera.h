// Where the game's camera is (included by pace_core.c). Copyright (c) 2026 Venix.
// Arma writes a projection (112 bytes, cb2) and an object's matrices (240 bytes, cb4: rows 0-2 object to world, 4-6 object to
// view) before its draws. The projection used most often in a frame is the world's; the weapon, a scope's picture and what is
// very far away have their own.
#pragma once

enum { CAM_PROJ = 112, CAM_OBJECT = 240, CAM_PROJS = 8, CAM_STILL = 96 };
typedef struct { float world[12], view[12]; } CamObject;
typedef struct {
    float dist, wide, proj[16];      // how near it begins to see, in metres; its x scale
    float from, to;                  // the depths its viewport draws into
    unsigned uses;
    int objects; CamObject object[CAM_STILL];   // the first ones drawn with it, to find some that did not move since the last frame
} CamProj;
static CamProj g_cam_sets[2][CAM_PROJS], *g_cams = g_cam_sets[0], *g_cams_was = g_cam_sets[1];   // this frame's and the last one's
static CamProj *g_cam_now;               // the one in use, NULL: none
static int g_cams_n, g_cams_lost, g_cam_most;
static unsigned g_cams_frame = ~0u;
static float g_near;                     // the world's dist at the last finished scene
static int g_on_camera;                  // what is drawn now is fixed to the camera: weapon, hands, optics
static double g_camera[16];              // world to clip space, row-major

static int cam_perspective(const float *f) { return f[11] == 1 && f[15] == 0 && f[10] != 0 && f[14] != 0; }
static CamProj *cam_slot(float dist, float wide) {
    CamProj *p = g_cams, *end = g_cams + g_cams_n;
    while (p < end && (fabsf(p->dist / dist - 1) > .002f || fabsf(p->wide / wide - 1) > .0002f)) p++;
    if (p < end) return p;
    if (g_cams_n == CAM_PROJS) { g_cams_lost = 1; return NULL; }   // shortcut: 8 a frame (5 seen); more would need a longer table
    g_cams_n++;
    p->dist = dist; p->wide = wide; p->from = 0; p->to = 1;
    p->uses = 0; p->objects = 0;
    return p;
}
static void cam_projection(const float *f) {
    g_cam_now = cam_perspective(f) ? cam_slot(-f[14] / f[10], f[0]) : NULL;
    g_on_camera = 0;
    if (!g_cam_now) return;
    memcpy(g_cam_now->proj, f, sizeof g_cam_now->proj);
    if (++g_cam_now->uses > g_cams[g_cam_most].uses) g_cam_most = (int)(g_cam_now - g_cams);
    // A weapon is seen from much nearer than the world, whose projection comes first in a frame. Zooming moves the world's a lot
    // from one frame to the next, so the last frame's only counts where a frame begins with the weapon (it is under 2 cm)
    float world = g_cams[0].dist < .02f && g_near > 0 ? g_near : g_cams[0].dist;
    g_on_camera = 2 * g_cam_now->dist < world;
}
static void cam_object(const float *f) {
    CamProj *p = g_cam_now;
    if (!p) return;
    if (p->objects < CAM_STILL && (f[0] != 0 || f[4] != 0 || f[8] != 0)) {
        CamObject *o = &p->object[p->objects++];
        memcpy(o->world, f, sizeof o->world); memcpy(o->view, f + 16, sizeof o->view);
    }
    // Arma draws the world into depths 0.011 to 0.999 and leaves the rest to the weapon and the sky. Taken as 0 to 1, everything
    // beyond 70 m counted as 70 m away: motion wrong by 1.1 pixels while walking, and FSR could not smooth the edges
    if (p->uses % 64 == 1) {
        D3D11_VIEWPORT v; UINT one = 1;
        ID3D11DeviceContext_RSGetViewports(g_ctx, &one, &v);
        if (one && v.MaxDepth - v.MinDepth > .5f) { p->from = v.MinDepth; p->to = v.MaxDepth; }
    }
}
static void cam_note(const float *f, UINT size) {   // each of those writes, in the main view
    if (g_cams_frame != g_frame) {
        CamProj *old = g_cams_was;
        g_cams_was = g_cams; g_cams = old;
        g_cams_frame = g_frame; g_cam_now = NULL;
        g_cams_n = g_cams_lost = g_cam_most = 0;
    }
    if (size == CAM_PROJ) cam_projection(f); else cam_object(f);
}
// Moves the picture by this frame's part of a pixel: row 2 of the projection (clip = [x y z 1] x P) is divided by the depth
static int cam_jitters(const float *f) { return g_fsr_on && g_running == 1 && (g_jx != 0 || g_jy != 0) && cam_perspective(f); }
static void cam_jitter(float *f) {
    f[8] += 2 * g_jx / (float)g_render_w;
    f[9] -= 2 * g_jy / (float)g_render_h;
}

// ---- In double: the map's coordinates reach tens of thousands
typedef struct { double m[16]; } Mat;
static Mat mat_of(const float *rows) {   // Arma writes three, the fourth is 0 0 0 1
    Mat a = {.m[15] = 1};
    for (int i = 0; i < 12; i++) a.m[i] = rows[i];
    return a;
}
static Mat mat_mul(const Mat *a, const Mat *b) { Mat o; pfg_multiply(a->m, b->m, o.m); return o; }

// World to view from one object's two matrices is off by up to 4 mm: that is how fine a float is at coordinate 60000, and each
// frame's error is another one. That made near things tremble in the motion vectors. An object that stands still says exactly
// how the camera moved between two frames, whatever its coordinates: view = object to view now x its inverse then x view then.
static struct { Mat view; unsigned frame; int proj; } g_cam_was = {.frame = ~0u};
static struct { unsigned frames, tied, off; double sum; } g_cam_stat;
static int cam_tied(const CamProj *now, const Mat *plain, Mat *out) {
    static double gap[3];   // between the two ways, last frame
    const CamProj *was = &g_cams_was[g_cam_was.proj];
    const CamObject *a = NULL, *b = NULL;
    float best = 1e30f;
    if (g_cam_was.frame != g_frame - 1) return 0;
    for (int i = 0; i < now->objects; i++) {   // the nearest: the smaller the numbers the finer
        const float *v = now->object[i].view, d = v[3] * v[3] + v[7] * v[7] + v[11] * v[11];
        if (d >= best) continue;
        for (int j = 0; j < was->objects; j++) {   // mostly drawn in the same order
            const CamObject *w = &was->object[(i + j) % was->objects];
            if (w->world[3] == now->object[i].world[3] && !memcmp(w->world, now->object[i].world, sizeof w->world)) { best = d; a = &now->object[i]; b = w; break; }
        }
    }
    if (!a) return 0;
    Mat o = mat_of(a->view), p = mat_of(b->view), back, move, eye, err;
    if (!pfg_invert(p.m, back.m) || !pfg_invert(plain->m, eye.m)) return 0;
    move = mat_mul(&o, &back);
    *out = mat_mul(&move, &g_cam_was.view);
    // both ways must agree but for that error, or the pair was no pair
    err = mat_mul(out, &eye);
    double off = hypot(hypot(err.m[3], err.m[7]), err.m[11]);
    for (int i = 0; i < 16; i++) if (i % 4 < 3 && fabs(err.m[i] - (i % 5 == 0)) > 1e-3) off = 1;
    if (off > .1) { g_cam_stat.off++; return 0; }
    double change = 0;
    for (int i = 0; i < 3; i++) { double e = err.m[i * 4 + 3]; change += (e - gap[i]) * (e - gap[i]); gap[i] = e; }
    g_cam_stat.tied++; g_cam_stat.sum += sqrt(change);
    return 1;
}
static int cam_view(const CamObject *o, Mat *view) {   // from one object
    Mat w = mat_of(o->world), v = mat_of(o->view), back;
    if (!pfg_invert(w.m, back.m)) return 0;
    *view = mat_mul(&v, &back);
    return 1;
}
static void cam_clip(const float *proj, const Mat *view) {   // into g_camera
    double across[16];   // Arma's projection is for rows, everything here for columns
    for (int i = 0; i < 16; i++) across[i] = proj[(i & 3) * 4 + (i >> 2)];
    pfg_multiply(across, view->m, g_camera);
}
// This frame's camera into g_camera; NULL: there is none (menus, loading). Not the next best projection then: it could be the weapon's
static const CamProj *cam_world(void) {
    const CamProj *p = &g_cams[g_cam_most];
    Mat plain, view;
    int i = 0, n = g_cams_frame == g_frame && g_cams_n ? p->objects : 0;
    while (i < n && !cam_view(&p->object[i], &plain)) i++;   // flattened ones do not say
    if (i == n) return NULL;
    if (!cam_tied(p, &plain, &view)) view = plain;
    cam_clip(p->proj, &view);
    g_cam_was.view = view; g_cam_was.frame = g_frame; g_cam_was.proj = g_cam_most;
    if (++g_cam_stat.frames >= 4096) {
        g_log("Pace: the camera's motion taken from something that stands still in %.1f %% of the frames, %.2f mm better than from its place; pairs refused %u",
              g_cam_stat.tied * 100.0 / g_cam_stat.frames, g_cam_stat.tied ? g_cam_stat.sum * 1000 / g_cam_stat.tied : 0, g_cam_stat.off);
        memset(&g_cam_stat, 0, sizeof g_cam_stat);
    }
    return p;
}
