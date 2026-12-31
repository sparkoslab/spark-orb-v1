// "globe" face (reference: @DuaneKing "Hello, world"): land as round dots on a regular grid, oceans black,
// the near side mint-white, the far side seen through the glass mirrored in dimmer blue, ~35 s a turn, north up with a
// slight forward tilt, turning the same way as the reference (eastern lands come in from the right). Portable C.
#pragma once
#include <stdint.h>

extern const int ORB_GLOBE_NDOTS;
extern const float ORB_GLOBE_PITCH_DEG;
extern const int16_t ORB_GLOBE_DOTS[][3];

#define ORB_GLOBE_TURN_S 35.0      // reference: Africa centred at ~1.5 s and again at ~36 s (frames 0-35 s, BUILD.md)
#define ORB_GLOBE_TILT_DEG 16.f    // north pole toward the viewer

int  orb_globe_init(void);
extern int ORB_GLOBE_WORLD, ORB_WORLD_X;   // ORB_WORLD_X: test switches (cfg wx): 1 no glow, 2 plain front, 4 undimmed back                           // world face: back half x BACK_A, front dots over the core x FRONT_CORE_A (and that see-through)
extern float ORB_GLOBE_BACK_A, ORB_GLOBE_FRONT_CORE_A;
void orb_globe_row_side(int y, float *L, int s0, int s1, int *XA, int *XB);
void orb_globe_prepare(double t, float vis_r);    // t = seconds (any clock)
void orb_globe_row(int y, float *L, int *xa, int *xb);
void orb_globe_row_q(int y, uint16_t *Lq, int *xa, int *xb);   // integer (Q12) twin of orb_globe_row
void orb_globe_row_p(int y, uint32_t *Lp, int *xa, int *xb);   // packed: one word per pixel (R11 G11 B10, Q8)     // widens [*xa,*xb] to the pixels it touched
