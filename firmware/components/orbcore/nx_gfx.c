// See nx_gfx.h.
#include "nx_gfx.h"
#include <math.h>
#include <string.h>

enum { K_DISC = 1, K_GLOW, K_RING, K_WEDGE, K_RIM, K_PILL, K_SPIKE, K_IMAGE, K_TEXT, K_FIELD, K_ART, K_ARC, K_HALO };
#define PC 233.f
static inline float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static uint8_t FALL[65], DEPTH[256], LIGHT[65];           // (1 - t)^2 falloff, 0..255; the same for rims with a soft first pixel; light direction^4, gone just past the side
#define LIGHT0 29                                                     // first lit entry of LIGHT
void nx_init(void) {
    for (int i = 0; i < 65; i++) { float t = 1.f - i / 64.f, f = i / 64.f; FALL[i] = (uint8_t)(t * t * 255.f + .5f); f = (f * f * f * f - .04f) / .96f; LIGHT[i] = i < LIGHT0 ? 0 : (uint8_t)(f * 255.f + .5f); }
    for (int i = 0; i < 256; i++) { float t = 1.f - i / 256.f; DEPTH[i] = (uint8_t)(t * t * (i < 5 ? (i + .5f) / 5.f : 1.f) * 255.f + .5f); }
}

// ---------------- recording ----------------
static uint32_t hash_words(uint32_t h, const void *d, int n) {
    const uint8_t *p = d;
    for (; n >= 4; n -= 4, p += 4) { uint32_t v; memcpy(&v, p, 4); h = (h ^ v) * 0x9E3779B1u; h ^= h >> 15; }
    for (; n > 0; n--) h = (h ^ *p++) * 0x01000193u;
    return h;
}
void nx_begin(nx_rec_t *r) { r->nops = r->used = r->over = 0; r->text_r = 0; r->vis = NX_PAGE_R; for (int i = 0; i < NX_ROWS * NX_COLS; i++) r->tile[i] = 1; }
static inline void mark(nx_rec_t *r, int tx, int ty, uint32_t h) { uint32_t *t = &r->tile[ty * NX_COLS + tx]; *t = ((*t << 5 | *t >> 27) ^ h) * 0x9E3779B1u; if (!*t) *t = 1; }

// each kind of shape in its own function. Folded into nx_draw they shared 16 registers and half of every pixel's time went into reloading pointers
#define ROW static __attribute__((noinline))
#define KEEP(m) __asm__("" : "+r"(m));                      // stays in a register instead of being fetched again for every pixel
static nx_op_t *put(nx_rec_t *r, int kind, float x0, float y0, float x1, float y1, uint32_t col, float a) {
    int ia = (int)(clampf(a, 0, 1) * 256.f + .5f);
    int X0 = imax(0, (int)floorf(x0)), Y0 = imax(0, (int)floorf(y0)), X1 = imin(NX_W, (int)ceilf(x1)), Y1 = imin(NX_W, (int)ceilf(y1));
    if (!ia || X0 >= X1 || Y0 >= Y1) return 0;
    if (r->nops >= NX_OPS) { r->over = 1; return 0; }
    nx_op_t *o = &r->op[r->nops++]; memset(o, 0, sizeof *o);
    o->kind = (uint8_t)kind; o->a = (uint16_t)ia; o->col = col; o->x0 = X0; o->y0 = Y0; o->x1 = X1; o->y1 = Y1;
    return o;
}
static uint32_t op_hash(const nx_op_t *o) {
    uint32_t h = 2166136261u;
    uint32_t k[3] = {(uint32_t)o->kind | (uint32_t)o->mode << 8 | (uint32_t)o->a << 16, o->col, (uint32_t)o->n};
    h = hash_words(h, k, sizeof k); h = hash_words(h, o->p, sizeof o->p); h = hash_words(h, &o->ptr, sizeof o->ptr); h = hash_words(h, &o->fill, sizeof o->fill);
    if (o->s) h = hash_words(h, o->s, (int)strlen(o->s) + 1);
    return h;
}
static void mark_box(nx_rec_t *r, const nx_op_t *o) {
    uint32_t h = op_hash(o);
    for (int ty = o->y0 / NX_TH; ty <= (o->y1 - 1) / NX_TH; ty++) for (int tx = o->x0 / NX_TW; tx <= (o->x1 - 1) / NX_TW; tx++) mark(r, tx, ty, h);
}
// nearest and furthest distance^2 of a tile (1 px margin) from a point
static void tile_dist(int tx, int ty, float cx, float cy, float *near2, float *far2) {
    float l = tx * NX_TW - 1 - cx, t = ty * NX_TH - 1 - cy, R = l + NX_TW + 2, b = t + NX_TH + 2;
    float nx = l > 0 ? l : R < 0 ? R : 0, ny = t > 0 ? t : b < 0 ? b : 0;
    float fx = fmaxf(fabsf(l), fabsf(R)), fy = fmaxf(fabsf(t), fabsf(b));
    *near2 = nx * nx + ny * ny; *far2 = fx * fx + fy * fy;
}
static void mark_annulus(nx_rec_t *r, const nx_op_t *o, float cx, float cy, float in, float out) {
    uint32_t h = op_hash(o); float n2, f2;
    for (int ty = o->y0 / NX_TH; ty <= (o->y1 - 1) / NX_TH; ty++) for (int tx = o->x0 / NX_TW; tx <= (o->x1 - 1) / NX_TW; tx++) {
        tile_dist(tx, ty, cx, cy, &n2, &f2);
        if (n2 > out * out || (in > 0 && f2 < in * in)) continue;
        mark(r, tx, ty, h);
    }
}
static float turn_deg(float x, float y) {                 // clockwise from 12 o'clock, 0..360, to 0.1 deg: only decides which tiles count
    float ax = fabsf(x), ay = fabsf(y), mx = fmaxf(ax, ay), mn = fminf(ax, ay); if (mx == 0) return 0;
    float a = mn / mx, s = a * a, v = ((-.0464964749f * s + .15931422f) * s - .327622764f) * s * a + a;
    if (ax > ay) v = 1.57079637f - v;                     // angle from the vertical axis
    if (y > 0) v = 3.14159274f - v;
    if (x < 0) v = 6.2831853f - v;
    return v * 57.29578f;
}
// a ring part: a tile wholly inside the drawn part does not depend on where the part ends, so a growing ring redraws its tip only
static void mark_arc(nx_rec_t *r, const nx_op_t *o, float cx, float cy, float R, float half, float start, float sweep) {
    float out = R + half + 2, in = R - half - 2, margin = (half + 4) / fmaxf(R, 1) * 57.29578f + .5f, n2, f2;
    uint32_t ends = op_hash(o); nx_op_t w = *o; w.p[4] = w.p[5] = w.p[6] = w.p[7] = w.p[8] = w.p[9] = 0; w.mode = 0; uint32_t whole = op_hash(&w);
    for (int ty = o->y0 / NX_TH; ty <= (o->y1 - 1) / NX_TH; ty++) for (int tx = o->x0 / NX_TW; tx <= (o->x1 - 1) / NX_TW; tx++) {
        tile_dist(tx, ty, cx, cy, &n2, &f2);
        if (n2 > out * out || (in > 0 && f2 < in * in)) continue;
        uint32_t h = ends;
        if (sweep >= 360.f) h = whole;
        else if (n2 > 0) {
            float l = tx * NX_TW - 1 - cx, t = ty * NX_TH - 1 - cy, lo = 1e9f, hi = -1e9f;
            for (int i = 0; i < 4; i++) { float d = turn_deg(l + (i & 1 ? NX_TW + 2 : 0), t + (i & 2 ? NX_TH + 2 : 0)) - start; while (d < 0) d += 360.f; while (d >= 360.f) d -= 360.f; lo = fminf(lo, d); hi = fmaxf(hi, d); }
            if (hi - lo < 180.f) {
                if (lo > margin && hi < sweep - margin) h = whole;
                else if (lo > sweep + margin && hi < 360.f - margin) continue;     // in the gap
            }
        }
        mark(r, tx, ty, h);
    }
}

