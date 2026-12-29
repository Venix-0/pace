// The test report, Pace\report.txt (included by pace_core.c): what is needed to see how Pace does on another PC. The menu's button
// writes it, and Pace itself when it cannot run. No names and no folders in it. Copyright (c) 2026 Venix.
#pragma once
#include <dxgi1_4.h>
#include "pace_version.h"

static struct { float real, shown; } g_rates[60];   // of each half second
static unsigned g_rates_n;
static void report_rate(double real, double shown) { g_rates[g_rates_n % 60].real = (float)real; g_rates[g_rates_n++ % 60].shown = (float)shown; }

typedef struct { char *t; size_t n, size; } Text;
static void report_put(Text *o, const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    int n = vsnprintf(o->t + o->n, o->size - o->n, fmt, a);
    va_end(a);
    if (n > 0) o->n = min(o->n + (size_t)n, o->size - 1);
}
static void blot(char *line, const char *word, const char *with) {   // every place of it, in any case
    size_t n = strlen(word), w = strlen(with);
    for (char *p = line; n > 2 && *p;) {
        if (_strnicmp(p, word, n)) { p++; continue; }
        if (w > n) w = n;
        memcpy(p, with, w);
        memmove(p + w, p + n, strlen(p + n) + 1);
        p += w;
    }
}
static void scrub(char *line) {   // never longer after it
    static char user[256], pc[256]; static int asked;
    if (!asked++) {
        DWORD n = sizeof user, m = sizeof pc;
        if (!GetUserNameA(user, &n)) *user = 0;
        if (!GetComputerNameA(pc, &m)) *pc = 0;
    }
    char *last = strrchr(line, '\\');
    for (char *p = line; last && p < last; p++) {   // a folder: from its drive or \\ to the line's last backslash
        int drive = isalpha((unsigned char)*p) && p[1] == ':' && (p[2] == '\\' || p[2] == '/');
        if (!drive && (p[0] != '\\' || p[1] != '\\')) continue;
        memmove(p, last + 1, strlen(last + 1) + 1);
        break;
    }
    blot(line, user, "***"); blot(line, pc, "***");
}
static char *log_text(const wchar_t *name) {   // its last half megabyte; to be freed
    enum { MOST = 1 << 19 };
    wchar_t p[MAX_PATH]; DWORD got = 0;
    _snwprintf(p, MAX_PATH - 1, L"%ls\\%ls", g_dir, name); p[MAX_PATH - 1] = 0;
    HANDLE f = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    char *t = calloc(MOST + 1, 1);
    if (GetFileSize(f, NULL) > MOST) SetFilePointer(f, -MOST, NULL, FILE_END);
    if (t && !ReadFile(f, t, MOST, &got, NULL)) { free(t); t = NULL; }
    CloseHandle(f);
    return t;
}
static void put_log(Text *o, const wchar_t *name, const char *from, int most) {   // the last lines from the last "from" on
    static const char *const OFTEN[] = {"Pace: frame time", "building cull:", "object motion:", "camera nudge:", "frames started", "Anti-Lag 2 held", "the camera's motion taken"};   // only the newest of each
    char *t = log_text(name), *at = t, *line[400];
    int n = 0;
    report_put(o, "\r\n---- %ls\r\n", name);
    if (!t) { report_put(o, "not there\r\n"); return; }
    for (char *p = t; from && (p = strstr(p, from)); p++) at = p;
    while (at > t && at[-1] != '\n') at--;
    for (char *end; *at; at = end) {
        end = at + strcspn(at, "\n");
        if (*end) *end++ = 0;
        at[strcspn(at, "\r")] = 0;
        int old = 0;
        for (unsigned i = 0; i < sizeof OFTEN / sizeof *OFTEN; i++) old |= strstr(at, OFTEN[i]) && strstr(end, OFTEN[i]);
        if (old || !*at) continue;
        if (n == most) memmove(line, line + 1, (size_t)--n * sizeof *line);
        line[n++] = at;
    }
    for (int i = 0; i < n; i++) { scrub(line[i]); report_put(o, "%s\r\n", line[i]); }
    free(t);
}
static void put_pc(Text *o) {
    typedef LONG(WINAPI *version_fn)(OSVERSIONINFOW *);
    OSVERSIONINFOW v = {.dwOSVersionInfoSize = sizeof v};
    version_fn version = (version_fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    char cpu[128] = "?"; DWORD n = sizeof cpu;
    MEMORYSTATUSEX m = {.dwLength = sizeof m};
    SYSTEM_INFO si;
    if (version) version(&v);
    HKEY key;
    if (!RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ, &key)) {
        if (RegQueryValueExA(key, "ProcessorNameString", NULL, NULL, (BYTE *)cpu, &n)) strcpy(cpu, "?");
        cpu[sizeof cpu - 1] = 0;
        for (size_t k = strlen(cpu); k && cpu[k - 1] == ' ';) cpu[--k] = 0;
        RegCloseKey(key);
    }
    GetSystemInfo(&si);
    GlobalMemoryStatusEx(&m);
    report_put(o, "Windows: %lu.%lu.%lu\r\nProcessor: %s, %lu threads\r\nMemory: %.0f GB, %lu %% in use\r\n", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber, cpu, si.dwNumberOfProcessors,
        (double)m.ullTotalPhys / (1 << 30), m.dwMemoryLoad);
}
static void put_card(Text *o) {
    DXGI_ADAPTER_DESC d; LARGE_INTEGER driver = {0}; IDXGIAdapter3 *a3 = NULL; DXGI_QUERY_VIDEO_MEMORY_INFO q;
    IDXGIAdapter *ad = card_adapter();
    if (!ad || FAILED(IDXGIAdapter_GetDesc(ad, &d))) { report_put(o, "Graphics card: ?\r\n"); if (ad) IDXGIAdapter_Release(ad); return; }
    IDXGIAdapter_CheckInterfaceSupport(ad, &iid_dxgi_device, &driver);
    report_put(o, "Graphics card: %ls, %.1f GB, driver %u.%u.%u.%u\r\n", d.Description, (double)d.DedicatedVideoMemory / (1 << 30), HIWORD(driver.HighPart), LOWORD(driver.HighPart), HIWORD(driver.LowPart), LOWORD(driver.LowPart));
    if (SUCCEEDED(IDXGIAdapter_QueryInterface(ad, &iid_adapter3, (void **)&a3))) {
        if (SUCCEEDED(IDXGIAdapter3_QueryVideoMemoryInfo(a3, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &q)))
            report_put(o, "Video memory: the game with Pace's part in it %.0f MB, Windows allows it %.0f MB\r\n", (double)q.CurrentUsage / (1 << 20), (double)q.Budget / (1 << 20));
        IDXGIAdapter3_Release(a3);
    }
    IDXGIAdapter_Release(ad);
}
static void put_rates(Text *o) {
    unsigned n = min(g_rates_n, 60u);
    float real = 0, shown = 0, low = 1e9f;
    for (unsigned i = 0; i < n; i++) { real += g_rates[i].real; shown += g_rates[i].shown; low = fminf(low, g_rates[i].real); }
    if (!n) { report_put(o, "Frames: none yet\r\n"); return; }
    report_put(o, "Frames a second, the last %.0f s: real %.1f, shown %.1f, slowest half second %.1f\r\n", n / 2.0, real / (float)n, shown / (float)n, low);
    report_put(o, "Input to picture: %.1f ms\r\n", pfg_input_latency_ms());
}
static int report_save(const char *why) {
    Text o = {.size = 1 << 18};
    SYSTEMTIME t;
    if (!(o.t = malloc(o.size))) return 0;
    GetLocalTime(&t);
    report_put(&o, "Pace %s test report, %04d-%02d-%02d %02d:%02d, %s\r\n\r\n", MOD_VERSION, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, why);
    put_pc(&o);
    put_card(&o);
    report_put(&o, "Screen: %ux%u, %.0f Hz; Arma renders %ux%u\r\n", g_out_w, g_out_h, pfg_refresh(), g_render_w, g_render_h);
    report_put(&o, "Running: upscaling %ls %s, frame generation %s %s\r\n", pfg_upscaler_name(), MODE[g_mode].name, engine_name(), FG_WORD[g_fg]);
    report_put(&o, "Installed: NoExcuse %s, XeSS %s, DLSS %s, MFG-Unlocker %s\r\n", engine_file(1) ? "yes" : "no", upscaler_ready(1) && engine_file(2) ? "yes" : "no", upscaler_ready(2) ? engine_file(3) ? "yes" : "yes, no frame generation on this card" : "no", g_eng.unlock ? "yes" : "no");
    report_put(&o, "Low latency: %s %s\r\n", latency_name(), latency_on() ? "on" : latency_ready() ? "off" : "not there");
    put_rates(&o);
    report_put(&o, "\r\n---- panel.ini\r\n%s\r\n", g_ini.text ? g_ini.text : "");
    put_log(&o, L"pfg_helper.log", NULL, 120);
    WIN32_FIND_DATAW f;   // MFG-Unlocker's log, whose name has a number in it
    wchar_t log[MAX_PATH + 16];
    HANDLE found = FindFirstFileW(mod_file(L"MFG-Unlocker\\RTXMFG-*.log", log), &f);
    if (found != INVALID_HANDLE_VALUE) {
        for (int more = 1; more && wcsstr(f.cFileName, L".previous"); ) more = FindNextFileW(found, &f);
        FindClose(found);
        _snwprintf(log, MAX_PATH + 16, L"%ls\\MFG-Unlocker\\%ls", g_folder, f.cFileName);
        put_log(&o, log, NULL, 100);
    }
    put_log(&o, L"pace.log", "======== Pace ", 200);
    int ok = file_write(L"report.txt", o.t);
    free(o.t);
    if (ok) g_log("Pace: test report written: %ls\\report.txt", g_folder);
    else g_log("Pace: the test report could not be written (%lu)", GetLastError());
    return ok;
}
static void report_click(void) {
    lstrcpynW(g_report_tip, report_save("from the menu") ? L"Written: Pace\\report.txt in the Arma 3 folder. Attach it to an issue on GitHub." : L"It could not be written, see pace.log.", 200);
    menu_touch();
}
