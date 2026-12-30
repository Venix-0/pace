// The Workshop item's start (workshop\pace_start.c) in a made-up Arma folder, build\workshop test: this program is also the game,
// as arma3_x64.exe, which has dinput8.dll among its imports as Arma does. Run after build.bat, from Pace's folder. Checked:
// Pace starts from the mod's folder without a file beside the game and without a restart, and gets the game's DirectInput; NoExcuse is
// offered once on a Radeon; the first version's dinput8.dll is removed, the one from GitHub after a question, another mod's never;
// nothing is written into the mod's folder. With build\start_1.2.4.dll, the first version's pace_x64.dll, also the change from it.
#define COBJMACROS
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <d3d11.h>
#include <dinput.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

static int failed, checks;
#define CHECK(ok, ...) do { checks++; if (!(ok)) { failed++; printf("FAILED line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define MODS L"C:\\nowhere\\@CBA_A3;%ls\\!Workshop\\@Pace mod;C:\\nowhere\\@ace"

// ---- The game. It writes a line about itself and calls the extension as the mod's script does
static volatile long boxes;
static BOOL CALLBACK click(HWND w, LPARAM yes) {
    wchar_t c[32]; DWORD pid;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId() && GetClassNameW(w, c, 32) && !wcscmp(c, L"#32770") && IsWindowVisible(w)) {
        boxes++;
        if (GetDlgItem(w, IDYES)) PostMessageW(w, WM_COMMAND, yes ? IDYES : IDNO, 0); else PostMessageW(w, WM_CLOSE, 0, 0);   // a box with only OK
        Sleep(200);
    }
    return TRUE;
}
static DWORD WINAPI clicker(void *yes) { for (;;) { EnumWindows(click, (LPARAM)yes); Sleep(20); } return 0; }
static void note(const wchar_t *f, ...) {
    wchar_t p[MAX_PATH]; va_list a;
    GetEnvironmentVariableW(L"TEST_NOTES", p, MAX_PATH);
    FILE *o = _wfopen(p, L"ab"); va_start(a, f); vfwprintf(o, f, a); va_end(a); fclose(o);
}
static int game(void) {
    wchar_t cwd[MAX_PATH], ext[MAX_PATH], yes[8] = L"", mark[8] = L"";
    HANDLE other = OpenMutexW(SYNCHRONIZE, FALSE, L"pace_workshop_test"), mine = CreateMutexW(NULL, FALSE, L"pace_workshop_test");
    IDirectInput8W *di = NULL;
    char out[1024] = "", check[1024] = "", again[1024] = "";
    int called = 0;
    if (GetEnvironmentVariableW(L"TEST_EXT", ext, MAX_PATH)) {   // as the mod's scripts do it: boot before the window, check later
        void (*call)(char *, unsigned, const char *) = (void *)GetProcAddress(LoadLibraryW(ext), "RVExtension");
        GetEnvironmentVariableW(L"TEST_YES", yes, 8);
        CreateThread(NULL, 0, clicker, (void *)(UINT_PTR)(*yes == L'1'), 0, NULL);
        if (GetEnvironmentVariableW(L"TEST_LATE", NULL, 0)) call(out, sizeof out, "check");
        else { call(out, sizeof out, "boot"); call(again, sizeof again, "boot"); call(check, sizeof check, "check"); called = !strcmp(out, again) && !strcmp(out, check); }
    }
    HRESULT hr = DirectInput8Create(GetModuleHandleW(NULL), DIRECTINPUT_VERSION, &IID_IDirectInput8W, (void **)&di, NULL);
    // Pace has it when the object's CreateDevice is in Pace's DLL
    HMODULE owner = NULL; wchar_t whose[MAX_PATH] = L"";
    if (di) GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)(void *)di->lpVtbl->CreateDevice, &owner);
    GetModuleFileNameW(owner, whose, MAX_PATH);
    GetCurrentDirectoryW(MAX_PATH, cwd);
    GetEnvironmentVariableW(L"TEST_MARK", mark, 8);
    note(L"start pace=%d keys=%d same=%d extra=%d di=%d alone=%d wait=%d mark=%ls cwd=%ls line=%ls\n", GetModuleHandleW(L"pace_game.dll") != NULL, wcsstr(whose, L"\\pace_game.dll") != NULL, called, GetFileAttributesW(L"Pace\\ne_done.txt") != INVALID_FILE_ATTRIBUTES, hr == S_OK, !other, GetEnvironmentVariableW(L"PACE_WAIT", NULL, 0) != 0, mark, cwd, GetCommandLineW());
    // what Pace hooks in the game's imports has to be among them
    if (mine == NULL) { D3D11CreateDevice(0, 0, 0, 0, 0, 0, 0, 0, 0, 0); CreateDXGIFactory(&IID_IDXGIFactory, 0); MSG m; PeekMessageA(&m, 0, 0, 0, 0); GetRawInputData(0, 0, 0, 0, 0); }
    if (*out) note(L"says boxes=%ld %hs\n", boxes, out);
    note(L"end\n");
    return 0;
}