void nx_disc(nx_rec_t *r, float cx, float cy, float rad, uint32_t col, float a) {
    nx_op_t *o = put(r, K_DISC, cx - rad - 1, cy - rad - 1, cx + rad + 1, cy + rad + 1, col, a); if (!o) return;
    o->p[0] = cx; o->p[1] = cy; o->p[2] = rad; mark_annulus(r, o, cx, cy, 0, rad + 1);
}
void nx_glow(nx_rec_t *r, float cx, float cy, float rad, uint32_t col, float a) {
    nx_op_t *o = put(r, K_GLOW, cx - rad, cy - rad, cx + rad, cy + rad, col, a); if (!o) return;
    o->p[0] = cx; o->p[1] = cy; o->p[2] = rad; mark_annulus(r, o, cx, cy, 0, rad + 1);
}
static void arc_box(float cx, float cy, float R, float half, float start, float sweep, float *b) {
    float e = half + 2.5f; b[0] = b[1] = 1e9f; b[2] = b[3] = -1e9f; if (sweep >= 300.f) { b[0] = cx - R - e; b[1] = cy - R - e; b[2] = cx + R + e; b[3] = cy + R + e; return; }
    int n = (int)(sweep / 10.f) + 2;
    for (int i = 0; i < n; i++) { float a = (start + sweep * i / (n - 1)) * .0174532925f, x = cx + sinf(a) * R, y = cy - cosf(a) * R; b[0] = fminf(b[0], x - e); b[1] = fminf(b[1], y - e); b[2] = fmaxf(b[2], x + e); b[3] = fmaxf(b[3], y + e); }
}
static void dirs(nx_op_t *o, float start, float sweep) {
    const float k = 3.14159265f / 180.f;
    o->p[4] = sinf(start * k); o->p[5] = -cosf(start * k); o->p[6] = sinf((start + sweep) * k); o->p[7] = -cosf((start + sweep) * k);
    o->mode = sweep >= 360.f ? 0 : sweep <= 180.f ? 1 : 2;
}
void nx_ring(nx_rec_t *r, float cx, float cy, float R, float half, float start, float sweep, uint32_t col, float a) {
    if (sweep <= 0.f) return; if (sweep > 360.f) sweep = 360.f;
    float b[4]; arc_box(cx, cy, R, half, start, sweep, b); nx_op_t *o = put(r, K_RING, b[0], b[1], b[2], b[3], col, a); if (!o) return;
    o->p[0] = cx; o->p[1] = cy; o->p[2] = R; o->p[3] = half; dirs(o, start, sweep); mark_arc(r, o, cx, cy, R, half, start, sweep);
}
void nx_wedge(nx_rec_t *r, float cx, float cy, float R, float half, float start, float sweep, float gap, uint32_t col, float a) {
    float b[4]; arc_box(cx, cy, R, half, start, sweep, b); nx_op_t *o = put(r, K_WEDGE, b[0], b[1], b[2], b[3], col, a); if (!o) return;
    o->p[0] = cx; o->p[1] = cy; o->p[2] = R; o->p[3] = half; dirs(o, start, sweep); o->p[8] = gap; mark_arc(r, o, cx, cy, R, half, start, sweep);
}
void nx_rim(nx_rec_t *r, float cx, float cy, float R, float w, float toward, uint32_t col, float a) {
    nx_op_t *o = put(r, K_RIM, cx - R - 1, cy - R - 1, cx + R + 1, cy + R + 1, col, a); if (!o) return;
    o->p[0] = cx; o->p[1] = cy; o->p[2] = R; o->p[3] = w; o->p[4] = sinf(toward * .0174532925f); o->p[5] = -cosf(toward * .0174532925f);
    mark_annulus(r, o, cx, cy, R - w - 1, R + 1);
}
void nx_pill(nx_rec_t *r, float x, float y, float w, float h, float rad, uint32_t col, float a) {
    nx_op_t *o = put(r, K_PILL, x - 1, y - 1, x + w + 1, y + h + 1, col, a); if (!o) return;
    if (rad > h / 2) rad = h / 2; if (rad > w / 2) rad = w / 2;
    o->p[0] = x; o->p[1] = y; o->p[2] = w; o->p[3] = h; o->p[4] = rad; mark_box(r, o);
}
void nx_spike(nx_rec_t *r, float cx, float cy, float deg, float len, float half, uint32_t col, float a) {
    float dx = sinf(deg * .0174532925f), dy = -cosf(deg * .0174532925f), tx = cx + dx * len, ty = cy + dy * len;
    nx_op_t *o = put(r, K_SPIKE, fminf(cx - half, tx) - 2, fminf(cy - half, ty) - 2, fmaxf(cx + half, tx) + 2, fmaxf(cy + half, ty) + 2, col, a); if (!o) return;
    o->p[0] = cx; o->p[1] = cy; o->p[2] = dx; o->p[3] = dy; o->p[4] = len; o->p[5] = half; mark_box(r, o);
}
void nx_image(nx_rec_t *r, const uint16_t *px, int iw, uint32_t version, float cx, float cy, float rad, float a) {
    if (!px) return;
    nx_op_t *o = put(r, K_IMAGE, cx - rad - 1, cy - rad - 1, cx + rad + 1, cy + rad + 1, version, a); if (!o) return;
    o->ptr = px; o->n = iw; o->p[0] = cx; o->p[1] = cy; o->p[2] = rad; mark_annulus(r, o, cx, cy, 0, rad + 1);
}

