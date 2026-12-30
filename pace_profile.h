// The F11 menu's "Profiler" (included by pace_core.c). Copyright (c) 2026 Venix.
// Where does Arma spend its time? For 25 seconds the main thread, the one that presents and the four busiest others are each
// stopped about a thousand times a second, for some microseconds: where the thread is and a copy of its stack are taken, nothing
// is changed. While one stands still nothing is called that could wait for it (no memory, no log, no module list): it may
// hold any lock. Who called whom is worked out from the copy afterwards, by the unwind tables every 64-bit module carries.
// The answer is in pace.log, all stacks in Pace\profile.txt: module and place in it, no names of folders or people.
#pragma once
#include <tlhelp32.h>
#include "pace_version.h"

enum { PR_THREADS = 6, PR_DEEP = 64, PR_COPY = 128 << 10, PR_STACKS = 1 << 16, PR_MODULES = 128, PR_FUNCS = 1 << 14 };
typedef struct { unsigned n, thread, waits, count; unsigned long long at[PR_DEEP]; } PrStack;   // at: functions' starts, the innermost first
static struct { volatile LONG on; unsigned wait_ms, run_ms; wchar_t text[120]; } g_pr = {0, 5000, 25000, L"not run yet"};
typedef struct { DWORD id; HANDLE h; char *teb; ULONGLONG cpu; double ms; unsigned samples, waits, cut; } PrThread;
typedef struct { char *base; char name[40]; } PrModule;
static PrModule g_pr_mod[PR_MODULES]; static int g_pr_mods;

static ULONGLONG pr_cpu(HANDLE h) {   // 100 ns
    FILETIME a, b, k, u;
    if (!GetThreadTimes(h, &a, &b, &k, &u)) return 0;
    return ((ULONGLONG)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((ULONGLONG)u.dwHighDateTime << 32 | u.dwLowDateTime);
}
static char *pr_teb(HANDLE h) {   // where Windows keeps, among others, the end of the stack it is on now
    typedef LONG(NTAPI *query_fn)(HANDLE, int, void *, ULONG, ULONG *);
    struct { LONG status; char *teb; void *id[2]; ULONG_PTR mask; LONG prio, base; } i = {0};
    query_fn q = (query_fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread");
    return q && q(h, 0, &i, sizeof i, NULL) >= 0 ? i.teb : NULL;
}
// Everything of the game's is read by the system, which says so when there is nothing to read: a plain read there ends the game.
static size_t pr_get(const void *from, void *to, size_t n) {
    SIZE_T got = 0;
    ReadProcessMemory(GetCurrentProcess(), from, to, n, &got);
    return got;
}
static int pr_module(unsigned long long at) {
    HMODULE m = NULL; wchar_t path[MAX_PATH] = L"";
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)at, &m)) return -1;
    for (int i = 0; i < g_pr_mods; i++) if (g_pr_mod[i].base == (char *)m) return i;
    if (g_pr_mods == PR_MODULES) return -1;
    GetModuleFileNameW(m, path, MAX_PATH - 1);
    const wchar_t *s = wcsrchr(path, L'\\');
    g_pr_mod[g_pr_mods].base = (char *)m;
    snprintf(g_pr_mod[g_pr_mods].name, sizeof g_pr_mod->name, "%ls", s ? s + 1 : path);
    return g_pr_mods++;
}

