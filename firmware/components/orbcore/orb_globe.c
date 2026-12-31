// "globe" face, see orb_globe.h. Orthographic: a land dot at depth z > 0 is on the near side (mint, toward teal at the
// limb), z < 0 is the far side, which lands mirrored by the projection itself and is drawn first, in blue, dimmer.
// Dots keep one size on screen (the reference's dots do not shrink at the limb, they bunch). Splats bucketed by row.
#include "orb_globe.h"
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
#define EXT 5                              // px a dot (core + glow, d^2 < 25) reaches from its centre
typedef struct { float x, y, r, g, b, a, occ; int16_t x0, y0; uint16_t qr, qg, qb; uint8_t qx, qy, front; } dot_t;   // q* = colour x alpha, Q12
#define SUB 4                              // dot sprites at 1/4 px sub-pixel steps: every dot has the same profile, so a pixel is one table read
#define SS (2 * EXT + 1)
static dot_t *D; static int nd;
static int32_t *nxt; ORB_PSRAM_BSS static int32_t head[2][ORB_PANEL + 2 * EXT + 2];   // [0] far side, [1] near side
ORB_PSRAM_BSS static float SPR[SUB][SUB][SS][SS];      // light (core + bloom)
ORB_PSRAM_BSS static float SCV[SUB][SUB][SS][SS];      // 1 - near-dot coverage (how much far-side light a near dot lets through)
ORB_PSRAM_BSS static uint16_t SPRQ[SUB][SUB][SS][SS], SCVQ[SUB][SUB][SS][SS];   // the same in Q12 for the integer path
ORB_PSRAM_BSS static uint32_t SPW[SUB][SUB][SS][SS];   // light | (1 - coverage) << 16, Q12 each: one load per sprite pixel
// compact copy of this frame's dots, sorted by (side, first row): the row loop walks a contiguous slice instead of a
// linked list scattered over PSRAM (the integer maths alone gained nothing on the board: memory, not the FPU, was the limit)
typedef struct { int16_t x0, y0; uint16_t qr, qg, qb; uint8_t qx, qy; } dq_t;
static dq_t *DQ; ORB_PSRAM_BSS static uint16_t QOFF[2][ORB_PANEL + 2 * EXT + 3];
static float built_pitch = -1;
#ifdef ORB_SKY_COUNT
long GLOBE_PX;
#endif

static inline float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }

int orb_globe_init(void) {
    if (D && nxt && DQ) return 0;
    if (!D) D = malloc(sizeof(dot_t) * ORB_GLOBE_NDOTS);
    if (!nxt) nxt = malloc(sizeof(int32_t) * ORB_GLOBE_NDOTS);
    if (!DQ) DQ = malloc(sizeof(dq_t) * ORB_GLOBE_NDOTS);
    return D && nxt && DQ ? 0 : -1;
}