void nx_field(nx_rec_t *r, nx_fill_t fill, uint32_t stamp, float cx, float cy, float rin, float rout, float a) {
    nx_op_t *o = put(r, K_FIELD, cx - rout - 1, cy - rout - 1, cx + rout + 1, cy + rout + 1, stamp, a); if (!o) return;
    o->fill = fill; o->p[0] = cx; o->p[1] = cy; o->p[2] = rout; o->p[3] = rin; mark_annulus(r, o, cx, cy, rin, rout + 1);
}
void nx_art(nx_rec_t *r, const uint16_t *px, int w, uint32_t version, float cx, float cy, float rad, float feather, float a) {
    if (!px) return; nx_op_t *o = put(r, K_ART, cx - rad - 1, cy - rad - 1, cx + rad + 1, cy + rad + 1, version, a); if (!o) return;
    o->ptr = px; o->n = w; o->p[0] = cx; o->p[1] = cy; o->p[2] = rad; o->p[3] = feather < 1 ? 1 : feather; mark_annulus(r, o, cx, cy, 0, rad + 1);
}

// ---------------- text ----------------
static unsigned next_cp(const char **s) {
    const unsigned char *p = (const unsigned char *)*s; unsigned c = *p++;
    if (c >= 0xF0 && p[0] && p[1] && p[2]) { c = 0xFFFD; p += 3; }
    else if (c >= 0xE0 && p[0] && p[1]) { c = ((c & 15) << 12) | ((p[0] & 63u) << 6) | (p[1] & 63u); p += 2; }
    else if (c >= 0xC0 && p[0]) { c = ((c & 31) << 6) | (*p++ & 63u); }
    *s = (const char *)p; return c;
}
static const nx_glyph_t *glyph(const nx_font_t *f, unsigned cp) {
    int lo = 0, hi = f->n - 1;
    while (lo <= hi) { int m = (lo + hi) >> 1; unsigned v = f->g[m].cp; if (v == cp) return &f->g[m]; if (v < cp) lo = m + 1; else hi = m - 1; }
    return 0;
}
static int cp_text(const nx_font_t *f) { return f->g[0].cp < 0xE000; }    // icons may sit further out than words
int nx_text_w(const nx_font_t *f, const char *s) { int w = 0; while (*s) { const nx_glyph_t *g = glyph(f, next_cp(&s)); if (g) w += g->adv; } return w; }
int nx_text(nx_rec_t *r, const nx_font_t *f, const char *s, float x, float base, int align, uint32_t col, float a) {
    int w = nx_text_w(f, s), n = (int)strlen(s) + 1; if (!w) return 0;
    int X = (int)floorf(align == NX_LEFT ? x : align == NX_CENTER ? x - w / 2.f : x - w), B = (int)floorf(base + .5f);
    nx_op_t *o = put(r, K_TEXT, X - 3, B - f->ascent, X + w + 4, B + f->descent + 1, col, a); if (!o) return w;
    if (r->used + n > NX_ARENA) { r->over = 1; r->nops--; return w; }
    char *d = r->arena + r->used; memcpy(d, s, n); r->used += n;
    o->s = d; o->ptr = f; o->p[0] = (float)X; o->p[1] = (float)B; mark_box(r, o);
    // furthest inked corner from the centre, glyph by glyph (the simulator's no-clipping check)
    for (int gx = X; *s; ) { const nx_glyph_t *g = glyph(f, next_cp(&s)); if (!g) continue;
        if (g->w && a > .05f && cp_text(f)) for (int i = 0; i < 4; i++) { float px = gx + g->xoff + (i & 1 ? g->w : 0) - PC, py = B + g->yoff + (i & 2 ? g->h : 0) - PC, q = sqrtf(px * px + py * py); if (q > r->text_r) r->text_r = q; }
        gx += g->adv; }
    return w;
}
void nx_halo(nx_rec_t *r, const nx_font_t *f, const nx_font_t *h, const char *s, float x, float base, int align) {
    int w = nx_text_w(f, s), n = (int)strlen(s) + 1; if (!w) return;
    int X = (int)floorf(align == NX_LEFT ? x : align == NX_CENTER ? x - w / 2.f : x - w), B = (int)floorf(base + .5f), e = h->ascent - f->ascent + 3;      // the same origin as nx_text
    nx_op_t *o = put(r, K_HALO, X - e, B - h->ascent, X + w + e, B + h->descent + 1, 0, 1); if (!o) return;
    if (r->used + n > NX_ARENA) { r->over = 1; r->nops--; return; }
    char *d = r->arena + r->used; memcpy(d, s, n); r->used += n; o->s = d; o->ptr = h; o->p[0] = (float)X; o->p[1] = (float)B; mark_box(r, o);
}
int nx_fit(char *b, int cap, const nx_font_t *f, const char *s, int maxw) {
    int w = nx_text_w(f, s), n = 0; if (w <= maxw && (int)strlen(s) < cap) { strcpy(b, s); return w; }
    const char *p = s; w = nx_text_w(f, "\xe2\x80\xa6");
    while (*p) { const char *q = p; const nx_glyph_t *g = glyph(f, next_cp(&q)); int l = (int)(q - p); if ((g && w + g->adv > maxw) || n + l > cap - 4) break; memcpy(b + n, p, l); n += l; if (g) w += g->adv; p = q; }
    while (n && b[n - 1] == ' ') n--;
    memcpy(b + n, "\xe2\x80\xa6", 4); return nx_text_w(f, b);
}
int nx_text_fit(nx_rec_t *r, const nx_font_t *f, const char *s, float x, float base, int align, int maxw, uint32_t col, float a) {
    if (nx_text_w(f, s) <= maxw) return nx_text(r, f, s, x, base, align, col, a);
    char b[96]; int w = nx_text_w(f, "\xe2\x80\xa6"), n = 0; const char *p = s;
    while (*p) { const char *q = p; const nx_glyph_t *g = glyph(f, next_cp(&q)); int l = (int)(q - p); if (g && w + g->adv > maxw) break; if (n + l > (int)sizeof b - 4) break; memcpy(b + n, p, l); n += l; if (g) w += g->adv; p = q; }
    while (n && b[n - 1] == ' ') n--;
    memcpy(b + n, "\xe2\x80\xa6", 4); return nx_text(r, f, b, x, base, align, col, a);
}