// ---- One step up the stack, in the copy. r: the registers (rsp is 4). 0: no further. *start: where the function begins
typedef struct { const char *bytes; unsigned long long from; size_t size; } PrCopy;
static int pr_read(const PrCopy *c, unsigned long long at, unsigned long long *v) {
    if (at < c->from || at - c->from + 8 > c->size) return 0;
    memcpy(v, c->bytes + (at - c->from), 8);
    return 1;
}
static int pr_up(const PrCopy *c, unsigned long long *rip, unsigned long long r[16], unsigned long long *start) {
    DWORD64 base = 0;
    RUNTIME_FUNCTION now, *f = &now, *found = RtlLookupFunctionEntry(*rip, &base, NULL);
    unsigned char info_[4 + 256 * 2 + 16];   // the longest there is
    *start = *rip;
    if (found) {
        if (pr_get(found, &now, sizeof now) != sizeof now) return 0;
        unsigned at = (unsigned)(*rip - base - f->BeginAddress);
        *start = base + f->BeginAddress;
        for (int chain = 0; chain < 32; chain++) {
            const unsigned char *u = info_;
            memset(info_, 0, sizeof info_);
            if (f->UnwindData & 1 || pr_get((const void *)(base + f->UnwindData), info_, sizeof info_) < 4) return 0;
            unsigned n = u[2], flags = u[0] >> 3, reg = u[3] & 15, off = (u[3] >> 4) * 16u;
            const unsigned short *k = (const unsigned short *)(u + 4);
            int all = chain || at >= u[1], set = 0;
            for (unsigned i = 0; i < n; i++) if ((k[i] >> 8 & 15) == 3 && (all || (k[i] & 255) <= at)) set = 1;   // (an operand that looks like it does no harm: reg decides)
            unsigned long long frame = reg && set ? r[reg] - off : r[4];
            for (unsigned i = 0; i < n;) {
                unsigned op = k[i] >> 8 & 15, info = k[i] >> 12, done = all || (k[i] & 255) <= at, slots = 1;
                switch (op) {
                case 0: if (done) { if (!pr_read(c, r[4], &r[info])) return 0; r[4] += 8; } break;                                   // push
                case 1: slots = info ? 3 : 2; if (done) r[4] += info ? k[i + 1] | (unsigned)k[i + 2] << 16 : k[i + 1] * 8u; break;   // a large piece
                case 2: if (done) r[4] += info * 8 + 8; break;                                                                      // a small one
                case 3: if (done) r[4] = r[reg] - off; break;                                                                       // a frame register
                case 4: slots = 2; if (done && !pr_read(c, frame + k[i + 1] * 8u, &r[info])) return 0; break;
                case 5: slots = 3; if (done && !pr_read(c, frame + (k[i + 1] | (unsigned)k[i + 2] << 16), &r[info])) return 0; break;
                case 6: slots = 1; break;                                                                                           // where the epilogue is
                case 7: slots = 2; break;
                case 8: slots = 2; break;
                case 9: slots = 3; break;
                default: return 0;                                                                                                  // an interrupt's frame
                }
                i += slots;
            }
            if (!(flags & 4)) break;
            memcpy(&now, k + ((n + 1) & ~1u), sizeof now);   // a part of another function: go on with that one's
            *start = base + f->BeginAddress;
        }
    }
    if (!pr_read(c, r[4], rip)) return 0;
    r[4] += 8;
    return *rip > 0xFFFF;
}

