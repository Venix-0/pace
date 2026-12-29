/* The camera matrices Streamline gets, against the ones they come from. No graphics card needed.
   dlss_test.exe <NVIDIA's sl.interposer.dll> <another DLL>: also that only the first counts as signed. Copyright (c) 2026 Venix */
#define WinMain helper_main
#include "../helper/pace_helper.cpp"
#undef WinMain
#include <random>

static int bad;
static void near_to(double a, double b, double off, const char *what) { if (!(fabs(a - b) <= off) && bad++ < 10) printf("FAIL %s: %g, wanted %g\n", what, a, b); }
static void row(const sl::float4x4 &m, const double *v, double *out)   /* v x M, as Streamline does it */
{
    for (int k = 0; k < 4; k++) { out[k] = 0; for (int i = 0; i < 4; i++) out[k] += v[i] * (&m[i].x)[k]; }
}
static void look_at(double yaw, double pitch, const double *eye, double sx, double sy, double zn, double zf, float *m)
{
    double r[3] = {cos(yaw), 0, -sin(yaw)}, f[3] = {sin(yaw) * cos(pitch), sin(pitch), cos(yaw) * cos(pitch)};
    double u[3] = {f[1] * r[2] - f[2] * r[1], f[2] * r[0] - f[0] * r[2], f[0] * r[1] - f[1] * r[0]}, a = zf / (zf - zn);
    for (int i = 0; i < 3; i++) { m[i] = (float)(sx * r[i]); m[4 + i] = (float)(sy * u[i]); m[8 + i] = (float)(a * f[i]); m[12 + i] = (float)f[i]; }
    m[3] = (float)(-sx * dot(r, eye)); m[7] = (float)(-sy * dot(u, eye)); m[11] = (float)(-a * dot(f, eye) - zn * a); m[15] = (float)-dot(f, eye);
}
static void clip(const float *m, const double *p, double *c) { for (int i = 0; i < 4; i++) c[i] = m[4 * i] * p[0] + m[4 * i + 1] * p[1] + m[4 * i + 2] * p[2] + m[4 * i + 3]; }

int wmain(int argc, wchar_t **argv)
{
    std::mt19937 rng(7);
    auto any = [&](double lo, double hi) { return std::uniform_real_distribution<double>(lo, hi)(rng); };
    qpc_freq = 10000000; out_w = 3440; out_h = 1440;
    History h = {};
    for (int n = 0; n < 2000; n++) {
        LinkFrame f = {};
        f.render_w = 1720; f.render_h = 720; f.jitter_x = .25f; f.jitter_y = -.3f;
        double here[3] = {}, before[3] = {any(-.2, .2), any(-.05, .05), any(-.2, .2)}, yaw = any(-3, 3), pitch = any(-1.2, 1.2), sy = any(1, 8), sx = sy * 1440 / 3440, zn = any(.05, .3);
        look_at(yaw, pitch, here, sx, sy, zn, 5000, f.view);
        look_at(yaw + any(-.02, .02), pitch + any(-.02, .02), before, sx, sy, zn, 5000, f.prev_view);
        Camera cam = look(h, n, f, qpc_freq * n / 60);
        sl::Constants k = nv_constants(f, cam);
        near_to(k.cameraNear, zn, zn * .001, "near"); near_to(k.cameraFOV, 2 * atan(1 / sy), 1e-4, "field of view");
        near_to(k.reset == sl::eTrue, n == 0, 0, "reset");
        double c[4], p[4], got[4], back[4], view[4], again[4];
        double world[3], z = exp(any(log(1), log(3000))), x = any(-.9, .9) / sx * z, y = any(-.9, .9) / sy * z;
        for (int i = 0; i < 3; i++) world[i] = here[i] + x * cam.right[i] + y * cam.up[i] + z * cam.forward[i];
        clip(f.view, world, c); clip(f.prev_view, world, p);
        double as[4] = {c[0] / c[3], c[1] / c[3], c[2] / c[3], 1};
        row(k.clipToPrevClip, c, got); row(k.prevClipToClip, p, back); row(k.clipToCameraView, c, view);
        double eye_space[4] = {x, y, z, 1}; row(k.cameraViewToClip, eye_space, again);
        for (int i = 0; i < 2; i++) {
            near_to(got[i] / got[3], p[i] / p[3], 2e-3, "to the last frame"); near_to(back[i] / back[3], as[i], 2e-3, "back from it");
            near_to(again[i] / again[3], as[i], 1e-4, "projection");
        }
        near_to(again[2] / again[3], as[2], 1e-5, "depth"); near_to(view[2] / view[3] / z, 1, .02, "distance from depth"); near_to(view[0] / view[2], x / z, 1e-4, "view x");
        near_to(k.mvecScale.x * 1720, 1, 1e-6, "motion scale"); near_to(k.jitterOffset.y, -.3, 1e-6, "jitter");
    }
    LinkFrame broken = {}; broken.render_w = 1720; broken.render_h = 720; broken.view[0] = NAN;
    sl::Constants k = nv_constants(broken, look(h, 5000, broken, 0));
    for (int i = 0; i < 16; i++) if (!std::isfinite((&k.clipToPrevClip[i / 4].x)[i % 4])) { bad++; printf("FAIL a broken camera gives broken matrices\n"); break; }
    if (k.reset != sl::eTrue) { bad++; printf("FAIL a broken camera does not reset\n"); }
    if (argc > 2 && (!sl::security::verifyEmbeddedSignature(argv[1]) || sl::security::verifyEmbeddedSignature(argv[2]))) { bad++; printf("FAIL signatures\n"); }
    printf(bad ? "%d checks failed\n" : "dlss_test passed\n", bad);
    return bad != 0;
}
