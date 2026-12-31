// See sphere.h.
#include "sphere.h"
#include "orb_sky.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define PSRAM_BSS EXT_RAM_BSS_ATTR
#else
#define PSRAM_BSS
#endif

#define PC 233.f
#define WN 466                                             // the whole panel
#define HW 233
#define R0 232.5f                                          // every ball ends where the panel ends
#define PI2 6.2831853f
#define DEG .0174532925f
#define WHITE 0xF3FAFC
#define CYAN 0x45EFFF
#define INL static inline __attribute__((always_inline))
const char *const SPH_NAME[SPH_N] = {"Black Hole", "Plasma Globe", "Living Sun", "Moon", "Night Sky", "The Eye", "Nebula", "Earth"};
const char *const SPH_KEY[SPH_N] = {"blackhole", "plasma", "sun", "moon", "zodiac", "eye", "nebula", "earth"};
const char *const SPH_SIGN[12] = {"Aries", "Taurus", "Gemini", "Cancer", "Leo", "Virgo", "Libra", "Scorpio", "Sagittarius", "Capricorn", "Aquarius", "Pisces"};
double SPH_LAT = 51.4779, SPH_LON = 0;       // Greenwich; the firmware sets them from config.h

static uint8_t *ARENA; static size_t used; static uint32_t gen;
static volatile uint8_t ready[SPH_N]; static volatile int asked = -1;
static void *grab(size_t n) { void *p = ARENA + used; used += (n + 63) & ~(size_t)63; return used <= SPH_ARENA ? p : NULL; }
size_t sphere_used(void) { return used; }

static inline float cl(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static inline float sm(float a, float b, float x) { x = cl((x - a) / (b - a), 0, 1); return x * x * (3 - 2 * x); }
static inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
static inline uint32_t rgb(float r, float g, float b) { return (uint32_t)(cl(r, 0, 1) * 255 + .5f) << 16 | (uint32_t)(cl(g, 0, 1) * 255 + .5f) << 8 | (uint32_t)(cl(b, 0, 1) * 255 + .5f); }
static inline uint16_t p565(float r, float g, float b) { return (uint16_t)((int)(cl(r, 0, 1) * 31 + .5f) << 11 | (int)(cl(g, 0, 1) * 63 + .5f) << 5 | (int)(cl(b, 0, 1) * 31 + .5f)); }
typedef struct { float t, r, g, b; } stop_t;
static void ramp(const stop_t *s, int n, float t, float *c) {
    int i = 0; while (i < n - 2 && t > s[i + 1].t) i++; float k = cl((t - s[i].t) / (s[i + 1].t - s[i].t), 0, 1);
    c[0] = mixf(s[i].r, s[i + 1].r, k); c[1] = mixf(s[i].g, s[i + 1].g, k); c[2] = mixf(s[i].b, s[i + 1].b, k);
}
// ---------------- noise ----------------
void (*sphere_rest)(void); static uint32_t beat;
#define BREATHE if (!(++beat & 0x3FFF) && sphere_rest) sphere_rest();      // all the slow work goes through the two noise functions
static inline float h3(int x, int y, int z) { uint32_t n = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)z * 2147483647u; n = (n ^ (n >> 13)) * 1274126177u; return (float)((n ^ (n >> 16)) & 0xFFFF) * (1.f / 65535.f); }
static inline float hn(uint32_t n) { n = (n ^ (n >> 13)) * 1274126177u; return (float)((n ^ (n >> 16)) & 0xFFFF); }
static inline int fl(float x) { int i = (int)x; return i - (x < i); }      // floorf() is a slow library call on the orb
static float vn3(float x, float y, float z) {              // same numbers as eight h3() calls, the products shared
    BREATHE
    int X = fl(x), Y = fl(y), Z = fl(z); x -= X; y -= Y; z -= Z; x = x * x * (3 - 2 * x); y = y * y * (3 - 2 * y); z = z * z * (3 - 2 * z);
    const uint32_t A = 374761393u, B = 668265263u, C = 2147483647u, n = (uint32_t)X * A + (uint32_t)Y * B + (uint32_t)Z * C;
    float a = hn(n), b = hn(n + B), c = hn(n + C), d = hn(n + B + C); a += (hn(n + A) - a) * x; b += (hn(n + A + B) - b) * x; c += (hn(n + A + C) - c) * x; d += (hn(n + A + B + C) - d) * x;
    a += (b - a) * y; c += (d - c) * y; return (a + (c - a) * z) * (1.f / 65535.f);
}
static float fbm(float x, float y, float z, int o) { float s = 0, a = .5f, n = 0; for (int i = 0; i < o; i++) { s += a * vn3(x, y, z); n += a; a *= .5f; x = x * 2.03f + 3.1f; y = y * 2.03f + 1.7f; z = z * 2.03f + 5.3f; } return s / n; }
static inline float hill(float n) { n = 1 - fabsf(2 * n - 1); return n; }
// noise that closes on itself after px cells across
static float vp2(float x, float y, int px, int seed) { BREATHE int X = (int)floorf(x), Y = (int)floorf(y); x -= X; y -= Y; x = x * x * (3 - 2 * x); y = y * y * (3 - 2 * y); int a = ((X % px) + px) % px, b = (a + 1) % px; return mixf(mixf(h3(a, Y, seed), h3(b, Y, seed), x), mixf(h3(a, Y + 1, seed), h3(b, Y + 1, seed), x), y); }
static uint32_t seed_; static float rnd(void) { seed_ = seed_ * 1664525u + 1013904223u; return (seed_ >> 8) * (1.f / 16777216.f); }

// ---------------- color ----------------
INL uint32_t lit(uint32_t c, uint32_t s) { return (((c & 0xFF00FFu) * s >> 8) & 0xFF00FFu) | (((c & 0xFF00u) * s >> 8) & 0xFF00u); }     // s 0..256
INL uint32_t lit565(uint32_t p, uint32_t s) { return ((p >> 11) * s >> 5) << 16 | (((p >> 5) & 63) * s >> 6) << 8 | ((p & 31) * s >> 5); }
INL uint32_t mix(uint32_t d, uint32_t s, uint32_t a) { return lit(d, 256 - a) + lit(s, a); }
INL uint32_t add(uint32_t a, uint32_t b) {                 // each color stops at full instead of running over
    uint32_t s = (a & 0xFEFEFEu) + (b & 0xFEFEFEu), o = s & 0x1010100u; o -= o >> 8; return (s | o) & 0xFFFFFFu;
}
#define MIX2(a, b) ((((a) ^ (b)) >> 1 & 0x7F7F7Fu) + ((a) & (b)))
// for soft pictures: work out every second pixel, the one between is the average of its neighbours. Always the even ones, so a
// tile redrawn alone comes out the same. P(x) = the color at x; x may be WN (one past the end), every map has that column
#define HALVES(P, s, e) { int x = (s); if (x < (e)) { \
        if (x & 1) { uint32_t a_ = P(x - 1), b_ = P(x + 1); L[x] = MIX2(a_, b_); x++; } \
        if (x < (e)) { uint32_t a_ = P(x); for (; x + 1 < (e); x += 2) { uint32_t b_ = P(x + 2); L[x] = a_; L[x + 1] = MIX2(a_, b_); a_ = b_; } if (x < (e)) L[x++] = a_; } } }

PSRAM_BSS static uint8_t WAVE[256]; static void waves(void) { if (!WAVE[64]) for (int i = 0; i < 256; i++) WAVE[i] = (uint8_t)(127.5f - 127.5f * cosf(i / 256.f * PI2)); }
// ---------------- where each pixel looks ----------------
// ONE map for every ball. A ball that leans toward us (no roll) is the same left and right, so half of it is kept: G[y][i] is
// the pixel i to the right of the middle: height z of the glass 0..255 in the top byte, row of the surface picture from bit 13,
// 13 bits of turn below it. Left half: the turn counts the other way. Turning a ball is one addition; the bits below a picture's
// own width make neighbours step at different moments, so slow turns stay smooth
#define GP (HW + 1)
#define TILT (15 * DEG)
static uint32_t *G;
#define GROW const uint32_t *g = G + (size_t)y * GP;
#define GK(x) ((x) < HW ? g[HW - 1 - (x)] : g[(x) - HW])
#define TURN(x, k, r) ((x) < HW ? (r) - (k) : (r) + (k))   // only the low 13 bits count
// the big sheets lie in blocks of 8 x 8, one memory line each: a pixel row runs slantwise over a ball, so it mostly stays in lines it already has
#define AT8(k, t) ((((k) & 0x3F0000u) >> 3) | ((t) & 0x1FC0u) | (((k) >> 13 & 7) << 3) | ((t) >> 3 & 7))      // 1024 x 512
#define AT8C(k, t) ((((k) & 0x3E0000u) >> 4) | ((t) & 0x1FC0u) | (((k) >> 14 & 7) << 3) | ((t) >> 3 & 7))     // 1024 x 256
#define AT8H(k, t) ((((k) & 0x3F0000u) >> 4) | ((t) & 0xFC0u) | (((k) >> 13 & 7) << 3) | ((t) >> 3 & 7))      // 512 x 512, coming round twice
#define IN8(u, v) ((((v) & 0x1F8u) << 9) | (((u) & 0x1F8u) << 3) | (((v) & 7) << 3) | ((u) & 7))              // the same, by column and row
#define AT4(k, t) ((((k) & 0x3FC000u) >> 6) | (((t) & 0xFFFu) >> 4))       // 256 x 256, coming round twice
static int g_open(void) {
    if (G) return 0; uint32_t *m = grab((size_t)GP * WN * 4); if (!m) return -1; const float ct = cosf(TILT), st = sinf(TILT);
    for (int y = 0; y < WN; y++) for (int i = 0; i < GP; i++) {
        float a = (i + .5f) / R0, b = -(y + .5f - PC) / R0, d2 = a * a + b * b; if (d2 > 1) { float k = 1 / sqrtf(d2); a *= k; b *= k; d2 = 1; }
        float z = sqrtf(1 - d2), yy = b * ct + z * st, zz = -b * st + z * ct, lon = atan2f(a, zz) / PI2, v = (.5f - asinf(cl(yy, -1, 1)) / 3.14159265f) * 512;
        m[y * GP + i] = (uint32_t)(int)(z * 255 + .5f) << 24 | (uint32_t)(int)cl(v, 0, 511) << 13 | ((uint32_t)(int)(lon * 8192) & 8191);
    }
    G = m; return 0;
}
// a surface that comes round twice in a turn: the two sides are never seen together, and it takes half the memory
static void on_half(int u, int v, int W, int H, float *p) { float lo = (u + .5f) / W * PI2, la = (.5f - (v + .5f) / H) * 3.14159265f, c = .5f * cosf(la); p[0] = c * sinf(lo); p[1] = sinf(la); p[2] = c * cosf(lo); }
// W x H sheet, smoothly doubled into 2W x 2H. In place: the small sheet waits in the last quarter, the writing never catches the reading. Closes on itself across
static void twice(uint8_t *o, int W, int H) {
    uint8_t a[256], b[256]; const uint8_t *s = o + 3 * W * H;
    for (int j = 0; j < H; j++) {
        memcpy(a, s + j * W, W); memcpy(b, s + (j < H - 1 ? j + 1 : j) * W, W); uint8_t *d = o + j * 4 * W, *e = d + 2 * W;
        for (int u = 0; u < W; u++) { int n = u + 1 < W ? u + 1 : 0; d[2 * u] = a[u]; d[2 * u + 1] = (uint8_t)((a[u] + a[n]) >> 1); e[2 * u] = (uint8_t)((a[u] + b[u]) >> 1); e[2 * u + 1] = (uint8_t)((a[u] + a[n] + b[u] + b[n]) >> 2); }
    }
}
PSRAM_BSS static uint8_t T8[4096];
static void blocks(uint8_t *o) { for (int j = 0; j < 512; j += 8, o += 4096) { memcpy(T8, o, 4096); for (int u = 0; u < 512; u++) for (int i = 0; i < 8; i++) o[(u >> 3) << 6 | i << 3 | (u & 7)] = T8[i << 9 | u]; if (sphere_rest) sphere_rest(); } }      // a 512 x 512 sheet into its blocks
static uint32_t turn(double now, double period) { double f = fmod(now / period, 1.0); if (f < 0) f += 1; return (uint32_t)(f * 8192) & 8191; }
static inline uint32_t stamp(double now) { return gen + (uint32_t)(fmod(now, 4e6) * 1000); }
static void two_phase(double now, double T, uint32_t *a, uint32_t *b, float *pa, float *pb) {        // things flow for ever: two copies, half a period apart, each fading out before it is stretched thin
    double f = fmod(now / T, 1.0), g = fmod(f + .5, 1.0); *pa = (float)f - .5f; *pb = (float)g - .5f; float w = 1 - fabsf(2 * (float)f - 1); w = w * w * (3 - 2 * w); *a = (uint32_t)(w * 256 + .5f); *b = 256 - *a;
}

