// Copyright (c) 2026 Venix.
// Arma's render size (pace_render.c) on a small program made here: the engine's two functions, its class, an object of it.
// render_test.exe <arma3_x64.exe> <the engine pointer's address in it, hex>: is everything found in the real game file?
#include "../pace_render.c"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>

static int bad;
#define CHECK(ok, ...) do { if (!(ok)) { bad++; printf("FAILED line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)
static char said[600];
static void say(const char *fmt, ...) { va_list a; va_start(a, fmt); vsnprintf(said, sizeof said, fmt, a); va_end(a); puts(said); }

enum { TEXT = 0x1000, CONSTS = 0x4000, VARS = 0x5000, IMAGE = 0x6000, F_RESIZE = 0x1400, F_APPLY = 0x1600, F_NEW = 0x1700, CLASS = 0x4100, OTHER = 0x4040, IN_ENGINE = 0xFD8, POINTER = 0x5238 };
static Byte *img;
static Byte engine[IN_ENGINE + 512], twin[IN_ENGINE + 512];
static UINT *asked_of(Byte *e) { return (UINT *)(e + IN_ENGINE + ASKED); }
static UINT *used_of(Byte *e) { return (UINT *)(e + IN_ENGINE + USED); }
static void put(unsigned at, const void *b, size_t n) { memcpy(img + at, b, n); }
static void rel(unsigned at, unsigned to) { INT32 d = (INT32)to - (INT32)at - 4; put(at, &d, 4); }
static void put_ptr(unsigned at, const void *p) { put(at, &p, sizeof p); }
static void program(void) {
    memset(img, 0xCC, IMAGE); memset(img + CONSTS, 0, IMAGE - CONSTS); memset(img, 0, TEXT);
    ((IMAGE_DOS_HEADER *)img)->e_lfanew = 64;
    IMAGE_NT_HEADERS64 *nt = (void *)(img + 64);
    nt->FileHeader.NumberOfSections = 3; nt->FileHeader.SizeOfOptionalHeader = sizeof nt->OptionalHeader; nt->OptionalHeader.SizeOfImage = IMAGE;
    static const struct { const char *name; unsigned at, end; } P[3] = {{".text", TEXT, CONSTS}, {".rdata", CONSTS, VARS}, {".data", VARS, IMAGE}};
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < 3; i++) { strncpy((char *)s[i].Name, P[i].name, 8); s[i].VirtualAddress = P[i].at; s[i].Misc.VirtualSize = P[i].end - P[i].at; }
    int in = IN_ENGINE;
    put(F_RESIZE, RESIZE, sizeof RESIZE); put(F_RESIZE + sizeof RESIZE, &in, 4);
    put(F_RESIZE + 0x90, LAST_CALL, sizeof LAST_CALL); rel(F_RESIZE + 0x90 + sizeof LAST_CALL, F_APPLY);
    // apply: copies the settings into the engine and "uses" the asked size:
    // pop rbp / lea rdi, [rcx+settings] / mov rsi, rdx / mov ecx, 98h / rep movsb / mov rax, [rdx+14h] / mov [rdi-98h+1Ch], rax /
    // mov rsi, [rsp+18h] / mov rdi, [rsp+20h] / ret
    static const Byte body[] = {0x5D, 0x48, 0x8D, 0xB9, 0xD8, 0x0F, 0, 0, 0x48, 0x89, 0xD6, 0xB9, 0x98, 0, 0, 0, 0xF3, 0xA4, 0x48, 0x8B, 0x42, 0x14, 0x48, 0x89, 0x87, 0x84, 0xFF, 0xFF, 0xFF, 0x48, 0x8B, 0x74, 0x24, 0x18, 0x48, 0x8B, 0x7C, 0x24, 0x20, 0xC3};
    put(F_APPLY, APPLY, sizeof APPLY); put(F_APPLY + sizeof APPLY, body, sizeof body);
    static const Byte lea[] = {0x48, 0x8D, 0x05};   // two constructors: another class before the engine's
    put(F_NEW, lea, 3); rel(F_NEW + 3, OTHER); put(F_NEW + 16, lea, 3); rel(F_NEW + 19, CLASS);
    put_ptr(CLASS + 0x518, img + F_RESIZE);
    memset(engine, 0, sizeof engine); memset(twin, 0, sizeof twin);
    *(void **)engine = *(void **)twin = img + CLASS;
}
static int resized;
static void resize_like_arma(void *e, const int size[2]) {   // a copy of the engine's settings with the new size, applied
    Byte s[SETTINGS];
    memcpy(s, (Byte *)e + IN_ENGINE, sizeof s);
    memcpy(s + ASKED, size, 8);
    resized++;
    ((UINT_PTR(*)(void *, const void *))(void *)(img + F_APPLY))(e, s);
}
static UINT menu_w, menu_h;
static int menu(UINT *w, UINT *h) { *w = menu_w; *h = menu_h; return menu_w != 0; }
static void refuse(const char *why, unsigned at, Byte with) { program(); img[at] ^= with; CHECK(!arma_init(img, menu, say), "taken: %s", why); CHECK(!arma_resize(1, 1, 0, 0), "used: %s", why); }

