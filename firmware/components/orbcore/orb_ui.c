#include <stdlib.h>
#include <stdio.h>
// Orb faces (see orb_ui.h). Every face is light added on pure black, row by row, so the firmware can compose a
// 20-row band straight into the DMA buffer. Voice mode has an integer fast path (2x bilinear + hairline effects on
// spans only); the other faces are mostly static and run at a low frame rate.
#include "orb_ui.h"
#include "orb_assets.h"
#include "orb_sky.h"
#include "orb_globe.h"
#include <math.h>
#include <string.h>
#ifdef ESP_PLATFORM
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

#define PC 233.0f                 // panel centre (466 px: between pixels 232 and 233)
typedef struct { float r, g, b; } col_t;
static const col_t ICE = {.55f, .86f, 1.f}, ICE_W = {.86f, .95f, 1.f}, ICE_DIM = {.38f, .62f, .74f};
static const col_t RED = {1.f, .16f, .12f}, NIGHT = {.80f, .88f, 1.f}, SUN = {1.f, .90f, .78f};

static col_t scene_tint(orb_scene_t s) {
    if (s == ORB_SCENE_THEATER) return (col_t){.46f, .48f, 1.f};
    if (s == ORB_SCENE_MUSIC) return (col_t){.72f, .50f, 1.f};
    return ICE;
}
static inline float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static inline float sstepf(float a, float b, float x) { float t = clampf((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }

// root cause #3 (measured on the board at boot): libm on the S3 costs sqrtf 92, expf 274, atan2f 351 cycles, and
// the faces called 1-4 of them per lit pixel (the glance ring alone ~1,000 cycles a pixel -> 130 ms a frame). Same maths,
// cheap: sqrt by the inverse-square-root bit trick + 2 Newton steps (relative error < 1e-6), exp(-q) from a 1/32 table with
// linear interpolation (abs error < 2e-5), atan2 in turns by a 4th-order octant polynomial (< 0.0002 turns).
static inline float fsqrt(float x) {
    if (x <= 0.f) return 0.f;
    union { float f; uint32_t i; } u = {x}; u.i = 0x5f3759df - (u.i >> 1);
    float y = u.f; y = y * (1.5f - .5f * x * y * y); y = y * (1.5f - .5f * x * y * y);
    return x * y;
}
ORB_PSRAM_BSS static float EXPN[16 * 32 + 2];
static int expn_ready;
static inline float fexpn(float q) {          // exp(-q), q >= 0
    if (q >= 16.f) return 0.f;
    float f = q * 32.f; int i = (int)f; float t = f - i; return EXPN[i] + (EXPN[i + 1] - EXPN[i]) * t;
}
static inline float fatan2_turns(float y, float x) {   // atan2(y, x) / 2pi in [-.5, .5]
    float ax = fabsf(x), ay = fabsf(y), mx = ax > ay ? ax : ay, mn = ax > ay ? ay : ax;
    if (mx == 0.f) return 0.f;
    float a = mn / mx, s = a * a;
    float r = ((-.0464964749f * s + .15931422f) * s - .327622764f) * s * a + a;      // atan(a), |a| <= 1
    if (ay > ax) r = 1.57079637f - r; if (x < 0) r = 3.14159274f - r; if (y < 0) r = -r;
    return r * .159154943f;
}

void orb_ui_init(orb_ui_t *ui) {
    memset(ui, 0, sizeof(*ui));
    if (!expn_ready) { for (int i = 0; i < 16 * 32 + 2; i++) EXPN[i] = expf(-i / 32.f); expn_ready = 1; }
    ui->mode = ORB_MODE_BOOT; ui->orb_window = 430; ui->ring_frac = -1; ui->bright = 1.f; ui->vis_r = ORB_VIS_R; ui->night_level = .7f;
    ui->flash_t0 = ui->ripple_t0 = -1e9; ui->alert_t0 = -1e9;
    ui->lat = 51.4779; ui->lon = 0;                 // Greenwich until config.h says where you are
}

// ---------------- row primitives (float line, rgb, additive) ----------------
static inline void add(float *L, int x, col_t c, float a) { if (a <= 0.f || x < 0 || x >= ORB_PANEL) return; L[x * 3] += c.r * a; L[x * 3 + 1] += c.g * a; L[x * 3 + 2] += c.b * a; }

// hairline ring at radius R: 1.3 px core + tight shine + faint glow on both sides. arc: only the part from 12 o'clock
// clockwise to `frac` (frac >= 1 = whole ring) at full strength, the rest at `rest`.
static void ring_row(float *L, int y, float R, col_t c, float a, float glow, float frac, float rest) {
    float dy = y + .5f - PC; float span = 1.3f + 12.f;   // the glow beyond 12 px from the ring adds < 4/255 (under one RGB565 step, sim-checked); 22 cost ~40% more ring pixels
    float ro = R + span, ri = R - span; if (fabsf(dy) > ro) return;
    float xo = sqrtf(ro * ro - dy * dy), xi = fabsf(dy) < ri ? sqrtf(ri * ri - dy * dy) : 0.f;
    // two spans (left and right of the hole) or, near the top and bottom of the ring, one span across
    int spans[2][2], ns = 0;
    if (xi > 0.f) { spans[0][0] = (int)(PC - xo) - 1; spans[0][1] = (int)(PC - xi) + 1; spans[1][0] = (int)(PC + xi) - 1; spans[1][1] = (int)(PC + xo) + 1; ns = 2; }
    else { spans[0][0] = (int)(PC - xo) - 1; spans[0][1] = (int)(PC + xo) + 1; ns = 1; }
    for (int k = 0; k < ns; k++)
        for (int x = spans[k][0]; x <= spans[k][1]; x++) {
            float dx = x + .5f - PC, d = fsqrt(dx * dx + dy * dy), q = fabsf(d - R);
            float v = clampf(1.f - q / 1.3f, 0, 1) + .35f * fexpn(q * .625f) + glow * fexpn(q * (1.f / 7.f)) * (d < R ? 1.f : .45f);
            float kk = 1.f;
            if (frac < 1.f) { float ang = fatan2_turns(dx, -dy); if (ang < 0) ang += 1.f; kk = ang <= frac ? 1.f : rest; }
            add(L, x, c, a * v * kk);
        }
}

// filled soft disc (night light / sunrise / alert wash)
static void disc_row(float *L, int y, float R, float soft, col_t c, float a) {
    float dy = y + .5f - PC; float ro = R + soft * 3; if (fabsf(dy) > ro) return;
    float xo = sqrtf(ro * ro - dy * dy);
    for (int x = (int)(PC - xo) - 1; x <= (int)(PC + xo) + 1; x++) {
        float dx = x + .5f - PC, d = fsqrt(dx * dx + dy * dy);
        add(L, x, c, a * (1.f - sstepf(R - soft, R + soft, d)));
    }
}

// text: glyph coverage as light. x is the centre of the string, baseline at by.
// glyph lookup by table (was a linear search over the font's 78 glyphs per character per row); same glyphs, same pixels
static const orb_glyph_t *GIDX[3][256]; static const orb_font_t *GFONT[3];
static const orb_glyph_t *glyph(const orb_font_t *f, unsigned cp) {
    int k = 0; while (k < 3 && GFONT[k] && GFONT[k] != f) k++;
    if (k == 3) { for (int i = 0; i < f->n; i++) if (f->g[i].cp == cp) return &f->g[i]; return 0; }
    if (!GFONT[k]) { GFONT[k] = f; for (int i = f->n - 1; i >= 0; i--) if (f->g[i].cp < 256) GIDX[k][f->g[i].cp] = &f->g[i]; }
    if (cp < 256) return GIDX[k][cp];
    for (int i = 0; i < f->n; i++) if (f->g[i].cp == cp) return &f->g[i];
    return 0;
}
static int text_width(const orb_font_t *f, const char *s) {
    int w = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; ) {
        unsigned cp = *p++;
        if (cp >= 0xC0 && *p) { cp = ((cp & 0x1F) << 6) | (*p++ & 0x3F); }
        const orb_glyph_t *g = glyph(f, cp); if (g) w += g->adv;
    }
    return w;
}
static void text_row(float *L, int y, const orb_font_t *f, const char *s, float cx, int by, col_t c, float a) {
    if (y < by - f->ascent - 2 || y > by + f->descent + 2) return;
    int x = (int)(cx - text_width(f, s) / 2.f);
    for (const unsigned char *p = (const unsigned char *)s; *p; ) {
        unsigned cp = *p++;
        if (cp >= 0xC0 && *p) { cp = ((cp & 0x1F) << 6) | (*p++ & 0x3F); }
        const orb_glyph_t *g = glyph(f, cp);
        if (!g) continue;
        int gy = y - (by + g->yoff);
        if (gy >= 0 && gy < g->h) {
            const uint8_t *row = f->bits + g->off + (size_t)gy * g->w;
            for (int i = 0; i < g->w; i++) if (row[i]) add(L, x + g->xoff + i, c, a * row[i] * (1.f / 255.f));
        }
        x += g->adv;
    }
}

// the Spark logo (additive light), centred, size px, core gain for the breathing glow
static void logo_row(float *L, int y, float size, float gain, float core_gain) {
    float y0 = PC - size / 2; float v = (y + .5f - y0) / size * ORB_LOGO_SIZE; if (v < 0 || v >= ORB_LOGO_SIZE) return;
    int sy = (int)v;
    for (int x = (int)(PC - size / 2); x < (int)(PC + size / 2); x++) {
        float u = (x + .5f - (PC - size / 2)) / size * ORB_LOGO_SIZE; int sx = (int)u; if (sx < 0 || sx >= ORB_LOGO_SIZE) continue;
        const uint8_t *p = ORB_LOGO_RGB + ((size_t)sy * ORB_LOGO_SIZE + sx) * 3;
        float dx = u - ORB_LOGO_SIZE / 2.f, dy = v - ORB_LOGO_SIZE / 2.f, rr = (dx * dx + dy * dy) / (ORB_LOGO_SIZE * ORB_LOGO_SIZE * .012f);
        float k = gain * (1.f + core_gain * fexpn(rr));                  // the core breathes, the rays stay
        L[x * 3] += p[0] * (1.f / 255.f) * k; L[x * 3 + 1] += p[1] * (1.f / 255.f) * k; L[x * 3 + 2] += p[2] * (1.f / 255.f) * k;
    }
}

// circle-masked RGB565 image (album art / porch snapshot), radius R, hairline-free edge (the ring is drawn separately)
static void image_row(float *L, int y, const uint16_t *img, int iw, float R, float cyo, float a) {
    float dy = y + .5f - (PC + cyo); if (!img || fabsf(dy) > R) return;
    float xo = sqrtf(R * R - dy * dy);
    for (int x = (int)(PC - xo); x <= (int)(PC + xo); x++) {
        float dx = x + .5f - PC, d = fsqrt(dx * dx + dy * dy);
        float m = 1.f - sstepf(R - 1.5f, R, d);
        int sx = (int)((dx + R) / (2 * R) * iw), sy = (int)((dy + R) / (2 * R) * iw);
        if (sx < 0 || sy < 0 || sx >= iw || sy >= iw) continue;
        uint16_t c = img[sy * iw + sx];
        float r = ((c >> 11) & 31) / 31.f, g = ((c >> 5) & 63) / 63.f, b = (c & 31) / 31.f;
        L[x * 3] += r * a * m; L[x * 3 + 1] += g * a * m; L[x * 3 + 2] += b * a * m;
    }
}

// ---------------- faces ----------------
static float breathe(double now) { return .5f + .5f * sinf((float)(now * 6.2831853 / 6.0)); }   // 6 s breath

static int alert_active(const orb_ui_t *ui, double now) { return ui->alert != ORB_ALERT_NONE && now - ui->alert_t0 >= 0; }

#define WORLD_R_IN 150.f
static void world_overlay(const orb_ui_t *ui, int y, float *L, double now, int *xa, int *xb);
static const char *dash_line(const orb_ui_t *ui, double now, float *a);
static void dash_text(float *L, int y, const orb_font_t *f, const char *s, int by, col_t c, float a);

static void face_row(const orb_ui_t *ui, int y, float *L, double now) {
    const orb_font_t *FC = &ORB_FONT_CLOCK, *FL = &ORB_FONT_LINE, *FS = &ORB_FONT_SMALL;
    col_t tint = scene_tint(ui->scene);
    if (alert_active(ui, now)) {
        int danger = ui->alert == ORB_ALERT_FIRE || ui->alert == ORB_ALERT_INTRUDER;
        col_t c = danger ? RED : ICE;
        float ph = (float)fmod(now - ui->alert_t0, 1.0);          // 1 Hz, same phase on every node (house epoch)
        float pulse = danger ? .5f + .5f * cosf(ph * 6.2831853f) : 1.f;
        if (danger) disc_row(L, y, ORB_VIS_R - 30, 60, RED, .28f * pulse);
        ring_row(L, y, ORB_VIS_R - 12, c, danger ? .9f * pulse + .1f : .8f, .5f, 1.f, 1.f);
        if (ui->alert_img) image_row(L, y, ui->alert_img, ui->alert_img_w, 112, -30, .95f);
        text_row(L, y, FL, ui->alert_text, PC, ui->alert_img ? 345 : 245, danger ? (col_t){1.f, .55f, .5f} : ICE_W, .95f);
        return;
    }
    if (ui->mode == ORB_MODE_NIGHT) {
        disc_row(L, y, ORB_VIS_R - 18, 10, NIGHT, .72f * ui->night_level);
        ring_row(L, y, ORB_VIS_R - 10, ICE_W, .9f * ui->night_level, .2f, 1.f, 1.f);
        return;
    }
    if (ui->mode == ORB_MODE_SUNRISE) {
        float s = clampf(ui->sunrise, 0, 1), k = s * s * (3 - 2 * s);
        disc_row(L, y, 40 + (ORB_VIS_R - 58) * sqrtf(k), 26 + 40 * (1 - k), SUN, .9f * k);
        if (ui->clock[0]) text_row(L, y, FC, ui->clock, PC, 262, ICE_W, .25f + .5f * k);
        return;
    }
    if (ui->mode == ORB_MODE_BOOT) { logo_row(L, y, 200, .95f, 0); return; }
    if (ui->mode == ORB_MODE_SLEEP) { if (ui->clock[0]) text_row(L, y, FC, ui->clock, PC, 262, ICE_DIM, ORB_SLEEP_GAIN); return; }
    if (ui->mode == ORB_MODE_SKY) { int a, b; orb_sky_row(y, L, &a, &b); return; }
    if (ui->mode == ORB_MODE_GLOBE) { int a, b; orb_globe_row(y, L, &a, &b); return; }
    if (ui->mode == ORB_MODE_WORLD) { int a = ORB_PANEL, b = -1; orb_globe_row_side(y, L, 0, 0, &a, &b); world_overlay(ui, y, L, now, &a, &b); orb_globe_row_side(y, L, 1, 1, &a, &b); return; }
    // IDLE
    if (ui->np_on && !ui->quiet) {
        ring_row(L, y, 152, tint, .55f + .45f * ui->beat, .35f + .9f * ui->beat, 1.f, 1.f);
        if (ui->art) image_row(L, y, ui->art, ui->art_w, 136, 0, .92f);
        else text_row(L, y, FL, ui->np_title, PC, 240, ICE_W, .9f);
        text_row(L, y, FS, ui->np_artist[0] ? ui->np_artist : ui->np_title, PC, 397, ICE_DIM, .9f);
        return;
    }
    if (!ui->have_glance || ui->quiet) {
        float b = breathe(now);
        logo_row(L, y, ui->quiet ? 150 : 170, ui->quiet ? .22f : .8f, .35f + .65f * b);
        return;
    }
    float b = breathe(now);
    ring_row(L, y, ORB_VIS_R - 14, tint, .55f, .18f + .1f * b, ui->ring_frac >= 0 ? ui->ring_frac : 1.f, ui->ring_frac >= 0 ? .38f : 1.f);
    text_row(L, y, FC, ui->clock, PC, 262, ICE_W, .95f);
    text_row(L, y, FL, ui->weather, PC, 312, ICE, .82f);
    { float da; const char *s = dash_line(ui, now, &da); if (s[0]) dash_text(L, y, FS, s, 352, ICE_DIM, .9f * da); }   // line3 + house dash, rotating
}

// dash: the secondary line rotates through the feed's line3 (alarm / printer) and the house's dash lines, 6 s each,
// fading through black at each change (time + weather stay fixed)
static const char *dash_line(const orb_ui_t *ui, double now, float *a) {
    const char *L[5]; int n = 0;
    if (ui->line3[0]) L[n++] = ui->line3;
    for (int i = 0; i < ui->ndash && i < 4; i++) if (ui->dash[i][0]) L[n++] = ui->dash[i];
    *a = 1.f; if (!n) return "";
    if (n == 1) return L[0];
    double t = fmod(now, 6.0 * n); int k = (int)(t / 6.0); float f = (float)(t - 6.0 * k);
    *a = clampf(f / .4f, 0, 1) * clampf((6.f - f) / .4f, 0, 1);
    return L[k];
}
static void dash_text(float *L, int y, const orb_font_t *f, const char *s, int by, col_t c, float a) {
    if (s[0] == '!' && s[1] == ' ') { text_row(L, y, f, s + 2, PC, by, (col_t){1.f, .72f, .45f}, a); return; }   // a line that starts with "! " needs attention: warm tint
    text_row(L, y, f, s, PC, by, c, a);
}

// world: the globe behind, darkened under a soft round halo so the dash reads from across the room, a glass hairline
// at the halo's edge (alarm/printer arc on it, like Normal's ring), then the dash. R_IN 150: every dash row fits the halo.
#define WORLD_HALO .07f          // globe light left behind the dash (sim: time reads clean at 7%, the dots still show the turning)
// No ring, the dash at the core of the world: text only, each line with a soft glow, kept inside a safe
// width (the dome's rim crops wide lines); a line too wide for its font drops to the small font, then gets cut with "..."
#define WORLD_SAFE_W 236
static const orb_font_t *fit_font(const char *s, const orb_font_t *f, const orb_font_t *small, int maxw) {
    return text_width(f, s) <= maxw ? f : small;
}
static void glow_text(float *L, int y, const orb_font_t *f, const char *s, int by, col_t c, float a, float glow, int rad) {
    static const int8_t O[12][2] = {{-2,0},{2,0},{0,-2},{0,2},{-2,-2},{2,-2},{-2,2},{2,2},{-4,0},{4,0},{0,-4},{0,4}};
    if (y < by - f->ascent - 2 - rad || y > by + f->descent + 2 + rad) return;
    int n = rad >= 4 ? 12 : 8;
    if (ORB_WORLD_X & 1) n = 0;
    for (int k = 0; k < n; k++) text_row(L, y, f, s, PC + O[k][0] * rad / 4.f, by + (int)(O[k][1] * rad / 4), (col_t){.30f, .55f, .75f}, glow);
    text_row(L, y, f, s, PC, by, c, a);
}
// the dash in two layers so a fade never repaints anything: [0] clock + weather (changes once a minute), [1] the rotating
// line (changes every 6 s), drawn at full strength and scaled by its fade when added
#define WORLD_X0 ((int)PC - WORLD_SAFE_W / 2 - 8)
#define WORLD_X1 ((int)PC + WORLD_SAFE_W / 2 + 8)
static void world_paint(const orb_ui_t *ui, int layer, int y, float *L, double now, const char *ds) {
    const orb_font_t *FC = &ORB_FONT_CLOCK, *FL = &ORB_FONT_LINE, *FS = &ORB_FONT_SMALL;
    float q = ui->quiet ? .8f : 1.f;
    if (layer == 0) {
        if (!ui->have_glance) { logo_row(L, y, 120, .7f * q, .35f + .65f * breathe(now)); return; }
        glow_text(L, y, FC, ui->clock, 238, ICE_W, 1.f * q, .09f * q, 4);
        glow_text(L, y, fit_font(ui->weather, FL, FS, WORLD_SAFE_W), ui->weather, 286, ICE_W, .92f * q, .07f * q, 4);
        return;
    }
    if (!ui->have_glance || !ds[0]) return;
    char cut[48]; strncpy(cut, ds, sizeof cut - 1); cut[sizeof cut - 1] = 0;
    while (strlen(cut) > 4 && text_width(FS, cut) > WORLD_SAFE_W) { size_t L2 = strlen(cut); cut[L2 - 4] = '.'; cut[L2 - 3] = '.'; cut[L2 - 2] = '.'; cut[L2 - 1] = 0; }
    if (cut[0] == '!' && cut[1] == ' ') glow_text(L, y, FS, cut + 2, 326, (col_t){1.f, .75f, .5f}, .95f * q, .06f * q, 4);
    else glow_text(L, y, FS, cut, 326, ICE, .95f * q, .06f * q, 4);
}

// each layer is painted once into a sparse list of lit pixels (x, rgb bytes) per row, only over the rows and the
// safe-width columns its text can touch, and every frame just adds those (on the orb: painting live cost ~3 fps; rebuilding
// one cache per fade step cost 6 ms of prepare a frame)
#define WC_MAX 16000
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define WC_BSS EXT_RAM_BSS_ATTR      // 12 KB that sat in the scarce internal memory; read twice a row
#else
#define WC_BSS
#endif
#define WL_MAX 7000           // one dash line's band: 29 rows x 252 px at most
#define WL_N 5                // line3 + up to 4 house lines
typedef orb_wpx_t wpx_t;
// layer 0 = clock + weather; layers 1.. = every rotating line, all painted when the list changes (never on a rotation or fade)
static wpx_t *WC[1 + WL_N]; WC_BSS static int WC_ROW[1 + WL_N][ORB_PANEL + 1]; WC_BSS static char WC_KEY[1 + WL_N][160]; static float WC_A[1 + WL_N];
static void world_layer(const orb_ui_t *ui, int layer, double now, const char *ds, const char *key, int y0, int y1) {
    if (WC[layer] && !strcmp(key, WC_KEY[layer])) return;
    int cap = layer ? WL_MAX : WC_MAX;
    if (!WC[layer]) { WC[layer] = (wpx_t *)malloc(sizeof(wpx_t) * cap); if (!WC[layer]) return; }
    strncpy(WC_KEY[layer], key, sizeof WC_KEY[layer] - 1);
    float L[ORB_PANEL * 3]; int n = 0; wpx_t *W = WC[layer]; int *R0 = WC_ROW[layer];
    for (int y = 0; y < ORB_PANEL; y++) {
        R0[y] = n;
        if (y < y0 || y >= y1) continue;
        int a = WORLD_X0, b = WORLD_X1;
        memset(L + a * 3, 0, sizeof(float) * 3 * (b - a + 1));
        world_paint(ui, layer ? 1 : 0, y, L, now, ds);
        for (int x = a; x <= b && n < cap; x++) {
            float r = L[x * 3], g = L[x * 3 + 1], bl = L[x * 3 + 2];
            if (r < .003f && g < .003f && bl < .003f) continue;
            int Rr = (int)(r * 170.f + .5f), G = (int)(g * 170.f + .5f), B = (int)(bl * 170.f + .5f);
            W[n].x = (uint16_t)x; W[n].r = (uint8_t)(Rr > 255 ? 255 : Rr); W[n].g = (uint8_t)(G > 255 ? 255 : G); W[n].b = (uint8_t)(B > 255 ? 255 : B); n++;
        }
    }
    R0[ORB_PANEL] = n;
}
static void world_cache(const orb_ui_t *ui, double now) {
    char k[160];
    snprintf(k, sizeof k, "%d|%s|%s|%d|%d", ORB_WORLD_X, ui->clock, ui->weather, ui->quiet, ui->have_glance);
    world_layer(ui, 0, now, "", k, 238 - 78 - 8, 286 + 8 + 8);            // clock + weather bands (+ glow)
    const char *Ls[WL_N]; int n = 0;
    if (ui->line3[0]) Ls[n++] = ui->line3;
    for (int i = 0; i < ui->ndash && i < 4 && n < WL_N; i++) if (ui->dash[i][0]) Ls[n++] = ui->dash[i];
    float da; const char *cur = dash_line(ui, now, &da);
    for (int i = 0; i < WL_N; i++) {
        WC_A[1 + i] = 0.f;
        if (i >= n) continue;
        snprintf(k, sizeof k, "%d|%s|%d|%d", ORB_WORLD_X, Ls[i], ui->quiet, ui->have_glance);
        world_layer(ui, 1 + i, now, Ls[i], k, 326 - 16 - 8, 326 + 5 + 8);   // the rotating line's band
        if (Ls[i] == cur) WC_A[1 + i] = da;
    }
    WC_A[0] = 1.f;
}
void orb_ui_world_cache(const orb_ui_t *ui, double now) { world_cache(ui, now); }
const orb_wpx_t *orb_ui_world_row(int l, int y, int *n, float *a) {
    *n = 0; *a = 0; if (!WC[l] || WC_A[l] <= 0.f) return 0;
    int i0 = WC_ROW[l][y]; *n = WC_ROW[l][y + 1] - i0; *a = WC_A[l]; return WC[l] + i0;
}
static void world_overlay(const orb_ui_t *ui, int y, float *L, double now, int *xa, int *xb) {
    (void)ui; (void)now;
    if (y < 0 || y >= ORB_PANEL) return;
    for (int l = 0; l < 1 + WL_N; l++) {
        if (!WC[l] || WC_A[l] <= 0.f) continue;
        int i0 = WC_ROW[l][y], i1 = WC_ROW[l][y + 1]; if (i1 <= i0) continue;
        const wpx_t *W = WC[l];
        if (W[i0].x < *xa) *xa = W[i0].x; if (W[i1 - 1].x > *xb) *xb = W[i1 - 1].x;
        const float kk = WC_A[l] * (1.f / 170.f);
        for (int i = i0; i < i1; i++) { float *o = L + W[i].x * 3; o[0] += W[i].r * kk; o[1] += W[i].g * kk; o[2] += W[i].b * kk; }
    }
}

// voice overlays on a row of 8-bit rgb: scene tint rim, wake flash, tap ripple (spans only)
static void voice_fx_row(const orb_ui_t *ui, int y, float *L, double now) {
    col_t tint = scene_tint(ui->scene);
    if (ui->scene != ORB_SCENE_DEFAULT) ring_row(L, y, ORB_VIS_R - 4, tint, .35f, .25f, 1.f, 1.f);
    float tf = (float)(now - ui->flash_t0);
    if (tf >= 0 && tf < .35f) { float k = 1.f - tf / .35f; ring_row(L, y, ORB_VIS_R - 6 - 8 * (1 - k), ICE_W, 1.2f * k, 1.4f * k, 1.f, 1.f); }
}

static void ripple_row(const orb_ui_t *ui, int y, float *L, double now) {
    float tr = (float)(now - ui->ripple_t0);
    if (tr >= 0 && tr < .45f) { float k = tr / .45f; ring_row(L, y, 30 + (ORB_VIS_R - 40) * k, ICE_W, .9f * (1 - k), .5f * (1 - k), 1.f, 1.f); }
}

void orb_ui_prepare(const orb_ui_t *ui, double now) {
    if (alert_active(ui, now)) return;
    if (ui->mode == ORB_MODE_SKY && !orb_sky_init()) orb_sky_prepare(now, ui->lat, ui->lon, ui->vis_r);
    if ((ui->mode == ORB_MODE_GLOBE || ui->mode == ORB_MODE_WORLD) && !orb_globe_init()) {
        ORB_GLOBE_WORLD = ui->mode == ORB_MODE_WORLD;
        orb_globe_prepare(now, ui->vis_r);
    }
    if (ui->mode == ORB_MODE_WORLD) world_cache(ui, now);
}

int orb_ui_animating(const orb_ui_t *ui, double now) {
    if (ui->mode == ORB_MODE_VOICE || ui->mode == ORB_MODE_SUNRISE || ui->mode == ORB_MODE_SKY || ui->mode == ORB_MODE_GLOBE || ui->mode == ORB_MODE_WORLD) return 1;
    if (now - ui->ripple_t0 < .5 || now - ui->flash_t0 < .4 || alert_active(ui, now)) return 1;
    return ui->mode == ORB_MODE_IDLE;                            // breathing logo / glance ring breathe
}

// one panel row as float rgb (0..1 light)
static void row_float(const orb_ui_t *ui, const uint8_t *orb, int wi, int y, float *L, double now) {
    memset(L, 0, sizeof(float) * ORB_PANEL * 3);
    if (ui->mode == ORB_MODE_DARK) return;
    if (ui->mode == ORB_MODE_VOICE && orb && !alert_active(ui, now)) {
        // bilinear up from the internal image: u = (X + .5 - X0) * wi / window - .5
        float s = (float)wi / ui->orb_window, X0 = PC - ui->orb_window / 2.f;
        float v = (y + .5f - X0) * s - .5f; int y0 = (int)floorf(v); float fy = v - y0;
        if (v > -1 && v < wi) {
            int ya = y0 < 0 ? 0 : y0, yb = y0 + 1 > wi - 1 ? wi - 1 : y0 + 1;
            const uint8_t *ra = orb + (size_t)ya * wi * 3, *rb = orb + (size_t)yb * wi * 3;
            float wa = y0 < 0 ? 0 : 1 - fy, wb = y0 + 1 > wi - 1 ? 0 : fy;
            int xa = (int)X0 - 1, xb = (int)(X0 + ui->orb_window) + 1; if (xa < 0) xa = 0; if (xb > ORB_PANEL) xb = ORB_PANEL;
            for (int x = xa; x < xb; x++) {
                float u = (x + .5f - X0) * s - .5f; int x0 = (int)floorf(u); float fx = u - x0;
                if (u <= -1 || u >= wi) continue;
                int xl = x0 < 0 ? 0 : x0, xr = x0 + 1 > wi - 1 ? wi - 1 : x0 + 1;
                float wl = x0 < 0 ? 0 : 1 - fx, wr = x0 + 1 > wi - 1 ? 0 : fx;
                for (int c = 0; c < 3; c++)
                    L[x * 3 + c] = ((ra[xl * 3 + c] * wl + ra[xr * 3 + c] * wr) * wa + (rb[xl * 3 + c] * wl + rb[xr * 3 + c] * wr) * wb) * (1.f / 255.f);
            }
        }
        voice_fx_row(ui, y, L, now);
    } else {
        face_row(ui, y, L, now);
    }
    ripple_row(ui, y, L, now);
    // nothing outside the dome's visible radius (plus the AA edge)
    float dy = y + .5f - PC;
    float vr = ui->vis_r + 1;
    if (fabsf(dy) >= vr) { memset(L, 0, sizeof(float) * ORB_PANEL * 3); return; }
    float xo = sqrtf(vr * vr - dy * dy);
    int xa = (int)(PC - xo), xb = (int)(PC + xo) + 1;
    if (xa > 0) memset(L, 0, sizeof(float) * 3 * xa);
    if (xb < ORB_PANEL) memset(L + xb * 3, 0, sizeof(float) * 3 * (ORB_PANEL - xb));
}

void orb_ui_compose_rgb888(const orb_ui_t *ui, const uint8_t *orb, int wi, int Y0, int Y1, uint8_t *out, double now) {
    float L[ORB_PANEL * 3];
    for (int y = Y0; y < Y1; y++) {
        row_float(ui, orb, wi, y, L, now);
        uint8_t *o = out + (size_t)(y - Y0) * ORB_PANEL * 3;
        for (int i = 0; i < ORB_PANEL * 3; i++) { float v = L[i] * ui->bright; o[i] = (uint8_t)(v >= 1.f ? 255 : v <= 0 ? 0 : v * 255.f + .5f); }
    }
}

// Voice-mode fast path (the 60 fps case): exact 2x bilinear (weights 9/3/3/1 of 16) in integers straight to RGB565,
// clipped to the visible disc. Used for every row that has no overlay on it.
static void fast_row565(const orb_ui_t *ui, const uint8_t *orb, int wi, int y, uint16_t *o) {
    int X0 = 233 - wi, ky = y - X0;
    memset(o, 0, ORB_PANEL * 2);
    if (ky < 0 || ky >= 2 * wi) return;
    int k = ky >> 1, ya, yb;                                   // ya gets weight 3, yb weight 1
    if (ky & 1) { ya = k; yb = k + 1 < wi ? k + 1 : k; } else { ya = k; yb = k > 0 ? k - 1 : k; }
    const uint8_t *ra = orb + (size_t)ya * wi * 3, *rb = orb + (size_t)yb * wi * 3;
    float dy = y + .5f - PC, vr = ui->vis_r + 1; if (fabsf(dy) >= vr) return;
    float xo = sqrtf(vr * vr - dy * dy); int xa = (int)(PC - xo), xb = (int)(PC + xo) + 1;
    if (xa < X0) xa = X0; if (xb > X0 + 2 * wi) xb = X0 + 2 * wi;
    uint16_t V[ORB_PANEL * 3 / 2 + 6];                         // vertical blend, 0..1020
    int ia = (xa - X0) / 2 - 1, ib = (xb - X0) / 2 + 1; if (ia < 0) ia = 0; if (ib > wi - 1) ib = wi - 1;
    for (int i = ia * 3; i <= ib * 3 + 2; i++) V[i] = (uint16_t)(3 * ra[i] + rb[i]);
    const unsigned bs = ui->bright >= 1.f ? 256 : (unsigned)(ui->bright * 256);
    for (int x = xa; x < xb; x++) {
        int kx = x - X0, j = kx >> 1, jb = (kx & 1) ? (j + 1 < wi ? j + 1 : j) : (j > 0 ? j - 1 : j);
        const uint16_t *pa = V + j * 3, *pb = V + jb * 3;
        unsigned r = ((3u * pa[0] + pb[0]) * bs) >> 12, g = ((3u * pa[1] + pb[1]) * bs) >> 12, b = ((3u * pa[2] + pb[2]) * bs) >> 12;   // /16 then 0..255
        uint16_t v = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        o[x] = (uint16_t)((v >> 8) | (v << 8));
    }
}

static int fast_ok(const orb_ui_t *ui, const uint8_t *orb, int wi, double now) {
    return ui->mode == ORB_MODE_VOICE && orb && ui->orb_window == 2 * wi && ui->scene == ORB_SCENE_DEFAULT &&
           !alert_active(ui, now) && !(now - ui->flash_t0 >= 0 && now - ui->flash_t0 < .35) && !(now - ui->ripple_t0 >= 0 && now - ui->ripple_t0 < .45);
}

// root cause #4: every row cleared and converted the whole 466 px (sky/globe: mostly black) — the dot/star faces now
// report the span they lit, and only that span is converted and cleared again (L stays all-zero between rows).
#ifdef ESP_PLATFORM
#include "esp_timer.h"
#define CS_NOW() esp_timer_get_time()
#else
#define CS_NOW() 0
#endif
volatile int64_t ORB_CS_ROW_US, ORB_CS_CONV_US, ORB_CS_CLR_US;   // probe: globe compose split (both cores summed)
// globe, packed: one 32-bit word per pixel (see orb_globe_row_p): one load + one store per pixel instead of six
__attribute__((unused)) ORB_HOT static void compose_spans_p(const orb_ui_t *ui, int Y0, int Y1, uint16_t *out) {
    uint32_t Lp[ORB_PANEL]; memset(Lp, 0, sizeof Lp);
    float vr = ui->vis_r + 1;
    uint32_t bq = ui->bright >= 1.f ? 256 : (uint32_t)(ui->bright * 256.f + .5f);
    for (int y = Y0; y < Y1; y++) {
        uint16_t *o = out + (size_t)(y - Y0) * ORB_PANEL; memset(o, 0, ORB_PANEL * 2);
        float dyc = y + .5f - PC; if (fabsf(dyc) >= vr) continue;
        int xa = ORB_PANEL, xb = -1;
        int64_t c0 = CS_NOW();
        orb_globe_row_p(y, Lp, &xa, &xb);
        int64_t c1 = CS_NOW(); ORB_CS_ROW_US += c1 - c0;
        if (xb < xa) continue;
        if (xa < 0) xa = 0; if (xb > ORB_PANEL - 1) xb = ORB_PANEL - 1;
        float xo = sqrtf(vr * vr - dyc * dyc); int ca = (int)(PC - xo), cb = (int)(PC + xo);
        if (ca < 0) ca = 0; if (cb > ORB_PANEL - 1) cb = ORB_PANEL - 1;
        int a = xa > ca ? xa : ca, b = xb < cb ? xb : cb;
        for (int x = a; x <= b; x++) {
            uint32_t q = Lp[x]; if (!q) continue;
            uint32_t r = ((q >> 21) * bq) >> 8, g = (((q >> 10) & 2047u) * bq) >> 8, bl = ((q & 1023u) * bq) >> 8;   // Q8 light
            uint32_t R = (r * 31 + 128) >> 8, G = (g * 63 + 128) >> 8, B = (bl * 31 + 128) >> 8;
            R = R > 31 ? 31 : R; G = G > 63 ? 63 : G; B = B > 31 ? 31 : B;
            uint16_t v = (uint16_t)((R << 11) | (G << 5) | B); o[x] = (uint16_t)((v >> 8) | (v << 8));
        }
        int64_t c2 = CS_NOW(); ORB_CS_CONV_US += c2 - c1;
        memset(Lp + xa, 0, sizeof(uint32_t) * (xb - xa + 1));
        ORB_CS_CLR_US += CS_NOW() - c2;
    }
}

// globe: integer light (Q12) end to end; converted with the same rounding as the float path
__attribute__((unused)) ORB_HOT static void compose_spans_q(const orb_ui_t *ui, int Y0, int Y1, uint16_t *out) {
    uint16_t Lq[ORB_PANEL * 3]; memset(Lq, 0, sizeof Lq);
    float vr = ui->vis_r + 1;
    uint32_t bq = ui->bright >= 1.f ? 4096 : (uint32_t)(ui->bright * 4096.f + .5f);
    for (int y = Y0; y < Y1; y++) {
        uint16_t *o = out + (size_t)(y - Y0) * ORB_PANEL; memset(o, 0, ORB_PANEL * 2);
        float dyc = y + .5f - PC; if (fabsf(dyc) >= vr) continue;
        int xa = ORB_PANEL, xb = -1;
        int64_t c0 = CS_NOW();
        orb_globe_row_q(y, Lq, &xa, &xb);
        int64_t c1 = CS_NOW(); ORB_CS_ROW_US += c1 - c0;
        if (xb < xa) continue;
        if (xa < 0) xa = 0; if (xb > ORB_PANEL - 1) xb = ORB_PANEL - 1;
        float xo = sqrtf(vr * vr - dyc * dyc); int ca = (int)(PC - xo), cb = (int)(PC + xo);
        if (ca < 0) ca = 0; if (cb > ORB_PANEL - 1) cb = ORB_PANEL - 1;
        int a = xa > ca ? xa : ca, b = xb < cb ? xb : cb;
        for (int x = a; x <= b; x++) {
            const uint16_t *q = Lq + x * 3; if (!(q[0] | q[1] | q[2])) continue;
            uint32_t r = (q[0] * bq) >> 12, g = (q[1] * bq) >> 12, bl = (q[2] * bq) >> 12;     // Q12 light
            uint32_t R = (r * 31 + 2048) >> 12, G = (g * 63 + 2048) >> 12, B = (bl * 31 + 2048) >> 12;
            R = R > 31 ? 31 : R; G = G > 63 ? 63 : G; B = B > 31 ? 31 : B;
            uint16_t v = (uint16_t)((R << 11) | (G << 5) | B); o[x] = (uint16_t)((v >> 8) | (v << 8));
        }
        int64_t c2 = CS_NOW(); ORB_CS_CONV_US += c2 - c1;
        memset(Lq + xa * 3, 0, sizeof(uint16_t) * 3 * (xb - xa + 1));
        ORB_CS_CLR_US += CS_NOW() - c2;
    }
}

ORB_HOT static void compose_spans(const orb_ui_t *ui, int Y0, int Y1, uint16_t *out, double now) {
    float L[ORB_PANEL * 3]; memset(L, 0, sizeof L);
    float vr = ui->vis_r + 1;
    for (int y = Y0; y < Y1; y++) {
        uint16_t *o = out + (size_t)(y - Y0) * ORB_PANEL; memset(o, 0, ORB_PANEL * 2);
        float dyc = y + .5f - PC; if (fabsf(dyc) >= vr) continue;
        int xa = ORB_PANEL, xb = -1;
        if (ui->mode == ORB_MODE_SKY) orb_sky_row(y, L, &xa, &xb);
        else if (ui->mode == ORB_MODE_WORLD) { orb_globe_row_side(y, L, 0, 0, &xa, &xb); world_overlay(ui, y, L, now, &xa, &xb); orb_globe_row_side(y, L, 1, 1, &xa, &xb); }   // back, dash, front
        else orb_globe_row(y, L, &xa, &xb);
        if (xb < xa) continue;
        if (xa < 0) xa = 0; if (xb > ORB_PANEL - 1) xb = ORB_PANEL - 1;
        float xo = sqrtf(vr * vr - dyc * dyc); int ca = (int)(PC - xo), cb = (int)(PC + xo);   // the visible chord (row_float's clip)
        if (ca < 0) ca = 0; if (cb > ORB_PANEL - 1) cb = ORB_PANEL - 1;
        int a = xa > ca ? xa : ca, b = xb < cb ? xb : cb;
        for (int x = a; x <= b; x++) {
            float r = L[x * 3] * ui->bright, g = L[x * 3 + 1] * ui->bright, bl = L[x * 3 + 2] * ui->bright;
            if (r == 0.f && g == 0.f && bl == 0.f) continue;
            int R = (int)(r * 31.f + .5f), G = (int)(g * 63.f + .5f), B = (int)(bl * 31.f + .5f);
            R = R < 0 ? 0 : R > 31 ? 31 : R; G = G < 0 ? 0 : G > 63 ? 63 : G; B = B < 0 ? 0 : B > 31 ? 31 : B;
            uint16_t v = (uint16_t)((R << 11) | (G << 5) | B); o[x] = (uint16_t)((v >> 8) | (v << 8));
        }
        memset(L + xa * 3, 0, sizeof(float) * 3 * (xb - xa + 1));
    }
}

void orb_ui_compose_rgb565be(const orb_ui_t *ui, const uint8_t *orb, int wi, int Y0, int Y1, uint16_t *out, double now) {
    if ((ui->mode == ORB_MODE_SKY || ui->mode == ORB_MODE_GLOBE || ui->mode == ORB_MODE_WORLD) && !alert_active(ui, now) && !(now - ui->ripple_t0 >= 0 && now - ui->ripple_t0 < .45)) {
        compose_spans(ui, Y0, Y1, out, now);   // float spans measured fastest for both (globe: float 21.5 fps, Q12 20.6, packed 17.1, -5..-10)
        return;
    }
    float L[ORB_PANEL * 3];
    int fast = fast_ok(ui, orb, wi, now);
    for (int y = Y0; y < Y1; y++) {
        if (fast) { fast_row565(ui, orb, wi, y, out + (size_t)(y - Y0) * ORB_PANEL); continue; }
        row_float(ui, orb, wi, y, L, now);
        uint16_t *o = out + (size_t)(y - Y0) * ORB_PANEL;
        // convert only the visible chord (row_float leaves everything outside it black): same output, ~21% less work
        float dyc = y + .5f - PC, vr = ui->vis_r + 1;
        if (fabsf(dyc) >= vr) { memset(o, 0, ORB_PANEL * 2); continue; }
        float xo = sqrtf(vr * vr - dyc * dyc); int xa = (int)(PC - xo), xb = (int)(PC + xo) + 1;
        if (xa < 0) xa = 0; if (xb > ORB_PANEL) xb = ORB_PANEL;
        memset(o, 0, (size_t)xa * 2); memset(o + xb, 0, (size_t)(ORB_PANEL - xb) * 2);
        for (int x = xa; x < xb; x++) {
            if (L[x * 3] == 0.f && L[x * 3 + 1] == 0.f && L[x * 3 + 2] == 0.f) { o[x] = 0; continue; }   // black is most of every face
            float r = L[x * 3] * ui->bright, g = L[x * 3 + 1] * ui->bright, b = L[x * 3 + 2] * ui->bright;
            // same result as clamping the float first (v >= 1 -> max, v <= 0 -> 0), clamped as integers: no float branches
            int R = (int)(r * 31.f + .5f), G = (int)(g * 63.f + .5f), B = (int)(b * 31.f + .5f);
            R = R < 0 ? 0 : R > 31 ? 31 : R; G = G < 0 ? 0 : G > 63 ? 63 : G; B = B < 0 ? 0 : B > 31 ? 31 : B;
            uint16_t v = (uint16_t)((R << 11) | (G << 5) | B);
            o[x] = (uint16_t)((v >> 8) | (v << 8));
        }
    }
}
