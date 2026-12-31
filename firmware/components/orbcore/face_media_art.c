#include <math.h>
#include <string.h>
#include "face_media_art.h"
#include "nx_fonts.h"
#define PC 233.f
#define WHITE 0xF3FAFC
#define ICE 0xBFEFF8
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define BIG EXT_RAM_BSS_ATTR
#else
#define BIG
#endif
static inline float cl(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static inline float sm(float a, float b, float x) { x = cl((x - a) / (b - a), 0, 1); return x * x * (3 - 2 * x); }
static inline uint32_t mul(uint32_t c, float k) { k = cl(k, 0, 8); float r = (c >> 16 & 255) * k, g = (c >> 8 & 255) * k, b = (c & 255) * k; return (uint32_t)cl(r, 0, 255) << 16 | (uint32_t)cl(g, 0, 255) << 8 | (uint32_t)cl(b, 0, 255); }
static inline uint32_t mix(uint32_t a, uint32_t b, float t) { return mul(a, 1 - t) + mul(b, t); }
static inline uint32_t lit(uint32_t c, uint32_t s) { return (((c & 0xFF00FFu) * s >> 8) & 0xFF00FFu) | (((c & 0xFF00u) * s >> 8) & 0xFF00u); }

// the strongest clear color of the cover: hue buckets weighed by how colorful their pixels are, lifted until it glows
uint32_t ma_accent(const uint16_t *px, int w) {
    float W[24] = {0}, R[24] = {0}, G[24] = {0}, B[24] = {0}; int st = w / 40 > 0 ? w / 40 : 1;
    for (int y = st / 2; y < w; y += st) for (int x = st / 2; x < w; x += st) {
        uint16_t p = px[y * w + x]; float r = (p >> 11) / 31.f, g = (p >> 5 & 63) / 63.f, b = (p & 31) / 31.f, hi = fmaxf(r, fmaxf(g, b)), lo = fminf(r, fminf(g, b)), d = hi - lo; if (d < .12f || hi < .18f) continue;
        float h = hi == r ? (g - b) / d : hi == g ? 2 + (b - r) / d : 4 + (r - g) / d; if (h < 0) h += 6; int i = (int)(h * 4) % 24; float k = d * d * (.3f + hi); W[i] += k; R[i] += r * k; G[i] += g * k; B[i] += b * k;
    }
    int m = 0; for (int i = 1; i < 24; i++) if (W[i] > W[m]) m = i; if (W[m] < .5f) return 0xBFD8E6;       // a gray cover gets a cool white
    float r = R[m] / W[m], g = G[m] / W[m], b = B[m] / W[m], k = .96f / fmaxf(r, fmaxf(g, b)); r *= k; g *= k; b *= k; float l = .30f * r + .59f * g + .11f * b; if (l < .42f) { float t = (.42f - l) / (1 - l); r += (1 - r) * t; g += (1 - g) * t; b += (1 - b) * t; }
    return (uint32_t)(r * 255) << 16 | (uint32_t)(g * 255) << 8 | (uint32_t)(b * 255);
}

static uint32_t under(uint32_t c, uint32_t base) {           // c, but never more than what is left above base
    uint32_t o = 0; for (int s = 0; s < 24; s += 8) { uint32_t a = c >> s & 255, m = 255 - (base >> s & 255); o |= (a < m ? a : m) << s; } return o;
}

// ---------------- the record ----------------
// by distance squared (half-pixels squared >> 7): the groove's own color, the light it throws back, and 1 / r^2 for the angle to the lamp
#define NR 1360
BIG static uint32_t BASE[NR], SHEEN[NR]; BIG static uint32_t INV[NR]; static uint8_t FAN[272]; static int Lx, Ly; static uint32_t made;
static void vinyl_row(int y, uint32_t *L, int x0, int x1) {
    int Y = 2 * y + 1 - 466, X = 2 * x0 + 1 - 466, r2 = X * X + Y * Y, d = X * Lx + Y * Ly; const int dd = 2 * Lx; const uint32_t *b = BASE, *s = SHEEN, *v = INV;
    for (int x = x0; x < x1; x++, r2 += 4 * X + 4, X += 2, d += dd) { int i = r2 >> 7; if (i >= NR) { L[x] = 0; continue; } int e = d >> 5; L[x] = b[i] + lit(s[i], FAN[((uint32_t)(e * e) * v[i]) >> 23]); }
}
static void label_row(int y, uint32_t *L, int x0, int x1) {      // the quiet band under the words: does not move, so it is not redrawn
    int Y = 2 * y + 1 - 466, X = 2 * x0 + 1 - 466, r2 = X * X + Y * Y; for (int x = x0; x < x1; x++, r2 += 4 * X + 4, X += 2) { int i = r2 >> 7; L[x] = i < NR ? BASE[i] : 0; }
}
static void vinyl(uint32_t acc, float breath, float k) {
    if (!made) { for (int i = 0; i < 272; i++) { float t = cl(i / 256.f, 0, 1); FAN[i] = (uint8_t)(255 * (.12f * t + .88f * powf(t, 9))); } }
    static uint32_t was; uint32_t key = acc ^ 0x5A000000u ^ (uint32_t)(int)(k * 100) << 24; int all = !made || was != key; made = 1; was = key;
    for (int i = all ? 100 : 900; i < NR; i++) {                          // only the glowing edge breathes; the grooves are worked out once a cover
        float R = sqrtf((i + .5f) * 32); if (all) INV[i] = (uint32_t)(134217728.f / ((i + .5f) * 128));
        float g = .5f + .5f * sinf(R * 2.9f), h = .5f + .5f * sinf(R * .73f + 2 * sinf(R * .19f)), gap = fabsf(fmodf(R - 158, 15.5f) - 1) < 1 ? 1 : 0, in = sm(159, 166, R), edge = expf(-(R - 206) * (R - 206) / 90) * .55f * breath * k;
        uint32_t base = mul(0x1A1D22, (.22f + in * (.25f + .45f * g * h)) * (1 - .6f * gap) * k); BASE[i] = base + under(mul(acc, edge), base); if (all) SHEEN[i] = under(mul(mix(0xFFFFFF, acc, .62f), (in * (.44f + .62f * g * (.4f + .6f * h))) * (1 - .75f * gap) * .85f * k * (1 - sm(199, 206, R))), base + under(mul(acc, breath > 0 ? edge / breath : 0), base));
    }
}
static void pause_mark(nx_rec_t *r, float a) { nx_disc(r, PC, PC, 40, 0x000000, .62f * a); nx_text(r, &NX_ICON_L, IC_PAUSE, PC, PC + 13, NX_CENTER, WHITE, a); }
static void cover(nx_rec_t *r, const ma_view_t *v, float feather, float a) {
    if (v->px) nx_art(r, v->px, v->w, v->ver, PC, PC, v->w / 2.f, feather, a);
    else { nx_disc(r, PC, PC, 119, 0x0C1216, a); nx_text(r, &NX_ICON_L, IC_MUSIC, PC, PC + 13, NX_CENTER, v->accent, .8f * a); }
}
int ma_album(nx_rec_t *r, const ma_view_t *v) {
    float k = v->a * (v->playing ? 1 : .45f), br = v->playing ? .72f + .28f * sinf((float)fmod(v->now * 1.7, 6.2831853)) : .5f, an = v->playing ? (float)fmod(v->now / 13, 1) * 6.2831853f : .8f;
    br = roundf(br * 48) / 48; vinyl(v->accent, br, k); Lx = (int)lroundf(sinf(an) * 127); Ly = (int)lroundf(-cosf(an) * 127);
    uint32_t still = v->accent ^ (uint32_t)(int)(k * 999); nx_field(r, label_row, still, PC, PC, v->px ? v->w / 2.f - 3 : 116, 159, 1); nx_field(r, vinyl_row, v->playing ? (uint32_t)(fmod(v->now, 4e6) * 1000) : still, PC, PC, 158, 207, 1);
    cover(r, v, 1.5f, v->playing ? v->a : v->a * .5f);
    nx_ring(r, PC, PC, v->px ? v->w / 2.f + .5f : 120, .8f, 0, 360, v->accent, .55f * k);
    if (v->frac >= 0) {                                    // how far through the song: a glowing arc on the rim
        nx_ring(r, PC, PC, 197, 2.2f, 0, 360, v->accent, .16f * k); float s = cl(v->frac, 0, 1) * 360;
        if (s > .5f) { nx_ring(r, PC, PC, 197, 6.5f, 0, s, v->accent, .22f * k); nx_ring(r, PC, PC, 197, 2.6f, 0, s, mix(v->accent, 0xFFFFFF, .25f), k); float x = PC + sinf(s * .0174533f) * 197, y = PC - cosf(s * .0174533f) * 197; nx_disc(r, x, y, 5, WHITE, k); }
    }
    if (v->vol_a > 0 && v->vol >= 0) { nx_ring(r, PC, PC, 176, 3, 222, 276, 0x0B1115, .85f * v->vol_a); if (v->vol > .004f) nx_ring(r, PC, PC, 176, 3, 222, 276 * cl(v->vol, 0, 1), ICE, v->vol_a); }
    if (v->title[0]) nx_arc_text(r, &NX_BODY, v->title, PC, PC, 131, 0, 0, 330, WHITE, v->playing ? v->a : .8f * v->a);
    if (v->sub[0]) nx_arc_text(r, &NX_CAP, v->sub, PC, PC, 147, 180, 1, 330, mix(v->accent, 0xFFFFFF, .45f), v->playing ? v->a : .8f * v->a);
    if (!v->playing) pause_mark(r, v->a);
    return v->playing ? 33 : 250;
}

// ---------------- the marquee ----------------
#define TN 34
BIG static uint32_t TH[TN * TN]; static uint32_t th_ver; static const uint16_t *th_px; BIG static uint8_t DARK[512];
static void thumb(const uint16_t *px, int w, uint32_t acc) {              // the cover shrunk to 32 x 32 and smeared: the light it throws on the room
    BIG static uint16_t t[2][TN * TN][3]; memset(t, 0, sizeof t);
    for (int j = 0; j < 32; j++) for (int i = 0; i < 32; i++) {
        uint32_t s[3] = {0}, n = 0; for (int y = j * w / 32; y < (j + 1) * w / 32; y += 2) for (int x = i * w / 32; x < (i + 1) * w / 32; x += 2) { uint16_t p = px[y * w + x]; s[0] += (p >> 11) * 8; s[1] += (p >> 5 & 63) * 4; s[2] += (p & 31) * 8; n++; }
        for (int c = 0; c < 3; c++) t[0][(j + 1) * TN + i + 1][c] = (uint16_t)(s[c] * 16 / (n ? n : 1));
    }
    for (int pass = 0; pass < 6; pass++) {
        uint16_t (*a)[3] = t[pass & 1], (*b)[3] = t[!(pass & 1)];
        for (int i = 0; i < TN; i++) { memcpy(a[i], a[TN + i], 6); memcpy(a[(TN - 1) * TN + i], a[(TN - 2) * TN + i], 6); } for (int j = 0; j < TN; j++) { memcpy(a[j * TN], a[j * TN + 1], 6); memcpy(a[j * TN + TN - 1], a[j * TN + TN - 2], 6); }
        for (int j = 1; j < TN - 1; j++) for (int i = 1; i < TN - 1; i++) for (int c = 0; c < 3; c++) { int q = j * TN + i; b[q][c] = (uint16_t)((4 * a[q][c] + 2 * (a[q - 1][c] + a[q + 1][c] + a[q - TN][c] + a[q + TN][c]) + a[q - TN - 1][c] + a[q - TN + 1][c] + a[q + TN - 1][c] + a[q + TN + 1][c]) >> 4); }
    }
    uint16_t (*a)[3] = t[0]; for (int i = 0; i < TN; i++) { memcpy(a[i], a[TN + i], 6); memcpy(a[(TN - 1) * TN + i], a[(TN - 2) * TN + i], 6); } for (int j = 0; j < TN; j++) { memcpy(a[j * TN], a[j * TN + 1], 6); memcpy(a[j * TN + TN - 1], a[j * TN + TN - 2], 6); }
    for (int q = 0; q < TN * TN; q++) { uint32_t c = (uint32_t)(a[q][0] >> 4) << 16 | (uint32_t)(a[q][1] >> 4) << 8 | (a[q][2] >> 4); TH[q] = mix(c, acc, .16f); }
}
static void room_row(int y, uint32_t *L, int x0, int x1) {
    int v = (y - 25) * (31 * 256) / 416 + 384, j = v >> 8, fy = v & 255, dy = y - 233; const uint32_t *a = TH + j * TN;
    for (int x = x0 & ~1; x < x1; x += 2) {                               // soft light: two pixels share one color
        int u = (x - 25) * (31 * 256) / 416 + 384, i = u >> 8; uint32_t f = (uint32_t)u & 255, g = 256 - f, R = 0, G = 0; int dx = x - 233;
        R = ((a[i] & 0xFF00FFu) * g + (a[i + 1] & 0xFF00FFu) * f) >> 8 & 0xFF00FFu; G = ((a[i] >> 8 & 255) * g + (a[i + 1] >> 8 & 255) * f) >> 8; uint32_t p = R | G << 8;
        R = ((a[i + TN] & 0xFF00FFu) * g + (a[i + TN + 1] & 0xFF00FFu) * f) >> 8 & 0xFF00FFu; G = ((a[i + TN] >> 8 & 255) * g + (a[i + TN + 1] >> 8 & 255) * f) >> 8; uint32_t q = R | G << 8;
        p = lit(lit(p, 256 - fy) + lit(q, fy), DARK[(dx * dx + dy * dy) >> 7]); if (x >= x0) L[x] = p; if (x + 1 < x1) L[x + 1] = p;
    }
}
int ma_marquee(nx_rec_t *r, const ma_view_t *v) {
    float k = v->playing ? 1 : .55f; double t = v->now;
    if (v->px && (th_ver != v->ver || th_px != v->px)) { thumb(v->px, v->w, v->accent); th_ver = v->ver; th_px = v->px; }
    if (!DARK[0]) for (int i = 0; i < 512; i++) { float R = sqrtf(i * 128 + 64); DARK[i] = (uint8_t)(255 * (.62f - .20f * sm(104, 132, R) - .20f * sm(158, 207, R))); }       // darker where the words lie
    if (v->px) nx_field(r, room_row, v->ver, PC, PC, 0, 207, v->a * k);
    if (v->px) nx_art(r, v->px, v->w, v->ver, PC, PC, v->w / 2.f, 16, v->playing ? v->a : v->a * .5f); else { nx_disc(r, PC, PC, 116, 0x0C1216, v->a); nx_text(r, &NX_ICON_L, IC_VIDEO, PC, PC + 13, NX_CENTER, v->accent, .8f * v->a); }
    // the bulbs: every third one lit, the pattern walking round; each fades like a real filament
    uint32_t hot = mix(0xFFE9C0, v->accent, .30f);
    for (int i = 0; i < 36; i++) {
        float p = v->playing ? (float)fmod(t * 1.5 - i / 3.0 + 12, 1.0) : 1, l = v->playing ? (p < .12f ? p / .12f : expf(-(p - .12f) * 3.0f)) : .10f, x = PC + sinf(i * .174533f) * 190, y = PC - cosf(i * .174533f) * 190; l = roundf(l * 24) / 24;
        if (l > .12f) nx_glow(r, x, y, 17, hot, .85f * l * v->a); nx_disc(r, x, y, 5.4f, mix(0x4A341C, hot, l), (.55f + .45f * l) * v->a); if (l > .5f) nx_disc(r, x, y, 2.8f, 0xFFFFFF, (l - .5f) * 1.6f * v->a);
    }
    nx_ring(r, PC, PC, 203.5f, 1.1f, 0, 360, v->accent, .55f * k * v->a); nx_ring(r, PC, PC, 176, 1.0f, 0, 360, v->accent, .30f * k * v->a);
    if (v->frac >= 0) { float s = cl(v->frac, 0, 1) * 360; if (s > .5f) nx_ring(r, PC, PC, 176, 2.0f, 0, s, mix(v->accent, 0xFFFFFF, .3f), k * v->a); }
    nx_arc_text(r, &NX_CAP, v->playing ? "N O W   P L A Y I N G" : "P A U S E D", PC, PC, 134, 0, 0, 330, mix(v->accent, 0xFFFFFF, .35f), v->a);
    char b[80]; int n = 0; for (const char *s = v->title; *s && n < 60; s++) b[n++] = *s; if (n && v->sub[0]) { memcpy(b + n, "  \xc2\xb7  ", 6); n += 6; } for (const char *s = v->sub; *s && n < 78; s++) b[n++] = *s; b[n] = 0;
    if (n) nx_arc_text(r, &NX_BODY, b, PC, PC, 149, 180, 1, 330, WHITE, v->a);
    if (!v->playing) pause_mark(r, v->a);
    return v->playing ? 33 : 250;
}
