// Auto render scale: Arma renders smaller while the graphics card keeps it under the real frame rate asked for (included by
// pace_choices.h). Only when the graphics card is the reason: then it works on long after Arma has
// handed a frame over ('after'), and Arma waits for a good part of each frame ('wait'). Either alone also happens with the processor
// as the limit. Each change stops the picture for some 30 to 100 ms, so there are few: two steps, a wait before each, and a longer
// one each time going back up was a mistake.
// Copyright (c) 2026 Venix.
#pragma once

enum { AUTO_STEPS = 3 };
static const float AUTO_SHARE[AUTO_STEPS] = {1, 0.87f, 0.75f};   // of the mode's width and height: 100, 76 and 56 % of its pixels
static const double AUTO_LOOK = 1500, AUTO_DOWN = 4000, AUTO_UP = 10000, AUTO_UP_MOST = 160000, AUTO_NO_USE = 60000, AUTO_NO_USE_MOST = 960000;   // ms
typedef struct {
    int step, votes, proving;            // votes: looks in a row that want the same, below 0 a smaller size; proving: a smaller size has to show its use
    double from, changed, went_up;       // when: this look began, the size changed last, it was made larger last
    double patience, no_use, not_before; // before the next larger size; after a smaller one that was of no use; none before that time
    double busy, after, wait, every; int n;   // sums of this look
    double was_every, was_after, other;  // ms per frame before the last smaller size; what a frame takes besides busy
    double longest;                      // frame since the change
} AutoScale;
typedef struct { double busy, after, wait, every; int waits; } AutoLook;   // averages, for the log and the menu; waits: for the graphics card

static void auto_change(AutoScale *a, int step, double now) {
    a->step = step; a->votes = a->n = 0; a->busy = a->after = a->wait = a->every = a->longest = 0; a->changed = now;
}
// For each frame with a scene. ms: now; busy, from its start until the graphics card had done it; after, the part of it after
// Arma's own work, without the upscaler's; wait, how long Arma did nothing; every, since the frame before; goal, wanted; steps: how many sizes there are. 1: another size
static int auto_frame(AutoScale *a, double now, double busy, double after, double wait, double every, double goal, int steps, AutoLook *look) {
    if (!a->patience) a->patience = AUTO_UP;
    if (every > a->longest) a->longest = every;
    if (every > 250 || !a->n) {   // loading, alt-tab, the change itself
        a->n = every <= 250; a->from = now; a->busy = busy; a->after = after; a->wait = wait; a->every = every;
        return 0;
    }
    a->busy += busy; a->after += after; a->wait += wait; a->every += every; a->n++;
    if (now - a->from < AUTO_LOOK || a->n < 15) return 0;
    busy = a->busy / a->n; after = fmax(0, a->after / a->n); wait = a->wait / a->n; every = a->every / a->n;
    a->n = 0;
    int waits = wait > every * 0.12 && after > every * 0.25;
    *look = (AutoLook){busy, after, wait, every, waits};
    if (now - a->changed < 1000 + AUTO_LOOK) return 0;   // the first look after a change has it in it
    if (a->proving) {
        a->proving = 0;
        if (every < a->was_every * 0.96 || (after < a->was_after * 0.9 && waits)) a->no_use = 0;   // or all got heavier meanwhile
        else {   // no faster: the smaller picture was for nothing
            a->no_use = a->no_use ? fmin(a->no_use * 2, AUTO_NO_USE_MOST) : AUTO_NO_USE;
            a->not_before = now + a->no_use;
            auto_change(a, a->step - 1, now);
            return 1;
        }
    }
    // busy near the goal too: else something not known here holds the frames, a limit of another program
    int less = a->step + 1 < steps && every > goal * 1.05 && busy > goal * 0.9 && waits && now >= a->not_before && now - a->changed >= AUTO_DOWN;
    int more = a->step && (busy + fmax(0, fmin(a->other, every - busy)) < goal * 0.8 || (wait < every * 0.04 && every > goal)) && now - a->changed >= a->patience;
    a->votes = less ? min(a->votes, 0) - 1 : more ? max(a->votes, 0) + 1 : 0;
    if (abs(a->votes) < 2) return 0;
    if (less) {
        if (a->went_up && now - a->went_up < 60000) a->patience = fmin(a->patience * 2, AUTO_UP_MOST);
        else if (now - a->went_up > 2 * AUTO_UP_MOST) a->patience = AUTO_UP;
        a->was_every = every; a->was_after = after; a->other = fmax(0, every - busy); a->proving = 1;
        auto_change(a, a->step + 1, now);
    } else { a->went_up = now; auto_change(a, a->step - 1, now); }
    return 1;
}
