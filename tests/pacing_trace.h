// For a pace_helper.exe built with -DPACE_TEST_TRACE: when each picture was handed to the screen, for tests\pacing_test.c.
// AMD's pacing presents from a thread of its own, so the present count is watched all the time. Written at the end, next to the log.
#pragma once
#include <cstdio>
#include <vector>
struct TraceFrame { uint32_t n, last; int64_t input, came, given; int real; };   // last: the present count of the real frame
struct TracePicture { UINT count; int64_t at; };
static std::vector<TraceFrame> trace_frames;
static std::vector<TracePicture> trace_pictures;
static volatile bool trace_on, trace_over;
static HANDLE trace_thread;
static DWORD WINAPI trace_watch(void *)
{
    UINT was = 0;
    while (trace_on) {
        UINT c = 0;
        if (swapchain && SUCCEEDED(swapchain->GetLastPresentCount(&c)) && c != was) { trace_pictures.push_back({c, qpc()}); was = c; }
        for (int i = 0; i < 200; i++) _mm_pause();
    }
    return 0;
}
static void trace_frame(uint32_t n, uint32_t last, int64_t input, int64_t came, int64_t given, bool on)
{
    if (trace_over) return;
    if (!trace_on) { trace_frames.reserve(1 << 16); trace_pictures.reserve(1 << 18); trace_on = true; trace_thread = CreateThread(nullptr, 0, trace_watch, nullptr, 0, nullptr); SetThreadPriority(trace_thread, THREAD_PRIORITY_TIME_CRITICAL); }
    trace_frames.push_back({n, last, input, came, given, on});
}
// AMD's tuning from outside: PACE_TUNE="margin factor hybrid spin wait"
static void trace_tune(FfxApiSwapchainFramePacingTuning &t)
{
    float m, f; int h, s, w; const char *e = getenv("PACE_TUNE");
    if (e && sscanf(e, "%f %f %d %d %d", &m, &f, &h, &s, &w) == 5) t = {m, f, h != 0, (uint32_t)s, w != 0};
    else say("pacing: margin %.2f, factor %.2f", t.safetyMarginInMs, t.varianceFactor);
}
static void trace_save()
{
    int n;
    wchar_t **args = CommandLineToArgvW(GetCommandLineW(), &n);   // the second one is the log's folder
    if (!args || n < 3) return;
    trace_over = true;
    trace_on = false;
    if (trace_thread) WaitForSingleObject(trace_thread, 1000);
    FILE *f = _wfopen((std::wstring(args[2]) + L"\\pacing_trace.txt").c_str(), L"w");
    if (!f) return;
    double ms = 1000.0 / qpc_freq;
    for (TraceFrame &t : trace_frames) fprintf(f, "F %u %u %.4f %.4f %.4f %d\n", t.n, t.last, t.input * ms, t.came * ms, t.given * ms, t.real);
    for (TracePicture &p : trace_pictures) fprintf(f, "P %u %.4f\n", p.count, p.at * ms);
    fclose(f);
}