static int real(const char *file, unsigned long pointer) {
    HMODULE m = LoadLibraryExA(file, NULL, DONT_RESOLVE_DLL_REFERENCES);
    if (!m) { printf("FAILED: %s cannot be loaded (%lu)\n", file, GetLastError()); return 1; }
    LARGE_INTEGER a, b, c, per; QueryPerformanceFrequency(&per);
    QueryPerformanceCounter(&a);
    CHECK(arma_init((const Byte *)m, menu, say), "the real game");
    CHECK(strstr(said, "kept when"), "the second function");
    QueryPerformanceCounter(&b);
    if (!A.class_) return 1;
    *(void **)twin = (void *)A.class_;
    UINT *used = (UINT *)(twin + A.settings + USED); used[0] = 2293; used[1] = 960;
    CHECK(!engine_find(2293, 960), "an engine although there is none");
    *(void **)((Byte *)m + pointer) = twin;
    Sleep(300);
    QueryPerformanceCounter(&c);
    CHECK(engine_find(2293, 960) == twin, "the engine by its pointer");
    LARGE_INTEGER d; QueryPerformanceCounter(&d);
    printf("start %.0f ms, search for the engine %.0f ms\n", (b.QuadPart - a.QuadPart) * 1e3 / per.QuadPart, (d.QuadPart - c.QuadPart) * 1e3 / per.QuadPart);
    return 0;
}
int main(int argc, char **argv) {
    if (argc > 2) { real(argv[1], strtoul(argv[2], NULL, 16)); puts(bad ? "render_test FAILED" : "render_test passed on the real game"); return bad; }
    img = VirtualAlloc(NULL, IMAGE, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    refuse("another first function", F_RESIZE + 9, 1);
    refuse("no class with it", CLASS + 0x518, 8);
    refuse("settings at an impossible place", F_RESIZE + sizeof RESIZE + 2, 0x10);
    program(); put(0x2000, RESIZE, sizeof RESIZE); CHECK(!arma_init(img, menu, say), "two such functions");
    program(); put_ptr(CLASS + 0x600, img + F_RESIZE); CHECK(!arma_init(img, menu, say), "two such classes");
    program(); img[F_APPLY] ^= 1; CHECK(arma_init(img, menu, say) && strstr(said, "puts its own back"), "another second function: the sizes still work");

    program();
    CHECK(arma_init(img, menu, say) && strstr(said, "kept when"), "the made program");
    CHECK(A.class_ == img + CLASS && A.settings == IN_ENGINE, "class %X, settings %X", (unsigned)(A.class_ - img), A.settings);
    A.resize = resize_like_arma;
    // the engine by its pointer; 1920x1080 is the player's own choice in Arma's options
    asked_of(engine)[0] = used_of(engine)[0] = 1920; asked_of(engine)[1] = used_of(engine)[1] = 1080;
    CHECK(!arma_resize(1280, 720, 1920, 1080) && !resized, "no engine yet");
    Sleep(300);
    put_ptr(POINTER, engine); put_ptr(POINTER + 64, engine); put_ptr(POINTER + 128, (void *)(UINT_PTR)0x7FF012345678); put_ptr(POINTER + 136, img + VARS);
    CHECK(!arma_resize(1280, 720, 1600, 900) && !resized, "it renders at another size than seen");
    Sleep(300);
    menu_w = 1280; menu_h = 720;
    CHECK(arma_resize(1280, 720, 1920, 1080) && resized == 1, "not called");
    CHECK(used_of(engine)[0] == 1280 && used_of(engine)[1] == 720, "used %u", used_of(engine)[0]);
    CHECK(asked_of(engine)[0] == 1920 && asked_of(engine)[1] == 1080, "the player's Sampling is lost: %u", asked_of(engine)[0]);
    CHECK(arma_resize(960, 540, 1280, 720) && used_of(engine)[0] == 1280, "the menu's size goes before a late request");
    // a mission starts: Arma applies its own settings again
    Byte s[SETTINGS]; memset(s, 7, sizeof s); ((UINT *)(s + ASKED))[0] = 3840; ((UINT *)(s + ASKED))[1] = 2160; unsigned kept = arma_kept();
    ((UINT_PTR(*)(void *, const void *))(void *)(img + F_APPLY))(engine, s);
    CHECK(used_of(engine)[0] == 1280 && asked_of(engine)[0] == 3840 && ((UINT *)(s + ASKED))[0] == 3840 && arma_kept() == kept + 1, "a mission's start: used %u, asked %u", used_of(engine)[0], asked_of(engine)[0]);
    CHECK(engine[IN_ENGINE] == 7 && engine[IN_ENGINE + SETTINGS - 1] == 7, "the other settings");
    menu_w = 0;
    ((UINT_PTR(*)(void *, const void *))(void *)(img + F_APPLY))(engine, s);
    CHECK(used_of(engine)[0] == 3840 && arma_kept() == kept + 1, "changed although the menu asks for nothing");
    // the engine seen at such a call needs no search; gone or doubled it is not used
    put_ptr(POINTER, NULL); put_ptr(POINTER + 64, NULL);
    CHECK(arma_resize(1920, 1080, 3840, 2160) && used_of(engine)[0] == 1920, "the engine it was applied to is not known");
    *(void **)engine = img + OTHER;
    CHECK(!arma_resize(1280, 720, 1920, 1080), "an object of another class");
    *(void **)engine = img + CLASS; used_of(twin)[0] = 1920; used_of(twin)[1] = 1080; A.engine = NULL; put_ptr(POINTER, engine); put_ptr(POINTER + 64, twin);
    Sleep(300);
    CHECK(!arma_resize(1280, 720, 1920, 1080), "two engines");
    puts(bad ? "render_test FAILED" : "render_test passed");
    return bad;
}