int nx_arc_text(nx_rec_t *r, const nx_font_t *f, const char *s, float cx, float cy, float R, float mid, int bottom, int maxw, uint32_t col, float a) {
    char b[96]; int w = nx_text_w(f, s), n = (int)strlen(s) + 1; if (!w) return 0;
    if (w > maxw || n > (int)sizeof b) {                  // cut on a whole character, with an ellipsis
        int k = 0; w = nx_text_w(f, "\xe2\x80\xa6"); const char *p = s;
        while (*p) { const char *q = p; const nx_glyph_t *g = glyph(f, next_cp(&q)); int l = (int)(q - p); if ((g && w + g->adv > maxw) || k + l > (int)sizeof b - 4) break; memcpy(b + k, p, l); k += l; if (g) w += g->adv; p = q; }
        while (k && b[k - 1] == ' ') k--;
        memcpy(b + k, "\xe2\x80\xa6", 4); s = b; n = k + 4; w = nx_text_w(f, s);
    }
    float in = bottom ? R - f->ascent - 1 : R - f->descent - 1, out = bottom ? R + f->descent + 1 : R + f->ascent + 1, sweep = (w + 8) / R * 57.29578f, bx[4];
    if (sweep > 356.f) return 0;
    arc_box(cx, cy, (in + out) / 2, (out - in) / 2, mid - sweep / 2, sweep, bx);
    nx_op_t *o = put(r, K_ARC, bx[0], bx[1], bx[2], bx[3], col, a); if (!o) return w;
    if (r->used + n > NX_ARENA) { r->over = 1; r->nops--; return w; }
    char *d = r->arena + r->used; memcpy(d, s, n); r->used += n;
    o->s = d; o->ptr = f; o->n = w; o->mode = (uint8_t)bottom; o->p[0] = cx; o->p[1] = cy; o->p[2] = R; o->p[3] = in; o->p[4] = out; o->p[5] = mid * .0174532925f;
    mark_annulus(r, o, cx, cy, in, out);
    if (a > .05f && cp_text(f)) { float off = sqrtf((cx - PC) * (cx - PC) + (cy - PC) * (cy - PC)); while (*s) { const nx_glyph_t *g = glyph(f, next_cp(&s)); if (!g || !g->w) continue; float e = off + (bottom ? R + g->yoff + g->h : R - g->yoff); if (e > r->text_r) r->text_r = e; } }
    return w;
}

// ---------------- what changed ----------------
int nx_changed(const nx_rec_t *r, const uint32_t *before, nx_area_t *out, int max) {
    int n = 0;
    for (int ty = 0; ty < NX_ROWS; ty++) {
        int y0 = ty * NX_TH, y1 = imin(NX_W, y0 + NX_TH), last = -9;
        // the dome's chord over these rows: nothing outside it is ever lit
        float dy = PC < y0 ? y0 - PC : PC > y1 ? PC - y1 : 0, q = (NX_VIS_R + 1) * (NX_VIS_R + 1) - dy * dy; if (q <= 0) continue;
        int cx0 = (int)(PC - sqrtf(q)) & ~1, cx1 = ((int)ceilf(PC + sqrtf(q)) + 1) & ~1;
        for (int tx = 0; tx < NX_COLS; tx++) {
            int i = ty * NX_COLS + tx; if (r->tile[i] == before[i]) continue;
            int x0 = imax(tx * NX_TW, cx0), x1 = imin(imin(NX_W, tx * NX_TW + NX_TW), cx1); if (x0 >= x1) continue;
            // a gap of one clean tile costs less to redraw than another window command does
            if (n && last >= tx - 2 && out[n - 1].y0 == y0) out[n - 1].x1 = (int16_t)x1;
            else { if (n >= max) return -1; out[n++] = (nx_area_t){(int16_t)x0, (int16_t)y0, (int16_t)x1, (int16_t)y1}; }
            last = tx;
        }
    }
    return n;
}

// ---------------- drawing (row by row; L is one row of 0x00RRGGBB) ----------------
static inline uint32_t mix(uint32_t d, uint32_t s, uint32_t a) {    // a 0..256
    uint32_t b = 256 - a;
    return ((((d & 0xFF00FFu) * b + (s & 0xFF00FFu) * a) >> 8) & 0xFF00FFu) | ((((d & 0xFF00u) * b + (s & 0xFF00u) * a) >> 8) & 0xFF00u);
}
static inline uint32_t dim(uint32_t s, uint32_t a) { return (((s & 0xFF00FFu) * a >> 8) & 0xFF00FFu) | (((s & 0xFF00u) * a >> 8) & 0xFF00u); }   // mix() over black
static inline void px(uint32_t *L, int x, uint32_t c, int a) { if (a >= 256) L[x] = c; else if (a > 0) L[x] = mix(L[x], c, (uint32_t)a); }
static inline void run(uint32_t *L, int a, int b, uint32_t c, int al) { if (!c && al == NX_SMOKE) { uint32_t m = 0x3F3F3Fu, k = 0x1F1F1Fu; KEEP(m) KEEP(k) for (int x = a; x < b; x++) { uint32_t p = L[x]; L[x] = (p >> 2 & m) + (p >> 3 & k); } } else if (al >= 256) for (int x = a; x < b; x++) L[x] = c; else for (int x = a; x < b; x++) L[x] = mix(L[x], c, (uint32_t)al); }