int ORB_GLOBE_WORLD = 0, ORB_WORLD_X = 0; float ORB_GLOBE_BACK_A = .55f, ORB_GLOBE_FRONT_CORE_A = .33f;
void orb_globe_prepare(double t, float vis_r) {
    nd = 0;
    for (int k = 0; k < 2; k++) for (int i = 0; i < ORB_PANEL + 2 * EXT + 2; i++) head[k][i] = -1;
    // centre longitude grows with time: the near surface slides right -> left, as in the reference
    double lam = fmod(t / ORB_GLOBE_TURN_S, 1.0) * 2 * M_PI + 20.0 * M_PI / 180.0;
    float cl = (float)cos(lam), sl = (float)sin(lam), tb = ORB_GLOBE_TILT_DEG * (float)M_PI / 180.f, ct = cosf(tb), st = sinf(tb);
    float R = vis_r - 2.f;
    // pitch on screen at the centre, so the dot size follows the grid
    float pitch_px = R * ORB_GLOBE_PITCH_DEG * (float)M_PI / 180.f;
    // dots a little larger and brighter with a soft bloom (reference); near dots let 15% of the far side through
    if (pitch_px != built_pitch) {
        built_pitch = pitch_px;
        float dot_r = .28f * pitch_px, glow_s = .24f * pitch_px, kg = 1.f / (2 * glow_s * glow_s);
        for (int qy = 0; qy < SUB; qy++) for (int qx = 0; qx < SUB; qx++) for (int r = 0; r < SS; r++) for (int j = 0; j < SS; j++) {
            float dx = j - EXT + .5f - (qx + .5f) / SUB, dy = r - EXT + .5f - (qy + .5f) / SUB, d2 = dx * dx + dy * dy, d = sqrtf(d2);
            float cov = clampf(dot_r + .5f - d, 0, 1), v = cov + .38f * expf(-d2 * kg) * (1 - cov);
            SPR[qy][qx][r][j] = v < .01f ? 0.f : v; SCV[qy][qx][r][j] = 1.f - .85f * cov;
            SPRQ[qy][qx][r][j] = (uint16_t)(SPR[qy][qx][r][j] * 4096.f + .5f); SCVQ[qy][qx][r][j] = (uint16_t)(SCV[qy][qx][r][j] * 4096.f + .5f);
            SPW[qy][qx][r][j] = SPRQ[qy][qx][r][j] | ((uint32_t)SCVQ[qy][qx][r][j] << 16);
        }
    }
    for (int i = 0; i < ORB_GLOBE_NDOTS; i++) {
        float x = ORB_GLOBE_DOTS[i][0] * (1.f / 32767), y = ORB_GLOBE_DOTS[i][1] * (1.f / 32767), z = ORB_GLOBE_DOTS[i][2] * (1.f / 32767);
        // spin so longitude lam faces the viewer: depth axis d, screen right e, north n
        float d = x * cl + y * sl, e = -x * sl + y * cl, n = z;
        // tilt the north pole toward the viewer about the screen's horizontal axis
        float dd = d * ct + n * st, nn = -d * st + n * ct;
        dot_t *p = &D[nd];
        p->x = PC + R * e; p->y = PC - R * nn;
        if (dd >= 0) {                     // near side: mint-white, teal toward the limb
            float k = clampf(dd * 1.6f, 0, 1);
            p->r = .40f + (.88f - .40f) * k; p->g = .92f + (1.f - .92f) * k; p->b = .78f + (.96f - .78f) * k;
            p->a = .85f + .25f * k; p->front = 1;
        } else {                           // far side through the glass: saturated blue, dimmer
            p->r = .17f; p->g = .30f; p->b = 1.f; p->a = 1.15f; p->front = 0;   // far side: saturated blue, as bright as the reference's t=18/21 s
        }
        float fx = floorf(p->x), fy = floorf(p->y); int qx = (int)((p->x - fx) * SUB), qy = (int)((p->y - fy) * SUB);
        p->qx = (uint8_t)(qx > SUB - 1 ? SUB - 1 : qx); p->qy = (uint8_t)(qy > SUB - 1 ? SUB - 1 : qy);
        p->occ = 1.f;
        if (ORB_GLOBE_WORLD && !(ORB_WORLD_X & 2 && p->front) && !(ORB_WORLD_X & 4 && !p->front)) {   // world: the dash sits at the core. Back half dimmer (seen through it), front land passing over
            if (!p->front) p->a *= ORB_GLOBE_BACK_A;  // the dash half see-through, so the time always wins
            else { float rr = sqrtf((p->x - PC) * (p->x - PC) + (p->y - PC) * (p->y - PC)), t = (rr - 118.f) / 55.f; t = t < 0.f ? 0.f : t > 1.f ? 1.f : t;
                   float k = ORB_GLOBE_FRONT_CORE_A + (1.f - ORB_GLOBE_FRONT_CORE_A) * t * t * (3 - 2 * t); p->a *= k; p->occ = k; }
        }
        p->x0 = (int16_t)fx - EXT; p->y0 = (int16_t)fy - EXT;
        p->qr = (uint16_t)(p->r * p->a * 4096.f + .5f); p->qg = (uint16_t)(p->g * p->a * 4096.f + .5f); p->qb = (uint16_t)(p->b * p->a * 4096.f + .5f);
        int b = p->y0 + EXT; if (b < 0 || b >= ORB_PANEL + 2 * EXT + 2) continue;
        nxt[nd] = head[p->front][b]; head[p->front][b] = nd; nd++;
    }
    return;   // the sorted compact copy (for the Q12/packed paths) measured slower overall (+4 ms prepare); kept for reference
    // counting sort into the compact array: QOFF[side][b] .. QOFF[side][b+1] are the dots of bucket b
    const int NB = ORB_PANEL + 2 * EXT + 2;
    memset(QOFF, 0, sizeof QOFF);
    for (int i = 0; i < nd; i++) QOFF[D[i].front][D[i].y0 + EXT]++;
    int run = 0;
    for (int sd = 0; sd < 2; sd++) for (int b = 0; b <= NB; b++) { int c = QOFF[sd][b]; QOFF[sd][b] = (uint16_t)run; run += c; }
    { uint16_t fill[2][ORB_PANEL + 2 * EXT + 3]; memcpy(fill, QOFF, sizeof fill);
      for (int i = nd - 1; i >= 0; i--) { const dot_t *p = &D[i]; dq_t *q = &DQ[fill[p->front][p->y0 + EXT]++];
          q->x0 = p->x0; q->y0 = p->y0; q->qr = p->qr; q->qg = p->qg; q->qb = p->qb; q->qx = p->qx; q->qy = p->qy; } }
}

