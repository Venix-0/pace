// The size Arma renders the 3D world at, set from the F11 menu. Copyright (c) 2026 Venix.
// Arma's engine has a function for it (the video option "Sampling" uses it): it copies the engine's video settings, puts the
// size into the copy and has a second function apply that, which rounds the size and makes the render targets anew. Both are
// called here as the game calls them. Every update moves them, so they are looked for by what they are:
//   the first     by its first bytes, there exactly once; where the settings are in the engine is written in them
//   the second    the call at the end of the first
//   the engine    whoever the second is called for; until that happened, a pointer in the game's data to an object of the same class
// Anything missing or there twice: no sizes from the menu, a line in the log, everything else works.
// The size asked for is what Arma writes into its own settings file at the end. The player's is put back there after each call.
#include <windows.h>
#include <string.h>

enum { SETTINGS = 0x98, ASKED = 0x14, USED = 0x1C };   // the settings' size; in them two sizes: width, height
typedef unsigned char Byte;
typedef struct { Byte *p; size_t n; } Part;
static struct {
    void (*resize)(void *engine, const int size[2]);
    UINT_PTR (*apply)(void *engine, const void *settings);   // past our jump
    Byte *apply_at;
    const Byte *class_;        // the engine's table of functions
    unsigned settings;         // where they are in the engine
    Part data;
    Byte *volatile engine;     // the last one seen; checked at each use
    int (*want)(UINT *w, UINT *h);
    unsigned kept;
} A;

static int part(const Byte *image, const char *name, Part *out) {
    const IMAGE_NT_HEADERS64 *nt = (const void *)(image + ((const IMAGE_DOS_HEADER *)image)->e_lfanew);
    const IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    for (int left = nt->FileHeader.NumberOfSections; left--; s++) {
        if (strncmp((const char *)s->Name, name, sizeof s->Name)) continue;
        *out = (Part){(Byte *)image + s->VirtualAddress, s->Misc.VirtualSize};
        return (UINT64)s->VirtualAddress + out->n <= nt->OptionalHeader.SizeOfImage;
    }
    return 0;
}
static Byte *target(const Byte *rel32) { INT32 d; memcpy(&d, rel32, 4); return (Byte *)rel32 + 4 + d; }

// mov r11, rsp / sub rsp, 0C8h / mov eax, [rdx] / mov r8d, [rdx+4] / mov edx, 4 / movups xmm0, [rcx+settings]
static const Byte RESIZE[] = {0x4C, 0x8B, 0xDC, 0x48, 0x81, 0xEC, 0xC8, 0, 0, 0, 0x8B, 0x02, 0x44, 0x8B, 0x42, 0x04, 0xBA, 4, 0, 0, 0, 0x0F, 0x10, 0x81};
// mov [rsp+38h], r8d / call apply
static const Byte LAST_CALL[] = {0x44, 0x89, 0x44, 0x24, 0x38, 0xE8};
// mov [rsp+10h], rbx / mov [rsp+18h], rsi / mov [rsp+20h], rdi / push rbp: may be moved elsewhere as they are
static const Byte APPLY[] = {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89, 0x7C, 0x24, 0x20, 0x55};