// ---- The test
static wchar_t top[MAX_PATH], arma[MAX_PATH], mod[MAX_PATH], exe[MAX_PATH], notes[MAX_PATH], dll[MAX_PATH], got[1 << 15];
static wchar_t *at(const wchar_t *dir, const wchar_t *name) { static wchar_t p[8][MAX_PATH]; static int k; k = (k + 1) % 8; _snwprintf(p[k], MAX_PATH, L"%ls\\%ls", dir, name); return p[k]; }
static int have(const wchar_t *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }
static void copy(const wchar_t *from, const wchar_t *to) {   // the game that was restarted may still be closing
    for (int i = 0; i < 200 && !CopyFileW(from, to, FALSE); i++) { if (GetLastError() != ERROR_SHARING_VIOLATION) break; Sleep(25); }
    if (!CopyFileW(from, to, FALSE)) { printf("cannot copy %ls to %ls (%lu)\n", from, to, GetLastError()); exit(1); } }
static void text(const wchar_t *p, const char *t) { FILE *f = _wfopen(p, L"wb"); fputs(t, f); fclose(f); }
static size_t bytes(const wchar_t *p, char *t, size_t most) { FILE *f = _wfopen(p, L"rb"); if (!f) return 0; size_t n = fread(t, 1, most, f); fclose(f); return n; }
static int same(const wchar_t *a, const wchar_t *b) { static char x[1 << 20], y[1 << 20]; size_t n = bytes(a, x, sizeof x), m = bytes(b, y, sizeof y); return n && n == m && !memcmp(x, y, n); }
static unsigned long long folder(const wchar_t *dir) {   // names, sizes and times of all in it
    WIN32_FIND_DATAW d; unsigned long long h = 1469598103934665603ull;
    HANDLE f = FindFirstFileW(at(dir, L"*"), &d);
    if (f == INVALID_HANDLE_VALUE) return 0;
    do {
        if (*d.cFileName == L'.') continue;
        for (wchar_t *c = d.cFileName; *c; c++) h = (h ^ *c) * 1099511628211ull;
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { wchar_t p[MAX_PATH]; _snwprintf(p, MAX_PATH, L"%ls\\%ls", dir, d.cFileName); h = (h ^ folder(p)) * 1099511628211ull; }
        else h = (h ^ d.nFileSizeLow ^ d.ftLastWriteTime.dwLowDateTime) * 1099511628211ull;
    } while (FindNextFileW(f, &d));
    FindClose(f);
    return h;
}
static int count(const wchar_t *what) { int n = 0; for (wchar_t *p = got; (p = wcsstr(p, what)); p++) n++; return n; }
// starts the game with these arguments, waits for the last of its notes; how many times it started
static int play(const wchar_t *args, int yes, int ext) {
    wchar_t line[4096]; STARTUPINFOW s = {.cb = sizeof s}; PROCESS_INFORMATION p;
    DeleteFileW(notes); DeleteFileW(at(arma, L"pace.log"));
    SetEnvironmentVariableW(L"TEST_NOTES", notes); SetEnvironmentVariableW(L"TEST_YES", yes ? L"1" : L"0"); SetEnvironmentVariableW(L"TEST_MARK", L"kept");
    SetEnvironmentVariableW(L"TEST_EXT", ext ? at(mod, L"pace_x64.dll") : NULL);
    _snwprintf(line, 4096, L"\"%ls\" %ls", exe, args);
    if (!CreateProcessW(exe, line, NULL, NULL, FALSE, 0, NULL, arma, &s, &p)) { printf("the game does not start (%lu)\n", GetLastError()); exit(1); }
    if (WaitForSingleObject(p.hProcess, 20000)) { TerminateProcess(p.hProcess, 9); CHECK(0, "the game hangs: %ls", args); }
    CloseHandle(p.hThread); CloseHandle(p.hProcess);
    for (int i = 0; i < 400; i++) {   // the restarted one is not our child
        memset(got, 0, sizeof got);
        bytes(notes, (char *)got, sizeof got - sizeof *got);   // wide: that is what a file in binary mode gets
        if (wcsstr(got, L"end\n")) break;
        Sleep(25);
    }
    if (!wcsstr(got, L"end\n")) { printf("FAILED: the game did not come to its end: %ls\n", got); exit(1); }
    CHECK(count(L"di=1") == count(L"start pace"), "DirectInput fails: %ls", got);
    Sleep(100);
    return count(L"start pace");
}
static int logged(const char *what) { static char t[1 << 16]; t[bytes(at(arma, L"pace.log"), t, sizeof t - 1)] = 0; return strstr(t, what) != NULL; }

