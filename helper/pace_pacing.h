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
