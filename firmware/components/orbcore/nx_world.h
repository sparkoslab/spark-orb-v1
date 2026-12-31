// The World face (dash floating in the turning globe), fast path. Same dots, same dash, same look as
// orb_globe.c + orb_ui.c's world mode; only the arithmetic differs: one 32-bit word per pixel (three 10-bit lanes, 200 =
// full light), one multiply for all three colours, and the result written straight in the panel's byte order and rotation.
#pragma once
#include <stdint.h>
#include "orb_ui.h"
#include "nx_gfx.h"
int  nx_world_init(void);                                   // 0 = ok (tables in PSRAM on the orb)
void nx_world_prepare(const orb_ui_t *ui, double now, int dash);      // once per frame, before any rows. dash: -1 = clock, weather and the changing lines, 1 = clock and weather, 0 = only the globe, at full light, 2 = only the globe, its near dots soft in the middle as always behind the text
void nx_world_fill(int y, uint32_t *L, int x0, int x1);     // one row as 0xRRGGBB, for a picture with something over it (nx_field)
int  nx_world_bands(nx_area_t *out);                        // the windows that cover the disc, 16 rows each
void nx_world_draw(const nx_rec_t *over, const nx_area_t *A, int ya, int yb, uint16_t *buf, int rot);      // over: text recorded with nx_halo / nx_text, or 0
extern long NX_WORLD_PX, NX_WORLD_ROWS, NX_WORLD_LIT;       // counters, filled only when built with -DNX_COUNT (the cost estimate)
