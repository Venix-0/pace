// Pace's folder and what it keeps there (included by pace_core.c). Copyright (c) 2026 Venix.
// panel.ini has the F11 menu's settings, rdna3_mlfg.ini NoExcuse's: lines "key=value". Only a changed value's line is touched, so
// comments and keys of others stay. A file is written whole beside the old one and then takes its place: a crash or a power cut
// in between leaves the old one.
#pragma once

static const wchar_t *g_folder = L"Pace", *g_exe = L"pace_helper.exe", VULKAN_EXE[] = L"pace_helper_vk.exe";
static wchar_t *mod_file(const wchar_t *name, wchar_t p[MAX_PATH]) { _snwprintf(p, MAX_PATH - 1, L"%ls\\%ls\\%ls", g_dir, g_folder, name); p[MAX_PATH - 1] = 0; return p; }
static int have(const wchar_t *name) { wchar_t p[MAX_PATH]; return GetFileAttributesW(mod_file(name, p)) != INVALID_FILE_ATTRIBUTES; }
static int folder_find(void) {   // 0: Pace is not installed. The second names are from before the rename
    static const wchar_t *const FOLDER[] = {L"Pace", L"FrameBridge"}, *const EXE[] = {L"pace_helper.exe", L"helper64.exe"};
    for (int i = 0; i < 4; i++) {
        g_folder = FOLDER[i / 2]; g_exe = EXE[i % 2];
        if (have(g_exe)) return 1;
    }
    g_folder = FOLDER[0]; g_exe = EXE[0];
    return 0;
}

static char *file_read(const wchar_t *name) {   // to be freed; NULL: not there
    wchar_t p[MAX_PATH]; DWORD got = 0;
    HANDLE f = CreateFileW(mod_file(name, p), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    DWORD n = GetFileSize(f, NULL);
    char *t = n < 1 << 20 ? calloc(n + 1, 1) : NULL;
    if (t && !ReadFile(f, t, n, &got, NULL)) { free(t); t = NULL; }
    CloseHandle(f);
    return t;
}
static int file_write(const wchar_t *name, const char *t) {
    wchar_t p[MAX_PATH], tmp[MAX_PATH + 4]; DWORD n = (DWORD)strlen(t), done = 0;
    _snwprintf(tmp, MAX_PATH + 4, L"%ls.new", mod_file(name, p));
    HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    int ok = WriteFile(f, t, n, &done, NULL) && done == n;
    CloseHandle(f);
    ok = ok && MoveFileExW(tmp, p, MOVEFILE_REPLACE_EXISTING);
    if (!ok) DeleteFileW(tmp);
    return ok;
}

typedef struct { const wchar_t *name; char *text; int read, there, changed; } Ini;
static Ini g_ini = {.name = L"panel.ini"}, g_ne = {.name = L"rdna3_mlfg.ini"};
static void ini_read(Ini *f) {   // once; then the text here is the file
    if (f->read) return;
    free(f->text);
    f->text = file_read(f->name);
    f->there = f->text != NULL;
    if (!f->there) f->text = calloc(1, 1);
    f->read = 1; f->changed = 0;
}
static char *ini_line(Ini *f, const char *key) {
    size_t n = strlen(key);
    ini_read(f);
    for (char *l = f->text; l; l = strchr(l, '\n')) {
        l += *l == '\n';
        if (!strncmp(l, key, n) && l[n] == '=') return l;
    }
    return NULL;
}
static float ini_num(Ini *f, const char *key, float otherwise) {
    const char *l = ini_line(f, key);
    char *end;
    if (!l) return otherwise;
    l += strlen(key) + 1;
    float v = strtof(l, &end);
    if (end == l) return strncmp(l, "Auto", 4) ? otherwise : 1;   // NoExcuse's QueueCut
    return fabsf(v) < 1e6f ? v : otherwise;   // not for "nan" either
}
static void ini_put(Ini *f, const char *key, const char *value) {   // NULL: the line goes
    char *l = ini_line(f, key);
    if (f == &g_ne && !f->there) return;   // NoExcuse is not installed
    size_t head = l ? (size_t)(l - f->text) : strlen(f->text), was = l ? strcspn(l, "\r\n") : 0, v = strlen(key) + 1;
    if (l ? value && was == v + strlen(value) && !strncmp(l + v, value, was - v) : !value) return;
    const char *rest = f->text + head + was;
    if (!value) rest += strspn(rest, "\r\n");
    size_t size = strlen(f->text) + v + (value ? strlen(value) : 0) + 5;
    char *t = malloc(size);
    if (!t) return;
    int fresh = !l && head && f->text[head - 1] != '\n';
    snprintf(t, size, "%.*s%s%s%s%s%s%s", (int)head, f->text, fresh ? "\r\n" : "", value ? key : "", value ? "=" : "", value ? value : "", l ? "" : "\r\n", rest);
    free(f->text);
    f->text = t; f->changed = 1;
}
static void ini_put_num(Ini *f, const char *key, double v) { char t[32]; snprintf(t, sizeof t, "%g", v); ini_put(f, key, t); }
static void ini_save(Ini *f) {
    if (!f->changed) return;
    if (file_write(f->name, f->text)) f->there = 1;
    else g_log("Pace: %ls cannot be written (%lu) - the change lasts until the game ends", f->name, GetLastError());
    f->changed = 0;
}
