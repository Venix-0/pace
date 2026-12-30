// dinput8.dll in the game folder. Arma asks for DirectInput by that name, so this is loaded before the game's own start runs:
// it starts Pace and hands DirectInput on to Windows. Copyright (c) 2026 Venix.
// From the Workshop the same file is pace_game.dll in the mod's folder: workshop\pace_start.c loads it a little later, still before
// the game's window, and it takes the place of DirectInput in the game's imports.
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "pace_version.h"

int pace_install(HMODULE game, const wchar_t *dir, void (*log)(const char *fmt, ...));   // pace_core.c
void pace_directinput(void *made);
void *pace_hook_directinput(HMODULE game, void *ours);

// ---- pace.log. Open all the time, for others to read too; a line is one write, so lines of several threads do not mix and the
// last one is there after a crash
static HANDLE g_file = INVALID_HANDLE_VALUE;
static void say(const char *fmt, ...) {
    char line[2048];
    SYSTEMTIME now;
    va_list more;
    DWORD done;
    GetLocalTime(&now);
    int n = sprintf(line, "[%02d:%02d:%02d.%03d] ", now.wHour, now.wMinute, now.wSecond, now.wMilliseconds);
    va_start(more, fmt);
    int text = vsnprintf(line + n, sizeof line - (size_t)n - 2, fmt, more);
    va_end(more);
    n += text < 0 ? 0 : min(text, (int)sizeof line - n - 3);
    memcpy(line + n, "\r\n", 2);
    WriteFile(g_file, line, (DWORD)n + 2, &done, NULL);
}
static void log_open(const wchar_t *path) {
    enum { MOST = 1 << 20, KEPT = 1 << 18 };   // past the first only the newest of it stays, from a whole line on
    static char tail[KEPT];
    const DWORD all = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    DWORD got = 0, done;
    HANDLE f = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, all, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        if (GetFileSize(f, NULL) > MOST && SetFilePointer(f, -KEPT, NULL, FILE_END) != INVALID_SET_FILE_POINTER && ReadFile(f, tail, KEPT, &got, NULL)) {
            const char *from = memchr(tail, '\n', got);
            if (from++) {
                SetFilePointer(f, 0, NULL, FILE_BEGIN);
                WriteFile(f, from, (DWORD)(tail + got - from), &done, NULL);
                SetEndOfFile(f);
            }
        }
        CloseHandle(f);
    }
    g_file = CreateFileW(path, FILE_APPEND_DATA, all, NULL, OPEN_ALWAYS, 0, NULL);
}

// ---- The only function of dinput8.dll that Arma imports. The real one is loaded at the first call: not allowed in DllMain
typedef HRESULT(WINAPI *make_fn)(HINSTANCE, DWORD, REFIID, void **, IUnknown *);
static make_fn g_before;   // from the Workshop: what the game had there, Windows' own or another mod's
HRESULT WINAPI pace_DirectInput8Create(HINSTANCE who, DWORD version, REFIID id, void **out, IUnknown *outer) {
    static make_fn windows;
    static __thread int inside;   // the one before may call this one again: the dinput8.dll of Pace's first Workshop version does
    if (g_before && !inside) {
        inside = 1;
        HRESULT r = g_before(who, version, id, out, outer);
        inside = 0;
        if (r == S_OK && out) pace_directinput(*out);
        return r;
    }
    if (!windows) {
        wchar_t p[MAX_PATH + 16];   // by its whole path: the bare name is this DLL
        UINT n = GetSystemDirectoryW(p, MAX_PATH);
        if (n && n < MAX_PATH) windows = (void *)GetProcAddress(LoadLibraryW(lstrcatW(p, L"\\dinput8.dll")), "DirectInput8Create");
        if (!windows) return E_FAIL;
    }
    HRESULT hr = windows(who, version, id, out, outer);
    if (hr == S_OK && out && !inside) pace_directinput(*out);
    return hr;
}