static UINT_PTR on_apply(void *engine, const void *settings) {   // each change of the video settings: ours, a mission's start, the options menu
    UINT given[2], size[2];
    A.engine = engine;
    memcpy(given, (const Byte *)settings + ASKED, sizeof given);
    if (!A.want || !A.want(&size[0], &size[1]) || !memcmp(given, size, sizeof size)) return A.apply(engine, settings);
    Byte ours[SETTINGS];
    memcpy(ours, settings, sizeof ours);
    memcpy(ours + ASKED, size, sizeof size);
    UINT_PTR r = A.apply(engine, ours);   // once with the right size; set again afterwards, the picture stood still twice
    memcpy((Byte *)engine + A.settings + ASKED, given, sizeof given);
    A.kept++;
    return r;
}
static void jump(Byte *at, const void *to) {   // jmp [rip]; the address
    static const Byte code[6] = {0xFF, 0x25};
    memcpy(at, code, sizeof code);
    memcpy(at + sizeof code, &to, sizeof to);
}
static int divert(Byte *fn) {   // before any of the game's code runs
    DWORD was;
    Byte *moved = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!moved || memcmp(fn, APPLY, sizeof APPLY)) return 0;
    memcpy(moved, fn, sizeof APPLY);
    jump(moved + sizeof APPLY, fn + sizeof APPLY);
    if (!VirtualProtect(moved, 4096, PAGE_EXECUTE_READ, &was) || !VirtualProtect(fn, sizeof APPLY, PAGE_EXECUTE_READWRITE, &was)) return 0;
    A.apply = (UINT_PTR(*)(void *, const void *))(void *)moved;
    jump(fn, (const void *)on_apply);
    VirtualProtect(fn, sizeof APPLY, was, &was);
    FlushInstructionCache(GetCurrentProcess(), fn, sizeof APPLY);
    return 1;
}
static const char *find(const Byte *image) {   // what is missing
    Part text, consts;
    if (!part(image, ".text", &text) || !part(image, ".rdata", &consts) || !part(image, ".data", &A.data) || text.n < 4096) return "the program's parts";
    Byte *fn = NULL, *end = text.p + text.n - 512;
    int n = 0;
    for (Byte *p = text.p + 2; (p = memchr(p, RESIZE[2], (size_t)(end - p))); p++) if (!memcmp(p - 2, RESIZE, sizeof RESIZE)) { fn = p - 2; n++; }
    if (n != 1) return "the function that sets the size";
    memcpy(&A.settings, fn + sizeof RESIZE, 4);
    if (A.settings < 0x100 || A.settings > 0x4000) return "the settings in the engine";
    for (Byte *p = fn + 64; !A.apply_at && p < fn + 224; p++) if (!memcmp(p, LAST_CALL, sizeof LAST_CALL)) A.apply_at = target(p + sizeof LAST_CALL);
    if (A.apply_at < text.p || A.apply_at > end) A.apply_at = NULL;
    // The class's table holds the function's address. Its start is what the constructor writes into an object: the nearest address
    // before it that code takes (lea register, [rip+x])
    const Byte *entry = NULL;
    n = 0;
    for (Byte **p = (Byte **)consts.p; (Byte *)(p + 1) <= consts.p + consts.n; p++) if (*p == fn) { entry = (const Byte *)p; n++; }
    if (n != 1) return "the engine's class";
    for (Byte *p = text.p + 1; (p = memchr(p, 0x8D, (size_t)(end - p))); p++) {
        if ((p[-1] | 4) != 0x4C || (p[1] & 0xC7) != 5) continue;
        const Byte *t = target(p + 2);
        if (t <= entry && entry - t < 4096 && t > A.class_ && !((UINT_PTR)t & 7)) A.class_ = t;
    }
    if (!A.class_) return "the start of the engine's class";
    A.resize = (void (*)(void *, const int *))(void *)fn;
    return NULL;
}
// image: arma3_x64.exe as loaded. want: the size the menu asks for now, 0 none. 1: arma_resize can be used
int arma_init(const unsigned char *image, int (*want)(UINT *w, UINT *h), void (*log)(const char *fmt, ...)) {
    memset(&A, 0, sizeof A);
    const char *missing = find(image);
    if (missing) {
        log("Pace: not found in this version of the game: %s. Modes below Native are off; Arma's own Sampling still works", missing);
        return 0;
    }
    A.want = want;
    int hooked = A.apply_at && divert(A.apply_at);
    log("Pace: Arma's render size is set by the function at %X, class at %X; %s", (unsigned)((Byte *)(void *)A.resize - image), (unsigned)(A.class_ - image),
        hooked ? "kept when Arma applies its own settings" : "Arma puts its own back at each mission (its second function is another one)");
    return 1;
}

// ---- Arma's main thread, outside rendering
static int readable(const void *p, size_t n) {
    static struct { UINT_PTR from, to; int ok; } seen[64];   // a search asks for thousands of addresses in a few hundred regions
    static DWORD when;
    MEMORY_BASIC_INFORMATION m;
    UINT_PTR a = (UINT_PTR)p;
    if (a < 65536 || a >> 47 || a & 7) return 0;
    if (GetTickCount() - when > 50) { memset(seen, 0, sizeof seen); when = GetTickCount(); }   // the game frees memory too
    unsigned i = (unsigned)(a >> 20) % 64;
    if (a < seen[i].from || a >= seen[i].to) {
        if (!VirtualQuery(p, &m, sizeof m)) return 0;
        seen[i].from = (UINT_PTR)m.BaseAddress; seen[i].to = seen[i].from + m.RegionSize;
        seen[i].ok = m.State == MEM_COMMIT && !(m.Protect & (PAGE_NOACCESS | PAGE_GUARD));
    }
    return seen[i].ok && a + n <= seen[i].to;
}
static int is_engine(const Byte *e, UINT w, UINT h) {   // and renders at that size now
    if (!readable(e, A.settings + SETTINGS) || *(const Byte *const *)e != A.class_) return 0;
    const UINT *used = (const UINT *)(e + A.settings + USED);
    return used[0] == w && used[1] == h;
}
static Byte *engine_find(UINT w, UINT h) {
    static DWORD last;
    Byte *found = NULL;
    if (is_engine(A.engine, w, h)) return A.engine;
    if (last && GetTickCount() - last < 250) return NULL;   // not at every call: it takes some ms
    last = GetTickCount() | 1;
    for (Byte **p = (Byte **)A.data.p; (Byte *)(p + 1) <= A.data.p + A.data.n; p++) {
        if (*p == found || !is_engine(*p, w, h)) continue;
        if (found) return NULL;   // two: which one is not known
        found = *p;
    }
    return A.engine = found;
}
// now_w, now_h: what it is seen to render at. 0: the engine is not there or in another state; try again later
int arma_resize(UINT w, UINT h, UINT now_w, UINT now_h) {
    Byte *e = A.resize ? engine_find(now_w, now_h) : NULL;
    if (!e) return 0;
    const int size[2] = {(int)w, (int)h};
    UINT given[2];
    memcpy(given, e + A.settings + ASKED, sizeof given);
    A.resize(e, size);
    memcpy(e + A.settings + ASKED, given, sizeof given);
    return 1;
}
unsigned arma_kept(void) { return A.kept; }   // how often Arma's own change was given the menu's size
