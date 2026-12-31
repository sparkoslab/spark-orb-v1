// What is playing, as a picture: the album cover as the label of a turning record, and a movie's poster or logo
// inside a ring of marquee bulbs. 240 x 240 covers, drawn pixel for pixel in the middle of the dome; all words inside r 156.
#pragma once
#include <stdint.h>
#include "nx_gfx.h"
#define MA_W 240
typedef struct {
    const uint16_t *px; int w; uint32_t ver;               // RGB565, w x w (240; the older 200 also fits). NULL = still on its way. ver changes with the picture
    uint32_t accent;                                       // 0xRRGGBB, picked from the cover by the house; colors every light around it
    const char *title, *sub;                               // song / artist and year; movie / year
    float frac;                                            // how far through, 0..1; below 0 = not known
    int playing; float vol, vol_a;                         // volume 0..1 and how visible its arc is, 0..1
    double now; float a;
} ma_view_t;
int ma_album(nx_rec_t *r, const ma_view_t *v);             // ms until the next frame
int ma_marquee(nx_rec_t *r, const ma_view_t *v);
uint32_t ma_accent(const uint16_t *px, int w);             // the same pick, made here, for a cover that came without one