ROW void disc_row(const nx_op_t *o, float cx, float cy, float rad, int y, uint32_t *L, int X0, int X1) {
    float dy = y + .5f - cy, dy2 = dy * dy, ro = rad + .7f, ri = rad - .7f; if (dy2 >= ro * ro) return;
    float so = sqrtf(ro * ro - dy2), si = dy2 < ri * ri && ri > 0 ? sqrtf(ri * ri - dy2) : -1.f;
    int a = imax(X0, (int)(cx - so)), b = imin(X1, (int)(cx + so) + 1), ia = b, ib = b;
    if (si > 0) { ia = imax(a, imin(b, (int)ceilf(cx - si))); ib = imax(ia, imin(b, (int)floorf(cx + si))); }
    float k = .5f / rad, r2 = rad * rad;
#define EDGE(x) { float dx = (x) + .5f - cx, c = .5f + (r2 - dx * dx - dy2) * k; if (c > 0) px(L, x, o->col, c >= 1.f ? o->a : (int)(c * o->a)); }
    for (int x = a; x < ia; x++) EDGE(x)
    run(L, ia, ib, o->col, o->a);
    for (int x = ib; x < b; x++) EDGE(x)
#undef EDGE
}
ROW void glow_row(const nx_op_t *o, int y, uint32_t *L, int X0, int X1) {
    float cx = o->p[0], dy = y + .5f - o->p[1], R2 = o->p[2] * o->p[2], q = R2 - dy * dy; if (q <= 0) return;
    float s = sqrtf(q); int l = (int)(cx - s), a = imax(X0, l), b = imin(X1, (int)(cx + s) + 1), m = a - l;
    // 64 d^2 / R^2 in 16.16, stepped with integer differences from the row's own left end (never from the tile's: a tile
    // redrawn alone must round exactly as in a full redraw)
    float k = 64.f * 65536.f / R2, dx = l + .5f - cx; int32_t v = (int32_t)((dx * dx + dy * dy) * k), dv = (int32_t)((2 * dx + 1) * k), dd = (int32_t)(2 * k + .5f);
    if (!o->col) {                                        // a shade: so soft that four neighbours, counted from the row's left end, share one strength
        m &= ~3; v += m * dv + m * (m - 1) / 2 * dd; dv += m * dd;
        for (int x = l + m; x < b; x += 4, v += 4 * dv + 6 * dd, dv += 4 * dd) { int i = v < 0 ? 0 : v >> 16; if (i > 63) continue; uint32_t s_ = 256 - ((FALL[i] * (uint32_t)o->a) >> 8); if (x >= a && x + 4 <= b) { uint32_t *p = L + x; p[0] = dim(p[0], s_); p[1] = dim(p[1], s_); p[2] = dim(p[2], s_); p[3] = dim(p[3], s_); } else for (int u = imax(x, a), e = imin(x + 4, b); u < e; u++) L[u] = dim(L[u], s_); }
        return;
    }
    v += m * dv + m * (m - 1) / 2 * dd; dv += m * dd;
    for (int x = a; x < b; x++, v += dv, dv += dd) { int i = v < 0 ? 0 : v >> 16; if (i < 64) { uint32_t al = (FALL[i] * (uint32_t)o->a) >> 8; if (al) L[x] = L[x] ? mix(L[x], o->col, al) : dim(o->col, al); } }
}
// ring / wedge: distance to the circle without a square root per pixel (d - R = e - e^2/2R, e = (d^2 - R^2) / 2R)
ROW void ring_row(const nx_op_t *o, int y, uint32_t *L, int X0, int X1) {
    float cx = o->p[0], cy = o->p[1], R = o->p[2], h = o->p[3], dy = y + .5f - cy, dy2 = dy * dy, ro = R + h + .6f, ri = R - h - .6f;
    if (dy2 >= ro * ro) return;
    float so = sqrtf(ro * ro - dy2), si = ri > 0 && dy2 < ri * ri ? sqrtf(ri * ri - dy2) : -1.f, k = .5f / R, R2 = R * R;
    int sp[2][2], ns = 1; sp[0][0] = (int)(cx - so); sp[0][1] = (int)(cx + so) + 1;
    if (si > 0) { sp[1][1] = sp[0][1]; sp[0][1] = (int)(cx - si) + 1; sp[1][0] = (int)(cx + si); ns = 2; if (sp[1][0] < sp[0][1]) { sp[0][1] = sp[1][1]; ns = 1; } }
    float sx = o->p[4], sy = o->p[5], ex = o->p[6], ey = o->p[7], gap = o->p[8]; int mode = o->mode, flat = o->kind == K_WEDGE;
    float c0x = sx * R, c0y = sy * R, c1x = ex * R, c1y = ey * R;                  // the two round ends
    for (int j = 0; j < ns; j++) for (int x = imax(X0, sp[j][0]), xe = imin(X1, sp[j][1]); x < xe; x++) {
        float dx = x + .5f - cx, e = (dx * dx + dy2 - R2) * k; e -= e * e * k;
        float c = h + .5f - fabsf(e);
        if (mode) {
            float a = sx * dy - sy * dx, b = dx * ey - dy * ex;                    // signed distances past the start and before the end
            if (flat) { a = (mode == 1 ? fminf(a, b) : fmaxf(a, b)) - gap + .5f; if (a < c) c = a; }
            else if (!(mode == 1 ? a >= 0 && b >= 0 : a >= 0 || b >= 0)) {
                float u = dx - c0x, v = dy - c0y, m = u * u + v * v; u = dx - c1x; v = dy - c1y; float w = u * u + v * v; if (w < m) m = w;
                float q = h + .5f; c = m >= q * q ? 0 : h > 0 ? .5f + (h * h - m) * .5f / h : 0;
            }
        }
        if (c > 0) px(L, x, o->col, c >= 1.f ? o->a : (int)(c * o->a));
    }
}
ROW void rim_row(const nx_op_t *o, int y, uint32_t *L, int X0, int X1) {      // integer: two table reads and one blend a pixel
    float cx = o->p[0], cy = o->p[1], R = o->p[2], w = o->p[3], dy = y + .5f - cy, dy2 = dy * dy, ri = R - w; if (dy2 >= R * R) return;
    float so = sqrtf(R * R - dy2), si = ri > 0 && dy2 < ri * ri ? sqrtf(ri * ri - dy2) : 0.f, k = 256.f * 4096.f / (R * R - ri * ri);
    int l = (int)(cx - so), sp[2][2] = {{l, si > 0 ? (int)(cx - si) + 1 : (int)(cx + so) + 1}, {(int)(cx + si), si > 0 ? (int)(cx + so) + 1 : 0}};
    // depth inside the edge (0..256 in 12 more bits) and the light's direction (0..64 in 16 more bits), both stepped as integers from the row's left end
    float dx = l + .5f - cx; int32_t v0 = (int32_t)((R * R - dx * dx - dy2) * k), dv0 = (int32_t)(-(2 * dx + 1) * k), dd = (int32_t)(-2 * k - .5f);
    int32_t g0 = (int32_t)(((dx * o->p[4] + dy * o->p[5]) / R * .5f + .5f) * 64 * 65536), dg = (int32_t)(o->p[4] / R * .5f * 64 * 65536);
    for (int j = 0; j < 2; j++) {
        int a = imax(X0, sp[j][0]), b = imin(X1, sp[j][1]); if (a >= b) continue;
        // the light fades to nothing on the far side: skip straight to where it starts (g is linear in x)
        int32_t need = LIGHT0 << 16; if (dg == 0 ? g0 < need : 0) continue;
        if (dg > 0 && g0 + (a - l) * dg < need) a = imin(b, l + (need - g0 + dg - 1) / dg); if (dg < 0 && g0 + (b - 1 - l) * dg < need) b = imax(a, l + (g0 - need) / -dg + 1);
        int m = a - l;
        int32_t v = v0 + m * dv0 + m * (m - 1) / 2 * dd, dv = dv0 + m * dd, g = g0 + m * dg;
        for (int x = a; x < b; x++, v += dv, dv += dd, g += dg) {
            uint32_t i = (uint32_t)v >> 12, f = (uint32_t)g >> 16; if (i >= 256 || f >= 65) continue;
            uint32_t al = ((uint32_t)DEPTH[i] * LIGHT[f] * o->a) >> 16; if (al) L[x] = L[x] ? mix(L[x], o->col, al) : dim(o->col, al);
        }
    }
}
ROW void pill_row(const nx_op_t *o, int y, uint32_t *L, int X0, int X1) {
    float x = o->p[0], y0 = o->p[1], w = o->p[2], h = o->p[3], r = o->p[4], cy = y0 + h / 2, dy = fabsf(y + .5f - cy), v = h / 2 + .5f - dy; if (v <= 0) return;
    float q = dy - (h / 2 - r); if (v > 1) v = 1;
    int al = o->a;
    if (q <= 0 || r <= 0) { int a = imax(X0, (int)ceilf(x)), b = imin(X1, (int)floorf(x + w)); run(L, a, b, o->col, (int)(v * al)); return; }
    float so = (r + .7f) * (r + .7f) - q * q; if (so <= 0) return; so = sqrtf(so); float lx = x + r, rx = x + w - r;
    int a = imax(X0, (int)(lx - so)), b = imin(X1, (int)(rx + so) + 1), ia = imin(imax((int)ceilf(lx), a), b), ib = imax(ia, imin(b, (int)floorf(rx))); float k = .5f / r;
    for (int i = a; i < b; i++) {
        if (i == ia && ib > ia) { float c = .5f + (r * r - q * q) * k; run(L, ia, ib, o->col, c >= 1.f ? al : (int)(c * al)); i = ib; if (i >= b) break; }
        float dx = i + .5f < lx ? lx - i - .5f : i + .5f > rx ? i + .5f - rx : 0, c = .5f + (r * r - dx * dx - q * q) * k;
        if (c > 0) px(L, i, o->col, c >= 1.f ? al : (int)(c * al));
    }
}
ROW void spike_row(const nx_op_t *o, int y, uint32_t *L, int X0, int X1) {
    float cx = o->p[0], cy = o->p[1], dx = o->p[2], dy = o->p[3], len = o->p[4], h = o->p[5], Y = y + .5f - cy;
    // the triangle's own span on this row, 1 px wider: base corners (-dy h, dx h), (dy h, -dx h), tip (dx len, dy len)
    float vx[3] = {-dy * h, dy * h, dx * len}, vy[3] = {dx * h, -dx * h, dy * len}, lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < 3; i++) {
        int j = i == 2 ? 0 : i + 1; float ya = vy[i], yb = vy[j], xa = vx[i], xb = vx[j]; if (ya > yb) { float t = ya; ya = yb; yb = t; t = xa; xa = xb; xb = t; }
        if (Y + 1 < ya || Y - 1 > yb) continue;
        float d = yb - ya, t0 = d > .01f ? clampf((Y - 1 - ya) / d, 0, 1) : 0, t1 = d > .01f ? clampf((Y + 1 - ya) / d, 0, 1) : 1, p = xa + (xb - xa) * t0, q = xa + (xb - xa) * t1;
        lo = fminf(lo, fminf(p, q)); hi = fmaxf(hi, fmaxf(p, q));
    }
    int a = imax(X0, (int)floorf(cx + lo) - 1), b = imin(X1, (int)ceilf(cx + hi) + 2); float slope = h / len;
    for (int x = a; x < b; x++) {
        float X = x + .5f - cx, u = X * dx + Y * dy, v = X * dy - Y * dx; if (u < 0) continue;
        float c = h - u * slope + .5f - fabsf(v), w = 2 * (h - u * slope) + .5f; if (c > w) c = w;   // thinner than a pixel at the tip: fainter
        if (c > 0) px(L, x, o->col, c >= 1.f ? o->a : (int)(c * o->a));
    }
}
ROW void image_row(const nx_op_t *o, int y, uint32_t *L, int X0, int X1) {
    float cx = o->p[0], cy = o->p[1], R = o->p[2], dy = y + .5f - cy, q = (R + .5f) * (R + .5f) - dy * dy; if (q <= 0) return;
    float s = sqrtf(q), k = .5f / R; int iw = o->n; int32_t st = (int32_t)(iw * 65536.f / (2 * R)), v = (int32_t)((dy + R) * st); const uint16_t *im = o->ptr;
    int sy = v >> 16; if (sy < 0) sy = 0; if (sy > iw - 2) sy = iw - 2;
    for (int x = imax(X0, (int)(cx - s)), b = imin(X1, (int)(cx + s) + 1); x < b; x++) {
        float dx = x + .5f - cx, c = .5f + (R * R - dx * dx - dy * dy) * k; if (c <= 0) continue;
        int sx = (int32_t)((dx + R) * st) >> 16; if (sx < 0) sx = 0; if (sx > iw - 2) sx = iw - 2;
        uint32_t r = 0, g = 0, bl = 0; for (int i = 0; i < 4; i++) { uint16_t p = im[(sy + (i >> 1)) * iw + sx + (i & 1)]; r += p >> 11; g += (p >> 5) & 63; bl += p & 31; }
        uint32_t col = (r * 255 / 124) << 16 | (g * 255 / 252) << 8 | (bl * 255 / 124);
        px(L, x, col, c >= 1.f ? o->a : (int)(c * o->a));
    }
}
ROW void text_row(const nx_op_t *o, int y, uint32_t *L, int X0, int X1) {
    const nx_font_t *f = o->ptr; int x = (int)o->p[0], by = (int)o->p[1]; const char *s = o->s;
    while (*s) {
        const nx_glyph_t *g = glyph(f, next_cp(&s)); if (!g) continue;
        int gx = x + g->xoff, gy = y - by - g->yoff; x += g->adv; if (gx >= X1) break;
        if (gy < 0 || gy >= g->h || gx + g->w <= X0) continue;
        const uint8_t *b = f->bits + g->off + gy * g->w;
        for (int i = imax(0, X0 - gx), e = imin(g->w, X1 - gx); i < e; i++) { int c = b[i]; if (c) px(L, gx + i, o->col, ((c + (c >> 7)) * o->a) >> 8); }
    }
}

