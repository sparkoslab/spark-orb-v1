// Taps on the glass from the QMI8658 accelerometer at 1 kHz (firmware plan 1.5). A tap through glass -> pad -> cover
// glass -> PCB is a short > 100 Hz transient with no lasting tilt; a nightstand bump or a hand on the orb moves the
// low-frequency tilt (4-pole low-pass at ~40 Hz a pole, so a tap's 150-400 Hz ringing cannot leak into it).
// Each transient is judged CHECK_MS after it: the tilt must have been steady for up to 300 ms before it and must sit
// where it was before afterwards, with every tap's own 70 ms of ringing (incl. the filter's delay) left out of both windows. Taps less than
// GAP_MS apart form one gesture; the gesture (1, 2 or 3) fires GAP_MS after its last tap. Software, not the chip's
// tap engine, so every threshold is visible and testable.
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define ORB_TAP_FS 1000
#define ORB_TAP_HIST 1024
typedef struct { int64_t start, end; } orb_burst_t;
typedef struct {
    float hp_thresh_g, veto_deg;
    int gap_ms, refract_ms, max_len_ms, check_ms;
    float hp_prev_in[3], hp_out[3], lp[4][3], env, peak;
    float tilt_hist[ORB_TAP_HIST];
    float g0[3]; int have_g0;
    int64_t t_ms, burst_start, last_burst_end; int in_burst;
    orb_burst_t pend[4]; int npend;          // transients waiting for their check, oldest first
    orb_burst_t acc[4]; int count;           // accepted taps of the current gesture (up to 4, 4 = sleep dim)
    float gest_mean;
    int rj_long, rj_rumble, rj_veto; float mx_len, mx_dev;   // diag: bursts dropped as too long / rumble / tilt veto, largest len (ms) and tilt dev (deg)
} orb_taps_t;

void orb_taps_init(orb_taps_t *t);
// one sample in g. returns 0, or 1/2/3/4 when a finished gesture fires on this sample (more than 4 taps count as 4).
int orb_taps_feed(orb_taps_t *t, float ax, float ay, float az);
// low-passed tilt (deg) of the latest sample against the ~2 s reference; taps' ringing is filtered out of it
float orb_taps_tilt(const orb_taps_t *t);
// 1 while a transient is ringing, waiting for its check, or part of an unfinished gesture (tilt there is not motion)
int orb_taps_busy(const orb_taps_t *t);

// What a finished gesture does to sleep dim.
// Awake: 1 tap (or 4) = sleep dim on. Dim: any gesture only wakes (2 still stops talking / snoozes). Tap 1's old pause is
// dropped (only false taps ever used it). Returns the n sent to the feed: 4 = went dim, 0 = woke, else the count;
// never 1, because today's feed pauses the room's media on n 1.
static inline int orb_tap_sleep_step(int g, bool busy, bool *sleep, bool *woke) {   // busy = talking/listening or the alarm ringing
    *woke = false;
    if (*sleep) { *sleep = false; *woke = true; return g == 2 && busy ? 2 : 0; }
    if (g == 2 && busy) return 2;
    if (g == 3) return 3;
    *sleep = true; return 4;
}
