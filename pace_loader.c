// dinput8.dll in the game folder. Arma asks for DirectInput by that name, so this is loaded before the game's own start runs:
// it starts Pace and hands DirectInput on to Windows. Copyright (c) 2026 Venix.
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "pace_version.h"

int pace_install(HMODULE game, const wchar_t *dir, void (*log)(const char *fmt, ...));   // pace_core.c
void pace_directinput(void *made);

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
HRESULT WINAPI pace_DirectInput8Create(HINSTANCE who, DWORD version, REFIID id, void **out, IUnknown *outer) {
    static HRESULT(WINAPI *windows)(HINSTANCE, DWORD, REFIID, void **, IUnknown *);
    if (!windows) {
        wchar_t p[MAX_PATH + 16];   // by its whole path: the bare name is this DLL
        UINT n = GetSystemDirectoryW(p, MAX_PATH);
        if (n && n < MAX_PATH) windows = (void *)GetProcAddress(LoadLibraryW(lstrcatW(p, L"\\dinput8.dll")), "DirectInput8Create");
        if (!windows) return E_FAIL;
    }
    HRESULT hr = windows(who, version, id, out, outer);
    if (hr == S_OK && out) pace_directinput(*out);
    return hr;
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD why, void *unused) {
    (void)unused;
    HMODULE game = GetModuleHandleW(L"arma3_x64.exe");
    if (why != DLL_PROCESS_ATTACH || !game || game != GetModuleHandleW(NULL)) return TRUE;   // the launcher, the server
    DisableThreadLibraryCalls(self);
    wchar_t dir[MAX_PATH], log[MAX_PATH + 16];
    DWORD n = GetModuleFileNameW(self, dir, MAX_PATH);
    if (!n || n == MAX_PATH) return TRUE;
    *wcsrchr(dir, L'\\') = 0;
    _snwprintf(log, MAX_PATH + 16, L"%ls\\pace.log", dir);
    log_open(log);
    SYSTEMTIME t;
    GetLocalTime(&t);
    say("======== Pace %s - game started %04d-%02d-%02d %02d:%02d ========", MOD_VERSION, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
    // BattlEye lets no unknown DLL into the game. Pace does nothing to get past it
    if (GetModuleHandleW(L"BEClient_x64.dll")) say("Pace: BattlEye runs, so Pace stays off. Start the game without BattlEye to use it");
    else pace_install(game, dir, say);
    return TRUE;
}
