// "sky" face: what is above you right now (look inspired by @DuaneKing "Starry
// night"): the real sky above the orb right now, star colours from B-V, constellation stick figures, every so often a
// zoom onto one constellation that is up, which then leans so near and far stars separate (real distances). Drawn live
// from flash tables; portable C shared by the firmware and the desktop simulator.
#pragma once
#include <stdint.h>

typedef struct { int16_t x, y, z; uint8_t mag, ci; uint16_t ly; } orb_star_t;   // mag = (V+2)*20, ci = (B-V+.5)*80, ly 0 = unknown
typedef struct { const char *abbr; uint16_t seg0, nseg; float c[3]; float rad; } orb_con_t;
extern const int ORB_SKY_NSTARS, ORB_SKY_NSEGS, ORB_SKY_NCONS;
extern const orb_star_t ORB_SKY_STARS[];
extern const uint16_t ORB_SKY_SEGS[][2];
extern const orb_con_t ORB_SKY_CONS[];

// timing of one cycle (s): full sky, zoom in, hold + lean, zoom out (reference video: ~2.5 s zooms, ~15 s hold)
#define ORB_SKY_FULL_S 40.0
#define ORB_SKY_SWAY_DEG 1.5f       // full-view float: chart sway amplitude (deg, 17 s period)
#define ORB_SKY_DRIFT .022f         // parallax drift (fraction of the scale, ~3 px for a star twice as near as the pivot)
#define ORB_SKY_TWINKLE .22f        // star flicker depth (faint stars; bright ones 40% of it)
#define ORB_SKY_ZOOM_S 3.0
#define ORB_SKY_HOLD_S 15.0
// full view: zenith at the centre, this many degrees of sky across the disc (measured on the reference: its Great Square
// is 1.33x the size a horizon-to-horizon chart gives, so the rim sits ~16 deg above the horizon)
#define ORB_SKY_FULL_ZENITH_DEG 148.f
#define ORB_SKY_CYCLE_S (ORB_SKY_FULL_S + 2 * ORB_SKY_ZOOM_S + ORB_SKY_HOLD_S)

int  orb_sky_init(void);                                    // allocates the per-frame lists (PSRAM on the orb). 0 = ok
// once per frame, before any rows: epoch = unix seconds (the orb's synced clock), lat/lon of the house (deg, east +)
void orb_sky_prepare(double epoch, double lat_deg, double lon_deg, float vis_r);
void orb_sky_row(int y, float *L, int *xa, int *xb);        // adds light into one panel row; widens [*xa,*xb] to what it touched
const char *orb_sky_target(void);
int orb_sky_animating(void);
int orb_sky_phase(void);                                    // after prepare: 0 full view, 1 zooming, 2 zoomed hold                                // after prepare: 1 while zooming/holding, 0 in the still full view
const char *orb_sky_marker(void);
void orb_sky_force_target(const char *abbr);
// Whole-chart roll (deg, + = counter-clockwise; 0 = north up). Default 40 matches the reference picture.
// Feed cfg "sky_roll" changes it.
#define ORB_SKY_ROLL_DEFAULT 40.f
extern float ORB_SKY_ROLL_DEG;                // sim/proof only: pin the zoom target (NULL = normal pick)                          // planet under the teal ring ("-" = none up)                           // constellation of the current/next zoom (for logs + the sim)
void orb_sky_planet(int k, double epoch, float *v);        // 0 Venus, 1 Jupiter, 2 Mars, 3 Saturn, 4 Mercury -> direction among the stars (equatorial)