// ================ 1. black hole ================
// Real light paths around a black hole (Schwarzschild, u'' = 3u^2 - u, mass = 1): each pixel's ray is followed to where it
// crosses the tilted disc, once or twice. That is what bends the far side of the disc up over the shadow
#define BH_S 19.6f                                         // panel px per unit of mass: shadow radius 5.196 x this
#define BH_IN 5.4f
#define BH_OUT 13.6f
#define BH_NB 288
#define BH_NP 400
static struct { uint32_t *m, *pal; uint8_t *t; } B;        // m: every second pixel across
PSRAM_BSS static uint32_t RS[128], RS2[128]; static uint32_t bh_a, bh_b;
static int bh_open(void) {
    B.m = grab(GP * WN * 4); B.t = grab(512 * 128); B.pal = grab(64 * 128 * 4); size_t keep = used; float *U = grab((size_t)BH_NB * BH_NP * 4); if (!U) return -1;
    const float dp = PI2 * 1.32f / BH_NP;                  // how far round the hole a ray is followed
    for (int i = 0; i < BH_NB; i++) {
        float b = .35f + i * .05f, u = 0, v = 1 / b; int dead = 0; if (!(i & 15) && sphere_rest) sphere_rest();
        for (int k = 0; k < BH_NP; k++) {
            U[i * BH_NP + k] = dead ? dead == 1 ? 9.f : 0.f : u; if (dead) continue;
            for (int q = 0; q < 4; q++) { float h = dp / 4, um = u + v * h / 2, vm = v + (3 * u * u - u) * h / 2; v += (3 * um * um - um) * h; u += vm * h; }
            if (u > .5f) dead = 1; else if (u <= 0) dead = 2;                                    // fell in / flew off
        }
    }
    const float inc = 77.5f * DEG, ci = cosf(inc), si = sinf(inc), roll = -9 * DEG;
    for (int y = 0; y < WN; y++) { if (!(y & 7) && sphere_rest) sphere_rest(); for (int i = 0; i < GP; i++) {
        float X0 = (2 * i + .5f - PC) / BH_S, Y0 = -(y + .5f - PC) / BH_S, X = X0 * cosf(roll) + Y0 * sinf(roll), Y = -X0 * sinf(roll) + Y0 * cosf(roll), b = sqrtf(X * X + Y * Y), ca = Y / (b + 1e-6f), sa = X / (b + 1e-6f);
        float psi = atan2f(-ci, si * ca); if (psi < 0) psi += 3.14159265f; float best = 0, br = 0, bp = 0, bi = (b - .35f) / .05f; if (bi < 0) bi = 0; int i0 = (int)bi; float fb = bi - i0;
        if (i0 < BH_NB - 1) for (int n = 0; n < 2; n++, psi += 3.14159265f) {
            float k = psi / dp; int k0 = (int)k; if (k0 >= BH_NP - 1) break; float fk = k - k0; const float *q = U + i0 * BH_NP + k0;
            if (q[0] > 1 || q[1] > 1 || q[BH_NP] > 1 || q[BH_NP + 1] > 1) { if (b < 5.0f) break; continue; }
            float u = mixf(mixf(q[0], q[1], fk), mixf(q[BH_NP], q[BH_NP + 1], fk), fb); if (u < 1 / 40.f) continue; float r = 1 / u; if (n && b < 5.62f) break; if (r < BH_IN || r > BH_OUT + 2) continue;
            // orbital speed: the side coming at us is brighter and hotter, the side leaving us dimmer and redder
            float gg = sqrtf(1 - 3 / r) / (1 + powf(r, -1.5f) * b * si * sa), e = sm(BH_IN, BH_IN + .55f, r) * (1 - sm(BH_OUT - 3.5f, BH_OUT + 1.9f, r)), I = e * powf(cl(gg * 1.22f, 0, 1.6f), 1.30f) * (.42f + .66f * powf(BH_IN / r, 1.3f));
            // where on the disc: angle of the crossing in the disc's own plane
            float cp = cosf(psi), sp = sinf(psi), px = sp * sa, py = cp * si - sp * ca * ci; if (I > best) { best = I; br = r; bp = atan2f(py, px); if (n == 0 && I > .10f) break; }
        }
        if (best < .16f && b > 5.35f) {                    // everywhere else: thin dust falling in from far out, all the way to the edge of the glass
            float d = .13f + .10f * expf(-(b - 5.35f) * .34f); if (d > best) { best = d; br = BH_IN + cl((b - 5.3f) / 6.7f, 0, 1) * (BH_OUT + 1.9f - BH_IN); bp = atan2f(Y, X); }
        }
        int T = (int)(cl(best, 0, 1) * 63 + .5f), ri = (int)((br - BH_IN) / (BH_OUT + 2 - BH_IN) * 127);
        B.m[y * GP + i] = T < 1 ? 0 : (uint32_t)T << 24 | (uint32_t)cl(ri, 0, 127) << 13 | ((uint32_t)(int)((bp / PI2 + 1) * 8192) & 8191);
    } }
    for (int r = 0; r < 128; r++) for (int a = 0; a < 512; a++) {                                   // hot gas pulled into streaks along its orbit; the pattern comes round twice
        float u = a / 512.f, v = r / 128.f, w = vp2(u * 5, v * 5, 5, 3) * .9f, n = .44f * vp2(u * 7 + w, v * 15 + w, 7, 1) + .30f * vp2(u * 17, v * 38 + w * 3, 17, 2) + .26f * vp2(u * 45, v * 64, 45, 4);
        B.t[r << 9 | a] = (uint8_t)(sm(.20f, .82f, n) * 127);
    }
    static const stop_t K[] = {{0, 0, 0, 0}, {.10f, .13f, .020f, .002f}, {.26f, .50f, .13f, .012f}, {.42f, .94f, .42f, .05f}, {.58f, 1, .70f, .24f}, {.74f, 1, .90f, .62f}, {.88f, 1, .98f, .90f}, {1, .93f, .98f, 1}};
    for (int t = 0; t < 64; t++) for (int n = 0; n < 128; n++) { float c[3], q = n / 127.f, x = t / 63.f; ramp(K, 8, x * (.40f + .70f * q), c); float s = .62f + .46f * q; B.pal[t << 7 | n] = rgb(c[0] * s, c[1] * s, c[2] * s); }
    used = keep; return 0;
}
static void bh_row(int y, uint32_t *L, int x0, int x1) {
    const uint32_t *m = B.m + (size_t)y * GP, *p = B.pal; const uint8_t *t = B.t; uint32_t A = bh_a, Bw = bh_b;
#define BHP(x) ({ uint32_t k = m[(x) >> 1], c = 0; if (k) { uint32_t r = (k >> 13) & 127; c = p[(k >> 24) << 7 | (t[r << 9 | ((k + RS[r]) & 4095) >> 3] * A + t[r << 9 | ((k + RS2[r]) & 4095) >> 3] * Bw) >> 8]; } c; })
    HALVES(BHP, x0, x1)
}
static int bh_build(nx_rec_t *r, const sph_view_t *v) {
    float pa, pb; two_phase(v->now, 12, &bh_a, &bh_b, &pa, &pb); double base = v->now * 8192 / 24.0;
    for (int i = 0; i < 128; i++) { float R = BH_IN + i * (BH_OUT + 2 - BH_IN) / 127, w = 2.35f * powf(BH_IN / R, 1.5f) * 8192; RS[i] = (uint32_t)(int64_t)(-base - w * pa + 1e9) & 8191; RS2[i] = (uint32_t)(int64_t)(-base - w * pb + 1365 + 1e9) & 8191; }
    nx_field(r, bh_row, stamp(v->now), PC, PC, 0, 233, v->a); r->op[r->nops - 1].mode = 1;
    const float R = 5.27f * BH_S; nx_ring(r, PC, PC, R, 3.6f, -89, 192, 0xFFB45E, .30f * v->a); nx_ring(r, PC, PC, R, 1.1f, -89, 192, 0xFFF1D8, .80f * v->a);      // light caught circling the hole
    return 25;
}

// ================ 7. nebula  ================
PSRAM_BSS static struct { uint8_t *t; uint16_t *f; uint32_t *pal; uint8_t w[256]; } N; static int ne_oa, ne_ob; static uint32_t ne_a, ne_b, ne_r;
static int ne_open(void) {
    if (g_open()) return -1; N.f = grab(256 * 256 * 2); N.pal = grab(16 * 128 * 4); uint8_t *T = grab(512 * 512); if (!T) return -1;
    for (int v = 0; v < 256; v++) for (int u = 0; u < 256; u++) {
        float p[3]; on_half(u, v, 256, 256, p); float a = fbm(p[0] * 1.9f + 5, p[1] * 1.9f, p[2] * 1.9f, 3) - .5f, b = fbm(p[0] * 1.9f, p[1] * 1.9f + 17, p[2] * 1.9f, 3) - .5f, x = p[0] + a * 1.5f, y = p[1] * 1.35f + b * 1.5f, z = p[2] + (a - b) * .8f;
        float n = fbm(x * 2.6f, y * 2.6f, z * 2.6f, 5), k = hill(fbm(x * 3.6f + 40, y * 3.6f, z * 3.6f, 4)), l = powf(cl(k * 1.06f - .05f, 0, 1), 9); T[3 * 65536 + (v << 8 | u)] = (uint8_t)(cl(sm(.28f, .80f, n) * .74f + l * .40f, 0, 1) * 255);
    }
    // which way it streams here: round the hills of a slow noise, so it curls and never bunches up. The hills wait in the first
    // quarter of the sheet's own memory until it is doubled
    { float *W = (float *)(void *)T; for (int v = 0; v < 128; v++) for (int u = 0; u < 128; u++) { float p[3]; on_half(u, v, 128, 128, p); W[v << 7 | u] = fbm(p[0] * 1.55f + 71, p[1] * 1.55f, p[2] * 1.55f, 2); }
#define PSI(i, j) (W[((j) < 0 ? 0 : (j) > 127 ? 127 : (j)) << 7 | ((i) & 127)])
    for (int v = 0; v < 256; v++) for (int u = 0; u < 256; u++) {
        int i = u >> 1, j = v >> 1, i2 = i + (u & 1), j2 = j + (v & 1); float cu = (PSI(i, j + 2) - PSI(i, j - 2) + PSI(i2, j2 + 2) - PSI(i2, j2 - 2)) * .375f, cv = (PSI(i - 2, j) - PSI(i + 2, j) + PSI(i2 - 2, j2) - PSI(i2 + 2, j2)) * .375f, la = (.5f - (v + .5f) / 256) * 3.14159265f, s = sm(.05f, .55f, cosf(la)) / fmaxf(cosf(la), .4f);
        cu = cl(cu * 1050 * s, -127, 127); cv = cl(cv * 1050 * s, -127, 127); int h = (int)cl((cu + cv + 30) / 16 + 7, 0, 15); N.f[v << 8 | u] = (uint16_t)((uint32_t)h << 12 | ((uint32_t)(int)(cv / 4) & 63) << 6 | ((uint32_t)(int)(cu / 4) & 63));      // hue, then the two ways, 4 turns to the step
    } }
    twice(T, 256, 256);
    // cyan, blue, violet, gold: the hues lie next to each other so the clouds melt into one another
    static const float HUE[6][3] = {{.03f, .95f, 1}, {.08f, .50f, 1}, {.42f, .20f, 1}, {.80f, .16f, .95f}, {1, .36f, .42f}, {1, .74f, .22f}};
    for (int h = 0; h < 16; h++) for (int n = 0; n < 128; n++) {
        float q = cl(n / 127.f * 1.16f, 0, 1), f = h / 15.f * 4.999f; int i = (int)f; f -= i; float e = powf(q, 1.45f), w = sm(.72f, 1, q), c[3]; for (int j = 0; j < 3; j++) c[j] = mixf(mixf(HUE[i][j], HUE[i + 1][j], f), 1, w * .62f) * (e * 1.18f) + (j == 2 ? .060f : j == 0 ? .020f : .006f) * (1 - q); N.pal[h << 7 | n] = rgb(c[0], c[1], c[2]);
    }
    for (int i = 0; i < 256; i++) { float z = i / 255.f; N.w[i] = (uint8_t)(255 * (.34f + .66f * powf(z, .55f))); }
    blocks(T); __sync_synchronize(); N.t = T; return 0;
}
INL uint32_t ne_px(uint32_t k, uint32_t t, const uint16_t *fl, const uint8_t *tx, const uint32_t *p, int oa, int ob, uint32_t A, uint32_t Bw) {
    uint32_t i = k >> 13 & 511, j = t >> 3 & 511, f = fl[j >> 1 | (i >> 1) << 8]; int u = (int32_t)(f << 26) >> 26, v = (int32_t)(f << 20) >> 26, d = (int)(k & 3) << 3;      // d: neighbours round differently, so the stream has no steps
#define NEAT(o) ({ uint32_t v_ = i + (uint32_t)((v * (o) + d) >> 5), u_ = j + (uint32_t)((u * (o) + d) >> 5); tx[IN8(u_, v_)]; })
    uint32_t a = NEAT(oa), b = NEAT(ob); return p[(f >> 12) << 7 | ((a * A + b * Bw) >> 8) * N.w[k >> 24] >> 9];
}
static void ne_row(int y, uint32_t *L, int x0, int x1) {
    GROW const uint32_t *p = N.pal; const uint8_t *tx = N.t; const uint16_t *fl = N.f; int oa = ne_oa, ob = ne_ob; uint32_t A = ne_a, Bw = ne_b, r = ne_r;
#define NEP(x) ({ uint32_t k = GK(x); ne_px(k, TURN(x, k, r), fl, tx, p, oa, ob, A, Bw); })
    HALVES(NEP, x0, x1)
}
static void stars(nx_rec_t *r, int n, uint32_t seed, float keep, double now, double drift, float a) {       // near stars slide over the clouds at their own speeds: that is the depth
    seed_ = seed;
    for (int i = 0; i < n; i++) {
        float la = asinf(rnd() * 1.8f - .9f), sp = .5f + 1.5f * rnd(), lo = rnd() * PI2 + (float)fmod(now / drift * sp, 1) * PI2, b = rnd(), s = .6f + 1.5f * b * b, k = .35f + .65f * b, z = cosf(la) * cosf(lo); uint32_t c = rnd() < .3f ? 0xFFE3C2 : rnd() < .5f ? 0xBFDFFF : 0xFFFFFF;
        if (z < .08f) continue; float x = PC + cosf(la) * sinf(lo) * 231, y = PC - sinf(la) * 231; if (hypotf(x - PC, y - PC) < keep) continue;
        k *= sm(.08f, .3f, z); if (i % 3 == 0) k *= .55f + .45f * sinf((float)fmod(now * (1.4 + b * 2), PI2) + i); nx_disc(r, x, y, s, c, k * a); if (b > .86f) nx_glow(r, x, y, 9, c, .40f * k * a);
    }
}
static int ne_build(nx_rec_t *r, const sph_view_t *v) {
    float pa, pb; two_phase(v->now, 8, &ne_a, &ne_b, &pa, &pb); ne_oa = (int)(pa * 256 * .46f); ne_ob = (int)(pb * 256 * .46f); ne_r = turn(v->now, 70);
    nx_field(r, ne_row, stamp(v->now), PC, PC, 0, 233, v->a); r->op[r->nops - 1].mode = 1;
    stars(r, 74, 91, 0, v->now, 150, v->a);
    return 25;
}

