// pace_x64.dll of the Workshop item: starts Pace from the mod's folder. Copyright (c) 2026 Venix. MIT licence.
// It has two jobs. In the mod's folder it is an extension: Arma's script fn_start.sqf calls it, and when the file is not there yet
// it asks the player whether it may put a copy of itself, as dinput8.dll, into Arma's folder, and restarts the game once.
// There Arma loads it at every start, before anything else, as it asks for DirectInput by that name. If a mod in -mod= has a
// pace_game.dll it loads that, and Pace runs; if not, it only hands DirectInput on to Windows, and nothing is changed.
// On a Radeon it also asks whether NoExcuse-FG may be downloaded, and has noexcuse.ps1 do it in a window of its own while the game restarts.
// It has no networking itself and starts nothing but the game and that script.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PATHS = 1024 };
#define GAME_DLL L"pace_game.dll"
static HMODULE g_self, g_pace;

static int there(const wchar_t *p) { DWORD a = GetFileAttributesW(p); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
static int folder_of(HMODULE m, wchar_t p[MAX_PATH]) {   // without the last backslash
    DWORD n = GetModuleFileNameW(m, p, MAX_PATH);
    wchar_t *end = n && n < MAX_PATH ? wcsrchr(p, L'\\') : NULL;
    if (end) *end = 0;
    return end != NULL;
}

// ---- As dinput8.dll in Arma's folder
// The mod with Pace: the launcher writes the ticked ones as "-mod=C:\...\@One;C:\...\@Two", others -mod=@One or -mod="C:\..."
static int find_pace(const wchar_t *line, const wchar_t *game, wchar_t out[PATHS]) {
    for (int quoted = 0; *line; line++) {
        if (*line == L'"') { quoted = !quoted; continue; }
        if (_wcsnicmp(line, L"-mod=", 5)) continue;
        for (line += 5; *line && (quoted || (*line != L' ' && *line != L'\t'));) {
            wchar_t mod[PATHS];
            int n = 0;
            for (; *line && *line != L';' && (quoted || (*line != L' ' && *line != L'\t')); line++) {
                if (*line == L'"') quoted = !quoted;
                else if (n < PATHS - 1) mod[n++] = *line;
            }
            while (n && (mod[n - 1] == L'\\' || mod[n - 1] == L'/')) n--;
            mod[n] = 0;
            if (*line == L';') line++;
            if (!n) continue;
            int whole = mod[1] == L':' || (mod[0] == L'\\' && mod[1] == L'\\');
            int k = whole ? _snwprintf(out, PATHS, L"%ls\\" GAME_DLL, mod) : _snwprintf(out, PATHS, L"%ls\\%ls\\" GAME_DLL, game, mod);
            if (k > 0 && k < PATHS && there(out)) return 1;
        }
        if (!*line) break;
    }
    return 0;
}

HRESULT WINAPI start_DirectInput8Create(HINSTANCE who, DWORD version, REFIID id, void **out, IUnknown *outer) {
    static HRESULT(WINAPI *next)(HINSTANCE, DWORD, REFIID, void **, IUnknown *);
    if (!next && g_pace) next = (void *)GetProcAddress(g_pace, "DirectInput8Create");
    if (!next) {
        wchar_t p[MAX_PATH + 16];   // Windows' own, by its whole path: the bare name is this DLL
        UINT n = GetSystemDirectoryW(p, MAX_PATH);
        if (n && n < MAX_PATH) next = (void *)GetProcAddress(LoadLibraryW(lstrcatW(p, L"\\dinput8.dll")), "DirectInput8Create");
    }
    return next ? next(who, version, id, out, outer) : E_FAIL;
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD why, void *unused) {
    (void)unused;
    if (why != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(self);
    g_self = self;
    HMODULE game = GetModuleHandleW(L"arma3_x64.exe");
    wchar_t name[MAX_PATH], dir[MAX_PATH], pid[32], *next, pace[PATHS];
    DWORD n = GetModuleFileNameW(self, name, MAX_PATH);
    if (!game || game != GetModuleHandleW(NULL) || !n || n == MAX_PATH || _wcsicmp(wcsrchr(name, L'\\'), L"\\dinput8.dll") || !folder_of(game, dir)) return TRUE;
    n = GetEnvironmentVariableW(L"PACE_WAIT", pid, 32);   // restarted by us: the game before this one has to be gone first, and the download done
    if (n && n < 32) {
        DWORD id[2] = {wcstoul(pid, &next, 10), wcstoul(next, NULL, 10)};
        for (int i = 0; i < 2; i++) {
            HANDLE before = id[i] ? OpenProcess(SYNCHRONIZE, FALSE, id[i]) : NULL;
            if (before) { WaitForSingleObject(before, i ? 300000 : 30000); CloseHandle(before); }
        }
        SetEnvironmentVariableW(L"PACE_WAIT", NULL);
    }
    if (find_pace(GetCommandLineW(), dir, pace)) g_pace = LoadLibraryExW(pace, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    return TRUE;
}

// ---- As extension of the mod
enum { NONE, SAME, OLDER, GITHUB, OTHER, UNREADABLE };   // what Arma's folder has as dinput8.dll
static char *read_all(const wchar_t *path, DWORD *size) {   // to be freed; NULL: not read
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    DWORD n = GetFileSize(f, NULL), got = 0;
    char *t = n && n < 64u << 20 ? malloc(n) : NULL;
    if (t && (!ReadFile(f, t, n, &got, NULL) || got != n)) { free(t); t = NULL; }
    CloseHandle(f);
    *size = n;
    return t;
}
static int holds(const char *t, DWORD n, const wchar_t *text) {   // a text of its version resource
    size_t k = wcslen(text) * sizeof *text;
    for (DWORD i = 0; i + k <= n; i++) if (t[i] == (char)*text && !memcmp(t + i, text, k)) return 1;
    return 0;
}
static int look(const wchar_t *self, const wchar_t *dll) {
    DWORD a = 0, b = 0;
    if (GetFileAttributesW(dll) == INVALID_FILE_ATTRIBUTES) return NONE;
    char *mine = read_all(self, &a), *its = read_all(dll, &b);
    int r = !mine || !its ? UNREADABLE : a == b && !memcmp(mine, its, a) ? SAME : holds(its, b, L"Pace Workshop start") ? OLDER : holds(its, b, L"Venix") ? GITHUB : OTHER;
    free(mine);
    free(its);
    return r;
}
static int ask(const wchar_t *text, UINT kind) { return MessageBoxW(GetActiveWindow(), text, L"Pace", kind | MB_TOPMOST | MB_SETFOREGROUND); }
static int put(const wchar_t *self, const wchar_t *dll, const wchar_t *old) {   // a DLL in use can be renamed, not written over
    int had = GetFileAttributesW(dll) != INVALID_FILE_ATTRIBUTES;
    if (had && !MoveFileExW(dll, old, MOVEFILE_REPLACE_EXISTING)) return 0;
    if (CopyFileW(self, dll, TRUE)) return 1;
    DWORD why = GetLastError();
    if (had) MoveFileExW(old, dll, 0);
    SetLastError(why);
    return 0;
}
static int radeon(void) {   // NoExcuse-FG is for these
    DISPLAY_DEVICEW d = {.cb = sizeof d};
    for (DWORD i = 0; EnumDisplayDevicesW(NULL, i, &d, 0); i++) if (wcsstr(d.DeviceString, L"Radeon")) return 1;
    return 0;
}
static DWORD noexcuse(const wchar_t *self, const wchar_t *dir) {   // the script that gets it, in its own window; 0: none runs
    wchar_t sys[MAX_PATH], exe[MAX_PATH + 64], line[4 * MAX_PATH];
    STARTUPINFOW s = {.cb = sizeof s};
    PROCESS_INFORMATION p;
    UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (!n || n >= MAX_PATH) return 0;
    _snwprintf(exe, MAX_PATH + 64, L"%ls\\WindowsPowerShell\\v1.0\\powershell.exe", sys);
    _snwprintf(line, 4 * MAX_PATH, L"\"%ls\" -NoProfile -ExecutionPolicy Bypass -File \"%.*ls\\noexcuse.ps1\" -Yes -Game \"%ls\"", exe, (int)(wcsrchr(self, L'\\') - self), self, dir);
    if (!CreateProcessW(exe, line, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, NULL, &s, &p)) return 0;
    CloseHandle(p.hThread);   // the process stays open: its number is not given to another one before we end
    return p.dwProcessId;
}
static int restart(DWORD script) {   // the same game with the same mods; it waits for this one and the script to end (DllMain). Returns only if it did not start
    wchar_t exe[MAX_PATH], pid[32];
    STARTUPINFOW s = {.cb = sizeof s};
    PROCESS_INFORMATION p;
    DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
    wchar_t *line = _wcsdup(GetCommandLineW());
    if (!n || n == MAX_PATH || !line) return 0;
    _snwprintf(pid, 32, L"%lu %lu", GetCurrentProcessId(), script);
    SetEnvironmentVariableW(L"PACE_WAIT", pid);
    if (CreateProcessW(exe, line, NULL, NULL, FALSE, 0, NULL, NULL, &s, &p)) TerminateProcess(GetCurrentProcess(), 0);   // before the main menu: nothing to save
    SetEnvironmentVariableW(L"PACE_WAIT", NULL);
    free(line);
    return 0;
}
static const char *start(void) {   // what it says goes to Arma's log (.rpt)
    wchar_t dir[MAX_PATH], self[MAX_PATH], dll[MAX_PATH + 32], old[MAX_PATH + 32], no[MAX_PATH + 32], ne[MAX_PATH + 80], text[1200];
    HMODULE game = GetModuleHandleW(L"arma3_x64.exe");
    DWORD n = GetModuleFileNameW(g_self, self, MAX_PATH);
    if (!game || game != GetModuleHandleW(NULL)) return "only arma3_x64.exe is supported - off";
    if (!folder_of(game, dir) || !n || n == MAX_PATH) return "the path of a folder is too long - off";
    _snwprintf(dll, MAX_PATH + 32, L"%ls\\dinput8.dll", dir);
    _snwprintf(old, MAX_PATH + 32, L"%ls\\dinput8.dll.pace_old", dir);
    _snwprintf(no, MAX_PATH + 32, L"%ls\\Pace\\workshop_no.txt", dir);
    _snwprintf(ne, MAX_PATH + 80, L"%ls\\Pace\\amd_fidelityfx_framegeneration_dx12.dll.noexcuse", dir);
    DeleteFileW(old);   // from the last time; in use it stays
    int what = look(self, dll);
    if (what == SAME) return GetModuleHandleW(GAME_DLL) ? "started, see pace.log in Arma's folder" : "not started: it is not among the -mod= folders the game was started with";
    if (what == UNREADABLE) return "dinput8.dll in Arma's folder cannot be read - off";
    if (what == OLDER) return put(self, dll, old) ? "dinput8.dll in Arma's folder updated, used from the next start" : "dinput8.dll in Arma's folder could not be updated";
    if (what != NONE && there(no)) return "another dinput8.dll is in Arma's folder and stays; to be asked again delete Pace\\workshop_no.txt there";
    if (what == OTHER) {
        ask(L"Pace cannot start: another mod's dinput8.dll is already in Arma's folder, and Pace needs that name. It was not touched.\n\n"
            L"To use Pace, remove that mod first. You are not told again.", MB_OK | MB_ICONWARNING);
    } else {
        _snwprintf(text, 1200, what == NONE ?
            L"Pace needs to add one small file to your Arma 3 folder, then restart the game. This is only needed once.\n\n%ls\n\n"
            L"It starts Pace whenever Pace is ticked in the launcher, and does nothing when it is not. No file of the game is changed.\n\n"
            L"Before you play with BattlEye on, delete that file: BattlEye may not let the game start with it.\n\nAdd it and restart now?" :
            L"Pace is already installed by hand in your Arma 3 folder. Use the Workshop's Pace from now on? It updates by itself.\n\n"
            L"This replaces %ls and restarts the game. Your settings stay, and NoExcuse-FG if you have it.\n\nReplace it and restart now?", dll);
        if (ask(text, MB_YESNO | MB_ICONQUESTION) == IDYES) {
            if (!put(self, dll, old)) {
                DWORD why = GetLastError();
                _snwprintf(text, 1200, L"The file could not be added (Windows error %lu). Nothing was changed.\n\nClose Arma, start Steam as administrator once, and try again.", why);
                ask(text, MB_OK | MB_ICONWARNING);
                return "dinput8.dll could not be added to Arma's folder";
            }
            DWORD script = 0;
            if (!there(ne) && radeon() && ask(L"Also install NoExcuse-FG by versodv? It adds 3x to 6x frame generation on your Radeon. Without it Pace has 2x.\n\n"
                L"It is downloaded now (11 MB) from its author's page on GitHub. It is a separate program for personal, non-commercial use, and its author says: "
                L"not in games with an anti-cheat running. Yes accepts its licence:\ngithub.com/versodv/NoExcuse-FG/blob/main/LICENSE", MB_YESNO | MB_ICONQUESTION) == IDYES) script = noexcuse(self, dir);
            restart(script);
            ask(L"Pace is ready, but the game could not restart by itself. Close it and start it again from the launcher.", MB_OK | MB_ICONINFORMATION);
            return "added, used from the next start";
        }
        if (what == NONE) return "the player said no; asked again at the next start";
    }
    wchar_t folder[MAX_PATH + 32];
    _snwprintf(folder, MAX_PATH + 32, L"%ls\\Pace", dir);
    CreateDirectoryW(folder, NULL);
    HANDLE f = CreateFileW(no, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    return "the dinput8.dll in Arma's folder stays";
}
void RVExtension(char *out, unsigned size, const char *function) {
    if (size) _snprintf(out, size, "%s", strcmp(function, "start") ? "" : start()), out[size - 1] = 0;
}
void RVExtensionVersion(char *out, unsigned size) { if (size) _snprintf(out, size, "1.0"), out[size - 1] = 0; }
