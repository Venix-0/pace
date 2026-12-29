// Copyright (c) 2026 Venix.
// "Save FSR picture": four frames of known pictures must come out of the file as they went in. shot_test.exe <empty folder>
#define pfg_scene_texture t_scene_
#define pfg_motion_texture t_mv_
#define pfg_depth_target t_depth_
#include "../pace_core.c"
#include <stdarg.h>
static ID3D11Texture2D *t[4]; static ID3D11UnorderedAccessView *du;
ID3D11Texture2D *t_scene_(void) { return t[0]; }
ID3D11Texture2D *t_mv_(void) { return t[2]; }
ID3D11UnorderedAccessView *t_depth_(void) { return du; }
static void say(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); puts(""); }
static unsigned value(int f, int i, UINT x, UINT y) { return (unsigned)(f * 7919 + i * 104729 + x * 31 + y * 1009) & 0x3F7FFFFF; }
int main(int argc, char **argv) {
    enum { W = 333, H = 77, OW = 500, OH = 116 };   // rows that the card pads
    static unsigned px[OW * OH];
    static const DXGI_FORMAT F[4] = {DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R16G16_FLOAT, DXGI_FORMAT_R8G8B8A8_UNORM};
    int bad = 0;
    if (argc < 2 || FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &g_dev, NULL, &g_ctx))) return 2;
    calls_hook();
    g_log = say; MultiByteToWideChar(CP_ACP, 0, argv[1], -1, g_dir, MAX_PATH);
    wchar_t p[MAX_PATH]; _snwprintf(p, MAX_PATH, L"%ls\\%ls", g_dir, g_folder); CreateDirectoryW(p, NULL);
    for (int i = 0; i < 4; i++) {
        D3D11_TEXTURE2D_DESC d = {i == 3 ? OW : W, i == 3 ? OH : H, 1, 1, F[i], {1, 0}, D3D11_USAGE_DEFAULT, i == 1 ? D3D11_BIND_UNORDERED_ACCESS : D3D11_BIND_SHADER_RESOURCE, 0, 0};
        if (FAILED(ID3D11Device_CreateTexture2D(g_dev, &d, NULL, &t[i]))) return 2;
    }
    if (FAILED(ID3D11Device_CreateUnorderedAccessView(g_dev, (ID3D11Resource *)t[1], NULL, &du))) return 2;
    g_shot_wanted = 1; g_shot_due = GetTickCount64() + 60000; shot_frame((ID3D11Resource *)t[3]);
    if (!g_shot_wanted) { bad++; puts("FAILED: did not wait"); }
    g_shot_due = 0;
    for (int f = 0; f < 4; f++) {
        if (!g_shot_wanted) { bad++; puts("FAILED: done too early"); }
        g_frame = 100 + f; g_jx = .25f * f; g_cams_n = 2; g_cams[1].uses = 5 + f; g_camera[15] = f;
        for (int i = 0; i < 4; i++) { UINT w = i == 3 ? OW : W, h = i == 3 ? OH : H; for (UINT y = 0; y < h; y++) for (UINT x = 0; x < w; x++) px[y * w + x] = value(f, i, x, y);
            ID3D11DeviceContext_UpdateSubresource(g_ctx, (ID3D11Resource *)t[i], 0, NULL, px, w * 4, 0); }
        shot_frame((ID3D11Resource *)t[3]);
    }
    if (g_shot_wanted) { bad++; puts("FAILED: not finished after four"); }
    _snwprintf(p, MAX_PATH, L"%ls\\%ls\\shots\\fsr_1.raw", g_dir, g_folder); FILE *o = _wfopen(p, L"rb");
    if (!o) { puts("FAILED: no file"); return 1; }
    for (int f = 0; f < 4; f++) {
        ShotHead h; if (fread(&h, sizeof h, 1, o) != 1 || h.frame != 100u + f || memcmp(h.is, "PACE", 4) || h.jitter[0] != .25f * f || h.cam[1].uses != 5u + f || h.camera[15] != f) { bad++; printf("FAILED: head %d\n", f); }
        for (int i = 0; i < 4; i++) { UINT w = i == 3 ? OW : W, n = w * (i == 3 ? OH : H), wrong = 0; if (fread(px, 4, n, o) != n) wrong = n; else for (UINT k = 0; k < n; k++) wrong += px[k] != value(f, i, k % w, k / w);
            if (wrong) { bad++; printf("FAILED: frame %d picture %d: %u pixels\n", f, i, wrong); } }
    }
    if (fgetc(o) != EOF) { bad++; puts("FAILED: more in the file"); }
    fclose(o); puts(bad ? "shot_test FAILED" : "shot_test passed"); return bad != 0;
}
