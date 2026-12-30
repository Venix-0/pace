// pace_x64.dll of the Workshop item: starts Pace from the mod's folder. Copyright (c) 2026 Venix. MIT licence.
// An Arma extension. addon\boot.sqf calls it while the game reads its addons' configs, before there is a window or a Direct3D device,
// and it loads pace_game.dll from beside it. So no file has to be in Arma's folder for it: without Pace ticked, or with BattlEye on,
// which refuses extensions it does not know, the game starts as if Pace did not exist.
// On a Radeon it asks once whether NoExcuse-FG may be downloaded, and has noexcuse.ps1 do it. It has no networking itself.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GAME_DLL L"pace_game.dll"
enum { PATHS = MAX_PATH + 80 };
static HMODULE g_self;
static const char *g_said;   // what the boot said

static int there(const wchar_t *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }
static int folder_of(HMODULE m, wchar_t p[MAX_PATH]) {   // without the last backslash
    DWORD n = GetModuleFileNameW(m, p, MAX_PATH);
    wchar_t *end = n && n < MAX_PATH ? wcsrchr(p, L'\\') : NULL;
    if (end) *end = 0;
    return end != NULL;
}
static int ask(const wchar_t *text) { return MessageBoxW(GetActiveWindow(), text, L"Pace", MB_YESNO | MB_ICONQUESTION | MB_TOPMOST | MB_SETFOREGROUND) == IDYES; }
static void remember(const wchar_t *dir, const wchar_t *file) {   // an empty file in Arma's Pace folder: not asked again
    wchar_t p[PATHS];
    _snwprintf(p, PATHS, L"%ls\\Pace", dir);
    CreateDirectoryW(p, NULL);
    HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
}