// ---- From the Workshop: its programs are copied into the game's Pace folder, those that are new or changed. There everything is as after
// the installer from GitHub: NoExcuse can take the place of AMD's DLL, and Steam's folder stays as Steam made it
#define FG_DLL L"amd_fidelityfx_framegeneration_dx12.dll"
static int there(const wchar_t *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }
static int bring_one(const wchar_t *from, const wchar_t *to) {   // 1: copied, 0: was there, -1: failed
    WIN32_FILE_ATTRIBUTE_DATA a, b;
    wchar_t part[MAX_PATH + 8];
    if (GetFileAttributesExW(from, GetFileExInfoStandard, &a) && GetFileAttributesExW(to, GetFileExInfoStandard, &b) &&
        a.nFileSizeLow == b.nFileSizeLow && !CompareFileTime(&a.ftLastWriteTime, &b.ftLastWriteTime)) return 0;
    _snwprintf(part, MAX_PATH + 8, L"%ls.new", to); part[MAX_PATH + 7] = 0;
    if (CopyFileW(from, part, FALSE) && MoveFileExW(part, to, MOVEFILE_REPLACE_EXISTING)) return 1;
    say("Pace: %ls could not be copied to the game's folder (%lu)", from, GetLastError());
    DeleteFileW(part);
    return -1;
}
static void bring(const wchar_t *mod, const wchar_t *game) {
    wchar_t from[MAX_PATH], to[MAX_PATH], mark[MAX_PATH];
    WIN32_FIND_DATAW d;
    int copied = 0, failed = 0;
    if (wcslen(mod) > MAX_PATH - 80 || wcslen(game) > MAX_PATH - 80) { say("Pace: the path of the mod's or the game's folder is too long"); return; }
    _snwprintf(to, MAX_PATH, L"%ls\\Pace", game);
    CreateDirectoryW(to, NULL);
    _snwprintf(from, MAX_PATH, L"%ls\\Pace\\*", mod);
    HANDLE f = FindFirstFileW(from, &d);
    if (f == INVALID_HANDLE_VALUE) { say("Pace: there is no folder Pace in %ls", mod); return; }
    do {
        if ((d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || wcslen(d.cFileName) > 60) continue;
        int fg = !_wcsicmp(d.cFileName, FG_DLL), r;
        _snwprintf(from, MAX_PATH, L"%ls\\Pace\\%ls", mod, d.cFileName);
        _snwprintf(to, MAX_PATH, L"%ls\\Pace\\%ls%ls", game, d.cFileName, fg ? L".amd-original" : L"");
        r = bring_one(from, to); copied += r > 0; failed += r < 0;
        if (!fg) continue;
        _snwprintf(to, MAX_PATH, L"%ls\\Pace\\" FG_DLL, game);
        _snwprintf(mark, MAX_PATH, L"%ls\\Pace\\fg_mfg_on.txt", game);
        if (there(mark) && there(to)) continue;   // NoExcuse is in its place (pace_choices.h)
        r = bring_one(from, to); copied += r > 0; failed += r < 0;
        DeleteFileW(mark);
    } while (FindNextFileW(f, &d));
    FindClose(f);
    say("Pace: from the Workshop: %d files copied into the game's Pace folder, %d failed", copied, failed);
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD why, void *unused) {
    (void)unused;
    HMODULE game = GetModuleHandleW(L"arma3_x64.exe");
    if (why != DLL_PROCESS_ATTACH || !game || game != GetModuleHandleW(NULL)) return TRUE;   // the launcher, the server
    DisableThreadLibraryCalls(self);
    wchar_t dir[MAX_PATH], files[MAX_PATH], log[MAX_PATH + 16];   // the game's folder and this DLL's, mostly the same
    DWORD n = GetModuleFileNameW(game, dir, MAX_PATH), m = GetModuleFileNameW(self, files, MAX_PATH);
    if (!n || n == MAX_PATH || !m || m == MAX_PATH) return TRUE;
    *wcsrchr(dir, L'\\') = 0;
    *wcsrchr(files, L'\\') = 0;
    _snwprintf(log, MAX_PATH + 16, L"%ls\\pace.log", dir);
    log_open(log);
    SYSTEMTIME t;
    GetLocalTime(&t);
    say("======== Pace %s - game started %04d-%02d-%02d %02d:%02d ========", MOD_VERSION, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
    // BattlEye lets no unknown DLL into the game. Pace does nothing to get past it
    if (GetModuleHandleW(L"BEClient_x64.dll")) say("Pace: BattlEye runs, so Pace stays off. Start the game without BattlEye to use it");
    else {
        int workshop = _wcsicmp(dir, files) != 0;
        if (workshop) bring(files, dir);
        if (pace_install(game, dir, say) && workshop) g_before = (make_fn)pace_hook_directinput(game, (void *)pace_DirectInput8Create);
    }
    return TRUE;
}