// ================ 2. the plasma globe ================
// Indigo gas glowing out to the glass, a white-hot ball in the middle, seven bolts feeling their way to the rim. The gas and the
// bolts' soft light are worked out on a 4 px grid and smoothed in between; the bright threads are drawn on top, pixel by pixel
#define PLC 118                                            // one cell per 4 x 4 px
#define PLH 60                                             // the bolts' soft light: one cell per 8 x 8 px, it has no detail finer than that
#define PL_N 7
#define PL_K 18                                            // steps from the ball to the glass
#define PL_SEG 480
#define PL_LNK 3000
#define PL_REACH 4.2f                                      // px from the middle of a bolt to where its light ends; forks and sparks are thinner
typedef struct { float x, y, tx, ty, itx, inx, ny, l, R, s; int16_t y0, y1; uint16_t k; } pls_t;       // one straight piece: start, direction, 1 / its two x parts, the normal's y part, length, reach, table steps a px, rows, strength
typedef struct { uint16_t seg; int16_t next; } pll_t;
PSRAM_BSS static struct { uint32_t *c, *pal; uint16_t *at; uint8_t *h, *n; pls_t *sg; pll_t *lk; int16_t band[30]; int nsg, nlk; uint8_t lut[256]; uint32_t hot[256]; uint8_t kern[2][16][121], base[128], core[128], now_[128], gl_[128], shade[128]; float en[PL_K + 1], arch[PL_K + 1]; uint32_t done[PLC], gas[PLC], fr, o1, o2, tn; double t; int all, names; } P;
static int pl_open(void) {
    P.c = grab(PLC * PLC * 4); P.pal = grab(32 * 128 * 4); P.at = grab(PLC * PLC * 2); P.h = grab(PLH * PLH); P.n = grab(128 * 256); P.sg = grab(sizeof(pls_t) * PL_SEG); P.lk = grab(sizeof(pll_t) * PL_LNK); if (!P.lk) return -1;
    for (int j = 0; j < PLC; j++) for (int i = 0; i < PLC; i++) {
        float X = i * 4 - PC, Y = j * 4 - PC, r = sqrtf(X * X + Y * Y), a = atan2f(Y, X) / PI2 + .5f; int o = j * PLC + i, rr = (int)(r * 126 / 240); if (rr > 127) rr = 127; P.at[o] = (uint16_t)(rr << 8 | ((int)(a * 256) & 255));
    }
    for (int i = 0; i < 128; i++) { float r = (i + .5f) * 240 / 126; P.base[i] = (uint8_t)(255 * cl(.50f + .40f * expf(-r * r / (2 * 62 * 62)) + .62f * powf(sm(100, 236, r), 1.7f), 0, 1)); P.core[i] = (uint8_t)(235 * cl(expf(-r * r / (2 * 24 * 24)) + .42f * expf(-r * r / (2 * 52 * 52)), 0, 1)); }
    for (int i = 0; i < 128; i++) P.shade[i] = (uint8_t)(255 * (.20f + .80f * sm(46, 124, (i + .5f) * 240 / 126)));
    for (int k = 0; k <= PL_K; k++) { float q = k / (float)PL_K; P.en[k] = sm(0, .22f, q) * (1 - sm(.80f, 1, q)); P.arch[k] = .55f * sinf(q * 3.14159f); }
    for (int v = 0; v < 128; v++) for (int u = 0; u < 256; u++) {                                   // the gas: long wisps running outward. It closes on itself both ways
        float w = v / 128.f, q[2]; for (int k = 0; k < 2; k++) { float y = (v + k * 128) / 128.f, b = vp2(u / 256.f * 7, y * 3, 7, 11) * 1.5f, e = hill(vp2(u / 256.f * 17 + b, y * 2.4f, 17, 12)); q[k] = .58f * e * e + .26f * vp2(u / 256.f * 34 + b * 2, y * 5, 34, 13) + .22f * vp2(u / 256.f * 5 + b, y * 2, 5, 14); }
        P.n[v << 8 | u] = (uint8_t)(255 * sm(.10f, .92f, mixf(q[1], q[0], w)));
    }
    static const stop_t A[] = {{0, .010f, .004f, .045f}, {.25f, .060f, .010f, .24f}, {.50f, .19f, .020f, .56f}, {.75f, .39f, .035f, .84f}, {1, .74f, .09f, 1}};
    static const stop_t H[] = {{0, 0, 0, 0}, {.22f, .24f, .010f, .50f}, {.48f, .86f, .05f, .84f}, {.72f, 1, .26f, .94f}, {.88f, 1, .66f, 1}, {1, 1, .95f, 1}};
    for (int a = 0; a < 32; a++) for (int h = 0; h < 128; h++) { float c[3], d[3]; ramp(A, 5, a / 31.f, c); ramp(H, 6, h / 127.f, d); P.pal[a << 7 | h] = rgb(1 - (1 - c[0]) * (1 - d[0]), 1 - (1 - c[1]) * (1 - d[1]), 1 - (1 - c[2]) * (1 - d[2])); }
    static const stop_t T[] = {{0, 0, 0, 0}, {.30f, .10f, .24f, .42f}, {.62f, .10f, .70f, .86f}, {.86f, .50f, 1, 1}, {1, 1, 1, 1}};
    // a thread by its strength: top byte = how much of the gas it hides, the rest = its own light, which never adds up past full
    for (int i = 0; i < 256; i++) { float c[3], d = i / 255.f * PL_REACH, d2 = d * d; ramp(T, 5, i / 255.f, c); float al = cl(i / 255.f * 1.35f, 0, 1); P.hot[i] = (uint32_t)(al * 255) << 24 | rgb(fminf(c[0], al - .004f), fminf(c[1], al - .004f), fminf(c[2], al - .004f)); P.lut[i] = (uint8_t)(255 * cl(cl(2.0f - d, 0, 1) + .66f * expf(-d2 / 7) - .66f * expf(-PL_REACH * PL_REACH / 7), 0, 1)); }
    for (int k = 0; k < 2; k++) for (int q = 0; q < 16; q++) for (int j = 0; j < 11; j++) for (int i = 0; i < 11; i++) {      // a soft dot of light, for 4 x 4 places inside a cell
        const float dx = i - 5 - ((q & 3) - 1.5f) / 4, dy = j - 5 - ((q >> 2) - 1.5f) / 4, d2 = dx * dx + dy * dy, m = k ? 28 : 11.5f, w = 2 * (k ? 1.7f * 1.7f : 1.2f * 1.2f); P.kern[k][q][j * 11 + i] = (uint8_t)(255 * (k ? .95f : .38f) * cl(expf(-d2 / w) - expf(-m / w), 0, 1)); }
    return 0;
}
static void pl_soft(float x, float y, int k, uint32_t amt) {   // light added so that it only ever nears full
    const int X = (int)(x * .5f + 2), Y = (int)(y * .5f + 2), cx = X >> 2, cy = Y >> 2, r = k ? 5 : 3; const uint8_t *q = P.kern[k][(Y & 3) << 2 | (X & 3)];
    int a = cx < r ? -cx : -r, b = cx + r >= PLH ? PLH - 1 - cx : r, c = cy < r ? -cy : -r, d = cy + r >= PLH ? PLH - 1 - cy : r;
    for (int j = c; j <= d; j++) { uint8_t *o = P.h + (cy + j) * PLH + cx; const uint8_t *w = q + (j + 5) * 11 + 5; for (int i = a; i <= b; i++) { uint32_t e = w[i] * amt >> 8, u = o[i]; o[i] = (uint8_t)(u + ((255 - u) * e >> 8)); } }
}
static inline void pl_sc(float a, float *s, float *c) {        // sine and cosine to 0.0002, a fifth of a hair at the glass, without the library
    a *= 1 / (PI2 / 4); int q = fl(a + .5f); a -= q; const float b = a * a, S = a * (1.570795f + b * (-.645921f + b * .079488f)), C = 1 + b * (-1.233669f + b * (.253570f - b * .020400f));
    switch (q & 3) { case 0: *s = S; *c = C; break; case 1: *s = C; *c = -S; break; case 2: *s = -S; *c = -C; break; default: *s = -C; *c = S; } }