// ---- dinput8.dll in Arma's folder: from Pace's first Workshop version, which needed it, from the zip on GitHub, or another mod's
enum { NONE, FIRST, GITHUB, OTHER, UNREADABLE };
static int holds(const char *t, DWORD n, const wchar_t *text) {   // a text of its version resource
    size_t k = wcslen(text) * sizeof *text;
    for (DWORD i = 0; i + k <= n; i++) if (t[i] == (char)*text && !memcmp(t + i, text, k)) return 1;
    return 0;
}
static int look(const wchar_t *dll) {
    if (!there(dll)) return NONE;
    HANDLE f = CreateFileW(dll, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return UNREADABLE;
    DWORD n = GetFileSize(f, NULL), got = 0;
    char *t = n && n < 64u << 20 ? malloc(n) : NULL;
    int ok = t && ReadFile(f, t, n, &got, NULL) && got == n;
    int r = !ok ? UNREADABLE : holds(t, n, L"Pace Workshop start") ? FIRST : holds(t, n, L"Venix") ? GITHUB : OTHER;
    CloseHandle(f);
    free(t);
    return r;
}

// ---- NoExcuse-FG
static int radeon(void) {
    DISPLAY_DEVICEW d = {.cb = sizeof d};
    for (DWORD i = 0; EnumDisplayDevicesW(NULL, i, &d, 0); i++) if (wcsstr(d.DeviceString, L"Radeon")) return 1;
    return 0;
}
static void noexcuse(const wchar_t *mod, const wchar_t *dir) {   // the script that gets it, in its own window; waits for it, 5 minutes at most
    wchar_t sys[MAX_PATH], exe[MAX_PATH + 64], line[4 * MAX_PATH];
    STARTUPINFOW s = {.cb = sizeof s};
    PROCESS_INFORMATION p;
    UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    _snwprintf(exe, MAX_PATH + 64, L"%ls\\WindowsPowerShell\\v1.0\\powershell.exe", sys);
    _snwprintf(line, 4 * MAX_PATH, L"\"%ls\" -NoProfile -ExecutionPolicy Bypass -File \"%ls\\noexcuse.ps1\" -Yes -Game \"%ls\"", exe, mod, dir);
    if (!CreateProcessW(exe, line, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, NULL, &s, &p)) return;
    WaitForSingleObject(p.hProcess, 300000);
    CloseHandle(p.hThread);
    CloseHandle(p.hProcess);
}

// ---- What the scripts call. The answers go to Arma's log (.rpt)
static const char *boot(void) {
    wchar_t dir[MAX_PATH], mod[MAX_PATH], dll[PATHS], old[PATHS], no[PATHS], asked[PATHS], ne[PATHS], pace[PATHS];
    HMODULE game = GetModuleHandleW(L"arma3_x64.exe");
    if (!game || game != GetModuleHandleW(NULL)) return "only arma3_x64.exe is supported - off";
    if (GetModuleHandleW(L"BEClient_x64.dll")) return "BattlEye runs - off";
    if (!folder_of(game, dir) || !folder_of(g_self, mod)) return "the path of a folder is too long - off";
    _snwprintf(dll, PATHS, L"%ls\\dinput8.dll", dir);
    _snwprintf(old, PATHS, L"%ls\\dinput8.dll.pace_old", dir);
    _snwprintf(no, PATHS, L"%ls\\Pace\\workshop_no.txt", dir);
    _snwprintf(asked, PATHS, L"%ls\\Pace\\noexcuse_asked.txt", dir);
    _snwprintf(ne, PATHS, L"%ls\\Pace\\amd_fidelityfx_framegeneration_dx12.dll.noexcuse", dir);
    _snwprintf(pace, PATHS, L"%ls\\" GAME_DLL, mod);
    DeleteFileW(old);   // from the last time; in use it stays
    int what = look(dll);
    if (what == UNREADABLE) return "dinput8.dll in Arma's folder cannot be read - off";
    if (what == GITHUB) {   // the game has loaded it: that Pace runs already
        if (there(no)) return "the Pace installed by hand in Arma's folder runs; to be asked again delete Pace\\workshop_no.txt there";
        if (ask(L"Pace is already installed by hand in your Arma 3 folder. Use the Workshop's Pace from now on? It updates by itself.\n\n"
                L"This removes Pace's dinput8.dll from there. Your settings stay, and NoExcuse-FG if you have it.")) {
            return MoveFileExW(dll, old, MOVEFILE_REPLACE_EXISTING) ? "the Pace installed by hand runs for the last time" : "the dinput8.dll in Arma's folder could not be removed";
        }
        remember(dir, no);
        return "the Pace installed by hand in Arma's folder stays";
    }
    // the first version's file is not needed any more, and Arma may not start with it when BattlEye is on. In use it can be renamed, not deleted
    if (what == FIRST) MoveFileExW(dll, old, MOVEFILE_REPLACE_EXISTING);
    if (GetModuleHandleW(GAME_DLL)) return "started by the first version's dinput8.dll, which is removed now";
    if (!there(ne) && !there(asked) && radeon()) {
        int yes = ask(L"Also install NoExcuse-FG by versodv? It adds 3x to 6x frame generation on your Radeon. Without it Pace has 2x.\n\n"
            L"It is downloaded now (11 MB) from its author's page on GitHub. It is a separate program for personal, non-commercial use, and its author says: "
            L"not in games with an anti-cheat running. Yes accepts its licence:\ngithub.com/versodv/NoExcuse-FG/blob/main/LICENSE\n\n"
            L"You are asked only once. NoExcuse.bat in the mod's folder gets it later.");
        remember(dir, asked);
        if (yes) noexcuse(mod, dir);
    }
    return LoadLibraryExW(pace, NULL, LOAD_WITH_ALTERED_SEARCH_PATH) ? "started, see pace.log in Arma's folder" : "pace_game.dll in the mod's folder could not be loaded - off";
}
void RVExtension(char *out, unsigned size, const char *function) {
    if (!size) return;
    if (!strcmp(function, "boot") && !g_said) g_said = boot();   // Arma may read that config entry more than once
    _snprintf(out, size, "%s", g_said ? g_said : "late");
    out[size - 1] = 0;
}
void RVExtensionVersion(char *out, unsigned size) { if (size) _snprintf(out, size, "2.0"), out[size - 1] = 0; }

BOOL WINAPI DllMain(HINSTANCE self, DWORD why, void *unused) {
    (void)unused;
    if (why == DLL_PROCESS_ATTACH) { g_self = self; DisableThreadLibraryCalls(self); }
    return TRUE;
}