// ---- The samples
static char *g_pr_copy;
static int pr_take(PrThread *t, PrStack *s) {
    _Alignas(16) CONTEXT x;
    size_t size = 0;
    char *top = NULL;   // asked every time: Arma's threads change stacks
    x.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    if (SuspendThread(t->h) == (DWORD)-1) return 0;
    int ok = GetThreadContext(t->h, &x) && pr_get(t->teb + 8, &top, 8) == 8 && x.Rsp < (DWORD64)top && (DWORD64)top - x.Rsp <= 64u << 20;
    if (ok) size = pr_get((const void *)x.Rsp, g_pr_copy, min((size_t)((DWORD64)top - x.Rsp), (size_t)PR_COPY));
    ResumeThread(t->h);
    if (!ok || !size) return 0;
    unsigned long long r[16], rip = x.Rip;
    memcpy(r, &x.Rax, sizeof r);
    PrCopy c = {g_pr_copy, x.Rsp, size};
    unsigned char b[2] = {0};
    s->n = 0;
    s->waits = pr_get((const void *)(rip - 2), b, 2) == 2 && b[0] == 0x0F && b[1] == 0x05;   // just after "syscall": in Windows, mostly waiting
    for (int first = 1; s->n < PR_DEEP; first = 0) {
        unsigned long long start, ip = first ? rip : rip - 1;   // a call can be a function's last instruction
        int more = pr_up(&c, &ip, r, &start);
        s->at[s->n++] = start;
        if (!more) break;
        rip = ip;
    }
    if (s->n == PR_DEEP) t->cut++;
    return 1;
}
static PrStack *pr_find(PrStack *all, const PrStack *s) {
    unsigned long long h = s->thread * 31 + s->waits;
    for (unsigned i = 0; i < s->n; i++) h = (h ^ s->at[i]) * 0x9E3779B97F4A7C15ull, h ^= h >> 29;
    for (unsigned k = 0; k < 256; k++) {
        PrStack *o = &all[(h + k) & (PR_STACKS - 1)];
        if (!o->count) { *o = *s; o->count = 0; return o; }
        if (o->n == s->n && o->thread == s->thread && o->waits == s->waits && !memcmp(o->at, s->at, s->n * sizeof *s->at)) return o;
    }
    return NULL;
}
static int pr_threads(PrThread *t, DWORD span) {   // main, the presenting one, and who worked most in that time
    static struct { DWORD id; ULONGLONG cpu, did; } seen[1024];
    int n = 0, used = 0;
    THREADENTRY32 e = {.dwSize = sizeof e};
    for (int round = 0; round < 2; round++) {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snap == INVALID_HANDLE_VALUE) return 0;
        for (BOOL more = Thread32First(snap, &e); more; more = Thread32Next(snap, &e)) {
            if (e.th32OwnerProcessID != GetCurrentProcessId() || e.th32ThreadID == GetCurrentThreadId()) continue;
            HANDLE h = OpenThread(THREAD_QUERY_INFORMATION, FALSE, e.th32ThreadID);
            if (!h) continue;
            ULONGLONG cpu = pr_cpu(h);
            CloseHandle(h);
            int i = 0;
            while (i < n && seen[i].id != e.th32ThreadID) i++;
            if (!round) { if (n < 1024) { seen[n].id = e.th32ThreadID; seen[n].did = 0; seen[n++].cpu = cpu; } }
            else if (i < n) seen[i].did = cpu - seen[i].cpu;
        }
        CloseHandle(snap);
        if (!round) Sleep(span);
    }
    for (int k = 0; k < PR_THREADS; k++) {
        int best = -1;
        for (int i = 0; i < n; i++) {
            if (!seen[i].id) continue;
            if (seen[i].id == (k == 0 ? g_main_thread : k == 1 ? g_present_thread : 0)) { best = i; break; }
            if (k > 1 && (best < 0 || seen[i].did > seen[best].did)) best = i;
        }
        if (best < 0 || (k > 1 && seen[best].did * 50 < span * 10000ull)) continue;   // under 2 % of a core
        HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, seen[best].id);
        char *teb = h ? pr_teb(h) : NULL;
        if (teb) t[used++] = (PrThread){.id = seen[best].id, .h = h, .teb = teb}; else if (h) CloseHandle(h);
        seen[best].id = 0;
    }
    return used;
}
static const char *pr_name(unsigned long long at, char o[64]) {
    int m = pr_module(at);
    if (m < 0) snprintf(o, 64, "?"); else snprintf(o, 64, "%s+%llX", g_pr_mod[m].name, at - (unsigned long long)g_pr_mod[m].base);
    return o;
}
typedef struct { unsigned long long at; unsigned own, with; } PrFunc;
static int pr_more_with(const void *a, const void *b) { const PrFunc *x = a, *y = b; return (x->with < y->with) - (x->with > y->with); }
static int pr_more_own(const void *a, const void *b) { const PrFunc *x = a, *y = b; return (x->own < y->own) - (x->own > y->own); }
static PrFunc *pr_func(PrFunc *f, unsigned long long at) {
    for (unsigned i = (unsigned)(at * 0x9E3779B97F4A7C15ull >> 50), k = 0; k < PR_FUNCS; k++, i = (i + 1) & (PR_FUNCS - 1)) if (!f[i].at || f[i].at == at) { f[i].at = at; return &f[i]; }
    return NULL;
}
static void pr_tell(const PrThread *t, int nt, const PrStack *all, double ms, unsigned frames) {
    PrFunc *f = malloc(PR_FUNCS * sizeof *f);
    char a[64];
    if (!f) return;
    g_log("Pace: profiler: %.0f s, %u frames, %.2f ms each", ms / 1000, frames, ms / frames);
    for (int k = 0; k < nt; k++) {
        unsigned mod[PR_MODULES + 1] = {0}, busy = t[k].samples - t[k].waits;
        double per = t[k].samples ? ms / frames / t[k].samples : 0;   // ms a frame that one sample stands for
        g_log("Pace: profiler: thread %d (%s): %.2f ms of a core a frame; %.2f ms working, %.2f ms waiting or in Windows, %u samples", k, t[k].id == g_main_thread ? "main" : t[k].id == g_present_thread ? "presents" : "other", t[k].ms / frames, busy * per, t[k].waits * per, t[k].samples);
        memset(f, 0, PR_FUNCS * sizeof *f);
        for (int i = 0; i < PR_STACKS; i++) {
            const PrStack *s = &all[i];
            if (!s->count || s->thread != (unsigned)k || s->waits) continue;
            int m = pr_module(s->at[0]);
            mod[m < 0 ? PR_MODULES : m] += s->count;
            for (unsigned j = 0; j < s->n; j++) {
                unsigned q = 0;
                while (q < j && s->at[q] != s->at[j]) q++;
                PrFunc *p = q < j ? NULL : pr_func(f, s->at[j]);   // one that calls itself counts once
                if (p) { p->with += s->count; if (!j) p->own += s->count; }
            }
        }
        for (int i = 0; i <= PR_MODULES; i++) if (busy && mod[i] * 100 >= busy) g_log("Pace: profiler:   in %s: %.2f ms", i == PR_MODULES ? "?" : g_pr_mod[i].name, mod[i] * per);
        for (int own = 0; own < 2; own++) {
            qsort(f, PR_FUNCS, sizeof *f, own ? pr_more_own : pr_more_with);
            for (int i = 0; i < (k < 2 ? 25 : 8) && (own ? f[i].own : f[i].with) * 100 >= busy && f[i].with; i++) g_log("Pace: profiler:   %s %.2f ms %s", own ? "itself" : "with what it calls", (own ? f[i].own : f[i].with) * per, pr_name(f[i].at, a));
        }
    }
    free(f);
}
static int pr_save(const PrThread *t, int nt, const PrStack *all, double ms, unsigned frames) {   // a line a stack: thread, w for waiting, samples, who called whom
    wchar_t path[MAX_PATH + 16];
    FILE *o = _wfopen(mod_file(L"profile.txt", path), L"w");
    char a[64];
    if (!o) return 0;
    fprintf(o, "Pace %s profile: %.0f ms, %u frames\n", MOD_VERSION, ms, frames);
    for (int k = 0; k < nt; k++) fprintf(o, "thread %d %s samples %u waits %u cut %u\n", k, t[k].id == g_main_thread ? "main" : t[k].id == g_present_thread ? "presents" : "other", t[k].samples, t[k].waits, t[k].cut);
    for (int i = 0; i < PR_STACKS; i++) if (all[i].count) {
        fprintf(o, "%u%s %u", all[i].thread, all[i].waits ? "w" : "", all[i].count);
        for (unsigned j = all[i].n; j-- > 0;) fprintf(o, " %s", pr_name(all[i].at[j], a));
        fputc('\n', o);
    }
    return fclose(o) == 0;
}
static DWORD WINAPI pr_run(void *unused) {
    (void)unused;
    PrThread t[PR_THREADS] = {0};
    PrStack *all = calloc(PR_STACKS, sizeof *all), s;
    HANDLE tick = CreateWaitableTimerExW(NULL, NULL, 2 /* high resolution */, TIMER_ALL_ACCESS);
    const wchar_t *end = L"it could not run, see pace.log";
    unsigned lost = 0;
    g_pr_copy = malloc(PR_COPY);
    Sleep(g_pr.wait_ms);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    int nt = all && g_pr_copy ? pr_threads(t, min(g_pr.run_ms / 10, 1000u)) : 0;
    if (nt) {
        LARGE_INTEGER a, b, per, due = {.QuadPart = -10000};
        unsigned frame = g_frame;
        for (int i = 0; i < nt; i++) t[i].cpu = pr_cpu(t[i].h);
        QueryPerformanceFrequency(&per); QueryPerformanceCounter(&a);
        do {
            if (!tick || !SetWaitableTimer(tick, &due, 0, NULL, NULL, FALSE)) Sleep(1); else WaitForSingleObject(tick, 20);
            for (int i = 0; i < nt; i++) {
                if (!pr_take(&t[i], &s)) continue;
                s.thread = (unsigned)i;
                PrStack *o = pr_find(all, &s);
                if (o) o->count++; else lost++;
                t[i].samples++; t[i].waits += s.waits;
            }
            QueryPerformanceCounter(&b);
        } while ((double)(b.QuadPart - a.QuadPart) * 1000 / (double)per.QuadPart < g_pr.run_ms);
        double ms = (double)(b.QuadPart - a.QuadPart) * 1000 / (double)per.QuadPart;
        unsigned frames = g_frame - frame;
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
        for (int i = 0; i < nt; i++) t[i].ms = (double)(pr_cpu(t[i].h) - t[i].cpu) / 10000;
        if (!frames) { g_log("Pace: profiler: no frames in that time"); end = L"no result: no frames"; }
        else {
            pr_tell(t, nt, all, ms, frames);
            end = pr_save(t, nt, all, ms, frames) ? L"done: Pace\\profile.txt" : L"profile.txt could not be written";
        }
        if (lost) g_log("Pace: profiler: %u samples found no room", lost);
    } else g_log("Pace: profiler: no thread could be looked at (%lu)", GetLastError());
    for (int i = 0; i < nt; i++) CloseHandle(t[i].h);
    if (tick) CloseHandle(tick);
    free(all); free(g_pr_copy);
    lstrcpynW(g_pr.text, end, 120);
    menu_touch();
    InterlockedExchange(&g_pr.on, 0);
    return 0;
}
static void pr_click(void) {
    if (InterlockedCompareExchange(&g_pr.on, 1, 0)) return;
    HANDLE h = CreateThread(NULL, 1 << 20, pr_run, NULL, 0, NULL);
    if (h) CloseHandle(h); else InterlockedExchange(&g_pr.on, 0);
    lstrcpynW(g_pr.text, h ? L"starts in 5 s, takes 30 s: close the menu" : L"it could not start", 120);
    menu_touch();
}
