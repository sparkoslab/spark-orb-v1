// Spark voice orb renderer for the ESP32-S3 (see orb_render.h). The maths:
// per-spike angular wedges with precomputed profile tables, 1-D radial/angular tables for the smooth terms,
// tone LUT, dither. Differences from the prototype, all for the S3's memory/FPU:
//  - single-precision float in the pixel loops (the S3 FPU is single-precision; doubles stay in the per-frame scalars
//    where the app's hash needs them),
//  - quadrant-symmetric polar table (r + angle in turns) so it fits in internal SRAM,
//  - per-spike per-row x spans (the prototype scanned the whole square and counted the waste),
//  - the profile table's current energy slice copied to internal RAM (only one slice is read per frame),
//  - row bands with their own accumulators so both cores render at once,
//  - dither from a per-pixel hash instead of one frame-long LCG (bands render out of order).
#include "orb_render.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_attr.h"
#define ORB_EXT_BSS EXT_RAM_BSS_ATTR   // 35 KB of tables out of internal RAM (Wi-Fi/mics/OTA need it)
#include "esp_timer.h"
#include "esp_memory_utils.h"
#define RT_NOW() esp_timer_get_time()
#define RT_INT(p) esp_ptr_internal(p)
#define ORB_FAST_ALLOC(n) orb_alloc_internal(n)
#define ORB_BIG_ALLOC(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
// Wi-Fi's static rx buffers, I2S DMA and task stacks come up after the renderer; leave them this much internal RAM
// (measured on the board: display 100 KB incl. stacks, then Wi-Fi 64 KB, audio 9 KB, feed + websocket ~16 KB;
//  at 72 KB the websocket task could not be created, so with the display up every table lands in PSRAM)
//  then with the 35 KB of tables moved to PSRAM bss: mics 12 KB + two stream tasks + OTA 8 KB still come after; 160 KB keeps
//  ~30 KB spare with privacy off (only the polar table, the hottest, stays internal)
#define ORB_INTERNAL_FLOOR (160 * 1024)
static void *orb_alloc_internal(size_t n) {
    void *p = NULL;
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= n + ORB_INTERNAL_FLOOR) p = heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
#else
#define ORB_EXT_BSS
#define RT_NOW() 0
#define RT_INT(p) 1
#define ORB_FAST_ALLOC(n) malloc(n)
#define ORB_BIG_ALLOC(n) malloc(n)
#endif

#define PI_D 3.14159265358979323846
#define TWO_PI_F 6.28318530717958647692f
#define Z 0.72
#define RG (0.965 * Z)
#define NSPK 14
#define NE 8
#define NX 64
#define ND 128
#define DMAX 0.34f
#define NA 1024
#define NR 512
#define NX2 32
#define ND2 64
#define D2MAX 0.03f
#define NRAD_MAX 168

