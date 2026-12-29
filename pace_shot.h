// The F11 menu's "Save FSR picture" (included by pace_core.c). Copyright (c) 2026 Venix.
// What FSR gets and gives, four frames in a row as fsr_<n>.raw (tests/shot_check.py reads it), and the last picture as a .bmp.
// Kept on the graphics card's side until the fourth, so that writing them does not stretch the time between them
#pragma once

enum { SHOT_FRAMES = 4, SHOT_PICS = 4 };   // the game's picture, depth, motion, FSR's picture; four bytes a pixel each
typedef struct {
    char is[4]; unsigned frame, w[SHOT_PICS], h[SHOT_PICS];
    float jitter[2];
    int cams; struct { float dist, wide; unsigned uses; } cam[CAM_PROJS];   // every projection of the frame
    double camera[16];
} ShotHead;
static void shot_bmp(const wchar_t *path, const D3D11_MAPPED_SUBRESOURCE *m, UINT w, UINT h) {
    FILE *b = _wfopen(path, L"wb");
    unsigned char *row = malloc((size_t)w * 4);
    if (b && row) {
        BITMAPFILEHEADER fh = {0x4D42, 54 + w * h * 4, 0, 0, 54};
        BITMAPINFOHEADER ih = {sizeof ih, (LONG)w, -(LONG)h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        fwrite(&fh, 14, 1, b); fwrite(&ih, 40, 1, b);
        for (UINT y = 0; y < h; y++) {
            const unsigned char *q = (const unsigned char *)m->pData + (size_t)y * m->RowPitch;
            for (UINT x = 0; x < w; x++) { row[x * 4] = q[x * 4 + 2]; row[x * 4 + 1] = q[x * 4 + 1]; row[x * 4 + 2] = q[x * 4]; row[x * 4 + 3] = 255; }
            fwrite(row, 4, w, b);
        }
    }
    if (b) fclose(b);
    free(row);
}
static void shot_frame(ID3D11Resource *bb) {   // F11 "Save FSR picture"
    static ID3D11Texture2D *stg[SHOT_FRAMES][SHOT_PICS];
    static ShotHead head[SHOT_FRAMES];
    static int at;
    if (GetTickCount64() < g_shot_due) return;
    ID3D11Resource *from[SHOT_PICS] = {(ID3D11Resource *)pfg_scene_texture(), NULL, (ID3D11Resource *)pfg_motion_texture(), bb};
    if (pfg_depth_target()) ID3D11UnorderedAccessView_GetResource(pfg_depth_target(), &from[1]);
    int ok = from[0] && from[1] && from[2];
    for (int f = 0; ok && !at && f < SHOT_FRAMES; f++) for (int i = 0; ok && i < SHOT_PICS; i++) {
        D3D11_TEXTURE2D_DESC d;
        ID3D11Texture2D_GetDesc((ID3D11Texture2D *)from[i], &d);
        D3D11_TEXTURE2D_DESC s = {d.Width, d.Height, 1, 1, d.Format, {1, 0}, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0};
        head[f].w[i] = d.Width; head[f].h[i] = d.Height;
        ok = SUCCEEDED(ID3D11Device_CreateTexture2D(g_dev, &s, NULL, &stg[f][i]));
    }
    if (ok) {
        ShotHead *h = &head[at];
        *h = (ShotHead){.is = {'P', 'A', 'C', 'E'}, .frame = g_frame, .jitter = {g_jx, g_jy}, .cams = g_cams_n, .w = {h->w[0], h->w[1], h->w[2], h->w[3]}, .h = {h->h[0], h->h[1], h->h[2], h->h[3]}};
        for (int i = 0; i < g_cams_n; i++) { h->cam[i].dist = g_cams[i].dist; h->cam[i].wide = g_cams[i].wide; h->cam[i].uses = g_cams[i].uses; }
        memcpy(h->camera, g_camera, sizeof h->camera);
        for (int i = 0; i < SHOT_PICS; i++) ID3D11DeviceContext_CopySubresourceRegion(g_ctx, (ID3D11Resource *)stg[at][i], 0, 0, 0, 0, from[i], 0, NULL);
        at++;
    }
    if (from[1]) ID3D11Resource_Release(from[1]);
    if (ok && at < SHOT_FRAMES) return;
    wchar_t p[MAX_PATH], q[MAX_PATH], name[40];
    CreateDirectoryW(mod_file(L"shots", p), NULL);
    int k = 0;
    do _snwprintf(name, 40, L"shots\\fsr_%d.bmp", ++k); while (have(name) && k < 9999);
    mod_file(name, p);
    _snwprintf(name, 40, L"shots\\fsr_%d.raw", k);
    mod_file(name, q);
    FILE *o = ok ? _wfopen(q, L"wb") : NULL;
    for (int f = 0; f < SHOT_FRAMES; f++) for (int i = 0; i < SHOT_PICS; i++) {
        D3D11_MAPPED_SUBRESOURCE m;
        if (!i && o) fwrite(&head[f], sizeof head[f], 1, o);
        if (ok && SUCCEEDED(ORIG(Map, g_ctx)(g_ctx, (ID3D11Resource *)stg[f][i], 0, D3D11_MAP_READ, 0, &m))) {
            for (UINT y = 0; o && y < head[f].h[i]; y++) fwrite((const char *)m.pData + (size_t)y * m.RowPitch, 4, head[f].w[i], o);
            if (f == SHOT_FRAMES - 1 && i == SHOT_PICS - 1) shot_bmp(p, &m, head[f].w[i], head[f].h[i]);
            ORIG(Unmap, g_ctx)(g_ctx, (ID3D11Resource *)stg[f][i], 0);
        }
        if (stg[f][i]) { ID3D11Texture2D_Release(stg[f][i]); stg[f][i] = NULL; }
    }
    int whole = o && !ferror(o);
    if (o && fclose(o)) whole = 0;
    g_shot_wanted = at = 0;
    if (whole) g_log("F11 menu: picture saved as shots\\fsr_%d.bmp, FSR's four frames as fsr_%d.raw", k, k);
    else g_log("F11 menu: the picture could not be saved");
}