static void pl_thread(float x0, float y0, float x1, float y1, float R, float k) {
    if (P.nsg >= PL_SEG || k < .03f) return; float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy); if (l < .1f) return; dx /= l; dy /= l;
    const float by = R * fabsf(dx) + 1.4f * fabsf(dy); int r0 = (int)((y0 < y1 ? y0 : y1) - by), r1 = (int)((y0 < y1 ? y1 : y0) + by) + 1; if (r0 < 0) r0 = 0; if (r1 > WN - 1) r1 = WN - 1; if (r0 > r1) return;       // 1.4 px over each end closes the joints
    P.sg[P.nsg] = (pls_t){x0, y0, dx, dy, 1 / (fabsf(dx) < 1e-4f ? 1e-4f : dx), 1 / (fabsf(dy) < 1e-4f ? 1e-4f : dy), -dx, l, R, 255 / R, (int16_t)r0, (int16_t)r1, (uint16_t)(256 * cl(k, 0, 1))};
    for (int b = r0 >> 4; b <= r1 >> 4 && P.nlk < PL_LNK; b++) { P.lk[P.nlk] = (pll_t){(uint16_t)P.nsg, P.band[b]}; P.band[b] = (int16_t)P.nlk++; } P.nsg++;
}
// even rows only (soft): gas in the high half of a word, the bolts' light in the low half, both stepped at once. Every second
// pixel is read from the grid, the one between is the average of its neighbours (as in HALVES)
#define PLV(i) (((a[i] * g + b[i] * f) >> 2) & 0x3FFF3FFFu)
#define PLP(w) ({ uint32_t w_ = (w); p[(w_ >> 27) << 7 | ((w_ >> 9) & 127)]; })
// one row of the grid, worked out by whichever core needs it first (both would write the same). The gas itself streams about 2 px a
// frame, so its rows take turns, every second one each frame (by age, so a frame that was prepared but never drawn leaves no gap); the bolts' light is new every frame
static void pl_cells(int j) {
    if (__atomic_load_n(&P.done[j], __ATOMIC_ACQUIRE) == P.fr) return; const uint16_t *at = P.at + j * PLC; const uint8_t *ha = P.h + (j >> 1) * PLH, *hb = ha + (j & 1) * PLH; uint32_t *c = P.c + j * PLC;
#define PLL(i) ({ int k_ = (i) >> 1; uint32_t v_ = ha[k_] + hb[k_]; (i) & 1 ? (v_ + ha[k_ + 1] + hb[k_ + 1]) >> 2 : v_ >> 1; })
    if (P.all || ((P.fr ^ (uint32_t)j) & 1) || P.fr - P.gas[j] >= 2) { P.gas[j] = P.fr; for (int i = 0; i < PLC; i++) {
        uint32_t q = at[i], rr = q >> 8; if (rr == 127) continue; uint32_t an = q & 255, m = P.n[((rr + P.o1) & 127) << 8 | ((an + P.tn) & 255)] + P.n[((rr + P.o2) & 127) << 8 | ((an + 97 - P.tn) & 255)], g = P.gl_[rr] * (108 + (m * 3 >> 3)) >> 8, h = PLL(i); h += (255 - h) * P.now_[rr] >> 8;
        c[i] = (g > 244 ? 244 : g) << 16 | (h > 250 ? 250 : h);
    } } else for (int i = 0; i < PLC; i++) { uint32_t rr = at[i] >> 8; if (rr == 127) continue; uint32_t h = PLL(i); h += (255 - h) * P.now_[rr] >> 8; c[i] = (c[i] & 0xFF0000) | (h > 250 ? 250 : h); }
    __atomic_store_n(&P.done[j], P.fr, __ATOMIC_RELEASE);
}
static void pl_row(int y, uint32_t *L, int x0, int x1) {
    pl_cells(y >> 2); pl_cells((y >> 2) + 1);
    const uint32_t *a = P.c + (y >> 2) * PLC, *b = a + PLC, *p = P.pal; const uint32_t f = (uint32_t)(y & 3) * 64, g = 256 - f, D0 = y & 2 ? 1664u << 16 | 416 : 128u << 16 | 32, D1 = y & 2 ? 640u << 16 | 160 : 1152u << 16 | 288;
#define PLX(x) ({ int i_ = (x) >> 2; uint32_t q_ = PLV(i_); (x) & 2 ? PLP((q_ + PLV(i_ + 1)) * 2 + D1) : PLP(q_ * 4 + D0); })
    int x = x0; for (; x < x1 && (x & 3); x++) { if (x & 1) { uint32_t m = PLX(x - 1), n = PLX(x + 1); L[x] = MIX2(m, n); } else L[x] = PLX(x); }
    if (x + 4 <= x1) { int i = x >> 2; uint32_t l = PLV(i), c0 = PLP(l * 4 + D0); for (; x + 4 <= x1; x += 4) { i++; uint32_t n = PLV(i), c1 = PLP((l + n) * 2 + D1), c2 = PLP(n * 4 + D0); L[x] = c0; L[x + 1] = MIX2(c0, c1); L[x + 2] = c1; L[x + 3] = MIX2(c1, c2); l = n; c0 = c2; } }
    for (; x < x1; x++) { if (x & 1) { uint32_t m = PLX(x - 1), n = PLX(x + 1); L[x] = MIX2(m, n); } else L[x] = PLX(x); }
}
static void pl_threads(int y, uint32_t *L, int x0, int x1) {   // where threads meet the brighter one counts, so a joint is no brighter than the thread
    int q = P.band[y >> 4]; if (q < 0) return; uint8_t I[WN + 2] __attribute__((aligned(4))); int lo = x1, hi = x0; const uint8_t *lut = P.lut; const uint32_t *hot = P.hot; memset(I + x0, 0, (size_t)(x1 - x0));
    for (; q >= 0; q = P.lk[q].next) {
        const pls_t *s = &P.sg[P.lk[q].seg]; if (y < s->y0 || y > s->y1) continue;
        // on this row: where it runs, cut to its width and to its two ends
        const float ey = y + .5f - s->y, mid = -ey * s->ny * s->inx, w = s->R * (s->inx < 0 ? -s->inx : s->inx); float a = mid - w, b = mid + w, c = (-1.4f - ey * s->ty) * s->itx, d = (s->l + 1.4f - ey * s->ty) * s->itx; if (c > d) { float t = c; c = d; d = t; } if (c > a) a = c; if (d < b) b = d; if (a >= b) continue;
        a += s->x - .5f; b += s->x - .5f; if (a < x0) a = x0 - .5f; if (b > x1) b = x1; int i0 = (int)(a + 1), i1 = (int)(b + 1); if (i0 < x0) i0 = x0; if (i1 > x1) i1 = x1; if (i0 >= i1) continue; if (i0 < lo) lo = i0; if (i1 > hi) hi = i1;
        const uint32_t k = s->k; const float st = s->ty * s->s; float v = ((i0 + .5f - s->x) * s->ty + ey * s->ny) * s->s;
        for (int x = i0; x < i1; x++, v += st) { int n = (int)v; n = n < 0 ? -n : n; if (n > 255) continue; uint32_t m = lut[n] * k >> 8; if (m > I[x]) I[x] = (uint8_t)m; }
    }
    if (lo < hi) memset(I + hi, 0, (size_t)(-hi & 3)); for (int x = lo; x < hi; x++) { if (!(x & 3)) while (x < hi && !*(const uint32_t *)(const void *)(I + x)) x += 4; if (x < hi && I[x]) { uint32_t h = hot[I[x]]; L[x] = lit(L[x], 255 - (h >> 24)) + (h & 0xFFFFFF); } }
}
static void pl_strike(nx_rec_t *r, float x, float y, float k, float a) {     // where a bolt meets the glass: it spreads along the inside of the rim
    const float ux = (x - PC) / 231, uy = (y - PC) / 231, l = 10 + 16 * k; for (int e = -1; e <= 1; e += 2) { float bx = x - uy * l * e, by = y + ux * l * e, q = 230.5f / sqrtf((bx - PC) * (bx - PC) + (by - PC) * (by - PC)); pl_thread(x, y, PC + (bx - PC) * q, PC + (by - PC) * q, 3.2f, .75f * k); }
    pl_soft(x, y, 1, (uint32_t)(256 * cl(k, 0, 1)));
    nx_glow(r, x, y, 14 + 13 * k, 0x5CF0FF, cl(1.25f * k, 0, 1) * a); nx_disc(r, x, y, 2.6f + 2.2f * k, 0xFFFFFF, cl(k, 0, 1) * a);
}
static inline float under(const sph_view_t *v, float R) { return v->names ? .20f + .80f * sm(46, 124, R) : 1; }
static int pl_build(nx_rec_t *r, const sph_view_t *v) {
    const double t = v->now; const float beat_ = .5f + .5f * sinf((float)fmod(t * 2.3, PI2)), pulse = .86f + .14f * beat_ + .06f * vn3((float)fmod(t * 11, 4096), 2.5f, 5);
    nx_field(r, pl_row, stamp(t), PC, PC, 0, 233, v->a); r->op[r->nops - 1].mode = 1; nx_field(r, pl_threads, stamp(t), PC, PC, 0, 233, v->a);
    const uint32_t pu = (uint32_t)(256 * cl(pulse, 0, 1)); for (int i = 0; i < 128; i++) { uint32_t q = v->names ? P.shade[i] + 1u : 256; P.now_[i] = (uint8_t)((P.core[i] * pu >> 8) * q >> 8); P.gl_[i] = (uint8_t)(P.base[i] * q >> 8); } memset(P.h, 0, PLH * PLH);      // under the clock everything burns low, so its digits stand out without a shade over the picture
    memset(P.band, 0xFF, sizeof P.band); P.nsg = P.nlk = 0; const float tw = (float)fmod(t * 1.1, 4096), tj = (float)fmod(t * 8.5, 4096);
    for (int i = 0; i < PL_N; i++) {
        // each bolt holds on to one spot, creeping along the glass, then lets go and strikes somewhere else: every 1.6 to 3.2 s, each on its own clock
        const double T = 1.6 + .27 * i, c = floor(t / T + i * .37); const float age = (float)((t / T + i * .37 - c) * T); const int n = (int)fmod(c, 1e6);
        const float grow = sm(0, .11f, age), flash = age < .11f ? 0 : expf(-(age - .11f) * 5.5f), slot = PI2 / PL_N, own = i * slot + (float)fmod(t / 47, 1) * PI2;
        const float tip = own + (h3(n, i, 41) - .5f) * slot * .84f + (vn3(tw * .55f, i * 7.3f, 9) - .5f) * .34f, root = own + (h3(n, i, 41) - .5f) * slot * .5f, side = (h3(n, i, 42) - .5f) * 74, lum = (.80f + .26f * vn3(tj * 1.7f, i * 3.1f, 4)) * (.92f + .4f * flash);
        float px[PL_K + 1], py[PL_K + 1], sa, ca; int upto = 0;
        for (int k = 0; k <= PL_K; k++) {
            float s = k / (float)PL_K, R = 17 + (231 - 17) * s, w = under(v, R), an = root + (tip - root) * s, off = P.en[k] * (side * P.arch[k] + (vn3(s * 3.2f + i * 9, tw * 1.6f, i + 20) - .5f) * 58 + (vn3(k * .93f + i * 31, tj, 21) - .5f) * 24); pl_sc(an, &sa, &ca);
            px[k] = PC + ca * R - sa * off; py[k] = PC + sa * R + ca * off; if (s <= grow + .001f) upto = k;
            if (k && k <= upto) { pl_thread(px[k - 1], py[k - 1], px[k], py[k], PL_REACH, lum * w * (1 - .22f * s)); pl_soft(px[k], py[k], 0, (uint32_t)(256 * cl(lum * w, 0, 1))); }
        }
        if (upto < PL_K) continue; pl_strike(r, px[PL_K], py[PL_K], cl(.62f * lum + .55f * flash, 0, 1), v->a);
        for (int b = 0; b < 1 + (h3(n, i, 43) > .42f); b++) {      // it forks on the way out; every fork finds its own spot
            int kb = 6 + (int)(h3(n, i, 44 + b) * 6), m = PL_K - kb; float sg = (b ? -1 : 1) * (h3(n, i, 46) < .5f ? -1 : 1), bt = tip + sg * (.17f + .20f * h3(n, i, 47 + b)) + (vn3(tw * .7f, i * 5.1f + b * 40, 14) - .5f) * .16f, X = px[kb] - PC, Y = py[kb] - PC, R0_ = sqrtf(X * X + Y * Y), a0 = atan2f(Y, X), da = bt - a0; while (da > 3.14159f) da -= PI2; while (da < -3.14159f) da += PI2;
            float qx = px[kb], qy = py[kb], g = sm(.09f, .24f, age);
            for (int k = 1; k <= m; k++) { float s = k / (float)m; if (s > g + .001f) break; float R = R0_ + (231 - R0_) * s, an = a0 + da * sm(-.25f, 1, s), off = sm(0, .25f, s) * (1 - sm(.78f, 1, s)) * (vn3(k * .93f + i * 17 + b * 60, tj, 31) - .5f) * 26; pl_sc(an, &sa, &ca); float x = PC + ca * R - sa * off, y = PC + sa * R + ca * off; pl_thread(qx, qy, x, y, 3.1f, .66f * lum * under(v, R) * (1 - .2f * s)); if (k & 1) pl_soft(x, y, 0, (uint32_t)(150 * cl(lum * under(v, R), 0, 1))); qx = x; qy = y; }
            if (g > .99f) pl_strike(r, qx, qy, cl(.40f * lum + .3f * flash, 0, 1), v->a);
        }
        for (int b = 0; b < 2; b++) { int z = (int)fmod(t * 9 + i * .3 + b * .5, 1e6), kb = 4 + (int)(h3(z, i, 51 + b) * 11); float an = atan2f(py[kb] - PC, px[kb] - PC) + (h3(z, i, 53 + b) - .5f) * 2.4f, l = 9 + 15 * h3(z, i, 55 + b), x = px[kb] + cosf(an) * l, y = py[kb] + sinf(an) * l, a2 = an + (h3(z, i, 57 + b) - .5f) * 2; pl_thread(px[kb], py[kb], x, y, 2.7f, .50f * lum); pl_thread(x, y, x + cosf(a2) * l * .8f, y + sinf(a2) * l * .8f, 2.7f, .32f * lum); }      // sparks that die in the gas
    }
    // the gas streams outward in two sheets at different speeds; then gas and light go into one word a cell
    P.o1 = (uint32_t)(256 - (int)(fmod(t / 5.2, 1) * 128)) & 127; P.o2 = (uint32_t)(256 - (int)(fmod(t / 8.6, 1) * 128)) & 127; P.tn = (uint32_t)(int)(fmod(t / 38, 1) * 256);
    P.all = !P.fr || t < P.t || t - P.t > .15 || P.names != v->names; P.t = t; P.names = v->names; if (!++P.fr) P.fr = 1;      // after a pause every row is new
    if (v->names) nx_glow(r, PC, PC, 44 * pulse, 0x86F2FF, .30f * v->a); else { nx_glow(r, PC, PC, 50 * pulse, 0x86F2FF, .92f * v->a); nx_glow(r, PC, PC, 27 * pulse, 0xFFFFFF, v->a); nx_disc(r, PC, PC, 9.5f * pulse, 0xFFFFFF, v->a); }
    return 25;
}

// ================ 3. the sun ================
static struct { uint8_t *t, *s; uint32_t *pal; } U; static uint32_t su_1, su_2, su_3, su_t;
static int su_open(void) {
    if (g_open()) return -1; U.s = grab(256 * 256); U.pal = grab(32 * 128 * 4); U.t = grab(512 * 512); if (!U.t) return -1;
    for (int v = 0; v < 512; v++) for (int u = 0; u < 512; u++) {                                   // the grain: small bright cells with dark lanes between them, and fine threads
        float p[3]; on_half(u, v, 512, 512, p); float a = vn3(p[0] * 9 + 9, p[1] * 9, p[2] * 9), b = vn3(p[0] * 9, p[1] * 9 + 31, p[2] * 9), x = p[0] + a * .11f, y = p[1] + b * .11f, z = p[2] + (a - b) * .08f;
        float g1 = vn3(x * 19, y * 19, z * 19), g2 = vn3(x * 41 + 7, y * 41, z * 41), h = hill(vn3(x * 11 + 3, y * 11, z * 11)); U.t[v << 9 | u] = (uint8_t)(cl(.50f * g1 + .26f * g2 + .34f * powf(h, 2.2f) - .04f, 0, 1) * 255);
    }
    blocks(U.t);
    for (int v = 0; v < 256; v++) for (int u = 0; u < 256; u++) { float p[3]; on_half(u, v, 256, 256, p); float a = fbm(p[0] * 2.4f + 3, p[1] * 2.4f, p[2] * 2.4f, 3) - .5f, n = fbm(p[0] * 3.1f + a * 2.4f, p[1] * 3.4f + a * 2, p[2] * 3.1f + 8, 4); U.s[v << 8 | u] = (uint8_t)(sm(.24f, .76f, n) * 255); }
    static const stop_t K[] = {{0, .20f, .012f, 0}, {.18f, .56f, .075f, .004f}, {.36f, .90f, .24f, .012f}, {.52f, 1, .45f, .040f}, {.68f, 1, .66f, .13f}, {.84f, 1, .86f, .42f}, {1, 1, .985f, .86f}};
    for (int z = 0; z < 32; z++) for (int n = 0; n < 128; n++) { float c[3], q = (z + .5f) / 32, l = .30f + .70f * powf(q, .50f); ramp(K, 7, cl(n / 127.f * (.62f + .42f * l) + .02f, 0, 1), c); U.pal[z << 7 | n] = rgb(c[0] * (.38f + .62f * l), c[1] * powf(l, 1.25f), c[2] * powf(l, 1.7f)); }      // the edge of the sun is cooler and redder
    return 0;
}
static void su_row(int y, uint32_t *L, int x0, int x1) {
    GROW const uint8_t *t = U.t, *s = U.s; const uint32_t *p = U.pal; const uint32_t r1 = su_1, r2 = su_2, r3 = su_3, tm = su_t;
    // two grains sliding against each other boil; under them slow light wells up in waves (the sheet read as "when", not "how bright")
#define SUP(x) ({ uint32_t k = GK(x), a = t[AT8H(k, TURN(x, k, r1))], b = t[AT8H((k + (37u << 13)), TURN(x, k, r2))], w = s[AT4(k, TURN(x, k, r3))]; int n = (int)(a * 5 + b * 5 + WAVE[(w * 2 + tm) & 255] * 3 + w * 2) - 620; p[(k >> 27) << 7 | (n < 0 ? 0 : n > 2032 ? 127 : n >> 4)]; })
    HALVES(SUP, x0, x1)
}
static int su_build(nx_rec_t *r, const sph_view_t *v) {
    waves();
    su_1 = -turn(v->now, 46) & 8191; su_2 = turn(v->now, 74); su_3 = -turn(v->now, 90) & 8191; su_t = 255 - ((uint32_t)(fmod(v->now / 5.5, 1) * 256) & 255);
    nx_field(r, su_row, stamp(v->now), PC, PC, 0, 233, v->a); r->op[r->nops - 1].mode = 1;
    for (int i = 0; i < 4; i++) {                          // flares: a spot on the surface brightens, bursts into rays, and dies down. Four places, each on its own clock
        double T = 5.5 + i * 1.3, c = floor(v->now / T + i * .41); float f = (float)(v->now / T + i * .41 - c); int n = (int)fmod(c, 1e6); float la = (h3(n, i, 1) - .5f) * 1.9f, lo = (h3(n, i, 2) - .5f) * 2.3f + f * .25f, z = cosf(la) * cosf(lo), x = PC + cosf(la) * sinf(lo) * 226, y = PC - sinf(la) * 226;
        float k = sm(0, .16f, f) * (1 - sm(.42f, .95f, f)), g = 20 + 30 * sm(0, .5f, f); if (k < .02f || z < .15f || hypotf(x - PC, y - PC) < 84) continue; k *= sm(.15f, .4f, z) * v->a;
        nx_glow(r, x, y, g * 1.15f, 0xFFD27A, .85f * k); nx_glow(r, x, y, g * .45f, 0xFFFBEA, k); for (int j = 0; j < 5; j++) { float an = h3(n, i, 5 + j) * 360, ln = g * (.7f + .9f * h3(n, i, 15 + j)); nx_spike(r, x, y, an, ln, 1.6f, 0xFFF0BE, .60f * k); }
    }
    return 25;
}