int wmain(void) {
    wchar_t self[MAX_PATH], cmd[2048], args[2048];
    GetModuleFileNameW(NULL, self, MAX_PATH);
    if (!_wcsicmp(wcsrchr(self, L'\\') + 1, L"arma3_x64.exe")) return game();
    setvbuf(stdout, NULL, _IONBF, 0);
    GetFullPathNameW(L"build\\workshop test", MAX_PATH, top, NULL);
    _snwprintf(arma, MAX_PATH, L"%ls\\Arma 3", top); _snwprintf(mod, MAX_PATH, L"%ls\\content\\123", top); _snwprintf(exe, MAX_PATH, L"%ls\\arma3_x64.exe", arma);
    _snwprintf(dll, MAX_PATH, L"%ls\\dinput8.dll", arma); _snwprintf(notes, MAX_PATH, L"%ls\\notes.txt", top);
    // the junction goes first, so that nothing is deleted through it
    _snwprintf(cmd, 2048, L"rmdir \"%ls\\!Workshop\\@Pace mod\" 2>nul & rmdir /s /q \"%ls\" 2>nul & mkdir \"%ls\\!Workshop\" \"%ls\\@Old\" \"%ls\\Pace\" && mklink /J \"%ls\\!Workshop\\@Pace mod\" \"%ls\" >nul", arma, top, arma, arma, mod, arma, mod);
    if (_wsystem(cmd)) { printf("the test folder could not be made\n"); return 1; }
    copy(self, exe); copy(L"build\\dinput8.dll", at(mod, L"pace_game.dll")); copy(L"build\\pace_x64.dll", at(mod, L"pace_x64.dll")); copy(L"build\\pace_helper.exe", at(mod, L"Pace\\pace_helper.exe"));
    // AMD's DLL, and in place of the script that downloads NoExcuse one that takes a moment and says that it ran
    #define FG L"Pace\\amd_fidelityfx_framegeneration_dx12.dll"
    text(at(mod, FG), "AMD 1");
    text(at(mod, L"noexcuse.ps1"), "param([string]$Game, [switch]$Yes)\nStart-Sleep 2\nif ($Yes) { $null = mkdir -Force \"$Game\\Pace\"; [IO.File]::WriteAllText(\"$Game\\Pace\\ne_done.txt\", '') }\n");
    int radeon = 0; DISPLAY_DEVICEW card = {.cb = sizeof card};
    for (DWORD i = 0; EnumDisplayDevicesW(NULL, i, &card, 0); i++) radeon |= wcsstr(card.DeviceString, L"Radeon") != NULL;
    printf("a Radeon: %s\n", radeon ? "yes, NoExcuse is offered" : "no, NoExcuse is not offered");
    unsigned long long before = folder(mod);
    _snwprintf(args, 2048, L"-noSplash \"-mod=" MODS L"\" -name=\"A B\"", arma);
    #define ON(boxes, words) (play(args, yes, 1) == 1 && wcsstr(got, L"start pace=1 keys=1 same=1") && wcsstr(got, L"boxes=" boxes) && wcsstr(got, words))
    int yes = 0;

    // the first start: no file beside the game, no restart
    CHECK(play(args, 0, 1) == 1 && wcsstr(got, L"start pace=1 keys=1 same=1") && wcsstr(got, radeon ? L"boxes=1 started" : L"boxes=0 started"), "the first start: %ls", got);
    CHECK(!have(dll) && !have(at(arma, L"dinput8.dll.pace_old")), "a dinput8.dll is in the game's folder");
    CHECK(wcsstr(got, L"extra=0"), "NoExcuse came after a No: %ls", got);
    CHECK(logged("from the Workshop: ") && logged("Pace: ready"), "Pace did not start, see pace.log");
    CHECK(same(at(mod, L"Pace\\pace_helper.exe"), at(arma, L"Pace\\pace_helper.exe")) && same(at(mod, FG), at(arma, FG)) && same(at(mod, FG), at(arma, FG L".amd-original")), "the programs are not in the game's folder");
    CHECK(have(at(arma, L"Pace\\panel.ini")), "no settings in the game's folder");

    // the starts after it
    CHECK(ON(L"0", L"started, see"), "again: %ls", got);
    CHECK(logged(" 0 files copied"), "copied again without a change");
    CHECK(play(L"", 1, 0) == 1 && wcsstr(got, L"start pace=0 keys=0") && !have(at(arma, L"pace.log")) && !have(dll), "not ticked: %ls", got);
    SetEnvironmentVariableW(L"TEST_LATE", L"1");
    CHECK(play(args, 1, 1) == 1 && wcsstr(got, L"start pace=0") && wcsstr(got, L"boxes=0 late"), "another mod took the early start: %ls", got);
    SetEnvironmentVariableW(L"TEST_LATE", NULL);
    if (radeon) {   // Yes: Pace starts when the download has ended
        DeleteFileW(at(arma, L"Pace\\noexcuse_asked.txt")); yes = 1;
        CHECK(ON(L"1", L"started, see") && wcsstr(got, L"extra=1"), "NoExcuse, yes: %ls", got);
        CHECK(ON(L"0", L"started, see"), "NoExcuse, asked again: %ls", got);
        DeleteFileW(at(arma, L"Pace\\noexcuse_asked.txt")); text(at(arma, FG L".noexcuse"), "NoExcuse");
        CHECK(ON(L"0", L"started, see"), "NoExcuse is there and offered: %ls", got);
        DeleteFileW(at(arma, FG L".noexcuse")); text(at(arma, L"Pace\\noexcuse_asked.txt"), "");
    }
    CHECK(folder(mod) == before, "something was written into the mod's folder");

    // an update by Steam: only what changed is copied, and NoExcuse stays where it is in use
    text(at(mod, FG), "AMD number 2");
    CHECK(ON(L"0", L"started") && logged(" 2 files copied") && same(at(mod, FG), at(arma, FG)), "the update did not come");
    text(at(arma, FG L".noexcuse"), "NoExcuse"); text(at(arma, FG), "NoExcuse"); text(at(arma, L"Pace\\fg_mfg_on.txt"), "");
    text(at(mod, FG), "AMD, the third"); before = folder(mod);
    CHECK(ON(L"0", L"started") && logged(" 1 files copied") && same(at(mod, FG), at(arma, FG L".amd-original")) && same(at(arma, FG), at(arma, FG L".noexcuse")), "NoExcuse is lost by an update");
    DeleteFileW(at(arma, FG));
    CHECK(ON(L"0", L"started") && same(at(mod, FG), at(arma, FG)) && !have(at(arma, L"Pace\\fg_mfg_on.txt")), "the DLL is missing and stays so");

    // the first version's dinput8.dll: it has started this Pace, and is gone after that. At the next start all is as new
    if (have(L"build\\start_1.2.4.dll")) {
        copy(L"build\\start_1.2.4.dll", dll);
        CHECK(ON(L"0", L"started by the first version's") && !have(dll), "the first version's: %ls", got);
        CHECK(ON(L"0", L"started, see") && !have(at(arma, L"dinput8.dll.pace_old")), "the first version's is left: %ls", got);
        copy(L"build\\start_1.2.4.dll", dll);   // it did not find the mod
        CHECK(play(L"-noSplash", 1, 1) == 1 && wcsstr(got, L"start pace=1 keys=1") && wcsstr(got, L"started, see") && !have(dll), "the first version's, not in -mod: %ls", got);
    } else printf("build\\start_1.2.4.dll is not there: the change from it is not tested\n");

    // Pace from GitHub: runs itself, never twice. No is remembered, Yes removes it and keeps the settings
    copy(L"build\\dinput8.dll", dll); text(at(arma, L"Pace\\panel.ini"), "mode=3\r\nkept=1\r\n");
    CHECK(play(args, 0, 1) == 1 && wcsstr(got, L"start pace=0") && wcsstr(got, L"boxes=1") && same(dll, L"build\\dinput8.dll") && logged("Pace: ready"), "GitHub, no: %ls", got);
    CHECK(play(args, 1, 1) == 1 && wcsstr(got, L"start pace=0") && wcsstr(got, L"boxes=0") && same(dll, L"build\\dinput8.dll"), "GitHub, asked again: %ls", got);
    DeleteFileW(at(arma, L"Pace\\workshop_no.txt"));
    CHECK(play(args, 1, 1) == 1 && wcsstr(got, L"start pace=0") && wcsstr(got, L"boxes=1") && !have(dll), "GitHub, yes: %ls", got);
    CHECK(ON(L"0", L"started, see") && !have(at(arma, L"dinput8.dll.pace_old")), "GitHub, after it: %ls", got);
    { static char t[4096]; bytes(at(arma, L"Pace\\panel.ini"), t, sizeof t - 1); CHECK(strstr(t, "mode=3") && strstr(t, "kept=1"), "the settings are lost: %s", t); }

    // another mod's is never touched, and Pace runs beside it
    wchar_t real[MAX_PATH]; GetSystemDirectoryW(real, MAX_PATH); wcscat(real, L"\\dinput8.dll"); copy(real, dll);
    CHECK(ON(L"0", L"started, see") && same(dll, real), "another mod's: %ls", got);
    DeleteFileW(dll);

    CHECK(folder(mod) == before, "something was written into the mod's folder");
    _snwprintf(cmd, 2048, L"rmdir \"%ls\\!Workshop\\@Pace mod\"", arma); _wsystem(cmd);   // the junction first

    _snwprintf(cmd, 2048, L"rmdir /s /q \"%ls\"", top); if (!failed) _wsystem(cmd);
    printf("workshop: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
