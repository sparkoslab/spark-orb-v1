// "sky" face, see orb_sky.h. Per frame: sidereal time from the orb's clock -> every star above the horizon through one
// camera (stereographic about the camera centre: the full view is the whole sky with the horizon on the rim, north up,
// east left as when you look up; the zoom slides the centre from the zenith to the chosen constellation and narrows the
// field), then the hold "leans" the camera sideways so stars shift by 1/distance. Stars become soft splats bucketed by
// panel row and the stick figures AA segments, so the firmware can compose any band of rows on either core.
#include "orb_sky.h"
#include "orb_ui.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM                    // tables live in PSRAM on the orb: internal RAM is spent (~31 KB free at run time)
#include "esp_attr.h"
#define ORB_PSRAM_BSS EXT_RAM_BSS_ATTR
#else
#define ORB_PSRAM_BSS
#endif
#if 0   /* IRAM placement measured no gain (-7) and cost 6.9 KB internal RAM */
#define ORB_HOT IRAM_ATTR                 // the per-pixel loops run from internal RAM, not through the 32 KB flash cache
#else
#define ORB_HOT
#endif

#define PC 233.0f
#define EXT_MAX 12                     // panel rows a star splat may reach from its centre (3 sigma of the widest glow)
typedef struct { float x, y, a0, k0, a1, k1, r, g, b, hr, hg, hb; int16_t x0, x1, y0, y1; } splat_t;   // core colour r,g,b; halo colour h*
#define HC 8                           // navy haze grid: one cell per 8x8 panel px (the reference's glass glows around bright areas)
#define HN (ORB_PANEL / HC + 2)
ORB_PSRAM_BSS static float HZ[HN][HN], HZT[HN][HN];
typedef struct { float x0, y0, x1, y1, il2, ca, ga, r, g, b, gr, gg, gb, ext; const float *lc, *lg; int16_t ymin, ymax; } seg_t;
#define LSTEP 4.f                      // line profile LUT: entries per px^2 of squared distance
#define LN 512
#define BAND 16
#define NBAND ((ORB_PANEL + BAND - 1) / BAND)
ORB_PSRAM_BSS static float LCORE[2][LN], LGLOW[2][LN];   // [0] every figure, [1] the zoom target (rebuilt per frame: it thickens)
ORB_PSRAM_BSS static uint16_t band_off[NBAND + 1]; static uint16_t *band_seg; static int band_cap;

static splat_t *SP; static int nsp;
static int32_t *nxt; ORB_PSRAM_BSS static int32_t head[ORB_PANEL + 2 * EXT_MAX + 2];
static seg_t *SG; static int nsg;
ORB_PSRAM_BSS static float LUT[257];                 // exp(-q) for q = 0..8 in 1/32 steps
static int target = -1;
static int haze_on;                   // the haze is a full-view look; zoom frames skip it (they must stay fast, the full view refreshes slowly)
static float phase_e; static double phase_ph;
ORB_PSRAM_BSS static float MS_F[256], MS_SQ[256], MS_P35[256], MS_P30[256];   // per catalogue magnitude step: flux and its powers (no powf per star per frame)
#ifdef ORB_SKY_COUNT
long SKY_LPX, SKY_SPX, SKY_SEGROW, SKY_PITER, SKY_PPROJ, SKY_HPX;   // sim cost model: line px, star px, segment-row visits, prepare loop / projections
#define CNT(v) (v)++
#else
#define CNT(v)
#endif
static int mk_on; static float mk_x, mk_y, mk_a; static const char *mk_name = "-";

// The reference's one teal ring sits ~15 deg south of the Great Square at the post's time, where Saturn (and Neptune)
// were (planets_check.py, BUILD.md): read as "the planet that is up". Brightest-first order, typical magnitudes.
// Mean elements + rates per century, J2000 (Standish, JPL "Approximate positions of the planets", 1800-2050).
static const double PEL[][12] = {
    {0.72333566, 0.00677672, 3.39467605, 181.97909950, 131.60246718, 76.67984255, 0.00000390, -0.00004107, -0.00078890, 58517.81538729, 0.00268329, -0.27769418},
    {5.20288700, 0.04838624, 1.30439695, 34.39644051, 14.72847983, 100.47390909, -0.00011607, -0.00013253, -0.00183714, 3034.74612775, 0.21252668, 0.20469106},
    {1.52371034, 0.09339410, 1.84969142, -4.55343205, -23.94362959, 49.55953891, 0.00001847, 0.00007882, -0.00813131, 19140.30268499, 0.44441088, -0.29257343},
    {9.53667594, 0.05386179, 2.48599187, 49.95424423, 92.59887831, 113.66242448, -0.00125060, -0.00050991, 0.00193609, 1222.49362201, -0.41897216, -0.28867794},
    {0.38709927, 0.20563593, 7.00497902, 252.25032350, 77.45779628, 48.33076593, 0.00000037, 0.00001906, -0.00594749, 149472.67411175, 0.16047689, -0.12534081},
    {1.00000261, 0.01671123, -0.00001531, 100.46457166, 102.93768193, 0.0, 0.00000562, -0.00004392, -0.01294668, 35999.37244981, 0.32327364, 0.0}};
