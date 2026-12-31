#include "orb_taps.h"
#include <math.h>
#include <string.h>

#define RAD2DEG 57.2957795f
#ifdef ORB_TAPS_DEBUG
#include <stdio.h>
#define DBG(...) printf(__VA_ARGS__)
#else
#define DBG(...)
#endif
#define ORB_TAP_SWING_MAX 25.f   // a swing this big is the orb being picked up or knocked over, not a tap (real taps: 3.8-5.7 deg)
#define RING 70                                        // a tap's own ringing, left out of the tilt windows

void orb_taps_init(orb_taps_t *t) {
    memset(t, 0, sizeof(*t));
    t->hp_thresh_g = .12f; t->veto_deg = .3f; t->gap_ms = 350; t->refract_ms = 60; t->max_len_ms = 40; t->check_ms = 150;
    t->last_burst_end = -100000;
}

static float tilt_deg(const float *g, const float *g0) {
    float d = g[0] * g0[0] + g[1] * g0[1] + g[2] * g0[2];
    float n = sqrtf((g[0] * g[0] + g[1] * g[1] + g[2] * g[2]) * (g0[0] * g0[0] + g0[1] * g0[1] + g0[2] * g0[2])) + 1e-9f;
    float c = d / n; if (c > 1.f) c = 1.f; if (c < -1.f) c = -1.f;
    return acosf(c) * RAD2DEG;
}

static float hist_at(const orb_taps_t *t, int64_t ms) { return t->tilt_hist[ms & (ORB_TAP_HIST - 1)]; }
int orb_taps_busy(const orb_taps_t *t) { return t->in_burst || t->npend || t->count || t->t_ms - t->last_burst_end < RING; }
float orb_taps_tilt(const orb_taps_t *t) { return t->t_ms ? t->tilt_hist[(t->t_ms - 1) & (ORB_TAP_HIST - 1)] : 0.f; }

static int in_ring(const orb_taps_t *t, int64_t ms) {
    for (int i = 0; i < t->npend; i++) if (ms >= t->pend[i].start - 5 && ms < t->pend[i].start + RING) return 1;
    for (int i = 0; i < t->count; i++) if (ms >= t->acc[i].start - 5 && ms < t->acc[i].start + RING) return 1;
    if (t->in_burst && ms >= t->burst_start - 5) return 1;   // a tap still ringing right now
    return 0;
}

static int judge(orb_taps_t *t, orb_burst_t b) {
    float mn = 1e9f, mx = -1e9f, mean = 0; int nb = 0;
    for (int64_t ms = b.start - 10; ms >= b.start - 300 && ms >= 0 && ms > t->t_ms - ORB_TAP_HIST + 1; ms--) {
        if (in_ring(t, ms)) continue;
        float v = hist_at(t, ms); if (v < mn) mn = v; if (v > mx) mx = v; mean += v; nb++;
    }
    mean = nb ? mean / nb : 0;
    if (t->count) mean = t->gest_mean;                 // later taps of a gesture keep the first tap's reference
    float pre_dev = nb ? mx - mn : 0, swing = 0, off = 1e9f; int np = 0;
    for (int64_t ms = b.start + RING; ms < t->t_ms; ms++) {
        if (in_ring(t, ms)) continue;
        float v = fabsf(hist_at(t, ms) - mean); if (v > swing) swing = v;
        if (ms >= t->t_ms - 60) { np++; if (v < off) off = v; }
    }
    // where it settles: the tilt is a magnitude (never negative), so rocking shows as dips to ~0 at each swing through rest;
    // the smallest value over the last 60 ms (half a rock period down to 8 Hz) is ~0 for a rocking tap, the lean for a hand
    if (!np) off = 0;
    DBG("   judge start=%lld pre=%.3f off=%.3f swing=%.3f count=%d\n", (long long)b.start, pre_dev, off, swing, t->count);
    if (off > t->mx_dev) t->mx_dev = off;
    if (swing > ORB_TAP_SWING_MAX || off > ORB_TAP_SWING_MAX) { t->rj_veto++; return 0; }   // pre_dev / off kept for the diag only
    (void)pre_dev;
    if (!t->count) t->gest_mean = mean;
    return 1;
}

int orb_taps_feed(orb_taps_t *t, float ax, float ay, float az) {
    float in[3] = {ax, ay, az};
    // 1st-order high-pass at ~100 Hz + a peak envelope (tau ~ 4.5 ms): a ringing tap is one burst, not one per half cycle
    const float a = .614f, lpa = .222f;               // 4 x one-pole at ~40 Hz: 150-400 Hz ringing < 0.2 %, 14 Hz rocking 79 %
    float hp2 = 0;
    for (int i = 0; i < 3; i++) {
        t->hp_out[i] = a * (t->hp_out[i] + in[i] - t->hp_prev_in[i]); t->hp_prev_in[i] = in[i];
        hp2 += t->hp_out[i] * t->hp_out[i];
        float v = in[i];
        for (int s = 0; s < 4; s++) { t->lp[s][i] += lpa * (v - t->lp[s][i]); v = t->lp[s][i]; }
    }
    float hpm = sqrtf(hp2), hp;
    t->env = hpm > t->env * .8f ? hpm : t->env * .8f; hp = t->env;
    float *g = t->lp[3];
    if (!t->have_g0 && t->t_ms > 200) { memcpy(t->g0, g, sizeof t->g0); t->have_g0 = 1; }
    if (t->have_g0) for (int i = 0; i < 3; i++) t->g0[i] += .0005f * (g[i] - t->g0[i]);   // ~2 s re-reference
    t->tilt_hist[t->t_ms & (ORB_TAP_HIST - 1)] = t->have_g0 ? tilt_deg(g, t->g0) : 0.f;
    int fired = 0;
    if (t->have_g0) {
        if (!t->in_burst && hp > t->hp_thresh_g && t->t_ms - t->last_burst_end > t->refract_ms) { t->in_burst = 1; t->burst_start = t->t_ms; t->peak = hp; }
        if (t->in_burst) {
            if (hp > t->peak) t->peak = hp;
            int over = hp < t->hp_thresh_g * .35f, rumble = t->t_ms - t->burst_start > 120;
            if (over || rumble) {
                t->in_burst = 0; t->last_burst_end = t->t_ms;
                DBG("   burst %lld len %lld over %d peak %.2f\n", (long long)t->burst_start, (long long)(t->t_ms - t->burst_start), over, t->peak);
                { float ln = (float)(t->t_ms - t->burst_start); if (ln > t->mx_len) t->mx_len = ln; if (!over) t->rj_rumble++; else if (ln > t->max_len_ms) t->rj_long++; }
                if (over && t->t_ms - t->burst_start <= t->max_len_ms && t->npend < 4) t->pend[t->npend++] = (orb_burst_t){t->burst_start, t->t_ms};
                else { t->count = 0; t->npend = 0; }   // a long rumble is a bump: drops the whole gesture
            }
        }
        while (t->npend && t->t_ms - t->pend[0].end >= t->check_ms) {
            orb_burst_t b = t->pend[0];
            memmove(t->pend, t->pend + 1, sizeof(orb_burst_t) * (t->npend - 1)); t->npend--;
            if (judge(t, b)) { if (t->count < 4) t->acc[t->count++] = b; }
            else { t->count = 0; t->npend = 0; }       // a bump: drop it and anything collected with it
        }
        if (t->count && !t->npend && !t->in_burst && t->t_ms - t->last_burst_end > t->gap_ms) { fired = t->count; t->count = 0; }
    }
    t->t_ms++;
    return fired;
}