// ================ 4. the moon ================
static void sun_moon(double epoch, double *ls, double *lm, double *d) {         // ecliptic longitudes, degrees: the large terms (Meeus ch. 25, 47); good to about 0.3 degrees
    double T = (epoch / 86400.0 + 2440587.5 - 2451545.0) / 36525.0, k = M_PI / 180, m = (357.52911 + 35999.05029 * T) * k, D = (297.8501921 + 445267.1114034 * T) * k, N1 = (134.9633964 + 477198.8675055 * T) * k, F = (93.272095 + 483202.0175233 * T) * k;
    *ls = fmod(280.46646 + 36000.76983 * T + (1.914602 - .004817 * T) * sin(m) + .019993 * sin(2 * m) + 36000 * 360.0, 360);
    *lm = fmod(218.3164477 + 481267.88123421 * T + 6.288774 * sin(N1) + 1.274027 * sin(2 * D - N1) + .658314 * sin(2 * D) + .213618 * sin(2 * N1) - .185116 * sin(m) - .114332 * sin(2 * F) + .058793 * sin(2 * D - 2 * N1) + .057066 * sin(2 * D - m - N1) + .053322 * sin(2 * D + N1) + .045758 * sin(2 * D - m) + 481267 * 360.0, 360);
    if (*ls < 0) *ls += 360; if (*lm < 0) *lm += 360; *d = fmod(*lm - *ls + 720, 360);
}
double sph_moon_age(double e, double *l) { double a, b, d; sun_moon(e, &a, &b, &d); if (l) *l = (1 - cos(d * M_PI / 180)) / 2; return d; }
const char *sph_moon_name(double d) { return d < 6 || d >= 354 ? "New Moon" : d < 84 ? "Waxing Crescent" : d < 96 ? "First Quarter" : d < 174 ? "Waxing Gibbous" : d < 186 ? "Full Moon" : d < 264 ? "Waning Gibbous" : d < 276 ? "Last Quarter" : "Waning Crescent"; }
int sph_sun_sign(double e) { double a, b, d; sun_moon(e, &a, &b, &d); return (int)(a / 30) % 12; }
void sph_sun_point(double e, double *lat, double *lon) {
    double a, b, d, k = M_PI / 180, eps = 23.437 * k; sun_moon(e, &a, &b, &d); *lat = asin(sin(eps) * sin(a * k)) / k; double ra = atan2(cos(eps) * sin(a * k), cos(a * k)) / k, g = fmod(280.46061837 + 360.98564736629 * (e / 86400.0 + 2440587.5 - 2451545.0), 360); *lon = fmod(ra - g + 1440 + 180, 360) - 180;
}
#define MOP 472                                            // 3 px more on every side: the ball rocks a little, and looks past its own edge
#define MOB 8                                              // rows worked out at a time, so renewing the shadow needs little memory
#define MO_CR 2600
typedef struct { float c[3], rad, dep, ray, lon; } cr_t;
PSRAM_BSS static struct { uint8_t *t; uint32_t pal[256]; cr_t *cr; float *w; int ncr; } Mo; static double mo_t; static int mo_y = -1; static float mo_s[3]; static int mo_dx, mo_dy;
static float sea(float X, float Y, float Z) {              // the dark seas, where they really are: longitude, latitude, size east-west and north-south (degrees), darkness
    static const float SEA[][5] = {{-17, 33, 19, 18, 1}, {18, 27, 11.5f, 11, 1}, {30, 9, 14, 11, 1.05f}, {59, 17, 8.5f, 7, 1.1f}, {51, -8, 9.5f, 13, .95f}, {34, -15, 6.5f, 6.5f, .95f}, {-16, -21, 13, 11, .85f}, {-39, -24, 7.5f, 7.5f, 1.05f}, {-57, 20, 15, 26, .92f}, {-48, -3, 14, 13, .9f}, {-31, 7, 14, 11, .72f}, {-23, -10, 9, 8, .8f}, {4, 13, 5.5f, 5, .8f}, {-2, 4, 7, 4.5f, .7f}, {0, 57, 34, 4, .62f}, {-34, 45, 8, 5.5f, .8f}, {-9.4f, 51.6f, 2.0f, 2.0f, 1.3f}, {45, 44, 7, 4, .45f}, {-68, -5.5f, 3, 3.6f, 1.25f}, {86, 13, 5, 9, .7f}};
    float w1 = fbm(X * 5 + 3, Y * 5, Z * 5, 4) - .5f, w2 = fbm(X * 5, Y * 5 + 13, Z * 5, 4) - .5f, lon = atan2f(X, Z) / DEG + w1 * 13, lat = asinf(cl(Y, -1, 1)) / DEG + w2 * 13, cs = cosf(lat * DEG), s = 0;
    for (int k = 0; k < (int)(sizeof SEA / sizeof *SEA); k++) { float a = (lon - SEA[k][0]) / SEA[k][2] * cs, b = (lat - SEA[k][1]) / SEA[k][3], d = a * a + b * b; if (d < 1.21f) s = fmaxf(s, SEA[k][4] * (1 - sm(.74f, 1.10f, sqrtf(d)))); }
    return s;
}
static void cr_add(float lon, float lat, float rad, float dep, float ray) { cr_t *c = &Mo.cr[Mo.ncr++]; c->c[0] = cosf(lat * DEG) * sinf(lon * DEG); c->c[1] = sinf(lat * DEG); c->c[2] = cosf(lat * DEG) * cosf(lon * DEG); c->rad = rad; c->dep = dep; c->ray = ray; c->lon = lon; }
static void crater(const cr_t *q, int yb, float *A, float *H) {        // rad in moon radii. Bowl, raised rim, thrown-out ground that thins away; ray: bright streaks. H = 3 floats a pixel, how the ground leans
    const float *c = q->c, rad = q->rad, reach = rad * (q->ray > 0 ? 11 : 2.1f), h = MOP / 2.f; if (c[2] < -.05f) return;
    int y0 = (int)cl(h - (c[1] + reach) * R0, yb, yb + MOB), y1 = (int)cl(h - (c[1] - reach) * R0 + 1, yb - 1, yb + MOB - 1); if (y1 < y0) return; int x0 = (int)cl(h + (c[0] - reach) * R0, 0, MOP - 1), x1 = (int)cl(h + (c[0] + reach) * R0 + 1, 0, MOP - 1);
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        float X = (x + .5f - h) / R0, Y = -(y + .5f - h) / R0, q2 = X * X + Y * Y; if (q2 >= 1) continue; float Z = sqrtf(1 - q2), dx = X - c[0], dy = Y - c[1], dz = Z - c[2], d2 = dx * dx + dy * dy + dz * dz; if (d2 > reach * reach) continue; float d = sqrtf(d2), t = d / rad; int i = (y - yb) * MOP + x;
        if (t < 2.1f && d > 1e-4f) {
            float s = t < .28f ? 0 : t < .92f ? 1.05f * sm(.28f, .72f, t) : t < 1.02f ? mixf(1.05f, -1.25f, (t - .92f) * 10) : -1.25f * expf(-(t - 1.02f) * 3.4f), k = -s * q->dep * 1.40f / d;
            H[3 * i] += dx * k; H[3 * i + 1] += dy * k; H[3 * i + 2] += dz * k; if (t < 1.05f) A[i] += q->ray > 0 ? .10f : .012f;
        }
        if (q->ray > 0 && t > 1) { float a = atan2f(dy - dz * c[1], dx - dz * c[0]), n = vp2((a / PI2 + 1) * 34, 2.2f, 34, (int)(q->lon * 7 + 99)), w = powf(cl(n * 1.5f - .42f, 0, 1), 1.5f) * (1 - t / 11) + .55f * expf(-(t - 1) * 1.3f); A[i] += q->ray * cl(w, 0, 1); }
    }
}
static void mo_begin(double epoch) { double el = sph_moon_age(epoch, 0); float a = (float)el * DEG, s[3] = {sinf(a), .06f * fabsf(sinf(a)), -cosf(a)}, k = 1 / sqrtf(1 + s[1] * s[1]); for (int i = 0; i < 3; i++) mo_s[i] = s[i] * k; mo_t = epoch; mo_y = 0; }     // waxing = lit from the right, seen from the north
static void mo_strip(void) {                               // the next 8 rows, lit by this hour's sun
    float *A = Mo.w, *H = A + MOP * MOB; const float h = MOP / 2.f; memset(H, 0, MOP * MOB * 12); const int yb = mo_y;
    for (int j = 0; j < MOB; j++) for (int x = 0; x < MOP; x++) {
        float X = (x + .5f - h) / R0, Y = -(yb + j + .5f - h) / R0, q = X * X + Y * Y; int i = j * MOP + x; A[i] = 0; if (q >= 1) continue; float Z = sqrtf(1 - q), s = sea(X, Y, Z), n = fbm(X * 11, Y * 11, Z * 11, 4), hi = 1 - cl(s, 0, 1); A[i] = .80f - .44f * s + (n - .5f) * (.16f + .16f * hi);
        // rough ground in the highlands, smooth in the seas
        float r = (.15f * hi + .025f) * 12.f, e = .009f, n0 = fbm(X * 30, Y * 30, Z * 30, 3); H[3 * i] = -(fbm((X + e) * 30, Y * 30, Z * 30, 3) - n0) * r; H[3 * i + 1] = -(fbm(X * 30, (Y + e) * 30, Z * 30, 3) - n0) * r;
    }
    for (int k = 0; k < Mo.ncr; k++) crater(&Mo.cr[k], yb, A, H);
    for (int j = 0; j < MOB; j++) { if (yb + j >= MOP) break; for (int x = 0; x < MOP; x++) {
        float X = (x + .5f - h) / R0, Y = -(yb + j + .5f - h) / R0, q = X * X + Y * Y; int i = j * MOP + x; if (q >= 1) { float k = 1 / sqrtf(q); X *= k; Y *= k; if (x > 0 && q < 1.03f) { Mo.t[(yb + j) * MOP + x] = 14; } else Mo.t[(yb + j) * MOP + x] = 0; continue; } float Z = sqrtf(cl(1 - q, .0001f, 1));
        float nx = X + H[3 * i], ny = Y + H[3 * i + 1], nz = Z + H[3 * i + 2], l = 1 / sqrtf(nx * nx + ny * ny + nz * nz), g = X * mo_s[0] + Y * mo_s[1] + Z * mo_s[2], m0 = (nx * mo_s[0] + ny * mo_s[1] + nz * mo_s[2]) * l, mu = Z;
        if (m0 < 0) m0 = 0; m0 *= sm(-.035f, .06f, g);                                              // no light on slopes well past the edge of night
        float v = cl(A[i], .15f, 1.25f) * (1.62f * m0 / (m0 + .62f * mu + .20f)) * (.62f + .38f * powf(cl(m0, 0, 1), .5f));       // the moon hardly darkens toward its edge
        float es = (nx * -.25f + ny * .35f + nz * .90f) * l; Mo.t[(yb + j) * MOP + x] = (uint8_t)(cl(powf(cl(v, 0, 1), .92f) + .235f * cl(A[i], .2f, 1.1f) * cl(es, 0, 1) * cl(es, 0, 1), 0, 1) * 254 + 1);              // earthshine: the night side is still a whole globe
    } }
    mo_y += MOB; if (mo_y >= MOP) mo_y = -1;
}
static int mo_open(double epoch) {
    if (g_open()) return -1; Mo.t = grab(MOP * MOP); Mo.cr = grab(sizeof(cr_t) * MO_CR); Mo.w = grab(MOP * MOB * 16); if (!Mo.w) return -1; seed_ = 77; Mo.ncr = 0;
    for (int i = 0; i < 2500; i++) {                       // many small craters, few big ones; the seas are younger and have fewer
        float z = 2 * rnd() - 1, lon = (rnd() - .5f) * 182, lat = asinf(z) / DEG, k = rnd(), rad = .0052f * powf(1 - k * .990f, -.52f), p = rnd(), la = lat * DEG, lo = lon * DEG; if (rad > .055f) rad = .055f;
        if (p > .13f && sea(cosf(la) * sinf(lo), sinf(la), cosf(la) * cosf(lo)) > .55f) continue; cr_add(lon, lat, rad, .34f + .22f * p, 0);
    }
    static const float BIG[][5] = {{-11.4f, -43.3f, .027f, .62f, .30f}, {-20.1f, 9.6f, .029f, .60f, .20f}, {-38, 8.1f, .012f, .6f, .19f}, {-47.5f, 23.7f, .013f, .55f, .20f}, {61, -8.9f, .042f, .5f, .05f}, {-14.4f, -58.4f, .070f, .5f, 0}, {-9.2f, -9.3f, .047f, .42f, 0}, {-2.8f, -13.4f, .034f, .42f, 0}, {26.4f, -11.4f, .030f, .52f, 0}, {5.6f, 50.2f, .025f, .4f, 0}, {-9.3f, 51.6f, .031f, .30f, 0}, {39, -70, .05f, .4f, 0}, {26, -21.5f, .034f, .42f, 0}, {60.4f, -25.3f, .05f, .45f, 0}, {-40, -17.6f, .033f, .32f, 0}, {30, 16.8f, .008f, .5f, .15f}, {46, 16, .0085f, .5f, .22f}, {-4, -30.7f, .05f, .33f, 0}, {-1, -33, .07f, .3f, 0}, {17, 45, .028f, .4f, 0}, {39, 47, .024f, .5f, .05f}, {-6, 29.7f, .024f, .4f, 0}, {-68, -5.5f, .06f, .2f, 0}, {5, -44, .034f, .4f, 0}, {14, -41, .045f, .4f, 0}, {-22, -50, .055f, .35f, 0}, {30, -56, .04f, .4f, 0}, {22, -31, .035f, .4f, 0}};
    for (int i = 0; i < (int)(sizeof BIG / sizeof *BIG); i++) cr_add(BIG[i][0], BIG[i][1], BIG[i][2], BIG[i][3], BIG[i][4]);
    for (int i = 0; i < 256; i++) { float v = i / 255.f, d = 1 - sm(.05f, .22f, v); Mo.pal[i] = rgb(v * mixf(1.03f, .66f, d), v * mixf(1.0f, .84f, d), v * mixf(.94f, 1.26f, d)); } Mo.pal[0] = 0;
    mo_begin(epoch); while (mo_y >= 0) mo_strip(); return 0;
}
static void mo_row(int y, uint32_t *L, int x0, int x1) {
    GROW const uint8_t *t = Mo.t + 3 * MOP + 3; const uint32_t *p = Mo.pal; int dx = mo_dx, dy = mo_dy;        // turning a ball a few degrees moves each point by (angle x its height): one multiply
    for (int x = x0; x < x1; x++) { int z = (int)(GK(x) >> 24); L[x] = p[t[(y + ((z * dy + 2048) >> 12)) * MOP + x + ((z * dx + 2048) >> 12)]]; }
}
static int mo_build(nx_rec_t *r, const sph_view_t *v) {
    float w = (float)fmod(v->now / 26, 1) * PI2; mo_dx = (int)(26 * 16 * sinf(w)); mo_dy = (int)(9 * 16 * sinf(w * 2 + 1));        // libration: the real one takes a month, this one 26 s
    nx_field(r, mo_row, gen + ((uint32_t)(mo_dx + 2048) << 12 | (uint32_t)(mo_dy + 2048)) * 2654435761u + (uint32_t)mo_t, PC, PC, 0, 233, v->a);
    return 33;
}

