// See nx_world.h.
#include "nx_world.h"
#include "orb_globe.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define PSRAM_BSS EXT_RAM_BSS_ATTR
#define HOT IRAM_ATTR
#else
#define PSRAM_BSS
#define HOT
#endif
#define PC 233.f
#define EXT 5
#define SS (2 * EXT + 1)
#define SUB 4
#define NB (ORB_PANEL + 2 * EXT + 2)
#define FULL 200.f                                         // one lane at full light: colour 25 x sprite 32 / 4
#define M8 0x0FF3FCFFu                                     // the low 8 bits of each 10-bit lane
#define M7 0x07F1FC7Fu                                     // the low 7
long NX_WORLD_PX, NX_WORLD_ROWS, NX_WORLD_LIT;

typedef struct { uint32_t col; int16_t x0, next; uint8_t sub, occ; uint16_t pad; } wd_t;       // colour: 5 bits a lane, 31 = 1.24 of full light
static wd_t *D; PSRAM_BSS static int16_t HEAD[2][NB];
// one sprite row: first and last lit pixel, light 0..32 and how much of the far side shows through 0..8
typedef struct { uint8_t a, b, ca, cb; uint8_t v[SS], k[SS]; } sr_t;
PSRAM_BSS static sr_t SPR[5][SUB * SUB][SS];               // [see-through step][sub-pixel][row]
PSRAM_BSS static uint16_t TR[256], TG[256], TB[256];
static float built; static int layers = ORB_WORLD_LAYERS, soft = 1; PSRAM_BSS static uint8_t T8[256];
static inline float cl(float x, float a, float b) { return x < a ? a : x > b ? b : x; }

int nx_world_init(void) { if (!D) D = malloc(sizeof(wd_t) * ORB_GLOBE_NDOTS); return D ? 0 : -1; }

static void tables(float pitch) {
    built = pitch; float dot_r = .28f * pitch, gs = .24f * pitch, kg = 1.f / (2 * gs * gs);
    for (int o = 0; o < 5; o++) for (int q = 0; q < SUB * SUB; q++) for (int r = 0; r < SS; r++) {
        sr_t *s = &SPR[o][q][r]; s->a = SS; s->b = 0; s->ca = SS; s->cb = 0; float occ = ORB_GLOBE_FRONT_CORE_A + (1.f - ORB_GLOBE_FRONT_CORE_A) * o / 4.f;
        for (int j = 0; j < SS; j++) {
            float dx = j - EXT + .5f - (q % SUB + .5f) / SUB, dy = r - EXT + .5f - (q / SUB + .5f) / SUB, d2 = dx * dx + dy * dy, d = sqrtf(d2);
            float cov = cl(dot_r + .5f - d, 0, 1), v = cov + .38f * expf(-d2 * kg) * (1 - cov);
            s->v[j] = (uint8_t)(v * 32.f + .5f); s->k[j] = (uint8_t)((1.f - .85f * cov * occ) * 8.f + .5f);
            if (s->v[j]) { if (j < s->a) s->a = j; s->b = j + 1; } if (s->k[j] < 8) { if (j < s->ca) s->ca = j; s->cb = j + 1; }
        }
        if (s->ca >= s->cb) s->ca = s->cb = s->b; if (s->ca < s->a) s->ca = s->a; if (s->cb > s->b) s->cb = s->b;
    }
    for (int i = 0; i < 256; i++) {                        // lane >> 2 -> panel colour, clamped at full light, bytes swapped
        float f = (i * 4 + 2.f) / FULL; if (f > 1) f = 1; uint16_t r = (uint16_t)((int)(f * 31 + .5f) << 11), g = (uint16_t)((int)(f * 63 + .5f) << 5), b = (uint16_t)(f * 31 + .5f);
        T8[i] = (uint8_t)(f * 255 + .5f); TR[i] = (uint16_t)(r >> 8 | r << 8); TG[i] = (uint16_t)(g >> 8 | g << 8); TB[i] = (uint16_t)(b >> 8 | b << 8);
    }
}
static inline uint32_t lanes(float r, float g, float b) { const float s = 25.f; int R = (int)(r * s + .5f), G = (int)(g * s + .5f), B = (int)(b * s + .5f); return (uint32_t)(R > 31 ? 31 : R) << 20 | (uint32_t)(G > 31 ? 31 : G) << 10 | (uint32_t)(B > 31 ? 31 : B); }