void orb_globe_row_side(int y, float *L, int s0, int s1, int *XA, int *XB) {   // sides s0..s1 (0 = far, 1 = near)
    int mnx = *XA, mxx = *XB;
    int b0 = y - 2 * EXT - 1 + EXT < 0 ? 0 : y - 2 * EXT - 1 + EXT, b1 = y + EXT;     // buckets keyed by y0 + EXT
    for (int side = s0; side <= s1; side++)
        for (int b = b0; b <= b1 && b < ORB_PANEL + 2 * EXT + 2; b++)
            for (int i = head[side][b]; i >= 0; i = nxt[i]) {
                const dot_t *p = &D[i];
                int r = y - p->y0; if (r < 0 || r >= SS) continue;
                const float *w = SPR[p->qy][p->qx][r], *c = SCV[p->qy][p->qx][r];
                int j0 = p->x0 < 0 ? -p->x0 : 0, j1 = p->x0 + SS > ORB_PANEL ? ORB_PANEL - p->x0 : SS;
                if (p->x0 + j0 < mnx) mnx = p->x0 + j0; if (p->x0 + j1 - 1 > mxx) mxx = p->x0 + j1 - 1;
                float pr = p->r * p->a, pg = p->g * p->a, pb = p->b * p->a;
                for (int j = j0; j < j1; j++) {
                    float v = w[j]; if (v == 0.f) continue;
#ifdef ORB_SKY_COUNT
                    GLOBE_PX++;
#endif
                    float *o = L + (p->x0 + j) * 3;
                    if (side) { float k = p->occ == 1.f ? c[j] : 1.f - (1.f - c[j]) * p->occ; o[0] = o[0] * k + pr * v; o[1] = o[1] * k + pg * v; o[2] = o[2] * k + pb * v; }   // near dot over the far side
                    else { o[0] += pr * v; o[1] += pg * v; o[2] += pb * v; }
                }
            }
    *XA = mnx; *XB = mxx;
}

void orb_globe_row(int y, float *L, int *XA, int *XB) { orb_globe_row_side(y, L, 0, 1, XA, XB); }