static const char *PNAME[] = {"Venus", "Jupiter", "Mars", "Saturn", "Mercury"};
static void helio(const double *e0, double T, double *o) {
    double a = e0[0] + e0[6] * T, e = e0[1] + e0[7] * T, I = (e0[2] + e0[8] * T) * M_PI / 180, L = e0[3] + e0[9] * T, w = e0[4] + e0[10] * T, O = e0[5] + e0[11] * T;
    double M = fmod(L - w, 360.0); if (M > 180) M -= 360; if (M < -180) M += 360; M *= M_PI / 180;
    double om = (w - O) * M_PI / 180, Or = O * M_PI / 180, E = M + e * sin(M);
    for (int i = 0; i < 6; i++) E -= (E - e * sin(E) - M) / (1 - e * cos(E));
    double xp = a * (cos(E) - e), yp = a * sqrt(1 - e * e) * sin(E);
    double co = cos(om), so = sin(om), cO = cos(Or), sO = sin(Or), cI = cos(I), sI = sin(I);
    o[0] = (co * cO - so * sO * cI) * xp + (-so * cO - co * sO * cI) * yp;
    o[1] = (co * sO + so * cO * cI) * xp + (-so * sO + co * cO * cI) * yp;
    o[2] = so * sI * xp + co * sI * yp;
}
static void planet_eq(int k, double d_j2000, float *v) {   // geocentric unit vector, equatorial J2000
    double T = d_j2000 / 36525.0, p[3], E[3]; helio(PEL[k], T, p); helio(PEL[5], T, E);
    double x = p[0] - E[0], y = p[1] - E[1], z = p[2] - E[2], eps = 23.43928 * M_PI / 180;
    double yq = y * cos(eps) - z * sin(eps), zq = y * sin(eps) + z * cos(eps), n = sqrt(x * x + yq * yq + zq * zq);
    v[0] = (float)(x / n); v[1] = (float)(yq / n); v[2] = (float)(zq / n);
}
void orb_sky_planet(int k, double epoch, float *v) { planet_eq(k, epoch / 86400.0 + 2440587.5 - 2451545.0, v); }
float ORB_SKY_ROLL_DEG = ORB_SKY_ROLL_DEFAULT;
static int forced = -1;
void orb_sky_force_target(const char *abbr) { forced = -1; for (int i = 0; abbr && i < ORB_SKY_NCONS; i++) if (!strcmp(ORB_SKY_CONS[i].abbr, abbr)) forced = i; }
const char *orb_sky_marker(void) { return mk_on ? mk_name : "-"; }