// ================ 5. the night sky over the house ================
// Straight up is the middle of the glass, the horizon is its edge, all the way round. Opens on this minute's real sky (stars,
// figures, planets, moon), then lets the night run: the sky turns 1 degree a second, four hours a minute
#define SKC 118                                            // the Milky Way's glow: one cell per 4 x 4 px, smoothed in between
#define SK_EXT 6
typedef struct { int16_t x, y, next; uint8_t k, a; uint32_t c; } st_t;                             // 16ths of a pixel; k: size 0..3
typedef struct { float x0, y0, x1, y1, nx, ny; uint32_t c; int16_t next[2]; uint8_t w; } sg_t;
typedef struct { uint16_t seg; int16_t next; } sl_t;
PSRAM_BSS static struct { uint32_t *cell; uint8_t *mw, *glow, *rim; st_t *st; int16_t *head; sg_t *sg; sl_t *sl; int16_t band[30]; int nstar, nst, nsg, nsl; uint32_t pal[256]; uint8_t spr[4][256]; } K; static double sk_open_t;
#define SK_NSL 4000
static void sk_eq(double ra, double de, float *v) { v[0] = (float)(cos(de) * cos(ra)); v[1] = (float)(cos(de) * sin(ra)); v[2] = (float)sin(de); }
static const char *const ZCON[12] = {"Ari", "Tau", "Gem", "Cnc", "Leo", "Vir", "Lib", "Sco", "Sgr", "Cap", "Aqr", "Psc"};
static int sk_open(void) {
    K.nstar = 0; while (K.nstar < ORB_SKY_NSTARS && ORB_SKY_STARS[K.nstar].mag <= (5.0f + 2) * 20) K.nstar++;       // sorted, brightest first
    K.cell = grab(SKC * SKC * 4); K.rim = grab(SKC * SKC); K.mw = grab(256 * 128); K.glow = grab(SKC * SKC); K.st = grab(sizeof(st_t) * (size_t)K.nstar); K.head = grab(2 * (WN + 2 * SK_EXT + 2)); K.sg = grab(sizeof(sg_t) * (size_t)ORB_SKY_NSEGS); K.sl = grab(sizeof(sl_t) * SK_NSL); if (!K.sl) return -1;
    const float la = (float)SPH_LAT * DEG, cl_ = cosf(la), sl_ = sinf(la);
    for (int j = 0; j < SKC; j++) for (int i = 0; i < SKC; i++) {                                   // which hour angle and declination each cell looks at: fixed for the house
        float X = (i * 4 - PC) / R0, Y = -(j * 4 - PC) / R0, r = sqrtf(X * X + Y * Y), e = r > 1 ? 1 : r, z = 2 * asinf(e * .70710678f), sz = sinf(z), cz = cosf(z), n = r > 1e-4f ? Y / r * sz : 0, w = r > 1e-4f ? X / r * sz : 0;       // w: west is right (as when you look up), n: north is up
        float sd = cz * sl_ + n * cl_, de = asinf(cl(sd, -1, 1)), ha = atan2f(w, cz * cl_ - n * sl_); K.cell[j * SKC + i] = (uint32_t)cl((.5f - de / 3.14159265f) * 128, 0, 127) << 13 | ((uint32_t)(int)((ha / PI2 + 1) * 8192) & 8191); K.rim[j * SKC + i] = (uint8_t)(14 + 46 * powf(e, 5) + 60 * powf(e, 22));
    }
    for (int j = 0; j < 128; j++) for (int i = 0; i < 256; i++) {                                   // the Milky Way: the real band, brightest toward Sagittarius, split by its dark lane
        float ra = (i + .5f) / 256 * PI2, de = (.5f - (j + .5f) / 128) * 3.14159265f, v[3]; sk_eq(ra, de, v); const float P[3] = {-.86766f, -.19808f, .45598f}, C[3] = {-.05488f, -.87344f, -.48384f}, E[3] = {.49411f, -.44483f, .74698f};
        float b = asinf(cl(v[0] * P[0] + v[1] * P[1] + v[2] * P[2], -1, 1)) / DEG, c = v[0] * C[0] + v[1] * C[1] + v[2] * C[2], l = atan2f(v[0] * E[0] + v[1] * E[1] + v[2] * E[2], c), n = fbm(v[0] * 6, v[1] * 6, v[2] * 6, 4), wd = 9 + 6 * (.5f + .5f * c);
        float w = expf(-powf((b + (n - .5f) * 10) / wd, 2)) * (.50f + .42f * powf(.5f + .5f * c, 2)) * (.45f + 1.1f * n), lane = expf(-powf((b - 1.5f + (n - .5f) * 16) / 2.8f, 2)) * sm(-2.6f, .4f, cosf(l) * 1.5f) * .62f; K.mw[j << 8 | i] = (uint8_t)(cl(w * (1 - lane), 0, 1) * 225);
    }
    static const stop_t H[] = {{0, .004f, .008f, .030f}, {.10f, .010f, .022f, .075f}, {.30f, .045f, .075f, .20f}, {.55f, .17f, .20f, .40f}, {.80f, .44f, .43f, .62f}, {1, .78f, .74f, .80f}};
    for (int i = 0; i < 256; i++) { float c[3]; ramp(H, 6, i / 255.f, c); K.pal[i] = rgb(c[0], c[1], c[2]); }
    for (int k = 0; k < 4; k++) for (int i = 0; i < 256; i++) { float d2 = i / 6.f, s = .62f + .30f * k, h = 1.2f + .85f * k; K.spr[k][i] = (uint8_t)(cl(expf(-d2 / (2 * s * s)) * 1.05f + (.10f + .09f * k) * expf(-d2 / (2 * h * h)) - .006f, 0, 1) * 255); }      // a bright point in a soft halo, by distance^2
    return 0;
}
static uint32_t star_col(int ci) { static const stop_t C[] = {{-.3f, .62f, .76f, 1}, {0, .80f, .88f, 1}, {.35f, 1, .98f, .95f}, {.7f, 1, .90f, .72f}, {1.1f, 1, .76f, .50f}, {1.7f, 1, .60f, .40f}}; float c[3]; ramp(C, 6, ci / 80.f - .5f, c); return rgb(c[0], c[1], c[2]); }
static void sk_row(int y, uint32_t *L, int x0, int x1) {
    // the glow
    int j = y >> 2, fy = (y & 3) * 64; const uint8_t *a = K.glow + j * SKC, *b = a + SKC; const uint32_t *p = K.pal;
    for (int x = x0; x < x1; ) { int i = x >> 2, l = a[i] * (256 - fy) + b[i] * fy, r = a[i + 1] * (256 - fy) + b[i + 1] * fy, d = (r - l) >> 2, v = l + d * (x & 3) + (y & 1 ? 40 : 168), e = (i + 1) * 4 < x1 ? (i + 1) * 4 : x1; for (; x < e; x++, v += d) L[x] = p[(v + (x & 1) * 64) >> 8]; }
    // the figures
    for (int q = K.band[y >> 4]; q >= 0; q = K.sl[q].next) {
        const sg_t *s = &K.sg[K.sl[q].seg]; float Y = y + .5f, h = .75f + s->w * .35f, lo, hi, dy = s->y1 - s->y0; if (Y < s->y0 - h || Y > s->y1 + h) continue;       // y0 <= y1
        if (dy > .5f) { float sx = (s->x1 - s->x0) / dy, m = s->x0 + (Y - s->y0) * sx, w = (h + .6f) * sqrtf(1 + sx * sx); lo = m - w; hi = m + w; } else { lo = fminf(s->x0, s->x1) - h; hi = fmaxf(s->x0, s->x1) + h; }
        lo = fmaxf(lo, fminf(s->x0, s->x1) - h); hi = fminf(hi, fmaxf(s->x0, s->x1) + h); int i0 = (int)lo, i1 = (int)hi + 1; if (i0 < x0) i0 = x0; if (i1 > x1) i1 = x1;
        for (int x = i0; x < i1; x++) { float d = fabsf((x + .5f - s->x0) * s->nx + (Y - s->y0) * s->ny), c = h + .5f - d; if (c > 0) L[x] = add(L[x], lit(s->c, c >= 1 ? 256 : (uint32_t)(c * 256))); }
    }
    // the stars
    for (int q = y; q <= y + 2 * SK_EXT; q++) for (int i = K.head[q]; i >= 0; i = K.st[i].next) {
        const st_t *s = &K.st[i]; int dy = y * 16 + 8 - s->y, ex = 2 + s->k + (s->k > 1), cx = s->x >> 4, i0 = cx - ex, i1 = cx + ex + 1; if (dy > ex * 16 + 8 || -dy > ex * 16 + 8) continue; if (i0 < x0) i0 = x0; if (i1 > x1) i1 = x1; const uint8_t *w = K.spr[s->k];
        for (int x = i0; x < i1; x++) { int dx = x * 16 + 8 - s->x, d2 = (dx * dx + dy * dy) * 6 >> 8; if (d2 < 256 && w[d2]) L[x] = add(L[x], lit(s->c, (uint32_t)w[d2] * s->a >> 8)); }
    }
}
// the floating clock, weather, print and music lines have the middle to themselves: a name that would run into them fades out
static float off_text(float x, float y, float hw) { return fmaxf(sm(110, 124, fabsf(y - PC)), sm(122, 134, fabsf(x - PC) - hw)); }
static int sk_build(nx_rec_t *r, const sph_view_t *v) {
    double run = v->now - sk_open_t; if (run < 0) run = 0; double e = v->now + run * 239.3, dd = e / 86400.0 + 2440587.5 - 2451545.0, lst = fmod(280.46061837 + 360.98564736629 * dd + SPH_LON, 360) * M_PI / 180;
    const float la = (float)SPH_LAT * DEG, cla = cosf(la), sla = sinf(la), cs = (float)cos(lst), sn = (float)sin(lst), up[3] = {cla * cs, cla * sn, sla}, no[3] = {-sla * cs, -sla * sn, cla}, we[3] = {sn, -cs, 0};       // up, north, west in star-map directions
#define DOT(a, v) ((a)[0] * (v)[0] + (a)[1] * (v)[1] + (a)[2] * (v)[2])
#define SKY_XY(p, X, Y, z) float z = DOT(up, p), X, Y; { float k_ = R0 / sqrtf(1 + (z > -.6f ? z : -.6f)); X = PC + DOT(we, p) * k_; Y = PC - DOT(no, p) * k_; }       // equal areas: straight up in the middle, the horizon at the edge
    { uint32_t rt = (uint32_t)(int)(lst / (2 * M_PI) * 8192 + 16384); for (int i = 0; i < SKC * SKC; i++) { uint32_t k = K.cell[i]; int g = K.mw[(k >> 13) << 8 | ((rt - k) & 8191) >> 5] + K.rim[i]; K.glow[i] = (uint8_t)(g > 255 ? 255 : g); } }
    const uint32_t tw = (uint32_t)(fmod(v->now, 4096) * 1024); waves();              // twinkling: every star at its own pace, from a table
    memset(K.head, 0xFF, 2 * (WN + 2 * SK_EXT + 2)); memset(K.band, 0xFF, sizeof K.band); K.nst = K.nsg = K.nsl = 0;
    for (int i = 0; i < K.nstar; i++) {
        const orb_star_t *q = &ORB_SKY_STARS[i]; float p[3] = {q->x * (1.f / 32767), q->y * (1.f / 32767), q->z * (1.f / 32767)}; SKY_XY(p, X, Y, z) if (z < .01f) continue; float m = q->mag * .05f - 2;
        st_t *s = &K.st[K.nst]; s->x = (int16_t)(X * 16); s->y = (int16_t)(Y * 16); s->k = m < .8f ? 3 : m < 2.1f ? 2 : m < 3.4f ? 1 : 0; float l = cl(1.30f - m * .150f, .38f, 1) * sm(.01f, .12f, z); uint32_t h = (uint32_t)i * 2654435761u; h ^= h >> 13;
        l *= 1 - (.16f + .34f / 255 * (float)(h >> 20 & 255)) * (1.f / 255) * WAVE[(((tw * (81 + ((h & 1023) * 184 >> 10))) >> 10) + (h >> 10)) & 255]; s->a = (uint8_t)(l * 255); s->c = star_col(q->ci);
        int b = (s->y >> 4) + SK_EXT; if (b < 0 || b >= WN + 2 * SK_EXT + 2) continue; s->next = K.head[b]; K.head[b] = (int16_t)K.nst++;
    }
    int sign = sph_sun_sign(v->now), nl = 0; struct { float x, y, a; int z; } lab[12];
    for (int c = 0; c < ORB_SKY_NCONS; c++) {
        const orb_con_t *C = &ORB_SKY_CONS[c]; if (DOT(up, C->c) < -.55f) continue; int zo = -1; for (int k = 0; k < 12; k++) if (!strcmp(C->abbr, ZCON[k])) zo = k;
        for (int i = 0; i < C->nseg && K.nsg < ORB_SKY_NSEGS; i++) {
            const uint16_t *g = ORB_SKY_SEGS[C->seg0 + i]; float p[2][3]; for (int j = 0; j < 2; j++) { const orb_star_t *s = &ORB_SKY_STARS[g[j]]; p[j][0] = s->x * (1.f / 32767); p[j][1] = s->y * (1.f / 32767); p[j][2] = s->z * (1.f / 32767); }
            SKY_XY(p[0], xa, ya, za) SKY_XY(p[1], xb, yb, zb) if (za < .02f || zb < .02f) continue; float dx = xb - xa, dy = yb - ya, len = sqrtf(dx * dx + dy * dy); if (len < 6) continue;
            float cut = len > 16 ? 4 : 2; xa += dx / len * cut; ya += dy / len * cut; xb -= dx / len * cut; yb -= dy / len * cut;               // the lines stop short of the stars, as on a printed chart
            sg_t *s = &K.sg[K.nsg]; if (ya > yb) { float t = xa; xa = xb; xb = t; t = ya; ya = yb; yb = t; } s->x0 = xa; s->y0 = ya; s->x1 = xb; s->y1 = yb; dx = xb - xa; dy = yb - ya; len = sqrtf(dx * dx + dy * dy) + 1e-3f; s->nx = dy / len; s->ny = -dx / len; s->w = zo >= 0;
            s->c = lit(zo == sign ? 0x5CF4FF : zo >= 0 ? 0x2FA6D8 : 0x2C5FA8, (uint32_t)(256 * sm(.02f, .16f, fminf(za, zb))));
            int b0 = (int)(ya - 2) >> 4, b1 = (int)(yb + 2) >> 4; if (b0 < 0) b0 = 0; if (b1 > 29) b1 = 29; for (int b = b0; b <= b1 && K.nsl < SK_NSL; b++) { K.sl[K.nsl] = (sl_t){(uint16_t)K.nsg, K.band[b]}; K.band[b] = (int16_t)K.nsl++; } K.nsg++;
        }
        if (zo >= 0 && v->names) { SKY_XY(C->c, x, y, z) float d = hypotf(x - PC, y - PC); if (z > .1f && nl < 12) { float hw = nx_text_w(&NX_CAP, SPH_SIGN[zo]) * .5f, far = hypotf(fabsf(x - PC) + hw, fabsf(y - PC) + 10); lab[nl].x = x; lab[nl].y = y; lab[nl].z = zo; lab[nl++].a = sm(74, 96, d) * (1 - sm(136, 153, far)) * off_text(x, y, hw); } }
    }
    nx_field(r, sk_row, stamp(v->now), PC, PC, 0, 233, v->a);
    static const char *const PN[5] = {"Venus", "Jupiter", "Mars", "Saturn", "Mercury"}; static const uint32_t PCOL[5] = {0xFFF6DC, 0xFFDDA8, 0xFF8A5C, 0xF6D892, 0xD8D0C8}; static const float PSZ[5] = {3.6f, 3.4f, 2.7f, 2.7f, 2.1f};
    for (int k = 0; k < 5; k++) { float p[3]; orb_sky_planet(k, e, p); SKY_XY(p, x, y, z) if (z < .05f) continue; float d = hypotf(x - PC, y - PC), f = sm(.05f, .15f, z) * v->a; nx_glow(r, x, y, 15, PCOL[k], .60f * f); nx_disc(r, x, y, PSZ[k], PCOL[k], f); float hw = nx_text_w(&NX_CAP, PN[k]) * .5f, ly = k == 2 ? y - 12 : y + 24, far = hypotf(fabsf(x - PC) + hw, fabsf(ly - 6 - PC) + 10); if (v->names && d > 62 && far < 153) nx_text(r, &NX_CAP, PN[k], x, ly, NX_CENTER, PCOL[k], .85f * f * (1 - sm(136, 153, far)) * off_text(x, ly - 6, hw)); }
    { double ls, lm, el; sun_moon(e, &ls, &lm, &el); double k = M_PI / 180, eps = 23.437 * k; float p[3] = {(float)cos(lm * k), (float)(sin(lm * k) * cos(eps)), (float)(sin(lm * k) * sin(eps))}; SKY_XY(p, x, y, z)
        if (z > .05f) { float f = sm(.05f, .15f, z) * v->a, ph = (float)cos(el * k); f *= sm(-.02f, .10f, (1 - ph) / 2); nx_glow(r, x, y, 34, 0xCFE2FF, (.12f + .4f * (1 - ph) / 2) * f); nx_disc(r, x, y, 10, 0xF4F1E6, f); if (ph > -.92f) nx_disc(r, x + (el < 180 ? -1 : 1) * 10 * (1 - ph), y, 10.4f, 0x0B1226, .93f * f); } }
    for (int i = 0; i < nl; i++) if (lab[i].a > .02f) nx_text(r, &NX_CAP, SPH_SIGN[lab[i].z], lab[i].x, lab[i].y + 6, NX_CENTER, lab[i].z == sign ? CYAN : 0x9CC8E8, .90f * lab[i].a * v->a);
    return 25;
}

