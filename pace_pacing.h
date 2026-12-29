// ---- Steady pacing (included by pace_bridge.c). Frame generation spaces its frames by how long the last ones took. Arma's
// frames in a city jump between e.g. 40 and 70 ms, so the generated frames are spaced for the wrong length: they come in a
// bunch and then the picture stands still (measured: 8 ms, then 37 ms). Here a frame that is ready early is handed over a
// little later, at an even beat the game can hold about three frames out of five. A slower frame goes out at once, as
// before. It costs a little frame rate and gives even steps.
#define SP_N 48
typedef struct { double w[SP_N], beat; unsigned n; } SteadyPace;
static double sp_max = 1.2;   // the most a very uneven game is slowed down
static int sp_cmp(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
// work: ms from the last hand-over to this frame being ready. Returns how long to hold it (ms)
static double sp_hold(SteadyPace *s, double work) {
    if (!(work > 0) || work > 250) return 0;   // loading, alt-tab, a stall: no beat to keep, and not counted
    s->w[s->n++ % SP_N] = work;
    if (s->n < 16) return 0;
    double v[SP_N];
    unsigned n = s->n < SP_N ? s->n : SP_N;
    memcpy(v, s->w, n * sizeof *v);
    qsort(v, n, sizeof *v, sp_cmp);
    double med = v[n / 2], t = v[n * 3 / 5];
    if (t > med * sp_max) t = med * sp_max;   // very uneven: not paid for with more than a fifth of the frame rate
    if (med < 12) { s->beat = 0; return 0; }   // over 80 fps: nothing to even out
    if (s->beat <= 0) s->beat = t;
    double d = t - s->beat, up = s->beat * 0.03;   // the beat itself moves slowly
    s->beat += d > up ? up : d < -up ? -up : d;
    double hold = s->beat - work;
    return hold <= 0 ? 0 : hold < s->beat * 0.5 ? hold : s->beat * 0.5;
}