static inline double fract_d(double x) { return x - floor(x); }
static inline double hh(double x) { return fract_d(sin(x * 127.1) * 43758.5453); }
static inline double n1(double x) { double i = floor(x), f = x - i; f = f * f * (3. - 2. * f); return hh(i) * (1 - f) + hh(i + 1.) * f; }
static inline double gmod(double x, double y) { return x - y * floor(x / y); }
static inline double wrapA(double a) { return gmod(a + PI_D, 2 * PI_D) - PI_D; }
static inline double sstep(double a, double b, double x) { double t = (x - a) / (b - a); t = t < 0 ? 0 : t > 1 ? 1 : t; return t * t * (3. - 2. * t); }
static inline double clamp01(double x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static inline double mx(double a, double b, double t) { return a + (b - a) * t; }

// value noise with a one-cell cache: along a monotonic sweep each lattice hash is computed once (the hash is a double
// sin, slow without a double FPU; a sweep of 100 radii crosses only ~10-30 cells)
typedef struct { double cell; double h0, h1; int valid; } n1c_t;
static inline double n1s(n1c_t *c, double x) {
    double i = floor(x), f = x - i;
    if (!c->valid || i != c->cell) {
        if (c->valid && i == c->cell + 1.) { c->h0 = c->h1; c->h1 = hh(i + 1.); }
        else { c->h0 = hh(i); c->h1 = hh(i + 1.); }
        c->cell = i; c->valid = 1;
    }
    f = f * f * (3. - 2. * f);
    return c->h0 * (1 - f) + c->h1 * f;
}

// the same noise with float arithmetic. x = (small float part) + c, where c (it carries the time, so it can be
// huge) is split once per frame into an integer cell base cb (double) and a fraction; only the lattice hash at the absolute
// cell is computed in double, and only when the cell changes. Same values as n1s() to float precision.
static inline float n1sr(n1c_t *c, double cb, float xrel) {
    float fi = floorf(xrel); double cell = cb + (double)(int)fi; float f = xrel - fi;
    if (!c->valid || cell != c->cell) {
        if (c->valid && cell == c->cell + 1.) { c->h0 = c->h1; c->h1 = hh(cell + 1.); }
        else { c->h0 = hh(cell); c->h1 = hh(cell + 1.); }
        c->cell = cell; c->valid = 1;
    }
    f = f * f * (3.f - 2.f * f);
    return (float)c->h0 * (1.f - f) + (float)c->h1 * f;
}
static inline void split_c(double c, double *cb, float *cf) { *cb = floor(c); *cf = (float)(c - *cb); }
static inline float sstepf_r(float a, float b, float x) { float t = (x - a) / (b - a); t = t < 0 ? 0 : t > 1 ? 1 : t; return t * t * (3.f - 2.f * t); }

typedef struct { double base, bend, L, hit, invL, r0, side, L2; int branch; } Spike;

static void spike_params(double t, double e, double pulse, Spike *S) {
    double tick = floor(t * 11.);
    for (int k = 0; k < NSPK; k++) {
        double fk = k; Spike *s = &S[k];
        s->base = fk * .44879895 + .16 * sin(t * .31 + fk * 1.7) + .09 * sin(t * .73 + fk * 4.1);
        s->bend = (.9 * sin(t * .57 + fk * 2.3) + .5 * sin(t * 1.31 + fk * 5.9)) * (.5 + .5 * e);
        double rate = 1.3 + 2.2 * hh(fk * 5.3), ph = t * rate * (.7 + .6 * e) + hh(fk * 2.9) * 9.;
        double k0 = floor(ph), fr = ph - k0; fr = fr * fr * (3. - 2. * fr);
        double a0 = hh(fk * 13.1 + k0 * 1.731), a1 = hh(fk * 13.1 + (k0 + 1.) * 1.731);
        double target = mx(pow(a0, 1.6), pow(a1, 1.6), fr);
        double flick = .85 + .15 * hh(fk * 3.1 + tick) + .25 * pulse * hh(fk + tick * .7);
        double L = (.22 + .78 * target) * flick * (.6 + .4 * e);
        s->hit = sstep(RG * .86, RG * 1.05, L * 1.15);
        L = fmin(L * 1.15, RG) / 1.15 * (1. + .15 * s->hit);
        s->L = L; s->invL = 1. / L;
        s->branch = (gmod(fk, 3.) < .5);
        s->r0 = L * (.35 + .15 * hh(fk + tick * .37)); s->side = hh(fk * 7. + tick) > .5 ? 1. : -1.; s->L2 = L * .42;
    }
}

// ---------------- static tables (built once) ----------------
static int W, H, C;            // internal size, quadrant side, centre index
static float half_f;
static uint16_t *polR, *polA;  // quadrant: r (q units, /R16 scale), angle in turns [0,.25] (x 65535*4)
#define R16 (65535.0 / (RG + .05))
static uint16_t *prof_all;     // [NE][NX][ND][3] in PSRAM
static uint16_t *prof_cur;     // the current energy slice [NX][ND][3], internal RAM
static int prof_cur_ei = -1;
static uint16_t prof2[NX2][ND2];
static float lutP7[NX], lutSM[256];
static ORB_EXT_BSS float lutTone[4096];

// ---------------- per-frame state ----------------
typedef struct {
    float base_t, invL, L, r0, L2; int branch, ext;
    float TH[NRAD_MAX], TB[NRAD_MAX];   // centreline / branch angle (turns) at radius index ri = r*half
    int16_t *xs, *xe;                    // per-row x span (W entries each), xs > xe = empty
} SpikeF;
static ORB_EXT_BSS SpikeF SF[NSPK];
static int16_t *spans;
static float SA[NA], HA[NA];
static float SR[NR], BR[NR], HR[NR], CB[NR], ER[NR], BL[NR], HE[NR];
static float rscale, shimmer;
static uint32_t frame_seed;
static int nrad;

volatile int64_t ORB_RT_SPIKE_US, ORB_RT_FINAL_US;   // perf: render time split, both cores summed
int orb_render_where(void) { return (RT_INT(polR) ? 1 : 0) | (RT_INT(polA) ? 2 : 0) | (RT_INT(spans) ? 4 : 0) | (RT_INT(prof_cur) ? 8 : 0) | (RT_INT(SF) ? 16 : 0) | (RT_INT(lutTone) ? 32 : 0); }
size_t orb_render_scratch_bytes(int rows) { return (size_t)rows * W * 4 * sizeof(float); }
int orb_render_wi(void) { return W; }

int orb_render_init(int wi) {
    if (wi < 31 || !(wi & 1)) return -1;
    W = wi; H = (W + 1) / 2; C = (W - 1) / 2; half_f = W / 2.f;
    nrad = (int)ceil((RG + .01) / Z * half_f) + 3;
    if (nrad > NRAD_MAX) return -2;
    polR = ORB_FAST_ALLOC(sizeof(uint16_t) * H * H); polA = ORB_FAST_ALLOC(sizeof(uint16_t) * H * H);
    spans = ORB_FAST_ALLOC(sizeof(int16_t) * NSPK * W * 2);
    prof_all = ORB_BIG_ALLOC(sizeof(uint16_t) * NE * NX * ND * 3);
    prof_cur = ORB_FAST_ALLOC(sizeof(uint16_t) * NX * ND * 3);
    if (!polR || !polA || !spans || !prof_all || !prof_cur) return -3;
    for (int k = 0; k < NSPK; k++) { SF[k].xs = spans + (size_t)k * W * 2; SF[k].xe = SF[k].xs + W; }
    for (int iy = 0; iy < H; iy++) for (int ix = 0; ix < H; ix++) {
        double ux = 2.0 * ix / W, uy = 2.0 * iy / W;           // |ux|, |uy| of a pixel ix/iy steps from the centre
        double r = hypot(ux * Z, uy * Z), a = atan2(uy, ux) / (2 * PI_D);
        polR[iy * H + ix] = (uint16_t)(r * R16 > 65535 ? 65535 : r * R16 + .5);   // beyond RG+.05 = outside the disc anyway
        polA[iy * H + ix] = (uint16_t)(a * 4 * 65535 + .5);
    }
    for (int ei = 0; ei < NE; ei++) {
        double e = (double)ei / (NE - 1);
        for (int xi = 0; xi < NX; xi++) {
            double x = (xi + .5) / NX * 1.15;
            double w = .075 * pow(fmax(1. - x, 0.), 1.15) * (.85 + .3 * e) + .002;
            for (int di = 0; di < ND; di++) {
                double d = (double)di / ND * DMAX;
                double spike = sstep(w, w * .62, d) * sstep(1.08, .9, x);
                double hot = clamp01(exp(-d * d / (w * w * .035 + 1e-6)) * fmax(1. - x * .85, 0.) * 1.3);
                double glow = (exp(-d / (.012 + .02 * x)) * .6 + exp(-d / (.05 + .05 * x)) * .3 + exp(-d / (.16)) * .12) * fmax(1. - x, 0.);
                uint16_t *p = prof_all + (((size_t)ei * NX + xi) * ND + di) * 3;
                p[0] = (uint16_t)(spike * 4095 + .5); p[1] = (uint16_t)(hot * 4095 + .5); p[2] = (uint16_t)(glow * 4095 + .5);
            }
        }
    }
    for (int xi = 0; xi < NX2; xi++) {
        double x2 = (xi + .5) / NX2, w2 = .012 * (1. - x2) + .0018;
        for (int di = 0; di < ND2; di++) { double d2 = (double)di / ND2 * D2MAX; prof2[xi][di] = (uint16_t)(sstep(w2, w2 * .3, d2) * (1. - x2) * 4095 + .5); }
    }
    for (int xi = 0; xi < NX; xi++) { double x = (xi + .5) / NX * 1.15; lutP7[xi] = (float)(.35 + .65 * pow(fmax(1. - x, 0.), .7)); }
    for (int i = 0; i < 256; i++) lutSM[i] = (float)sstep(.15, .6, i / 255. * 1.2);
    for (int i = 0; i < 4096; i++) { double c = i / 1024.; lutTone[i] = (float)(c / (1. + c * .25)); }
    prof_cur_ei = -1;
    return 0;
}

void orb_render_prepare(double t, float e_f, float pulse_f) {
    double e = e_f, pulse = pulse_f;
    Spike S[NSPK]; spike_params(t, e, pulse, S);
    shimmer = (float)(.92 + .08 * hh(floor(t * 48.)) + .04 * sin(t * 90.));
    int ei = (int)(e * (NE - 1) + .5); if (ei < 0) ei = 0; if (ei > NE - 1) ei = NE - 1;
    if (ei != prof_cur_ei) { memcpy(prof_cur, prof_all + (size_t)ei * NX * ND * 3, sizeof(uint16_t) * NX * ND * 3); prof_cur_ei = ei; }
    double half = half_f;

    // angular splash: only the spikes that hit the rim, only inside +-3 sigma of each
    double sa = (.12 + .12 * e + .3 * pulse), talk = sstep(.08, .6, pulse);
    for (int i = 0; i < NA; i++) SA[i] = 0;
    if (talk > 0) for (int k = 0; k < NSPK; k++) if (S[k].hit > 0) {
        double c = gmod(S[k].base, 2 * PI_D) / (2 * PI_D) * NA; int span = (int)(3 * sa / (2 * PI_D) * NA) + 1;
        for (int j = -span; j <= span; j++) {
            int i = ((int)floor(c) + j) % NA; if (i < 0) i += NA;
            double a = (i + .5) / NA * 2 * PI_D, q = fabs(wrapA(a - S[k].base)) / sa;
            SA[i] += (float)S[k].hit * expf(-(float)(q * q)) * (float)talk;   // float exp (double exp is software on the S3)
        }
    }
    n1c_t ch = {0};
    { double cb; float cf; split_c(t * .15, &cb, &cf);
      for (int i = 0; i < NA; i++) { float a = (i + .5f) / NA * TWO_PI_F; HA[i] = n1sr(&ch, cb, a * 2.f + cf); } }
    double coreR = .05 + .012 * e + .02 * pulse + .006 * sin(t * 23.), sr = (.03 + .03 * e + .04 * pulse);
    n1c_t cr = {0};
    // root cause (voice orb, 136 ms of per-frame prepare on the board): these 512-entry radial tables used double
    // exp() five times per entry, software double on the S3. Same formulas in float (the noise hash stays double, cached).
    {
        const float sr_f = (float)sr, cr2 = (float)(coreR * coreR), bp = (float)(.35 * pulse * talk), fe = (float)e, fp = (float)pulse;
        const float bl_k = 1.f / (.09f + .05f * fe), bl_a = .55f + .35f * fe, he_k = 1.f / (.32f + .15f * fe), he_a = .10f + .12f * fe + .2f * fp, rg = (float)RG;
        double hcb; float hcf; split_c(-t * .4, &hcb, &hcf);
        for (int i = 0; i < NR; i++) {
            float r = (i + .5f) / NR * (rg + .02f), dr = fabsf(r - rg);
            SR[i] = expf(-dr / sr_f); BR[i] = expf(-dr / .028f) * bp;
            HR[i] = n1sr(&cr, hcb, r * 6.f + hcf); CB[i] = expf(-r * r / cr2); ER[i] = (float)sstep(RG + .004, RG - .006, r);
            BL[i] = expf(-r * bl_k) * bl_a; HE[i] = expf(-r * he_k) * he_a * (float)sstep(RG, RG - .06, r);
        }
    }
    rscale = (float)(NR / (RG + .02));

    int Rpx = (int)ceil((RG + .01) / Z * half) + 1;
    float dpx = (float)(DMAX / Z * half) + 2.f;                // DMAX in internal pixels, plus slack
    for (int k = 0; k < NSPK; k++) {
        Spike *s = &S[k]; SpikeF *f = &SF[k]; double fk = k;
        f->invL = (float)s->invL; f->L = (float)s->L; f->r0 = (float)s->r0; f->L2 = (float)s->L2; f->branch = s->branch;
        int ext = (int)ceil(1.15 * s->L / Z * half) + 1; if (ext > Rpx) ext = Rpx; f->ext = ext;
        n1c_t c1 = {0}, c2 = {0}, c3 = {0};
        // float per radius (was double: ~100 ms a frame of software double on the S3 for the 14 spikes)
        double cb1, cb2, cb3; float cf1, cf2, cf3;
        split_c(-t * 9. + fk * 5., &cb1, &cf1); split_c(t * 31. + fk * 11., &cb2, &cf2); split_c(t * 21. + fk, &cb3, &cf3);
        const float invL = (float)s->invL, ek = (float)(.5 + .7 * e), sbase = (float)s->base, sbend = (float)s->bend * .9f;
        const float r0 = (float)s->r0, invL2 = (float)(1. / s->L2), side = (float)s->side, inv2pi = (float)(1. / (2 * PI_D)), hf = (float)half;
        for (int ri = 0; ri < nrad; ri++) {
            float r = ri / hf, x = r * invL, jit = sstepf_r(.04f, .2f, r), rr = r > .02f ? r : .02f;
            float jag = ((n1sr(&c1, cb1, r * 9.f + cf1) - .5f) * .035f + (n1sr(&c2, cb2, r * 34.f + cf2) - .5f) * .012f) * jit * ek * (.3f + x);
            f->TH[ri] = (sbase + jag / rr + sbend * r * r) * inv2pi;
            if (s->branch) {
                float x2 = (r - r0) * invL2, jag2 = (n1sr(&c3, cb3, r * 30.f + cf3) - .5f) * .02f;
                f->TB[ri] = (sbase + jag / rr + side * (.22f * x2) + jag2 / rr) * inv2pi;
            }
        }
        // row spans: union of discs (radius DMAX) around centreline samples every 3 px of radius
        for (int y = 0; y < W; y++) { f->xs[y] = (int16_t)W; f->xe[y] = -1; }
        double rmax = fmin(1.15 * s->L, RG + .01);
        for (double rr = 0; ; rr += 3.0 / half) {
            double r = rr > rmax ? rmax : rr; int ri = (int)(r * half); if (ri > nrad - 2) ri = nrad - 2;
            float th = f->TH[ri] * TWO_PI_F;
            double px = C + (r / Z) * cosf(th) * half, py = C - (r / Z) * sinf(th) * half;   // float cos/sin
            float rad = dpx + 3.f;
            int y0 = (int)floor(py - rad), y1 = (int)ceil(py + rad);
            int x0 = (int)floor(px - rad), x1 = (int)ceil(px + rad);
            if (y0 < 0) y0 = 0; if (y1 > W - 1) y1 = W - 1; if (x0 < 0) x0 = 0; if (x1 > W - 1) x1 = W - 1;
            for (int y = y0; y <= y1; y++) { if (x0 < f->xs[y]) f->xs[y] = (int16_t)x0; if (x1 > f->xe[y]) f->xe[y] = (int16_t)x1; }
            if (rr >= rmax) break;
        }
    }
    frame_seed = (uint32_t)(t * 1000) * 2654435761u;
}

static inline void polar_at(int px, int py, float *r, float *a) {
    int ix = px >= C ? px - C : C - px, iy = py >= C ? py - C : C - py;
    float a0 = polA[iy * H + ix] * (float)(1.0 / (4 * 65535.0)); *r = polR[iy * H + ix] * (float)(1.0 / R16);
    int right = px >= C, up = py <= C;                         // uy >= 0 on the upper half
    *a = right ? (up ? a0 : 1.f - a0) : (up ? .5f - a0 : .5f + a0);
}

void orb_render_rows(int y0, int y1, uint8_t *rgb, void *scratch, orb_render_stats_t *st) {
    int64_t rt0 = RT_NOW();
    float *acc = (float *)scratch; int rows = y1 - y0;
    memset(acc, 0, orb_render_scratch_bytes(rows));
    const float hf = half_f;
    uint64_t accepted = 0, disc = 0;
    for (int k = 0; k < NSPK; k++) {
        const SpikeF *f = &SF[k];
        for (int py = y0; py < y1; py++) {
            int xs = f->xs[py], xe = f->xe[py]; if (xs > xe) continue;
            float *Arow = acc + (size_t)(py - y0) * W * 4;
            for (int px = xs; px <= xe; px++) {
                float r, ang; polar_at(px, py, &r, &ang);
                float x = r * f->invL; if (x > 1.15f) continue;
                float rf = r * hf; int ri = (int)rf; float rt = rf - ri; if (ri > nrad - 2) { ri = nrad - 2; rt = 1.f; }
                float th = f->TH[ri] + (f->TH[ri + 1] - f->TH[ri]) * rt;
                float dth = ang - th; dth -= floorf(dth + .5f);           // wrap to [-.5,.5) turns
                float d = fabsf(dth) * TWO_PI_F * r; if (d >= DMAX) continue;
                accepted++;
                int xi = (int)(x * (NX / 1.15f)); if (xi > NX - 1) xi = NX - 1;
                float df = d * (ND / DMAX); int di = (int)df; if (di > ND - 1) di = ND - 1; float ff = df - di; int di1 = di + 1 < ND ? di + 1 : di;
                const uint16_t *p0 = prof_cur + ((size_t)xi * ND + di) * 3, *p1 = prof_cur + ((size_t)xi * ND + di1) * 3;
                const float q = 1.f / 4095.f;
                float sp = (p0[0] + (p1[0] - p0[0]) * ff) * q, h = (p0[1] + (p1[1] - p0[1]) * ff) * q, g = (p0[2] + (p1[2] - p0[2]) * ff) * q;
                float amp = lutP7[xi]; int gi = (int)(d * f->invL * (255.f / 1.2f)); if (gi > 255) gi = 255; float gm = lutSM[gi];
                float *A = Arow + px * 4;
                A[0] += (.10f + .85f * h) * amp * sp * .8f + (.08f + .27f * gm) * g * 1.2f;
                A[1] += (.55f + .44f * h) * amp * sp * .8f + (.6f - .35f * gm) * g * 1.2f;
                A[2] += amp * sp * .8f + g * 1.2f;
                float am = sp > g * .8f ? sp : g * .8f; if (am > A[3]) A[3] = am;
                if (f->branch) {
                    float x2 = (r - f->r0) / f->L2;
                    if (x2 > 0.f && x2 < 1.f) {
                        float thb = f->TB[ri] + (f->TB[ri + 1] - f->TB[ri]) * rt;
                        float db = ang - thb; db -= floorf(db + .5f);
                        float d2 = fabsf(db) * TWO_PI_F * r;
                        if (d2 < D2MAX) {
                            int x2i = (int)(x2 * NX2); int d2i = (int)(d2 * (ND2 / D2MAX));
                            float b = prof2[x2i][d2i] * q;
                            A[0] += (.2f + .7f * b) * b; A[1] += (.75f + .23f * b) * b; A[2] += b; if (b > A[3]) A[3] = b;
                        }
                    }
                }
            }
        }
    }
    int64_t rt1 = RT_NOW(); ORB_RT_SPIKE_US += rt1 - rt0;
    const float rlim = (float)(RG + .01);
    for (int py = y0; py < y1; py++) for (int px = 0; px < W; px++) {
        float r, ang; polar_at(px, py, &r, &ang);
        uint8_t *o = rgb + ((size_t)py * W + px) * 3;
        if (r > rlim) { o[0] = o[1] = o[2] = 0; continue; }
        disc++;
        int ri = (int)(r * rscale); if (ri > NR - 1) ri = NR - 1; int ai = (int)(ang * NA); if (ai > NA - 1) ai = NA - 1;
        float *A = acc + ((size_t)(py - y0) * W + px) * 4;
        float cr = A[0], cg = A[1], cb = A[2], al = A[3];
        float core = CB[ri], bloom = BL[ri];
        cr += core * 1.4f + .3f * bloom; cg += core * 1.4f + .8f * bloom; cb += core * 1.4f + bloom;
        float m = core > bloom * .85f ? core : bloom * .85f; if (m > al) al = m;
        float splash = SA[ai] * SR[ri], band = BR[ri];
        cr += .6f * splash * 1.7f + .15f * (band + splash * .5f); cg += .93f * splash * 1.7f + .6f * (band + splash * .5f); cb += splash * 1.7f + (band + splash * .5f);
        m = splash * 1.3f + band; if (m > 1) m = 1; if (m > al) al = m;
        float edge = ER[ri]; cr *= edge * shimmer; cg *= edge * shimmer; cb *= edge * shimmer; al *= edge;
        float hz = HA[ai] * .5f + HR[ri] * .5f, haze = HE[ri] * (.6f + .4f * hz);
        cr += .06f * haze; cg += .4f * haze; cb += .85f * haze; if (haze * .9f > al) al = haze * .9f;
        uint32_t hsh = (frame_seed ^ ((uint32_t)(py * W + px) * 2654435761u)) * 1664525u + 1013904223u;
        float dn = ((hsh >> 8) * (1.f / 16777216.f) - .5f) * .018f; cr += dn; cg += dn; cb += dn;
        int tr = (int)(cr * 1024), tg = (int)(cg * 1024), tb = (int)(cb * 1024);
        tr = tr < 0 ? 0 : tr > 4095 ? 4095 : tr; tg = tg < 0 ? 0 : tg > 4095 ? 4095 : tg; tb = tb < 0 ? 0 : tb > 4095 ? 4095 : tb;
        float a = al > 1 ? 1 : al;
        float v0 = lutTone[tr] * a, v1 = lutTone[tg] * a, v2 = lutTone[tb] * a;
        o[0] = (uint8_t)((v0 > 1 ? 1 : v0) * 255.f + .5f); o[1] = (uint8_t)((v1 > 1 ? 1 : v1) * 255.f + .5f); o[2] = (uint8_t)((v2 > 1 ? 1 : v2) * 255.f + .5f);
    }
    ORB_RT_FINAL_US += RT_NOW() - rt1;
    if (st) { st->accepted += accepted; st->disc += disc; st->tested_rows += rows; }
}