static inline float ex(float q) { return q >= 8.f ? 0.f : LUT[(int)(q * 32.f)]; }
static inline float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static inline float sstep(float a, float b, float x) { float t = clampf((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }
static inline float dot3(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static inline void cross3(const float *a, const float *b, float *o) { o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0]; }
static inline void norm3(float *a) { float n = sqrtf(dot3(a, a)) + 1e-12f; a[0] /= n; a[1] /= n; a[2] /= n; }

int orb_sky_init(void) {
    if (SP && nxt && SG && band_seg) return 0;
    for (int i = 0; i <= 256; i++) LUT[i] = expf(-i / 32.f);
    LUT[256] = 0;
    for (int i = 0; i < 256; i++) { float f = powf(10.f, -.4f * (i * .05f - 3.f)); MS_F[i] = f; MS_SQ[i] = fminf(1.f, sqrtf(f)); MS_P35[i] = fminf(1.f, powf(f, .35f)); MS_P30[i] = fminf(1.f, powf(f, .3f)); }
    int ns = 0; while (ns < ORB_SKY_NSTARS && ORB_SKY_STARS[ns].mag * .05f - 2.f <= 6.1f) ns++;                       // room for the stars this face can ever draw (its limit is 5.8 + .3), not for all 25,791: that was 1.7 MB
    if (!SP) SP = malloc(sizeof(splat_t) * (ns + 2 * ORB_SKY_NSEGS));   // + the zoom figure's node stars
    if (!nxt) nxt = malloc(sizeof(int32_t) * (ns + 2 * ORB_SKY_NSEGS));
    if (!SG) SG = malloc(sizeof(seg_t) * ORB_SKY_NSEGS);
    band_cap = ORB_SKY_NSEGS * 8;   // a segment spans at most the disc (27 bands); 8 on average is far above what a frame uses, checked below
    if (!band_seg) band_seg = malloc(sizeof(uint16_t) * band_cap);
    return SP && nxt && SG && band_seg ? 0 : -1;
}
int orb_sky_phase(void) { return phase_e <= 0.f ? 0 : phase_e < 1.f ? 1 : 2; }
int orb_sky_animating(void) {           // the full view floats, so it is always animated
    return 1;
}
const char *orb_sky_target(void) { return target >= 0 ? ORB_SKY_CONS[target].abbr : "-"; }

// star colour from B-V, pushed toward the reference's saturated red / white / pale blue
static void star_rgb(float ci, float *c) {
    static const float K[][4] = {{-.30f, .45f, .62f, 1.f}, {0.f, .62f, .76f, 1.f}, {.30f, .90f, .93f, 1.f}, {.60f, 1.f, .88f, .80f},
                                 {.90f, 1.f, .62f, .55f}, {1.25f, 1.f, .40f, .42f}, {1.70f, 1.f, .30f, .34f}};
    int n = sizeof K / sizeof K[0];
    if (ci <= K[0][0]) { c[0] = K[0][1]; c[1] = K[0][2]; c[2] = K[0][3]; return; }
    for (int i = 1; i < n; i++) if (ci <= K[i][0]) {
        float t = (ci - K[i - 1][0]) / (K[i][0] - K[i - 1][0]);
        for (int j = 0; j < 3; j++) c[j] = K[i - 1][j + 1] + (K[i][j + 1] - K[i - 1][j + 1]) * t;
        return;
    }
    c[0] = K[n - 1][1]; c[1] = K[n - 1][2]; c[2] = K[n - 1][3];
}

static inline void star_vec(int i, float *v) { const orb_star_t *s = &ORB_SKY_STARS[i]; v[0] = s->x * (1.f / 32767); v[1] = s->y * (1.f / 32767); v[2] = s->z * (1.f / 32767); }
static inline float star_ly(int i) { return ORB_SKY_STARS[i].ly ? ORB_SKY_STARS[i].ly : 1000.f; }

// camera: centre c, up u, right r (= c x u), scale S (px per stereographic unit), parallax shift along dir per 1/distance
typedef struct { float c[3], u[3], r[3], S, rot_c, rot_s, par, pdx, pdy, piv_ly; } cam_t;

static int project(const cam_t *K, const float *v, int i, float *X, float *Y) {
    float cz = dot3(v, K->c); if (cz < -.9f) return 0;
    float k = 2.f / (1.f + cz), x = k * dot3(v, K->r) * K->S, y = k * dot3(v, K->u) * K->S;
    if (K->par != 0.f && i >= 0) {
        float f = K->piv_ly / star_ly(i) - 1.f; f = clampf(f, -1.f, 2.0f);    // beyond 3x nearer than the pivot the shift would tear the figure apart
        x += K->pdx * K->par * f; y += K->pdy * K->par * f;
    }
    float xr = x * K->rot_c - y * K->rot_s, yr = x * K->rot_s + y * K->rot_c;
    *X = PC + xr; *Y = PC - yr; return 1;
}

void orb_sky_prepare(double epoch, double lat_deg, double lon_deg, float vis_r) {
    nsp = nsg = 0;
    // local sidereal time (Meeus 12.4); double only here, once a frame
    double d = epoch / 86400.0 + 2440587.5 - 2451545.0;
    double gmst = fmod(280.46061837 + 360.98564736629 * d, 360.0);
    double lst = (gmst + lon_deg) * M_PI / 180.0, la = lat_deg * M_PI / 180.0;
    float Z[3] = {(float)(cos(la) * cos(lst)), (float)(cos(la) * sin(lst)), (float)sin(la)};
    const float P[3] = {0, 0, 1};
    // where in the cycle we are; the target is fixed per cycle and must be well up
    double cyc = floor(epoch / ORB_SKY_CYCLE_S), ph = epoch - cyc * ORB_SKY_CYCLE_S;
    float e = 0, lean = 0;
    double z0 = ORB_SKY_FULL_S, z1 = z0 + ORB_SKY_ZOOM_S, z2 = z1 + ORB_SKY_HOLD_S, z3 = z2 + ORB_SKY_ZOOM_S;
    if (ph >= z0 && ph < z1) e = sstep(0, 1, (float)((ph - z0) / ORB_SKY_ZOOM_S));
    else if (ph >= z1 && ph < z2) { e = 1; lean = sstep(0, 1, (float)((ph - z1) / ORB_SKY_HOLD_S)); }
    else if (ph >= z2 && ph < z3) { e = 1 - sstep(0, 1, (float)((ph - z2) / ORB_SKY_ZOOM_S)); lean = 1; }
    {   // pick: constellations with the figure's centre >= 65 deg up (the zoom is then mostly a push-in, as on the reference) and the whole figure above 25 deg, hashed by cycle
        int cand[96], nc = 0, best = 0; float balt = -2;
        for (int i = 0; i < ORB_SKY_NCONS && nc < 96; i++) {
            const orb_con_t *C = &ORB_SKY_CONS[i];
            float alt = asinf(clampf(dot3(C->c, Z), -1, 1));
            if (alt > balt) { balt = alt; best = i; }
            if (alt > 1.134f && alt - C->rad > .436f && C->nseg >= 4) {
                int mb = 255;                                  // a figure worth a zoom has a star of V 2.6 or brighter
                for (int k = 0; k < C->nseg; k++) for (int j = 0; j < 2; j++) { int m = ORB_SKY_STARS[ORB_SKY_SEGS[C->seg0 + k][j]].mag; if (m < mb) mb = m; }
                if (mb <= 92) cand[nc++] = i;
            }
        }
        uint32_t h = (uint32_t)(int64_t)cyc * 2654435761u; h ^= h >> 15;
        target = forced >= 0 ? forced : nc ? cand[h % nc] : best;
    }
    const orb_con_t *T = &ORB_SKY_CONS[target];
    cam_t K;
    // centre: slerp zenith -> target
    float cw = clampf(dot3(Z, T->c), -1, 1), om = acosf(cw);
    if (om < 1e-4f) memcpy(K.c, Z, sizeof K.c);
    else { float so = sinf(om), a = sinf((1 - e) * om) / so, b = sinf(e * om) / so; for (int j = 0; j < 3; j++) K.c[j] = a * Z[j] + b * T->c[j]; norm3(K.c); }
    float pc = dot3(P, K.c); for (int j = 0; j < 3; j++) K.u[j] = P[j] - pc * K.c[j];
    norm3(K.u); cross3(K.c, K.u, K.r);
    float R = vis_r, rad = T->rad < .14f ? .14f : T->rad;
    float S0 = R / (2.f * tanf(ORB_SKY_FULL_ZENITH_DEG * (float)M_PI / 720.f)), S1 = .92f * R / (2.f * tanf(rad / 2.f));   // the figure fills ~75-80% of the disc, as on the reference
    K.S = S0 * powf(S1 / S0, e);
    // float (full view only, fades out as the zoom starts): a slow sway of the chart (+-1.5 deg, 17 s) and a parallax
    // drift in a slowly turning direction (23 s a turn) so near and far stars slide a few px against each other, as in the lean
    float fl = 1.f - e, tw17 = (float)fmod(epoch / 17.0, 1.0) * 6.2831853f, tw23 = (float)fmod(epoch / 23.0, 1.0) * 6.2831853f;
    float ang = lean * e * 0.12f + ORB_SKY_ROLL_DEG * (float)M_PI / 180.f + fl * ORB_SKY_SWAY_DEG * (float)M_PI / 180.f * sinf(tw17);   // the slow tilt during the hold (~9 deg, as on the reference t=4 -> 17 s)
    K.rot_c = cosf(ang); K.rot_s = sinf(ang);
    // pivot = median distance of the figure's stars; the lean moves the eye sideways by ~4% of it
    {
        float ds[64]; int nd = 0;
        for (int s = 0; s < T->nseg && nd < 63; s++) { ds[nd++] = star_ly(ORB_SKY_SEGS[T->seg0 + s][0]); ds[nd++] = star_ly(ORB_SKY_SEGS[T->seg0 + s][1]); }
        for (int a = 1; a < nd; a++) for (int b = a; b > 0 && ds[b] < ds[b - 1]; b--) { float t = ds[b]; ds[b] = ds[b - 1]; ds[b - 1] = t; }
        K.piv_ly = nd ? ds[nd / 2] : 300.f;
    }
    {   // the hold's lean and the full view's drift as one parallax vector (continuous through the zoom)
        float px = lean * e * 0.035f * K.S * .94f + fl * ORB_SKY_DRIFT * K.S * cosf(tw23);
        float py = lean * e * 0.035f * K.S * .34f + fl * ORB_SKY_DRIFT * K.S * sinf(tw23);
        K.par = sqrtf(px * px + py * py); K.pdx = K.par > 1e-6f ? px / K.par : .94f; K.pdy = K.par > 1e-6f ? py / K.par : .34f;
    }
    // stars: brighter than the limit (sorted bright -> faint, so this is a prefix); deeper while zoomed, like a telescope
    float mlim = 5.8f + .3f * e, grow = 1.f + .45f * e;      // zoomed: the field stays sparse, the stars just grow (reference)
    memset(HZ, 0, sizeof HZ); haze_on = e == 0.f; phase_e = e; phase_ph = ph;
    for (int i = 0; i < ORB_PANEL + 2 * EXT_MAX + 2; i++) head[i] = -1;
    float vr2 = (R + 4) * (R + 4);
    for (int i = 0; i < ORB_SKY_NSTARS; i++) {
        int mi = ORB_SKY_STARS[i].mag; float m = mi * .05f - 2.f; if (m > mlim) break;
        CNT(SKY_PITER);
        float v[3]; star_vec(i, v);
        float alt = dot3(v, Z); if (alt <= 0.f) continue;
        CNT(SKY_PPROJ);
        float X, Y; if (!project(&K, v, i, &X, &Y)) continue;
        float dx = X - PC, dy = Y - PC; if (dx * dx + dy * dy > vr2) continue;
        float fade = sstep(mlim, mlim - .6f, m) * sstep(0.f, .03f, alt);       // flux f = 10^(-0.4 (m - 1)), from the tables
        splat_t *s = &SP[nsp];
        // size + brightness climb steeply with magnitude, every star has a 1-2 px coloured halo,
        // the core is whiter, the halo carries the spectral colour at the reference's saturation
        float s0 = (.62f + 1.05f * MS_P35[mi]) * grow, s1 = (1.5f + 1.9f * MS_P35[mi]) * grow;
        // twinkle (full view): each star its own slow flicker, deeper on the faint ones, gone once zoomed
        float tw = 1.f;
        if (fl > 0.f) { uint32_t h = (uint32_t)i * 2654435761u; h ^= h >> 13; float w = 1.3f + 2.4f * (h & 1023) / 1023.f, ph = (h >> 10 & 1023) * (6.2831853f / 1023.f);
                        tw = 1.f + fl * ORB_SKY_TWINKLE * (1.f - .6f * MS_SQ[mi]) * sinf((float)fmod(epoch * w, 6.2831853) + ph); }
        s->a0 = (.72f + .75f * MS_SQ[mi]) * fade * tw; s->k0 = 1.f / (2 * s0 * s0);
        s->a1 = (.14f + .55f * MS_SQ[mi]) * fade * tw; s->k1 = 1.f / (2 * s1 * s1);
        float c[3]; star_rgb(ORB_SKY_STARS[i].ci / 80.f - .5f, c);
        { float sat = .45f + .55f * MS_P30[mi];                  // faint halos lean blue-white, as the reference's faint stars
          c[0] = 1 - sat * (1 - c[0]) - .06f * (1 - sat); c[1] = 1 - sat * (1 - c[1]); c[2] = 1 - sat * (1 - c[2]); }
        s->hr = c[0]; s->hg = c[1]; s->hb = c[2];
        s->r = .55f + .45f * c[0]; s->g = .55f + .45f * c[1]; s->b = .55f + .45f * c[2];
        float ext = (MS_SQ[mi] > .3f ? 2.4f : 2.0f) * s1; if (ext > EXT_MAX) ext = EXT_MAX;   // faint halos end at 2 sigma (a1 <= .3: < .04 left)
        { int gx = (int)(X / HC), gy = (int)(Y / HC); if (gx >= 0 && gy >= 0 && gx < HN && gy < HN) HZ[gy][gx] += .5f * s->a1 + .25f * s->a0 * MS_SQ[mi]; }
        s->x = X; s->y = Y; s->x0 = (int16_t)floorf(X - ext); s->x1 = (int16_t)ceilf(X + ext); s->y0 = (int16_t)floorf(Y - ext); s->y1 = (int16_t)ceilf(Y + ext);
        if (s->y1 < 0 || s->y0 >= ORB_PANEL) continue;
        int b = s->y0 + EXT_MAX; if (b < 0) b = 0; nxt[nsp] = head[b]; head[b] = nsp; nsp++;
    }
    mk_on = 0;
    for (int k = 0; k < 5 && !mk_on; k++) {
        float v[3]; planet_eq(k, d, v);
        float alt = dot3(v, Z); if (alt < .09f) continue;                   // >= 5 deg up
        float X, Y; if (!project(&K, v, -1, &X, &Y)) continue;
        float dx = X - PC, dy = Y - PC; if (dx * dx + dy * dy > (R - 8) * (R - 8)) continue;
        mk_on = 1; mk_x = X; mk_y = Y; mk_name = PNAME[k]; mk_a = 1.f - .6f * e;
    }
    // stick figures: blue hairlines in the full view; the target turns white-blue and thick while the rest fade out.
    // Profiles (core coverage + glow) as LUTs on squared distance, so a line pixel costs no sqrt/exp.
    static float built_e[2] = {-1, -1};
    for (int st = 0; st < 2; st++) {
        float hw = st ? 1.2f + .3f * e : 1.2f, sg = st ? 1.8f + .8f * e : 1.8f, kg = 1.f / (2 * sg * sg);
        if (built_e[st] == (st ? e : 0.f)) continue;              // only the target's profile changes, and only while zooming
        built_e[st] = st ? e : 0.f;
        for (int i = 0; i < LN; i++) { float d2 = (i + .5f) / LSTEP, d = sqrtf(d2); LCORE[st][i] = clampf(hw + .5f - d, 0, 1); LGLOW[st][i] = expf(-d2 * kg); }
    }
    int nb_ent = 0;
    for (int ci = 0; ci < ORB_SKY_NCONS; ci++) {
        const orb_con_t *C = &ORB_SKY_CONS[ci];
        int tgt = ci == target;
        float a = tgt ? 1.f : 1.f - e; if (a < .01f) continue;
        float hw = tgt ? 1.2f + .3f * e : 1.2f, ca = 1.05f, ga = .75f, sg = tgt ? 1.8f + .8f * e : 1.8f;   // 2 px lines, 3.6 px when zoomed
        float col[3] = {.26f, .46f, 1.f}, gcol[3] = {.14f, .27f, 1.f}, wcol[3] = {.76f, .87f, 1.f}, wg[3] = {.36f, .55f, 1.f};
        if (tgt) for (int j = 0; j < 3; j++) { col[j] += (wcol[j] - col[j]) * e; gcol[j] += (wg[j] - gcol[j]) * e; }
        float ext = hw + 2.2f * sg; if (ext * ext * LSTEP > LN - 1) ext = sqrtf((LN - 1) / LSTEP);
        for (int k = 0; k < C->nseg; k++) {
            int i0 = ORB_SKY_SEGS[C->seg0 + k][0], i1 = ORB_SKY_SEGS[C->seg0 + k][1];
            float v0[3], v1[3]; star_vec(i0, v0); star_vec(i1, v1);
            float al = fminf(dot3(v0, Z), dot3(v1, Z)); if (al <= 0.f) continue;
            seg_t *g = &SG[nsg];
            if (!project(&K, v0, i0, &g->x0, &g->y0) || !project(&K, v1, i1, &g->x1, &g->y1)) continue;
            float dx = g->x1 - g->x0, dy = g->y1 - g->y0; g->il2 = 1.f / (dx * dx + dy * dy + 1e-6f);
            g->ca = ca * a * sstep(0.f, .04f, al); g->ga = ga * a * sstep(0.f, .04f, al);
            g->lc = LCORE[tgt]; g->lg = LGLOW[tgt];
            g->r = col[0]; g->g = col[1]; g->b = col[2]; g->gr = gcol[0]; g->gg = gcol[1]; g->gb = gcol[2]; g->ext = ext;
            float ymn = fminf(g->y0, g->y1) - ext, ymx = fmaxf(g->y0, g->y1) + ext;
            if (ymx < 0 || ymn >= ORB_PANEL) continue;
            float mx = fminf(g->x0, g->x1), Mx = fmaxf(g->x0, g->x1);
            if (Mx + ext < PC - R - 4 || mx - ext > PC + R + 4) continue;
            g->ymin = (int16_t)(ymn < 0 ? 0 : floorf(ymn)); g->ymax = (int16_t)(ymx > ORB_PANEL - 1 ? ORB_PANEL - 1 : ceilf(ymx));
            nb_ent += g->ymax / BAND - g->ymin / BAND + 1; nsg++;
            {   // lines feed the navy haze too: one sample per 6 px of length
                float len = sqrtf(dx * dx + dy * dy); int ns = 1 + (int)(len / 6.f);
                for (int q = 0; q <= ns; q++) { float t = (float)q / ns; int gx = (int)((g->x0 + dx * t) / HC), gy = (int)((g->y0 + dy * t) / HC);
                    if (gx >= 0 && gy >= 0 && gx < HN && gy < HN) HZ[gy][gx] += .10f * g->ca; }
            }
            // the zoom target's joints: large bright node stars in their own colour
            if (tgt && e > .01f) for (int j = 0; j < 2; j++) {
                int si = j ? i1 : i0; float X = j ? g->x1 : g->x0, Y = j ? g->y1 : g->y0, dup = 0;
                for (int q = 0; q < k; q++) if (ORB_SKY_SEGS[C->seg0 + q][0] == si || ORB_SKY_SEGS[C->seg0 + q][1] == si) dup = 1;
                if (j && si == i0) dup = 1;
                if (dup) continue;
                splat_t *s = &SP[nsp]; float c[3]; star_rgb(ORB_SKY_STARS[si].ci / 80.f - .5f, c);
                float s0 = 1.5f, s1 = 3.4f;
                s->a0 = 1.1f * e; s->k0 = 1.f / (2 * s0 * s0); s->a1 = .55f * e; s->k1 = 1.f / (2 * s1 * s1);
                s->hr = c[0]; s->hg = c[1]; s->hb = c[2]; s->r = .6f + .4f * c[0]; s->g = .6f + .4f * c[1]; s->b = .6f + .4f * c[2];
                float ext = 2.4f * s1; s->x = X; s->y = Y;
                s->x0 = (int16_t)floorf(X - ext); s->x1 = (int16_t)ceilf(X + ext); s->y0 = (int16_t)floorf(Y - ext); s->y1 = (int16_t)ceilf(Y + ext);
                if (s->y1 < 0 || s->y0 >= ORB_PANEL) continue;
                int b = s->y0 + EXT_MAX; if (b < 0) b = 0; nxt[nsp] = head[b]; head[b] = nsp; nsp++;
            }
        }
    }
    // haze: two 3x3 box blurs of the coarse light map; drawn as a faint deep-navy glow where the sky is busy
    for (int pass = 0; pass < 2; pass++) {
        for (int y = 0; y < HN; y++) for (int x = 0; x < HN; x++) {
            float s = 0; for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) { int yy = y + dy, xx = x + dx; if (yy >= 0 && xx >= 0 && yy < HN && xx < HN) s += HZ[yy][xx]; }
            HZT[y][x] = s * (1.f / 9);
        }
        memcpy(HZ, HZT, sizeof HZ);
    }
    // per-band segment lists (two passes: count, fill), so a row only looks at the lines that reach its band
    memset(band_off, 0, sizeof band_off);
    if (nb_ent > band_cap) { nsg = 0; nb_ent = 0; }          // cannot happen with these tables (<= 695 x 27 is checked in the sim)
    for (int k = 0; k < nsg; k++) for (int b = SG[k].ymin / BAND; b <= SG[k].ymax / BAND; b++) band_off[b + 1]++;
    for (int b = 0; b < NBAND; b++) band_off[b + 1] += band_off[b];
    { uint16_t fill[NBAND]; memcpy(fill, band_off, sizeof fill);
      for (int k = 0; k < nsg; k++) for (int b = SG[k].ymin / BAND; b <= SG[k].ymax / BAND; b++) band_seg[fill[b]++] = (uint16_t)k; }
}

ORB_HOT void orb_sky_row(int y, float *L, int *XA, int *XB) {
    float yc = y + .5f; int mnx = *XA, mxx = *XB;
#define TOUCH(a, b) do { if ((a) < mnx) mnx = (a); if ((b) > mxx) mxx = (b); } while (0)
    if (haze_on) {   // navy haze, bilinear from the 8 px grid; skipped where it would round to black (most of a dark sky stays pure black)
        float gy = yc / HC - .5f; int y0 = (int)floorf(gy); float fy = gy - y0; if (y0 < 0) { y0 = 0; fy = 0; } if (y0 > HN - 2) { y0 = HN - 2; fy = 1; }
        const float *ra = HZ[y0], *rb = HZ[y0 + 1];
        for (int gx = 0; gx < HN - 1; gx++) {
            float h0 = ra[gx] + (rb[gx] - ra[gx]) * fy, h1 = ra[gx + 1] + (rb[gx + 1] - ra[gx + 1]) * fy;
            if (h0 < .02f && h1 < .02f) continue;
            TOUCH(gx * HC + HC / 2, gx * HC + HC / 2 + HC - 1 < ORB_PANEL - 1 ? gx * HC + HC / 2 + HC - 1 : ORB_PANEL - 1);
            for (int k = 0; k < HC; k++) {
                int x = (int)(gx * HC + HC / 2) + k; if (x >= ORB_PANEL) break;
                float h = h0 + (h1 - h0) * (k + .5f) / HC; if (h > 2.f) h = 2.f; CNT(SKY_HPX);
                L[x * 3] += .035f * h; L[x * 3 + 1] += .05f * h; L[x * 3 + 2] += .26f * h;
            }
        }
    }
    int band = y / BAND;
    for (int q = band_off[band]; q < band_off[band + 1]; q++) {
        const seg_t *g = &SG[band_seg[q]];
        if (y < g->ymin || y > g->ymax) continue;
        CNT(SKY_SEGROW);
        float dx = g->x1 - g->x0, dy = g->y1 - g->y0;
        float xa, xb;                                  // x range of this row within ext of the segment
        if (fabsf(dy) < 1e-3f) { xa = fminf(g->x0, g->x1); xb = fmaxf(g->x0, g->x1); }
        else {
            float t0 = clampf((yc - g->ext - g->y0) / dy, 0, 1), t1 = clampf((yc + g->ext - g->y0) / dy, 0, 1);
            xa = g->x0 + dx * fminf(t0, t1); xb = g->x0 + dx * fmaxf(t0, t1);
            if (xa > xb) { float t = xa; xa = xb; xb = t; }
        }
        int ia = (int)floorf(xa - g->ext), ib = (int)ceilf(xb + g->ext);
        if (ia < 0) ia = 0; if (ib > ORB_PANEL - 1) ib = ORB_PANEL - 1;
        float py = yc - g->y0, lim = (LN - 1) / LSTEP;
        TOUCH(ia, ib);
        for (int x = ia; x <= ib; x++) {
            float px = x + .5f - g->x0; CNT(SKY_LPX);
            float t = clampf((px * dx + py * dy) * g->il2, 0, 1), qx = px - t * dx, qy = py - t * dy, d2 = qx * qx + qy * qy;
            if (d2 >= lim) continue;
            int i = (int)(d2 * LSTEP);
            float c = g->lc[i] * g->ca, w = g->lg[i] * g->ga;
            L[x * 3] += g->r * c + g->gr * w; L[x * 3 + 1] += g->g * c + g->gg * w; L[x * 3 + 2] += g->b * c + g->gb * w;
        }
    }
    if (mk_on && fabsf(yc - mk_y) < 12.f) {        // teal
        TOUCH((int)(mk_x - 12) < 0 ? 0 : (int)(mk_x - 12), (int)(mk_x + 12) > ORB_PANEL - 1 ? ORB_PANEL - 1 : (int)(mk_x + 12));   // ring + centre dot (#2FE0B0), ~13 px across as on the reference
        for (int x = (int)(mk_x - 12); x <= (int)(mk_x + 12); x++) {
            if (x < 0 || x >= ORB_PANEL) continue;
            float dx = x + .5f - mk_x, dy = yc - mk_y, d = sqrtf(dx * dx + dy * dy);
            float ring = clampf(1.2f - fabsf(d - 6.8f), 0, 1) + .5f * ex((d - 6.8f) * (d - 6.8f) * .2f);   // reference: a solid glowing teal disc in a ring
            float v = mk_a * (1.0f * ring + 1.8f * ex(d * d * .12f));
            L[x * 3] += .18f * v; L[x * 3 + 1] += .88f * v; L[x * 3 + 2] += .69f * v;
        }
    }
    int b0 = y - EXT_MAX - 1, b1 = y + EXT_MAX;                    // buckets keyed by y0 + EXT_MAX; a splat spans <= 2*EXT_MAX+1 rows
    if (b0 < 0) b0 = 0;
    for (int b = b0; b <= b1 && b < ORB_PANEL + 2 * EXT_MAX + 2; b++)
        for (int i = head[b]; i >= 0; i = nxt[i]) {
            const splat_t *s = &SP[i];
            if (y < s->y0 || y > s->y1) continue;
            float ddy = yc - s->y, dy2 = ddy * ddy;
            int xa = s->x0 < 0 ? 0 : s->x0, xb = s->x1 > ORB_PANEL - 1 ? ORB_PANEL - 1 : s->x1;
            TOUCH(xa, xb);
            for (int x = xa; x <= xb; x++) {
                float ddx = x + .5f - s->x, d2 = ddx * ddx + dy2; CNT(SKY_SPX);
                float v = s->a0 * ex(d2 * s->k0), w = s->a1 * ex(d2 * s->k1);
                L[x * 3] += s->r * v + s->hr * w; L[x * 3 + 1] += s->g * v + s->hg * w; L[x * 3 + 2] += s->b * v + s->hb * w;
            }
        }
    *XA = mnx; *XB = mxx;
#undef TOUCH
}