// the halos of one line: where two letters' halos meet the darker one counts, never both, so the gap between them is no darker than their edges
ROW void halo_row(const nx_op_t *o, int y, uint32_t *L, int X0, int X1) {
    const nx_font_t *f = o->ptr; int x = (int)o->p[0], by = (int)o->p[1], lo = X1, hi = X0; const char *s = o->s; uint8_t m[NX_W];
    while (*s) {
        const nx_glyph_t *g = glyph(f, next_cp(&s)); if (!g) continue;
        int gx = x + g->xoff, gy = y - by - g->yoff; x += g->adv; if (gx >= X1) break;
        if (gy < 0 || gy >= g->h || gx + g->w <= X0) continue;
        int a = imax(gx, X0), e = imin(gx + g->w, X1); const uint8_t *b = f->bits + g->off + gy * g->w - gx;
        if (lo > hi) { lo = hi = a; } if (a > hi) memset(m + hi, 0, (size_t)(a - hi));       // a gap between two letters
        if (a < lo) { memset(m + a, 0, (size_t)(lo - a)); lo = a; }
        int i = a; for (int k = imin(e, hi); i < k; i++) if (b[i] > m[i]) m[i] = b[i];
        if (i < e) { memcpy(m + i, b + i, (size_t)(e - i)); hi = e; }
    }
    for (int i = lo; i < hi; i++) { uint32_t k = m[i]; if (k) L[i] = dim(L[i], 256 - k); }
}