void nx_world_prepare(const orb_ui_t *ui, double now, int dash) {
    layers = dash < 0 ? ORB_WORLD_LAYERS : dash == 1; soft = dash != 0; if (layers) orb_ui_world_cache(ui, now);
    float R = ui->vis_r - 2.f, pitch = R * ORB_GLOBE_PITCH_DEG * (float)M_PI / 180.f; if (pitch != built) tables(pitch);
    memset(HEAD, 0xFF, sizeof HEAD);
    double lam = fmod(now / ORB_GLOBE_TURN_S, 1.0) * 2 * M_PI + 20.0 * M_PI / 180.0; float cs = (float)cos(lam), sn = (float)sin(lam), tb = ORB_GLOBE_TILT_DEG * (float)M_PI / 180.f, ct = cosf(tb), st = sinf(tb);
    // rows of the rotation, scaled once: screen x, screen y, depth
    const float U = 1.f / 32767, ex = -sn * U * R, ey = cs * U * R, nx = -st * cs * U * R, ny = -st * sn * U * R, nz = ct * U * R, dx = ct * cs * U, dy = ct * sn * U, dz = st * U;
    const float ba = 1.15f * ORB_GLOBE_BACK_A; const uint32_t back = lanes(.17f * ba, .30f * ba, 1.f * ba);
    for (int i = 0; i < ORB_GLOBE_NDOTS; i++) {
        const int16_t *q = ORB_GLOBE_DOTS[i]; float X = q[0], Y = q[1], Z = q[2], x = PC + X * ex + Y * ey, y = PC - (X * nx + Y * ny + Z * nz), dd = X * dx + Y * dy + Z * dz;
        int ix = (int)x, iy = (int)y, b = iy; wd_t *p = &D[i]; int front = dd >= 0;                 // x, y > 0: truncation is floor
        p->sub = (uint8_t)((int)((y - iy) * SUB) * SUB + (int)((x - ix) * SUB)); p->x0 = (int16_t)(ix - EXT); p->occ = 4;
        if (front) {
            float k = dd * 1.6f; if (k > 1) k = 1; float a = .85f + .25f * k, rr = (x - PC) * (x - PC) + (y - PC) * (y - PC);
            if (soft && rr < 173.f * 173.f) { float t = rr <= 118.f * 118.f ? 0.f : (sqrtf(rr) - 118.f) / 55.f; t = t * t * (3 - 2 * t); a *= ORB_GLOBE_FRONT_CORE_A + (1.f - ORB_GLOBE_FRONT_CORE_A) * t; p->occ = (uint8_t)(t * 4.f + .5f); }
            p->col = lanes((.40f + .48f * k) * a, (.92f + .08f * k) * a, (.78f + .18f * k) * a);
        } else p->col = back;
        p->next = HEAD[front][b]; HEAD[front][b] = (int16_t)i;
    }
}

int nx_world_bands(nx_area_t *out) {
    int n = 0;
    for (int y0 = 24; y0 < 442; y0 += NX_TH) {
        int y1 = y0 + NX_TH; float d = PC < y0 ? y0 - PC : PC > y1 ? PC - y1 : 0, q = 208.f * 208.f - d * d; if (q <= 0) continue; q = sqrtf(q);
        out[n++] = (nx_area_t){(int16_t)((int)(PC - q) & ~1), (int16_t)y0, (int16_t)(((int)(PC + q) + 2) & ~1), (int16_t)y1};
    }
    return n;
}

static inline __attribute__((always_inline)) void side(int s, int y, uint32_t *L) {
    int b0 = y - EXT, b1 = y + EXT; if (b0 < 0) b0 = 0;                                          // a dot in bucket b covers rows b-EXT .. b+EXT
    for (int b = b0; b <= b1; b++) for (int i = HEAD[s][b]; i >= 0; ) {
        const wd_t *p = &D[i]; i = p->next; const sr_t *w = &SPR[p->occ][p->sub][y - b + EXT]; uint32_t c = p->col, *o = L + p->x0; int j = w->a, e = w->b;
        if (j >= e) continue;
#ifdef NX_COUNT
        NX_WORLD_PX += e - j; NX_WORLD_ROWS++;
#endif
        if (!s) { do o[j] += ((w->v[j] * c) >> 2) & M8; while (++j < e); continue; }
        for (int ca = w->ca; j < ca; j++) o[j] += ((w->v[j] * c) >> 2) & M8;                      // bloom only
        for (int cb = w->cb; j < cb; j++) o[j] = ((o[j] >> 3) & M7) * w->k[j] + (((w->v[j] * c) >> 2) & M8);   // the near dot covers the far side
        for (; j < e; j++) o[j] += ((w->v[j] * c) >> 2) & M8;
    }
}

