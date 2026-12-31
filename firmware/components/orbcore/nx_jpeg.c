// See nx_jpeg.h.
#include "nx_jpeg.h"
#include <string.h>

typedef struct { uint8_t val[256], look[256], len[256]; int32_t maxc[18]; int valp[17], mincode[17]; uint8_t ok; } huff_t;   // look/len: codes up to 8 bits
typedef struct {
    const uint8_t *p, *e; uint32_t bits; int nb, eof;
    int w, h, nc, ri, y, left; uint8_t id[3], hs[3], vs[3], tq[3], td[3], ta[3], qok[4], sof; int dc[3];
    uint16_t q[4][64]; huff_t hu[2][2]; int16_t blk[64]; uint8_t mcu[3][256];
} jd_t;
_Static_assert(sizeof(jd_t) + 8 <= NX_JPEG_WORK, "work memory");
static const uint8_t ZZ[64] = {0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

static int dht(jd_t *j, const uint8_t *p, int n) {
    while (n >= 17) {
        int c = p[0] >> 4, t = p[0] & 15, tot = 0; if (c > 1 || t > 1) return -1;
        huff_t *h = &j->hu[c][t]; memset(h, 0, sizeof *h); for (int i = 1; i <= 16; i++) tot += p[i]; if (tot > 256 || n < 17 + tot) return -1;
        memcpy(h->val, p + 17, tot); int code = 0, k = 0;
        for (int l = 1; l <= 16; l++) {
            h->valp[l] = k; h->mincode[l] = code; int cnt = p[l]; if (code + cnt > 1 << l) return -1;
            for (int i = 0; i < cnt; i++, k++, code++) if (l <= 8) { int s = code << (8 - l); for (int m = 0; m < 1 << (8 - l); m++) { h->look[s + m] = h->val[k]; h->len[s + m] = (uint8_t)l; } }
            h->maxc[l] = cnt ? code - 1 : -1; code <<= 1;
        }
        h->ok = 1; p += 17 + tot; n -= 17 + tot;
    }
    return n ? -1 : 0;
}
// headers up to the scan data; j->p is left at its first byte
static int parse(jd_t *j, const uint8_t *d, size_t n, int only_size) {
    const uint8_t *p = d, *e = d + n; memset(j, 0, sizeof *j); if (n < 4 || p[0] != 0xFF || p[1] != 0xD8) return -1; p += 2;
    for (;;) {
        while (p < e && *p != 0xFF) p++; while (p < e && *p == 0xFF) p++; if (p >= e) return -1;
        int m = *p++; if (m == 0xD9) return -1; if (m == 1 || (m >= 0xD0 && m <= 0xD7)) continue;
        if (e - p < 2) return -1; int l = p[0] << 8 | p[1]; if (l < 2 || e - p < l) return -1; const uint8_t *s = p + 2; int k = l - 2; p += l;
        if (m == 0xDB) { while (k > 0) { int w = s[0] >> 4, t = s[0] & 15, z = w ? 129 : 65; if (w > 1 || t > 3 || k < z) return -1; for (int i = 0; i < 64; i++) j->q[t][i] = w ? (uint16_t)(s[1 + 2 * i] << 8 | s[2 + 2 * i]) : s[1 + i]; j->qok[t] = 1; s += z; k -= z; } }
        else if (m == 0xC4) { if (dht(j, s, k)) return -1; }
        else if (m == 0xC0) {
            if (k < 6 || s[0] != 8 || j->sof) return -1; j->h = s[1] << 8 | s[2]; j->w = s[3] << 8 | s[4]; j->nc = s[5]; if (!j->w || !j->h || (j->nc != 1 && j->nc != 3) || k < 6 + 3 * j->nc) return -1;
            for (int i = 0; i < j->nc; i++) { j->id[i] = s[6 + 3 * i]; j->hs[i] = s[7 + 3 * i] >> 4; j->vs[i] = s[7 + 3 * i] & 15; j->tq[i] = s[8 + 3 * i]; if (j->tq[i] > 3) return -1; }
            if (j->nc == 1) j->hs[0] = j->vs[0] = 1;
            if (j->hs[0] < 1 || j->hs[0] > 2 || j->vs[0] < 1 || j->vs[0] > 2) return -1; for (int i = 1; i < j->nc; i++) if (j->hs[i] != 1 || j->vs[i] != 1) return -1;
            j->sof = 1; if (only_size) return 0;
        } else if ((m >= 0xC1 && m <= 0xCF) && m != 0xC8 && m != 0xCC) return -2;             // progressive and friends
        else if (m == 0xDD) { if (k < 2) return -1; j->ri = s[0] << 8 | s[1]; }
        else if (m == 0xDA) {
            if (!j->sof || k < 1 + 2 * j->nc || s[0] != j->nc) return -1;
            for (int i = 0; i < j->nc; i++) { if (s[1 + 2 * i] != j->id[i]) return -1; j->td[i] = s[2 + 2 * i] >> 4; j->ta[i] = s[2 + 2 * i] & 15; if (j->td[i] > 1 || j->ta[i] > 1 || !j->hu[0][j->td[i]].ok || !j->hu[1][j->ta[i]].ok || !j->qok[j->tq[i]]) return -1; }
            j->p = p; j->e = e; return 0;
        }
    }
}
int nx_jpeg_size(const uint8_t *d, size_t n, int *w, int *h) {                                // only the frame header: cheap, no work memory
    if (n < 4 || d[0] != 0xFF || d[1] != 0xD8) return -1; size_t i = 2;
    while (i + 4 <= n) {
        if (d[i] != 0xFF) { i++; continue; } int m = d[i + 1]; if (m == 0xFF) { i++; continue; } if (m == 0 || m == 1 || (m >= 0xD0 && m <= 0xD8)) { i += 2; continue; } if (m == 0xD9 || m == 0xDA) return -1;
        size_t l = (size_t)(d[i + 2] << 8 | d[i + 3]); if (l < 2 || i + 2 + l > n) return -1;
        if (m == 0xC0) { if (l < 8) return -1; *h = d[i + 5] << 8 | d[i + 6]; *w = d[i + 7] << 8 | d[i + 8]; return *w && *h ? 0 : -1; }
        if (m >= 0xC1 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) return -2;
        i += 2 + l;
    }
    return -1;
}

static void fill(jd_t *j) {
    while (j->nb <= 24) {
        int b = 0; if (j->p < j->e && !j->eof) { b = *j->p++; if (b == 0xFF) { int c = j->p < j->e ? *j->p : 0xD9; if (c == 0) j->p++; else { j->p--; j->eof = 1; b = 0; } } } else if (++j->eof > 64) { j->eof = 64; }
        j->bits |= (uint32_t)b << (24 - j->nb); j->nb += 8;
    }
}
static inline int take(jd_t *j, int n) { if (!n) return 0; if (j->nb < n) fill(j); int v = (int)(j->bits >> (32 - n)); j->bits <<= n; j->nb -= n; return v; }
static inline int ext(int v, int n) { return n && v < 1 << (n - 1) ? v - (1 << n) + 1 : v; }
static int sym(jd_t *j, const huff_t *h) {
    if (j->nb < 16) fill(j); int k = (int)(j->bits >> 24); if (h->len[k]) { j->bits <<= h->len[k]; j->nb -= h->len[k]; return h->look[k]; }
    for (int l = 9; l <= 16; l++) { int c = (int)(j->bits >> (32 - l)); if (h->maxc[l] >= 0 && c <= h->maxc[l] && c >= h->mincode[l]) { j->bits <<= l; j->nb -= l; return h->val[h->valp[l] + c - h->mincode[l]]; } }
    return -1;
}
// 8-point inverse transform, 12-bit constants
#define F(x) ((int)((x) * 4096 + .5))
#define IDCT(s0, s1, s2, s3, s4, s5, s6, s7) \
    int p2 = s2, p3 = s6, p1 = (p2 + p3) * F(.5411961), t2 = p1 - p3 * F(1.847759065), t3 = p1 + p2 * F(.765366865); p2 = s0; p3 = s4; int t0 = (p2 + p3) * 4096, t1 = (p2 - p3) * 4096, \
    x0 = t0 + t3, x3 = t0 - t3, x1 = t1 + t2, x2 = t1 - t2; t0 = s7; t1 = s5; t2 = s3; t3 = s1; p3 = t0 + t2; int p4 = t1 + t3; p1 = t0 + t3; p2 = t1 + t2; int p5 = (p3 + p4) * F(1.175875602); \
    t0 *= F(.298631336); t1 *= F(2.053119869); t2 *= F(3.072711026); t3 *= F(1.501321110); p1 = p5 - p1 * F(.899976223); p2 = p5 - p2 * F(2.562915447); p3 *= -F(1.961570560); p4 *= -F(.390180644); \
    t3 += p1 + p4; t2 += p2 + p3; t1 += p2 + p4; t0 += p1 + p3;
static inline uint8_t c8(int v) { return (unsigned)v > 255 ? v < 0 ? 0 : 255 : (uint8_t)v; }
static inline int lim(int v) { return v < -16383 ? -16383 : v > 16383 ? 16383 : v; }          // far above any real picture: broken data must not overflow the second pass
static void idct(const int16_t *d, uint8_t *o, int st) {
    int v[64];
    for (int i = 0; i < 8; i++) {
        const int16_t *s = d + i; int *t = v + i;
        if (!(s[8] | s[16] | s[24] | s[32] | s[40] | s[48] | s[56])) { int k = s[0] * 4; for (int m = 0; m < 64; m += 8) t[m] = k; continue; }
        IDCT(s[0], s[8], s[16], s[24], s[32], s[40], s[48], s[56])
        x0 += 512; x1 += 512; x2 += 512; x3 += 512; t[0] = lim((x0 + t3) >> 10); t[56] = lim((x0 - t3) >> 10); t[8] = lim((x1 + t2) >> 10); t[48] = lim((x1 - t2) >> 10); t[16] = lim((x2 + t1) >> 10); t[40] = lim((x2 - t1) >> 10); t[24] = lim((x3 + t0) >> 10); t[32] = lim((x3 - t0) >> 10);
    }
    for (int i = 0; i < 8; i++, o += st) {
        const int *s = v + i * 8; IDCT(s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7]) const int r = 65536 + (128 << 17); x0 += r; x1 += r; x2 += r; x3 += r;
        o[0] = c8((x0 + t3) >> 17); o[7] = c8((x0 - t3) >> 17); o[1] = c8((x1 + t2) >> 17); o[6] = c8((x1 - t2) >> 17); o[2] = c8((x2 + t1) >> 17); o[5] = c8((x2 - t1) >> 17); o[3] = c8((x3 + t0) >> 17); o[4] = c8((x3 - t0) >> 17);
    }
}
static int block(jd_t *j, int c, uint8_t *o) {
    const uint16_t *q = j->q[j->tq[c]]; int16_t *b = j->blk; memset(b, 0, sizeof j->blk);
    int t = sym(j, &j->hu[0][j->td[c]]); if (t < 0 || t > 11) return -1; j->dc[c] += ext(take(j, t), t); if (j->dc[c] < -32768 || j->dc[c] > 32767) return -1;
    int v = j->dc[c] * q[0]; b[0] = (int16_t)(v < -8192 ? -8192 : v > 8191 ? 8191 : v);        // more than any real file holds: broken data must not overflow below
    for (int k = 1; k < 64; ) {
        int s = sym(j, &j->hu[1][j->ta[c]]); if (s < 0) return -1; int r = s >> 4, n = s & 15; if (!n) { if (r < 15) break; k += 16; continue; }
        k += r; if (k > 63 || n > 10) return -1; v = ext(take(j, n), n) * q[k]; b[ZZ[k]] = (int16_t)(v < -8192 ? -8192 : v > 8191 ? 8191 : v); k++;
    }
    idct(b, o, 16); return 0;
}
#define JD(w) ((jd_t *)(((uintptr_t)(w) + 7) & ~(uintptr_t)7))
int nx_jpeg_begin(const uint8_t *d, size_t n, void *work) { jd_t *j = JD(work); int r = parse(j, d, n, 0); j->y = 0; j->left = j->ri; return r; }
int nx_jpeg_band(void *work, void *out, int gray) {
    jd_t *j = JD(work); int mw = 8 * j->hs[0], mh = 8 * j->vs[0], sx = j->hs[0] - 1, sy = j->vs[0] - 1, y = j->y; if (y >= j->h) return 0;
    int ye = y + mh < j->h ? mh : j->h - y;
    for (int x = 0; x < j->w; x += mw) {
        if (j->ri && !j->left--) {                       // restart marker
            j->bits = 0; j->nb = 0; j->eof = 0; j->dc[0] = j->dc[1] = j->dc[2] = 0;
            while (j->e - j->p >= 2 && !(j->p[0] == 0xFF && j->p[1] >= 0xD0 && j->p[1] <= 0xD7)) { if (j->p[0] == 0xFF && j->p[1] == 0xD9) return -1; j->p++; }
            if (j->e - j->p < 2) return -1; j->p += 2; j->left = j->ri - 1;
        }
        for (int c = 0; c < j->nc; c++) for (int v = 0; v < j->vs[c]; v++) for (int h = 0; h < j->hs[c]; h++) if (block(j, c, j->mcu[c] + v * 128 + h * 8)) return -1;
        if (j->eof >= 64) return -1;                     // ran far past the end: cut-off file
        int xe = x + mw < j->w ? mw : j->w - x;
        for (int v = 0; v < ye; v++) {
            const uint8_t *Y = j->mcu[0] + v * 16, *B = j->mcu[1] + (v >> sy) * 16, *R = j->mcu[2] + (v >> sy) * 16; size_t at = (size_t)v * j->w + x;
            if (gray) { memcpy((uint8_t *)out + at, Y, xe); continue; }
            uint16_t *o = (uint16_t *)out + at;
            if (j->nc == 1) { for (int i = 0; i < xe; i++) o[i] = (uint16_t)((Y[i] >> 3) << 11 | (Y[i] >> 2) << 5 | Y[i] >> 3); continue; }
            for (int i = 0; i < xe; i++) {
                static const uint8_t DT[2][2] = {{1, 5}, {7, 3}};                            // 2x2 dither: 16-bit colour without bands
                int t = DT[v & 1][(x + i) & 1], l = Y[i] * 4096, cb = B[i >> sx] - 128, cr = R[i >> sx] - 128;
                int rr = c8(((l + 5743 * cr + 2048) >> 12) + t - 4), gg = c8(((l - 1410 * cb - 2925 * cr + 2048) >> 12) + (t >> 1) - 2), bb = c8(((l + 7258 * cb + 2048) >> 12) + t - 4);
                o[i] = (uint16_t)((rr >> 3) << 11 | (gg >> 2) << 5 | bb >> 3);
            }
        }
    }
    j->y += ye; return ye;
}
int nx_jpeg_decode(const uint8_t *d, size_t n, void *out, size_t cap, int gray, void *work) {
    int r = nx_jpeg_begin(d, n, work); if (r) return r; jd_t *j = JD(work); if ((size_t)j->w * (size_t)j->h > cap) return -3;
    for (int y = 0; (r = nx_jpeg_band(work, (uint8_t *)out + (size_t)y * j->w * (gray ? 1 : 2), gray)) > 0; ) y += r;
    return r;
}