// ================ 6. the eye ================
#define EY_R 114                                           // the iris on the glass
#define EY_IR 132                                          // where it can reach round its middle, wherever the eye looks
#define EY_N 240                                           // its picture
#define EY_IN .36f                                         // the pupil's edge in that picture
PSRAM_BSS static struct { uint16_t *iris; uint8_t *v; uint16_t wx[WN + 1]; uint8_t li[256], ed[256]; uint32_t scl[256], skin[256]; } Y_; static int ey_gx, ey_gy, ey_hu, ey_hd; PSRAM_BSS static uint16_t ey_sc[256];
static void vein(float x, float y, float an, float w, float al, float len, int deep) {        // one blood vessel wandering in from the edge toward the iris, with branches
    float st = .8f, bend = 0;
    for (float s = 0; s < len; s += st) {
        float d = hypotf(x, y), t = s / len, W = w * (1 - .7f * t), a = al * (1 - t * t) * sm(118, 150, d); if (d < 116) return;
        bend += (rnd() - .5f) * .16f; bend *= .93f; an += bend * .5f; float in = atan2f(-y, -x), df = in - an; while (df > 3.14159f) df -= PI2; while (df < -3.14159f) df += PI2; an += df * .012f; x += cosf(an) * st; y += sinf(an) * st;
        int r = (int)(W + 1.5f); for (int j = -r; j <= r; j++) for (int i = -r; i <= r; i++) { int X = (int)floorf(x + PC) + i, Y = (int)floorf(y + PC) + j; if (X < 0 || Y < 0 || X >= WN || Y >= WN) continue; float c = W * .5f + .95f - hypotf(X + .5f - PC - x, Y + .5f - PC - y); if (c <= 0) continue; int n = (int)(cl(c, 0, 1) * a * 135); uint8_t *o = &Y_.v[Y * WN + X]; if (n > *o) *o = (uint8_t)n; }
        if (deep < 3 && rnd() < .016f) vein(x, y, an + (rnd() < .5f ? -1 : 1) * (.35f + .5f * rnd()), W * .72f, a * .85f, (len - s) * (.4f + .5f * rnd()), deep + 1);
    }
}
static int ey_open(void) {
    if (g_open()) return -1; Y_.v = grab(WN * WN); Y_.iris = grab(EY_N * EY_N * 2); if (!Y_.iris) return -1;
    for (int y = 0; y < EY_N; y++) for (int x = 0; x < EY_N; x++) {
        float X = x + .5f - EY_N / 2, Y = y + .5f - EY_N / 2, q = hypotf(X, Y) / EY_R, u = atan2f(X, -Y) / PI2 + .5f, c[3]; if (q > 1.06f) q = 1.06f;
        // iris: threads running outward, a ragged gold ring near the pupil, a dark rim
        float w = vp2(u * 13, q * 2.2f, 13, 1) - .5f, f1 = hill(vp2(u * 62 + w * 3.2f, q * 1.7f, 62, 2)), f2 = hill(vp2(u * 170 + w * 5, q * 2.6f, 170, 3)), f3 = vp2(u * 340, q * 5, 340, 4), f = powf(f1, 2.1f) * .52f + powf(f2, 2.0f) * .40f + f3 * .12f;
        float col = .50f + .07f * w + .05f * (vp2(u * 40, 0, 40, 6) - .5f), ring = expf(-powf((q - col) / .05f, 2)), in = 1 - sm(col - .02f, col + .10f, q), cr = hill(vp2(u * 24 + w * 2, q * 9, 24, 7)); cr = cr > .86f ? (cr - .86f) * 5 : 0;
        float e = (.20f + 1.02f * f) * (1 - .93f * sm(.84f, 1.0f, q)) * (.70f + .42f * sm(.35f, .75f, q)); static const stop_t C[] = {{0, 0, .02f, .04f}, {.22f, 0, .17f, .28f}, {.46f, .01f, .48f, .68f}, {.74f, .12f, .86f, 1}, {1, .76f, 1, 1}}; ramp(C, 5, cl(e, 0, 1), c);
        float g = in * (.32f + 1.05f * f); c[0] = mixf(c[0], g * 1.10f, in * .88f) + ring * .46f; c[1] = mixf(c[1], g * .62f, in * .88f) + ring * .37f; c[2] = mixf(c[2], g * .11f, in * .88f) + ring * .15f; c[1] += cr * .5f; c[2] += cr * .55f; float k = sm(EY_IN - .012f, EY_IN + .035f, q);
        Y_.iris[y * EY_N + x] = p565(c[0] * k, c[1] * k + .004f, c[2] * k + .006f);
    }
    memset(Y_.v, 0, WN * WN); seed_ = 4242;
    for (int i = 0; i < 46; i++) { float a = (i + .8f * rnd()) / 46 * PI2, sd = .55f + .45f * fabsf(cosf(a)), r = 226; vein(cosf(a) * r, sinf(a) * r, a + 3.14159f + (rnd() - .5f) * .9f, .9f + 1.3f * rnd() * sd, (.34f + .50f * rnd()) * sd, 50 + 75 * rnd() * sd, 0); }      // more of them toward the corners of the eye
    for (int x = 0; x <= WN; x++) { float X = (x + .5f - PC) / R0; Y_.wx[x] = (uint16_t)(256 * sqrtf(cl(1 - X * X, 0, 1))); }
    for (int i = 0; i < 256; i++) {
        float z = i / 255.f, l = .26f + .74f * powf(z, .60f), w = 1 - sm(.10f, .85f, z); Y_.scl[i] = rgb(l * mixf(1.02f, .98f, w), l * mixf(1.0f, .80f, w), l * mixf(.985f, .70f, w)); Y_.li[i] = (uint8_t)(255 * (.40f + .60f * powf(z, .55f)));      // pearl white in front, warmer and darker where the ball curves away
        float t = i / 255.f * 128, e = 1 - expf(-t / 7), cr = 1 - .30f * expf(-powf((t - 46) / 5, 2)), s = (.50f + .30f * sm(4, 60, t)) * e * cr; Y_.skin[i] = rgb(s * .98f, s * .66f, s * .52f);      // the lid, by distance from its edge: dark lashes, then skin with a fold
    }
    for (int i = 0; i < 256; i++) { float r = sqrtf(i * 64.f + 32); Y_.ed[i] = (uint8_t)(255 * (1 - .74f * (1 - sm(EY_R - 1, EY_R + 13, r)))); }                     // the soft gray ring where white meets iris
    return 0;
}
// the lids, only while blinking: two half ellipses hung from the corners of the eye
static void ey_lids(int y, uint32_t *L, int x0, int x1) {
    GROW const int Y = y - HW, hu = ey_hu, hd = ey_hd;
    for (int x = x0; x < x1; x++) { int w = Y_.wx[x], tu = (hu * w >> 8) - Y, td = Y - (hd * w >> 8), t = tu > td ? tu : td; if (t > 0) { uint32_t z = GK(x) >> 24; t *= 2; if (t == td * 2 && t > 40) t = 40 + (t - 40) / 8; L[x] = lit(Y_.skin[t > 255 ? 255 : t], 40 + (z * 216 >> 8)); } }
}
#define BROW(y) (150 + (uint32_t)(y) * 106 / 150)          // the brow's shade over the top 150 rows
// the white: a soft picture. The ball turned: every point moves by the angle x its height
static void ey_white(int y, uint32_t *L, int x0, int x1) {
    GROW const uint8_t *vn = Y_.v, *ed = Y_.ed; const uint32_t *scl = Y_.scl; const int gx = ey_gx, gy = ey_gy, Y = y - HW; const uint32_t rl = y < 150 ? BROW(y) : 256;
#define EYW(x) ({ uint32_t k = GK(x), z = k >> 24, c = scl[z]; int ex = (x) - HW - ((gx * (int)z) >> 8), ey = Y - ((gy * (int)z) >> 8), r2 = ex * ex + ey * ey; uint32_t v = vn[(HW + (ey * 15 >> 4)) * WN + HW + (ex * 15 >> 4)]; \
        if (v) c = mix(c, lit(0xC4242A, 90 + (z * 166 >> 8)), v); if (r2 < 256 * 64) c = lit(c, ed[r2 >> 6] + 1); rl < 256 ? lit(c, rl) : c; })
    int i0 = x1, i1 = x1, cy = Y - gy * 7 / 8, h = 84 * 84 - cy * cy; if (h > 0) { h = (int)sqrtf(h); i0 = (HW + gx * 7 / 8 - h) & ~1; i1 = (HW + gx * 7 / 8 + h) & ~1; if (i0 < x0) i0 = x0; if (i1 > x1) i1 = x1; if (i0 > i1) i0 = i1 = x1; }      // the iris lies over this part for certain
    HALVES(EYW, x0, i0) if (i1 < x1) HALVES(EYW, i1, x1) if (i0 < i1) memset(L + i0, 0, (size_t)(i1 - i0) * 4);
}
static void ey_iris(int y, uint32_t *L, int x0, int x1) {      // and the iris on it, every pixel its own
    GROW const uint16_t *im = Y_.iris + EY_N / 2 * EY_N + EY_N / 2, *sc = ey_sc; const uint8_t *li = Y_.li; const int gx = ey_gx, gy = ey_gy, Y = y - HW; const uint32_t rl = y < 150 ? BROW(y) : 256;
    for (int x = x0; x < x1; x++) {
        uint32_t k = GK(x); int z = (int)(k >> 24), ex = x - HW - ((gx * z) >> 8), ey = Y - ((gy * z) >> 8), r2 = ex * ex + ey * ey;
        if (r2 < EY_R * EY_R) { int q = sc[r2 >> 6]; uint32_t l = li[z]; if (rl < 256) l = l * rl >> 8; L[x] = lit565(im[((ey * q) >> 10) * EY_N + ((ex * q) >> 10)], l); }
    }
}
static int ey_build(nx_rec_t *r, const sph_view_t *v) {
    // quick darts, never slow pans: 60 ms a move, then it holds. Every second look comes back to you and stays longest
    const double t = v->now, T = 5.2; double c = floor(t / T); float f = (float)((t - c * T) / T); int n = (int)fmod(c, 1e6); static const float AT[5] = {0, .30f, .42f, .54f, .66f}; float px = 0, py = 0, gx = 0, gy = 0;
#define LOOK(n, j, s) ((h3((n), (j), s) * 2 - 1))
    for (int j = 0; j < 5; j++) { float tx = j == 0 || j == 4 ? 0 : LOOK(n, j, 4) * 62, ty = j == 0 || j == 4 ? 0 : LOOK(n, j, 5) * 36; if (j == 0) { px = gx = tx; py = gy = ty; continue; } if (h3(n, j, 6) < .22f && j < 4) continue; if (f >= AT[j]) { float k = sm(0, .013f, f - AT[j]); gx = mixf(px, tx, k); gy = mixf(py, ty, k); px = tx; py = ty; } }
    double mc = floor(t * 1.7); int mn = (int)fmod(mc, 1e6); gx += LOOK(mn, 1, 8) * 2.2f + .9f * sinf((float)fmod(t * 1.1, PI2)); gy += LOOK(mn, 2, 8) * 1.6f + .8f * sinf((float)fmod(t * 1.5, PI2));       // it is never quite still
    ey_gx = (int)lroundf(gx); ey_gy = (int)lroundf(gy);
    float op = 1, bk; { double bc = floor(t / 4.3); float b = (float)(t - bc * 4.3); int bn = (int)fmod(bc, 1e6); bk = h3(bn, 7, 3); float t0 = .5f + 2.6f * h3(bn, 8, 3); for (int i = 0; i < (bk > .72f ? 2 : 1); i++) { float d = b - t0 - i * .42f; if (d > 0 && d < .34f) op = fminf(op, d < .10f ? 1 - sm(0, .10f, d) : sm(.13f, .34f, d)); } }
    ey_hu = (int)mixf(74, -(HW + 10), op); ey_hd = (int)mixf(72, HW + 10, op);
    float pu = .37f + .035f * sinf((float)fmod(t * .8, PI2)) + .035f * sinf((float)fmod(t * .31, PI2)); { double pc = floor(t / 6.1); float q = (float)(t / 6.1 - pc); pu += .11f * (h3((int)fmod(pc, 1e6), 9, 3) - .5f) * sm(0, .10f, q) * (1 - sm(.78f, 1, q)); }
    for (int i = 0; i < 256; i++) { float d = sqrtf(i * 64.f + 32) / EY_R, q = d < pu ? d / pu * EY_IN : EY_IN + (d - pu) / (1 - pu) * (1 - EY_IN); if (q > 1.03f) q = 1.03f; ey_sc[i] = (uint16_t)(q / d * 1024); }
    nx_field(r, ey_white, stamp(t), PC, PC, 0, 233, v->a); r->op[r->nops - 1].mode = 1; nx_field(r, ey_iris, stamp(t), PC + ey_gx * .88f, PC + ey_gy * .88f, 0, EY_IR, v->a);
    if (op < 1) nx_field(r, ey_lids, stamp(t), PC, PC, 0, 233, v->a);
    if (op > .55f) {                                       // light on the wet glass: it stays put while the eye moves under it
        float g = (op - .55f) / .45f * v->a; nx_glow(r, PC - 52, PC - 62, 58, 0xE8FBFF, .30f * g); nx_glow(r, PC - 52, PC - 62, 27, 0xFFFFFF, .95f * g); nx_disc(r, PC - 52, PC - 62, 14, 0xFFFFFF, g); nx_disc(r, PC - 31, PC - 41, 4.5f, 0xFFFFFF, .85f * g); nx_glow(r, PC + 50, PC + 62, 30, 0x9FEFFF, .34f * g * (1 - sm(6, 22, hypotf(gx, gy)))); nx_ring(r, PC, PC, 176, 3.0f, 128, 44, 0xFFFFFF, .16f * g);
    }
    return 16;
}