// the part of a row that carries text: to 8 bits a color, the text over it, straight to the panel's 16 bits. Not in internal memory: a third of the rows need it
static __attribute__((noinline)) void over_row(const nx_rec_t *r, int y, uint32_t *L, int a, int b, uint16_t *e, int st) {
    for (int x = a; x < b; x++) { uint32_t p = L[x]; if (p) L[x] = (uint32_t)T8[p >> 22] << 16 | (uint32_t)T8[(p >> 12) & 255] << 8 | T8[(p >> 2) & 255]; }
    nx_over(r, y, L, a, b);
    for (int x = a; x < b; x++, e += st) { uint32_t p = L[x]; L[x] = 0; if (p) *e = (uint16_t)((p >> 16 & 0xF8) | (p >> 13 & 7) | (p & 0x1C00) << 3 | (p & 0xF8) << 5); }
}
HOT void nx_world_draw(const nx_rec_t *over, const nx_area_t *A, int ya, int yb, uint16_t *buf, int rot) {
    uint32_t line[ORB_PANEL + 16], *L = line + 8; int w = A->x1 - A->x0, h = A->y1 - A->y0; memset(line, 0, sizeof line);
    for (int y = ya; y < yb; y++) {
        int row = y - A->y0; uint16_t *d = buf + (size_t)(rot ? h - 1 - row : row) * w; memset(d, 0, (size_t)w * 2);
        float dy = y + .5f - PC, q = 208.f * 208.f - dy * dy; if (q <= 0) continue; q = sqrtf(q);
        int X0 = (int)(PC - q), X1 = (int)(PC + q) + 1; if (X0 < A->x0) X0 = A->x0; if (X1 > A->x1) X1 = A->x1;
        side(0, y, L);
        for (int l = 0; l < layers; l++) {
            int n; float a; const orb_wpx_t *t = orb_ui_world_row(l, y, &n, &a); if (!n) continue; uint32_t k = (uint32_t)(a * FULL / 170.f * 256.f + .5f);      // 170 = full light in the list
            for (int i = 0; i < n; i++, t++) L[t->x] += (t->r * k >> 8) << 20 | (t->g * k >> 8) << 10 | (t->b * k >> 8);
        }
        side(1, y, L);
        int oa, ob; if (over && nx_over_span(over, y, &oa, &ob)) { if (oa < X0) oa = X0; if (ob > X1) ob = X1; if (oa < ob) over_row(over, y, L, oa, ob, rot ? d + (A->x1 - 1 - oa) : d + (oa - A->x0), rot ? -1 : 1); }      // leaves its part of the row empty
        uint16_t *e = rot ? d + (A->x1 - 1 - X0) : d + (X0 - A->x0); int st = rot ? -1 : 1;
        for (int x = X0; x < X1; x++, e += st) {
            uint32_t p = L[x]; if (!p) continue;
#ifdef NX_COUNT
            NX_WORLD_LIT++;
#endif
            *e = TR[p >> 22] | TG[(p >> 12) & 255] | TB[(p >> 2) & 255];
        }
        memset(L + X0 - 8, 0, (size_t)(X1 - X0 + 16) * 4);
    }
}

void nx_world_fill(int y, uint32_t *out, int x0, int x1) {
    uint32_t line[ORB_PANEL + 16], *L = line + 8; float dy = y + .5f - PC, q = 208.f * 208.f - dy * dy; if (q <= 0) { memset(out + x0, 0, (size_t)(x1 - x0) * 4); return; }
    memset(line, 0, sizeof line); side(0, y, L); side(1, y, L); q = sqrtf(q); const int a = (int)(PC - q), b = (int)(PC + q) + 1;
    for (int x = x0; x < x1; x++) { uint32_t p = x >= a && x < b ? L[x] : 0; out[x] = p ? (uint32_t)T8[p >> 22] << 16 | (uint32_t)T8[(p >> 12) & 255] << 8 | T8[(p >> 2) & 255] : 0; }
}
