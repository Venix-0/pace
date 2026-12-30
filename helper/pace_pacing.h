/* Even pacing. Arma's frames in a city jump between e.g. 40 and 70 ms, and frame generation spaces its pictures by how long the
   last frame took: they come in a bunch and then the picture stands still. So a frame that came early is shown a little later, at a
   beat just under the frames' average. The wait is here, not in the game: that is already at its next frame meanwhile, so it costs
   no frame rate. Copyright (c) 2026 Venix. */
#pragma once
#include <algorithm>

struct SteadyPace {
    static const unsigned N = 48;
    double between[N], beat, last_came, last_shown;
    unsigned n;

    /* came: when the frame was handed over, ms. Returns how long after that to show it */
    double hold(double came)
    {
        double ms = came - last_came, v[N], sum = 0;
        last_came = came;
        if (!(ms > 0) || ms > 250) return 0;   /* loading, alt-tab, a stall: no beat to keep, and not counted */
        between[n++ % N] = ms;
        if (n < 16) return 0;
        unsigned have = std::min(n, N);
        std::copy(between, between + have, v);
        std::nth_element(v, v + have / 2, v + have);
        if (v[have / 2] < 12) { beat = 0; return 0; }   /* over 80 fps: nothing to even out */
        for (unsigned i = 0; i < have; i++) sum += between[i];
        double want = sum / have * 0.98;   /* under the average, or late frames would pile up into delay */
        if (beat <= 0) beat = want;
        beat += std::clamp(want - beat, -0.03 * beat, 0.03 * beat);   /* the beat itself moves slowly */
        return std::clamp(last_shown + beat - came, 0.0, 0.3 * beat);
    }
};

/* AMD's frame generation shows each picture "half the average frame time - factor x the frame times' variance - margin" after the one
   before. What is taken off makes the pictures run ahead of the frames, until one is not ready or the screen has no room for it: that
   one comes up to a whole refresh late, and it starts again. With 0.6 every second picture was 1 to 3 ms off (tests\pacing_test.c).
   With too little the pictures fall behind instead, and at low, uneven frame rates that holds the game back for good: at 28 fps
   0.1 costs 8 % of the frame rate and 25 ms of delay, at 50 fps 4 ms. So it follows the frame rate, and is least where a limit keeps the beat. */
struct Tuning {
    double every = 0;             /* ms, the frames' average */
    float margin = 0, factor = 0;   /* what AMD's code was told last; 0: nothing yet */

    /* step: from the frame before to this one; period: what the limit makes of it, 0 none; ms. True: they have changed */
    bool look(double step, double period)
    {
        if (!(step > 0) || step > 250) return false;
        every += every > 0 ? (step - every) * 0.05 : step;
        bool held = period > 0 && every < period * (margin == 0.05f ? 1.03 : 1.01);
        float m = held ? 0.05f : 0.1f, f = held ? 0.05f : (float)std::clamp(0.2 + 0.05 * (every - 14), 0.2, 0.6);
        if (m == margin && std::abs(f - factor) < 0.04f) return false;
        margin = m;
        factor = f;
        return true;
    }
};
