// The profiler (pace_profile.h) on a program whose answer is known: a "main" thread that spends 3/4 of its work in one function
// and 1/4 in another, through callers with big frames, saved registers and alloca; one thread that only waits; one that takes
// and frees memory all the time (a lock the profiler must never wait for);
// one that changes stacks all the time, as Arma's do: small ones, each with nothing readable after it.
#include "../pace_core.c"
static volatile double sink; static volatile LONG stop; static volatile unsigned turns;
static void tlog(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); putchar('\n'); }
static double now(void) { LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f); return (double)t.QuadPart * 1000 / (double)f.QuadPart; }
#define NOIN __attribute__((noinline))
static NOIN void spin(double ms) { double e = now() + ms, x = 1; while (now() < e) for (int i = 0; i < 400; i++) x = x * 1.0000001 + 1e-9; sink = x; }
static NOIN void heavy(int k) { volatile char big[9000]; big[k & 1023] = 1; spin(3); sink += big[k & 1023]; }
static NOIN void light(int k) { volatile char *p = __builtin_alloca(64 + (k & 255) * 16); p[3] = 1; spin(1); sink += p[3]; }
static NOIN int middle(int a, int b, int c, int d, int e, int f) { heavy(a); light(b); sink += a * b + c * d + e * f; return a + b + c + d + e + f; }
static DWORD WINAPI worker(void *u) { (void)u; g_main_thread = GetCurrentThreadId(); while (!stop) { turns += (unsigned)middle(1, turns & 255, 3, 4, 5, 6) & 1; g_frame++; } return 0; }
static DWORD WINAPI idle(void *u) { (void)u; g_present_thread = GetCurrentThreadId(); while (!stop) Sleep(5); return 0; }
static DWORD WINAPI memory(void *u) { (void)u; while (!stop) { void *p[64]; for (int i = 0; i < 64; i++) p[i] = malloc(16u << i % 9); for (int i = 0; i < 64; i++) free(p[i]); } return 0; }
static void *s_home, *s_fib[8];
static NOIN void on_fiber(void) { spin(0.2); sink += 1; }
static void WINAPI fiber(void *u) { (void)u; for (;;) { on_fiber(); SwitchToFiber(s_home); } }
static DWORD WINAPI fibers(void *u) { (void)u; s_home = ConvertThreadToFiber(NULL); for (int i = 0; i < 8; i++) s_fib[i] = CreateFiber(16 << 10, fiber, NULL); for (unsigned i = 0; !stop; i++) SwitchToFiber(s_fib[i & 7]); return 0; }
int main(void) {
    g_log = tlog;
    GetTempPathW(MAX_PATH, g_dir); g_folder = L".";
    HANDLE t[4] = {CreateThread(NULL, 0, fibers, NULL, 0, NULL), CreateThread(NULL, 0, worker, NULL, 0, NULL), CreateThread(NULL, 0, idle, NULL, 0, NULL), CreateThread(NULL, 0, memory, NULL, 0, NULL)};
    Sleep(100);
    g_pr.wait_ms = 10; g_pr.run_ms = 6000;
    pr_click();
    double e = now() + 30000; while (g_pr.on && now() < e) Sleep(20);
    int bad = g_pr.on != 0;
    stop = 1; WaitForMultipleObjects(4, t, TRUE, 2000);
    wchar_t path[MAX_PATH + 16]; static char line[8192]; char want[4][64]; unsigned n[4] = {0}, all = 0, wait = 0, idle_all = 0, whole = 0, other = 0, onfib = 0; char fb[65] = " "; pr_name((unsigned long long)on_fiber, fb + 1); strcat(fb, " ");
    void *fn[4] = {heavy, light, middle, worker}; for (int i = 0; i < 4; i++) { want[i][0] = ' '; pr_name((unsigned long long)fn[i], want[i] + 1); }
    FILE *f = _wfopen(mod_file(L"profile.txt", path), L"r");
    while (f && fgets(line, sizeof line, f)) {
        unsigned th, c; char w = 0; if (sscanf(line, "%u%c %u", &th, &w, &c) != 3) { if (sscanf(line, "%u %u", &th, &c) != 2) continue; w = ' '; } if (w != 'w' && sscanf(line, "%u %u", &th, &c) != 2) continue;
        strcat(line, " "); for (char *q = line; *q; q++) if (*q == '\n') *q = ' ';
        if (th == 1) { idle_all += c; if (w == 'w') wait += c; } else if (th > 1) { other += c; if (strstr(line, fb)) onfib += c; }
        if (th) continue;
        all += c; int in[4]; for (int i = 0; i < 4; i++) { size_t l = strlen(want[i]); in[i] = 0; for (char *q = line; (q = strstr(q, want[i])); q++) if (q[l] == ' ') in[i] = 1; n[i] += in[i] ? c : 0; }
        if (in[3] && in[2] && (in[0] || in[1])) whole += c;
    }
    if (f) { fclose(f); DeleteFileW(path); }
    double h = 100.0 * n[0] / all, l = 100.0 * n[1] / all, who = 100.0 * whole / all, wt = 100.0 * wait / idle_all;
    if (!all || !idle_all || !other || onfib * 100 < all * 90 || fabs(h - 75) > 4 || fabs(l - 25) > 4 || who < 98 || wt < 95) bad = 1;
    printf("%s: %u samples; heavy %.1f %% (75), light %.1f %% (25), the whole way up %.1f %%; the idle thread waits %.1f %%; %u of the others, %u on small stacks\n", bad ? "profile_test FAILED" : "profile_test ok", all, h, l, who, wt, other, onfib);
    return bad;
}