// integer path (the S3's FPU runs these dependent load-multiply-add-store chains at a CPI ~2.5, measured): light in
// Q12 (4096 = 1.0) in uint16 per channel, same sprites and colours rounded to Q12. Within 1 RGB565 step of the float path.
ORB_HOT void orb_globe_row_q(int y, uint16_t *Lq, int *XA, int *XB) {
    int mnx = *XA, mxx = *XB;
    int b0 = y - EXT - 1 < 0 ? 0 : y - EXT - 1, b1 = y + EXT; if (b1 > ORB_PANEL + 2 * EXT + 1) b1 = ORB_PANEL + 2 * EXT + 1;
    for (int side = 0; side < 2; side++)
        for (int k = QOFF[side][b0], ke = QOFF[side][b1 + 1]; k < ke; k++) {
            const dq_t *p = &DQ[k];
            int r = y - p->y0; if (r < 0 || r >= SS) continue;
            const uint16_t *w = SPRQ[p->qy][p->qx][r], *c = SCVQ[p->qy][p->qx][r];
            int j0 = p->x0 < 0 ? -p->x0 : 0, j1 = p->x0 + SS > ORB_PANEL ? ORB_PANEL - p->x0 : SS;
            if (p->x0 + j0 < mnx) mnx = p->x0 + j0; if (p->x0 + j1 - 1 > mxx) mxx = p->x0 + j1 - 1;
            const uint32_t pr = p->qr, pg = p->qg, pb = p->qb;
            uint16_t *o = Lq + (p->x0 + j0) * 3;
            if (side) {
                for (int j = j0; j < j1; j++, o += 3) {
                    uint32_t v = w[j]; if (!v) continue;
                    uint32_t kk = c[j];
                    uint32_t r0 = ((o[0] * kk) >> 12) + ((pr * v) >> 12), g0 = ((o[1] * kk) >> 12) + ((pg * v) >> 12), b0_ = ((o[2] * kk) >> 12) + ((pb * v) >> 12);
                    o[0] = (uint16_t)(r0 > 65535 ? 65535 : r0); o[1] = (uint16_t)(g0 > 65535 ? 65535 : g0); o[2] = (uint16_t)(b0_ > 65535 ? 65535 : b0_);
                }
            } else {
                for (int j = j0; j < j1; j++, o += 3) {
                    uint32_t v = w[j]; if (!v) continue;
                    uint32_t r0 = o[0] + ((pr * v) >> 12), g0 = o[1] + ((pg * v) >> 12), b0_ = o[2] + ((pb * v) >> 12);
                    o[0] = (uint16_t)(r0 > 65535 ? 65535 : r0); o[1] = (uint16_t)(g0 > 65535 ? 65535 : g0); o[2] = (uint16_t)(b0_ > 65535 ? 65535 : b0_);
                }
            }
        }
    *XA = mnx; *XB = mxx;
}

// packed path. Measured on the board (probe build -9): a load from internal RAM costs ~7 cycles in these loops, so
// the per-pixel cost is the memory ops (8 per sprite pixel with 3 separate channels). One 32-bit word per pixel:
// R bits 21-31, G 10-20 (Q8, up to 8.0), B 0-9 (Q8, up to 4.0, saturating); sprite light + cover in one word.
#define PK_R(o) ((o) >> 21)
#define PK_G(o) (((o) >> 10) & 2047u)
#define PK_B(o) ((o) & 1023u)
ORB_HOT void orb_globe_row_p(int y, uint32_t *Lp, int *XA, int *XB) {
    int mnx = *XA, mxx = *XB;
    int b0 = y - EXT - 1 < 0 ? 0 : y - EXT - 1, b1 = y + EXT; if (b1 > ORB_PANEL + 2 * EXT + 1) b1 = ORB_PANEL + 2 * EXT + 1;
    for (int side = 0; side < 2; side++)
        for (int k = QOFF[side][b0], ke = QOFF[side][b1 + 1]; k < ke; k++) {
            const dq_t *p = &DQ[k];
            int r = y - p->y0; if (r < 0 || r >= SS) continue;
            const uint32_t *w = SPW[p->qy][p->qx][r];
            int j0 = p->x0 < 0 ? -p->x0 : 0, j1 = p->x0 + SS > ORB_PANEL ? ORB_PANEL - p->x0 : SS;
            if (p->x0 + j0 < mnx) mnx = p->x0 + j0; if (p->x0 + j1 - 1 > mxx) mxx = p->x0 + j1 - 1;
            const uint32_t pr = p->qr, pg = p->qg, pb = p->qb;
            uint32_t *o = Lp + p->x0 + j0;
            for (int j = j0; j < j1; j++, o++) {
                uint32_t wc = w[j], v = wc & 0xffffu; if (!v) continue;
                uint32_t px = *o, R = PK_R(px), G = PK_G(px), B = PK_B(px);
                if (side) { uint32_t kk = wc >> 16; R = (R * kk) >> 12; G = (G * kk) >> 12; B = (B * kk) >> 12; }
                R += (pr * v) >> 16; G += (pg * v) >> 16; B += (pb * v) >> 16;
                R = R > 2047u ? 2047u : R; G = G > 2047u ? 2047u : G; B = B > 1023u ? 1023u : B;
                *o = (R << 21) | (G << 10) | B;
            }
        }
    *XA = mnx; *XB = mxx;
}
