// Eight pictures that fill the whole 466 px dome, edge to edge, dead center. Everything they
// need is worked out ONCE after a start and stays in PSRAM, all eight at the same time, so any face is up on the very next frame.
// Drawn as one nx_field, so clock, toasts and rings lie on top as on every page. Pure picture: the clock and the house are orb_os.c's overlay.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "nx_gfx.h"
enum { SPH_BLACKHOLE = 0, SPH_PLASMA, SPH_SUN, SPH_MOON, SPH_ZODIAC, SPH_EYE, SPH_NEBULA, SPH_EARTH, SPH_N };
extern const char *const SPH_NAME[SPH_N]; extern const char *const SPH_KEY[SPH_N];      // shown; the feed's face name
typedef struct { double now; float a; int names; } sph_view_t;    // a: 0..1 fade. names: 1 = the night sky may name its planets and signs
int  sphere_init(size_t earth_spare);                      // takes the work memory (PSRAM on the orb), once. earth_spare: bytes that may go to a faster copy of the Earth map. 0 = ok
int  sphere_build(nx_rec_t *r, int face, const sph_view_t *v);      // records the face; ms until the next frame. -1 = not ready yet (only in the first seconds after a start)
int  sphere_ready(int face);                               // 1 = its tables are in place
extern void (*sphere_rest)(void);                          // called now and then while tables are built, so nothing else on that core starves; NULL = no need
extern void (*sphere_wake)(void);                          // set = the firmware's side task builds; NULL = built on the spot (simulator)
int  sphere_work(double now);                              // the side task: builds ONE thing (the face being asked for first), or renews the moon's shadow. 1 = did something, call again
size_t sphere_used(void);                                  // bytes of work memory all faces take together
#define SPH_ARENA (2960u * 1024u)                          // measured by the simulator (it fails when it is too small), rounded up to 16 KB
#define SPH_EARTH_BYTES (1024u * 512u)
// the sky's own numbers, checked by the simulator
double sph_moon_age(double epoch, double *lit);            // elongation 0..360 (0 new, 180 full), lit part 0..1
const char *sph_moon_name(double elong);
int  sph_sun_sign(double epoch);                           // 0 Aries .. 11 Pisces
void sph_sun_point(double epoch, double *lat, double *lon);   // where on Earth the sun stands overhead, degrees
extern double SPH_LAT, SPH_LON;                            // the house (degrees, east +), for the sky
extern const char *const SPH_SIGN[12];