// a soft field (mode 1) is worked out on even rows only; an odd row is the average of its two neighbours. H remembers the last even
// row, so going down the picture each one is worked out once. Always the same rows, so a tile redrawn alone comes out the same
typedef struct { int y, i; uint32_t px[2][NX_W]; } hold_t;
ROW void avg_row(uint32_t *L, const uint32_t *p, const uint32_t *q, int n) { uint32_t m = 0x7F7F7Fu; KEEP(m) for (; n > 0; n--) { uint32_t a = *p++, b = *q++; *L++ = ((a ^ b) >> 1 & m) + (a & b); } }
ROW void soft_row(const nx_op_t *o, int y, uint32_t *L, int a, int b, hold_t *H) {
    int e = y & ~1; if (H->y != e) { o->fill(e, H->px[H->i], a, b); H->y = e; }
    if (!(y & 1) || y + 1 >= NX_W) { memcpy(L + a, H->px[H->i] + a, (size_t)(b - a) * 4); return; }
    int j = H->i ^ 1; o->fill(y + 1, H->px[j], a, b); avg_row(L + a, H->px[j] + a, H->px[H->i] + a, b - a); H->i = j; H->y = y + 1;
}
ROW void field_row(const nx_op_t *o, int y, uint32_t *L, int X0, int X1, const nx_area_t *A, hold_t *H) {
    float dy = y + .5f - o->p[1], q = o->p[2] * o->p[2] - dy * dy; if (q <= 0) return;
    float s = sqrtf(q), si = o->p[3] > 0 && dy * dy < o->p[3] * o->p[3] ? sqrtf(o->p[3] * o->p[3] - dy * dy) : 0; int sp[2][2] = {{(int)(o->p[0] - s), (int)(o->p[0] + s) + 1}, {0, 0}}, ns = 1;
    if (si > 1) { sp[1][1] = sp[0][1]; sp[0][1] = (int)(o->p[0] - si) + 1; sp[1][0] = (int)(o->p[0] + si); ns = 2; }
    for (int j = 0; j < ns; j++) {
        int a = imax(X0, sp[j][0]), b = imin(X1, sp[j][1]); if (a >= b) continue;
        if (o->mode && ns == 1) soft_row(o, y, L, A->x0, A->x1, H);       // the whole window: the same span on every row, so nothing is worked out twice. What lies past the round edge is never sent
         else o->fill(y, L, a, b);
        if (o->a < 256) for (int x = a; x < b; x++) L[x] = dim(L[x], o->a);
    }
}
static inline uint32_t c565(uint32_t p) { uint32_t r = p >> 11, g = (p >> 5) & 63, b = p & 31; return (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2); }
ROW void art_row(const nx_op_t *o, int y, uint32_t *L, int X0, int X1) {
    float cx = o->p[0], cy = o->p[1], R = o->p[2], dy = y + .5f - cy, q = (R + .5f) * (R + .5f) - dy * dy; if (q <= 0) return;
    int w = o->n, sy = y - (int)(cy - w / 2.f), x0 = (int)(cx - w / 2.f); if (sy < 0 || sy >= w) return;
    float s = sqrtf(q), k = .5f / R, fi = 1.f / o->p[3]; const uint16_t *im = (const uint16_t *)o->ptr + (size_t)sy * w;
    for (int x = imax(imax(X0, x0), (int)(cx - s)), b = imin(imin(X1, x0 + w), (int)(cx + s) + 1); x < b; x++) {
        float dx = x + .5f - cx, c = .5f + (R * R - dx * dx - dy * dy) * k; if (c <= 0) continue; c *= fi;
        px(L, x, c565(im[x - x0]), c >= 1.f ? o->a : (int)(c * o->a));
    }
}
ROW void arc_row(const nx_op_t *o, int y, uint32_t *L, int X0, int X1) {
    const nx_font_t *f = o->ptr; float cx = o->p[0], cy = o->p[1], R = o->p[2], dy = y + .5f - cy, dy2 = dy * dy, in2 = o->p[3] * o->p[3], out2 = o->p[4] * o->p[4]; if (dy2 >= out2) return;
    struct { const nx_glyph_t *g; int x; } gl[96]; int n = 0, at = 0; const char *s = o->s;
    while (*s && n < 96) { const nx_glyph_t *g = glyph(f, next_cp(&s)); if (!g) continue; gl[n].g = g; gl[n++].x = at; at += g->adv; }
    float so = sqrtf(out2 - dy2), half = o->n / 2.f, dir = o->mode ? -1.f : 1.f; int last = 0;
    for (int x = imax(X0, (int)(cx - so)), xe = imin(X1, (int)(cx + so) + 1); x < xe; x++) {
        float dx = x + .5f - cx, d2 = dx * dx + dy2; if (d2 < in2 || d2 > out2) continue;
        float t = atan2f(dx, -dy) - o->p[5]; if (t > 3.14159265f) t -= 6.2831853f; if (t < -3.14159265f) t += 6.2831853f;
        float gx = t * R * dir + half, gy = (R - sqrtf(d2)) * dir; if (gx < -4 || gx > o->n + 4) continue;
        if (last >= n || gl[last].x > gx) last = 0;
        while (last + 1 < n && gl[last + 1].x <= gx) last++;
        int c = 0;
        for (int k = imax(0, last - 1); k < n && k <= last + 1; k++) {     // a glyph may lean over its neighbour's box
            const nx_glyph_t *g = gl[k].g; float u = gx - gl[k].x - g->xoff - .5f, v = gy - g->yoff - .5f; if (u <= -1 || v <= -1 || u >= g->w || v >= g->h) continue;
            int iu = (int)floorf(u), iv = (int)floorf(v), fu = (int)((u - iu) * 256), fv = (int)((v - iv) * 256); const uint8_t *b = f->bits + g->off;
#define TX(i, j) ((i) < 0 || (j) < 0 || (i) >= g->w || (j) >= g->h ? 0 : b[(j) * g->w + (i)])
            int e = (TX(iu, iv) * (256 - fu) + TX(iu + 1, iv) * fu) * (256 - fv) + (TX(iu, iv + 1) * (256 - fu) + TX(iu + 1, iv + 1) * fu) * fv; e >>= 16; if (e > c) c = e;
#undef TX
        }
        if (c) px(L, x, o->col, ((c + (c >> 7)) * o->a) >> 8);
    }
}

