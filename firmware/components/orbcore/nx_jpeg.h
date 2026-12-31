// Small baseline JPEG decoder for album covers, movie art and the Earth picture. Whole-number maths, no
// allocation (the caller gives the work memory), and safe on broken data: every read is bounds-checked, a bad file returns < 0.
// Baseline (SOF0), 8 bit, 1 or 3 components, sampling 1x1 / 2x1 / 1x2 / 2x2, restart markers. Progressive files are refused.
#pragma once
#include <stdint.h>
#include <stddef.h>
#define NX_JPEG_WORK 12288
int nx_jpeg_size(const uint8_t *d, size_t n, int *w, int *h);                                   // 0 = a file this decoder takes
// out: w*h RGB565 (native order), or w*h bytes of brightness when gray. cap = pixels the buffer holds. 0 = ok
// the same a strip at a time (8 or 16 rows), for pictures too big to stop for: begin once, then band until it returns 0.
// out gets that strip only, w pixels a row. returns the rows written, 0 = finished, < 0 = bad file
int nx_jpeg_begin(const uint8_t *d, size_t n, void *work);
int nx_jpeg_band(void *work, void *out, int gray);
int nx_jpeg_decode(const uint8_t *d, size_t n, void *out, size_t cap, int gray, void *work);
