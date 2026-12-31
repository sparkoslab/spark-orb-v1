// Orb OS drawing engine. A face is recorded as a short list of shapes; each shape stamps a hash on the 32x16
// tiles it touches. Tiles whose hash did not change hold the same picture and are neither drawn nor sent. The rest are drawn
// row by row, straight into the DMA buffer in the panel's own byte order and orientation (no pack pass, no rotate pass).
// The "record, hash the tiles, redraw the difference" idea is from github.com/TimeLincoln/desk-knob (MIT); this is new code.
// Portable C: the firmware and the desktop simulator build the same file.
#pragma once
#include <stdint.h>
#include "nx_fonts.h"

#define NX_W 466
#define NX_TW 32
#define NX_TH 16                  // = the display's 16-row DMA band
#define NX_COLS 15
#define NX_ROWS 30
#define NX_OPS 200
#define NX_ARENA 3072
#define NX_VIS_R 233.f            // the whole panel: what may have to be redrawn (the space faces fill it)
#define NX_PAGE_R 207.f           // every other page is cut off here (ORB_VIS_R), as before
#define NX_AREAS (NX_ROWS * 8)
#define NX_SMOKE 160              // black at this opacity (5/8) is the quick one: two shifts a pixel, for a big pane of dark glass over a moving picture

typedef struct { int16_t x0, y0, x1, y1; } nx_area_t;     // [x0,x1) x [y0,y1); x0 and width even, at most NX_TH rows
typedef void (*nx_fill_t)(int y, uint32_t *L, int x0, int x1);
typedef struct {
    uint8_t kind, mode; uint16_t a;                       // a: opacity 0..256
    int16_t x0, y0, x1, y1;                               // pixels it can touch, [x0,x1) x [y0,y1)
    uint32_t col;                                         // 0xRRGGBB
    float p[10];
    const void *ptr; const char *s; int32_t n; nx_fill_t fill;
} nx_op_t;
typedef struct {
    int nops, used, over;                                 // over: more than fits (the sim fails on it)
    float vis;                                            // this picture is cut off at this radius: NX_PAGE_R, or NX_VIS_R for a space face
    float text_r;                                         // furthest corner of any text from the centre (sim check)
    uint32_t tile[NX_ROWS * NX_COLS];
    nx_op_t op[NX_OPS];
    char arena[NX_ARENA];
} nx_rec_t;

void nx_init(void);
void nx_begin(nx_rec_t *r);
// angles: degrees clockwise from 12 o'clock. a: 0..1
void nx_disc(nx_rec_t *r, float cx, float cy, float rad, uint32_t col, float a);
void nx_glow(nx_rec_t *r, float cx, float cy, float rad, uint32_t col, float a);               // soft light, gone at rad
void nx_ring(nx_rec_t *r, float cx, float cy, float R, float half, float start, float sweep, uint32_t col, float a);   // round ends
void nx_wedge(nx_rec_t *r, float cx, float cy, float R, float half, float start, float sweep, float gap, uint32_t col, float a);   // flat ends, gap px trimmed off each
void nx_rim(nx_rec_t *r, float cx, float cy, float R, float w, float toward, uint32_t col, float a);   // light on the inside edge of a sphere, strongest toward that angle
void nx_pill(nx_rec_t *r, float x, float y, float w, float h, float rad, uint32_t col, float a);
void nx_spike(nx_rec_t *r, float cx, float cy, float deg, float len, float half, uint32_t col, float a);               // tapered ray from the centre
void nx_image(nx_rec_t *r, const uint16_t *px, int iw, uint32_t version, float cx, float cy, float rad, float a);       // round-masked RGB565
int  nx_text_w(const nx_font_t *f, const char *s);
enum { NX_LEFT = 0, NX_CENTER, NX_RIGHT };
int  nx_text(nx_rec_t *r, const nx_font_t *f, const char *s, float x, float base, int align, uint32_t col, float a);    // returns the width
int  nx_fit(char *b, int cap, const nx_font_t *f, const char *s, int maxw);                                             // s, or as much of it as fits, with an ellipsis -> b; returns the width
// the dark halo of a line of text, hugging its letters: h = the halo font that belongs to f (nx_float.h). Record it before the text itself
void nx_halo(nx_rec_t *r, const nx_font_t *f, const nx_font_t *h, const char *s, float x, float base, int align);
int  nx_text_fit(nx_rec_t *r, const nx_font_t *f, const char *s, float x, float base, int align, int maxw, uint32_t col, float a);   // cut with an ellipsis

// sphere: a full picture drawn a row at a time (planets, plasma, record grooves). Everything recorded after it lies on
// top of it. fill() writes 0x00RRGGBB for x in [x0,x1) and must give the same pixel whatever span is asked for. stamp: change
// it and the area is drawn again. rin..rout: the ring of the panel it touches (rin 0 = a disc).
void nx_field(nx_rec_t *r, nx_fill_t fill, uint32_t stamp, float cx, float cy, float rin, float rout, float a);
void nx_art(nx_rec_t *r, const uint16_t *px, int w, uint32_t version, float cx, float cy, float rad, float feather, float a);   // RGB565, pixel for pixel, round; the edge fades over `feather` px
// text on a circle, R = the baseline. mid: degrees clockwise from 12. The lower half reads left to right with its tops toward the centre
int  nx_arc_text(nx_rec_t *r, const nx_font_t *f, const char *s, float cx, float cy, float R, float mid, int bottom, int maxw, uint32_t col, float a);

int  nx_changed(const nx_rec_t *r, const uint32_t *before, nx_area_t *out, int max);            // areas to redraw, inside the dome only
// for a picture drawn elsewhere (the World map): which part of row y has recorded text on it (0 = none), and that text drawn over 0x00RRGGBB pixels
int  nx_over_span(const nx_rec_t *r, int y, int *a, int *b);
void nx_over(const nx_rec_t *r, int y, uint32_t *L, int a, int b);
// draws rows [ya,yb) of area A into buf (A's own w x h, packed). rot: the whole panel is mounted turned by 180 degrees
void nx_draw(const nx_rec_t *r, const nx_area_t *A, int ya, int yb, uint16_t *buf, int rot);