// ================ 8. Earth ================
extern const uint8_t SPHERE_EARTH[], SPHERE_CLOUD[]; extern const uint32_t SPHERE_EARTH_PAL[64]; static uint8_t *ea_fast;
PSRAM_BSS static struct { const uint8_t *e, *c; uint32_t air[256]; uint16_t day[256], night[256]; } Ea; static uint32_t ea_r, ea_c; PSRAM_BSS static uint32_t ea_pal[64]; static double ea_t0, ea_lon;
#define EA_S0 (-.85f)                                      // where the sun stands: left of us and a little up, so day, dusk and city lights are always in view together
#define EA_S1 .20f
#define EA_S2 .487f
static int ea_open(void) {
    if (g_open()) return -1; memcpy(ea_pal, SPHERE_EARTH_PAL, sizeof ea_pal); Ea.e = SPHERE_EARTH; Ea.c = SPHERE_CLOUD;
    if (ea_fast) { for (int i = 0; i < (int)SPH_EARTH_BYTES; i += 16384) { memcpy(ea_fast + i, SPHERE_EARTH + i, 16384); if (sphere_rest) sphere_rest(); } Ea.e = ea_fast; }
    for (int i = 0; i < 256; i++) {
        float d = (i - 128) / 127.f, l = powf(cl(d * 1.04f + .07f, 0, 1), .72f), z = i / 255.f, k = powf(1 - z, 3.0f); Ea.day[i] = (uint16_t)(256 * cl(l * 1.06f, 0, 1)); Ea.night[i] = (uint16_t)(256 * cl(.30f - d * 4.5f, 0, 1));
        Ea.air[i] = rgb(.16f * k + .10f * powf(1 - z, 12), .52f * k + .16f * powf(1 - z, 12), .98f * k);       // thin blue air, thickest at the very edge of the glass
    }
    return 0;
}
// two pixels share cloud, light and air (always the even one's); the ground itself is read for every pixel
// side: 1 = left half, 0 = right half, 2 = the one pair across the middle
INL void ea_half(uint32_t *L, int x0, int x1, const uint32_t *g, const int side, int Y, uint32_t half) {
    const uint8_t *e = Ea.e, *cd = Ea.c; const uint32_t r = ea_r, rc = ea_c, *pal = ea_pal; const int sx = (int)(EA_S0 * 32768 / R0), sz = (int)(EA_S2 * 32768 / 255);
#define EK(x, l) ((l) ? g[HW - 1 - (x)] : g[(x) - HW])
#define ET(k, r, l) ((l) ? (r) - (k) : (r) + (k))
    const int la = side != 0, lb = side == 1;
    int D = Y + (x0 - HW) * sx + (128 << 8);
    for (int x = x0; x < x1; x += 2, D += 2 * sx) {
        uint32_t k = EK(x, la), z = k >> 24, a = cd[AT8C(k + half, ET(k, rc, la))]; int d = (D + (int)z * sz) >> 8; d = d < 0 ? 0 : d > 255 ? 255 : d;
        uint32_t l = Ea.day[d], n = Ea.night[d], gl = l, o = 0x010206, c = e[AT8(k, ET(k, r, la))], c2; if (a > 7) { gl = l * (256 - a) >> 8; o += lit(0xF0F4FA, l * a >> 8); } k = EK(x + 1, lb); c2 = e[AT8(k, ET(k, r, lb))];
        uint32_t s = lit(pal[c & 63], gl), s2 = c2 == c ? s : lit(pal[c2 & 63], gl);
        if (n && (c | c2) > 63) { static const uint32_t CITY[4] = {0, 0x7A4A12, 0xD89030, 0xFFE09A}; n = n * (290 - a) >> 8; if (n > 256) n = 256; s = add(s, lit(CITY[c >> 6], n)); s2 = add(s2, lit(CITY[c2 >> 6], n)); s = add(s, o); s2 = add(s2, o); o = 0; }
        if (z < 170) { o = add(o, lit(Ea.air[z], 56 + (l * 200 >> 8))); L[x] = add(s, o); L[x + 1] = add(s2, o); } else { L[x] = s + o; L[x + 1] = s2 + o; }        // away from the rim the sum never passes full
    }
}
static void ea_row(int y, uint32_t *L, int x0, int x1) {
    const uint32_t hr = (uint32_t)(y & 1) << 13;               // the cloud sheet has half the rows: every other line looks half a row further
    GROW const int Y = (int)(EA_S1 * 32768 * (PC - y - .5f) / R0); uint32_t a = 0, b = 0; const int e0 = x0 & ~1, e1 = (x1 + 1) & ~1;      // whole pairs; the neighbours' pixels are put back
    if (e0 < x0) a = L[e0]; if (e1 > x1 && x1 < WN) b = L[x1];
    if (e0 < HW - 1) ea_half(L, e0, e1 < HW - 1 ? e1 : HW - 1, g, 1, Y, hr);
    if (e0 <= HW - 1 && e1 > HW - 1) ea_half(L, HW - 1, HW + 1, g, 2, Y, hr);
    if (e1 > HW + 1) ea_half(L, e0 > HW + 1 ? e0 : HW + 1, e1, g, 0, Y, hr);
    if (e0 < x0) L[e0] = a; if (e1 > x1 && x1 < WN) L[x1] = b;
}
static int ea_build(nx_rec_t *r, const sph_view_t *v) {
    // comes up with this minute's real daylight, then turns once in 80 seconds. The clouds drift a little faster than the ground
    double lon = ea_lon - (v->now - ea_t0) * 360 / 80; ea_r = (uint32_t)(int)(fmod(fmod(lon / 360 + .5, 1) + 1, 1) * 8192) & 8191; ea_c = (ea_r - turn(v->now, 420)) & 8191;
    nx_field(r, ea_row, stamp(v->now), PC, PC, 0, 233, v->a); r->op[r->nops - 1].mode = 1;
    nx_glow(r, PC - 92, PC - 34, 64, 0xFFF6DE, .20f * v->a);                                         // the sun's glint
    return 25;
}

// ================ all of them ================
// The first seconds after a start: a side task builds the faces one after another, the one being asked for first. After that nothing is ever built again
void (*sphere_wake)(void);
int sphere_init(size_t spare) { if (!ARENA) { ARENA = malloc(SPH_ARENA + 64); if (ARENA) ARENA += -(uintptr_t)ARENA & 63; if (ARENA && spare >= SPH_EARTH_BYTES) ea_fast = malloc(SPH_EARTH_BYTES + 64); if (ea_fast) ea_fast += -(uintptr_t)ea_fast & 63; } return ARENA ? 0 : -1; }
static int make(int f, double now) {
    int e = f == SPH_BLACKHOLE ? bh_open() : f == SPH_PLASMA ? pl_open() : f == SPH_SUN ? su_open() : f == SPH_MOON ? mo_open(now) : f == SPH_ZODIAC ? sk_open() : f == SPH_EYE ? ey_open() : f == SPH_NEBULA ? ne_open() : ea_open();
    __sync_synchronize(); ready[f] = e ? 2 : 1; return e;
}
int sphere_work(double now) {
    if (!ARENA) return 0; int f = asked; if (f >= 0 && !ready[f]) { make(f, now); return 1; }
    for (f = 0; f < SPH_N; f++) if (!ready[f]) { make(f, now); return 1; }
    if (mo_y >= 0) { mo_strip(); return 1; }
    if (ready[SPH_MOON] == 1 && fabs(now - mo_t) > 1800) { mo_begin(now); return 1; }               // the shadow moves 1 px in 20 minutes
    return 0;
}
int sphere_build(nx_rec_t *r, int f, const sph_view_t *v) {
    static int (*const BUILD[SPH_N])(nx_rec_t *, const sph_view_t *) = {bh_build, pl_build, su_build, mo_build, sk_build, ey_build, ne_build, ea_build}; static int shown = -1; static double last;
    if (f < 0 || f >= SPH_N) return -1;
    if (!sphere_wake) { if (sphere_init(SPH_EARTH_BYTES)) return -1; if (!ready[f]) make(f, v->now); if (f == SPH_MOON && fabs(v->now - mo_t) > 1800) { mo_begin(v->now); while (mo_y >= 0) mo_strip(); } }
    asked = f; if (ready[f] != 1) return -1; __sync_synchronize();
    if (shown != f || v->now - last > 2 || v->now < last - 2) {    // just came up: the sky and the Earth start from this moment
        if (shown != f) gen += 0x10001; shown = f; sk_open_t = ea_t0 = v->now; double la, lo; sph_sun_point(v->now, &la, &lo); ea_lon = lo - atan2(EA_S0, EA_S2) * 180 / M_PI;
    }
    last = v->now; r->vis = NX_VIS_R; return BUILD[f](r, v);
}
int sphere_ready(int f) { return f >= 0 && f < SPH_N && ready[f] == 1; }