static int touches(const nx_op_t *o, int x0, int y0, int x1, int y1) {         // rings and rims: is the box in their hole or outside them?
    float in; if (o->kind == K_RING || o->kind == K_WEDGE) in = o->p[2] - o->p[3] - 1; else if (o->kind == K_RIM) in = o->p[2] - o->p[3] - 1; else if (o->kind == K_FIELD) in = o->p[3] > 0 ? o->p[3] - 1 : 0; else if (o->kind == K_ART || o->kind == K_GLOW || o->kind == K_DISC) in = 0; else return 1;
    float out = o->kind == K_RING || o->kind == K_WEDGE ? o->p[2] + o->p[3] + 1 : o->p[2] + 1, l = x0 - o->p[0], t = y0 - o->p[1], R = x1 - o->p[0], b = y1 - o->p[1];
    float nx = l > 0 ? l : R < 0 ? R : 0, ny = t > 0 ? t : b < 0 ? b : 0, fx = fmaxf(fabsf(l), fabsf(R)), fy = fmaxf(fabsf(t), fabsf(b));
    return nx * nx + ny * ny <= out * out && (in <= 0 || fx * fx + fy * fy >= in * in);
}
// one row to the panel's 16 bits. Room at the top for the dither, then the panel's own byte order straight away. Black stays black: the dither alone never reaches a step
ROW void pack_row(const uint32_t *p, int n, uint16_t *e, int st, const uint32_t *by, int k) {
    uint32_t M7 = 0x070707u, M5 = 0xF8u, M3 = 0x1C00u; KEEP(M7) KEEP(M5) KEEP(M3) uint32_t D0 = by[k], D1 = by[(k + 1) & 3], D2 = by[(k + 2) & 3], D3 = by[(k + 3) & 3], c;
#define PACK(d) c = *p++; c = c - ((c >> 5) & M7) + d; *e = (uint16_t)(((c >> 16) & M5) | ((c >> 13) & 7u) | ((c & M3) << 3) | ((c & M5) << 5)); e += st; __asm__ volatile("" ::: "memory");      // one pixel after the other: mixed together they run out of registers
    for (int i = n >> 2; i > 0; i--) { PACK(D0) PACK(D1) PACK(D2) PACK(D3) }
    if (n & 2) { PACK(D0) PACK(D1) D0 = D2; } if (n & 1) { PACK(D0) }
}
void nx_draw(const nx_rec_t *r, const nx_area_t *A, int ya, int yb, uint16_t *buf, int rot) {
    #define D(t) ((t) | (t) << 16 | ((t) >> 1) << 8)
    static const uint32_t BAYER[4][4] = {{D(0), D(4), D(1), D(5)}, {D(6), D(2), D(7), D(3)}, {D(1), D(5), D(0), D(4)}, {D(7), D(3), D(6), D(2)}};     // ordered dither: smooth glows on 16-bit colour
    uint32_t line[NX_W]; hold_t H; H.y = -9; H.i = 0; uint8_t act[NX_OPS]; int na = 0, w = A->x1 - A->x0, h = A->y1 - A->y0;
    for (int i = 0; i < r->nops; i++) { const nx_op_t *o = &r->op[i]; if (o->x0 < A->x1 && o->x1 > A->x0 && o->y0 < yb && o->y1 > ya && touches(o, A->x0, ya, A->x1, yb)) act[na++] = (uint8_t)i; }
    for (int y = ya; y < yb; y++) {
        int row = y - A->y0; uint16_t *d = buf + (size_t)(rot ? h - 1 - row : row) * w;
        float dy = y + .5f - PC, q = (r->vis + .5f) * (r->vis + .5f) - dy * dy; int X0 = A->x1, X1 = A->x1;
        if (q > 0) { float s = sqrtf(q); X0 = imax(A->x0, (int)(PC - s)); X1 = imin(A->x1, (int)(PC + s) + 1); if (X0 > A->x1) X0 = A->x1; if (X1 < X0) X1 = X0; }
        memset(d, 0, (size_t)w * 2); if (X0 >= X1) continue;
        memset(line + X0, 0, (size_t)(X1 - X0) * 4); int lit = 0;
        for (int k = 0; k < na; k++) {
            const nx_op_t *o = &r->op[act[k]]; if (y < o->y0 || y >= o->y1 || o->x0 >= X1 || o->x1 <= X0) continue;
            lit = 1; int a = imax(X0, o->x0), b = imin(X1, o->x1);
            switch (o->kind) {
            case K_DISC: disc_row(o, o->p[0], o->p[1], o->p[2], y, line, a, b); break;
            case K_GLOW: glow_row(o, y, line, a, b); break;
            case K_RING: case K_WEDGE: ring_row(o, y, line, a, b); break;
            case K_RIM: rim_row(o, y, line, a, b); break;
            case K_PILL: pill_row(o, y, line, a, b); break;
            case K_SPIKE: spike_row(o, y, line, a, b); break;
            case K_IMAGE: image_row(o, y, line, a, b); break;
            case K_TEXT: text_row(o, y, line, a, b); break;
            case K_HALO: halo_row(o, y, line, a, b); break;
            case K_FIELD: field_row(o, y, line, a, b, A, &H); break;
            case K_ART: art_row(o, y, line, a, b); break;
            case K_ARC: arc_row(o, y, line, a, b); break;
            }
        }
        if (!lit) continue;
        pack_row(line + X0, X1 - X0, rot ? d + (A->x1 - 1 - X0) : d + (X0 - A->x0), rot ? -1 : 1, BAYER[y & 3], X0 & 3);
    }
}
int nx_over_span(const nx_rec_t *r, int y, int *a, int *b) {
    int lo = NX_W, hi = 0; for (int i = 0; i < r->nops; i++) { const nx_op_t *o = &r->op[i]; if (y < o->y0 || y >= o->y1) continue; lo = imin(lo, o->x0); hi = imax(hi, o->x1); }
    *a = lo; *b = hi; return lo < hi;
}
void nx_over(const nx_rec_t *r, int y, uint32_t *L, int a, int b) {
    for (int i = 0; i < r->nops; i++) { const nx_op_t *o = &r->op[i]; if (y < o->y0 || y >= o->y1) continue; int x0 = imax(a, o->x0), x1 = imin(b, o->x1); if (x0 >= x1) continue; if (o->kind == K_HALO) halo_row(o, y, L, x0, x1); else if (o->kind == K_TEXT) text_row(o, y, L, x0, x1); }
}
