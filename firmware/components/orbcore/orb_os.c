// See orb_os.h. Look: pitch-black glass, one thin icy-cyan light ring as the bezel, the cyan 14-point Spark
// star, no purple. All text stays within 152 px of the centre: the glass dome crops wider lines (measured).
#include "orb_os.h"
#include "face_media_art.h"
#include "nx_float.h"
#include <time.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define C 233.f
#define CYAN 0x45EFFF
#define ICE 0xBFEFF8
#define WHITE 0xF3FAFC
#define SOFT 0x93AAB3
#define DIM 0x566870
#define TRACK 0x14242B
#define TEAL 0x1E8C96
#define AMBER 0xFFB547
#define GREEN 0x4FDC94
#define RED 0xFF5C54
#define CORAL 0xF0906A
#define BLUE 0x6CB4FF

const char *const OS_ACT_NAME[] = {"", "play_pause", "next", "prev", "volume", "room", "talk", "night", "bright", "timer_add", "timer_stop", "face", "menu", "lights", "ac"};
const char *const OS_PAGE_NAME[] = {"Home", "Agents", "Music", "House", "Timers", "Menu", "Controls", "Album", "Movie", "Black Hole", "Plasma Globe", "Living Sun", "Moon", "Night Sky", "The Eye", "Nebula", "Earth"};
const char *const OS_PAGE_ICON[] = {IC_HOUSE, IC_ROBOT, IC_MUSIC, IC_CUBE, IC_TIMER, IC_STAR, IC_HOUSE, IC_MUSIC, IC_VIDEO, IC_STAR, IC_STAR, IC_SUN, IC_MOON, IC_STAR, IC_STAR, IC_STAR, IC_GLOBE};
const char *const OS_LN_NAME[] = {"Home", "Agents", "Music", "House", "Timers", "World", "Sky", "Night light", "Sphere"};
static const char *const LN_ICON[] = {IC_HOUSE, IC_ROBOT, IC_MUSIC, IC_CUBE, IC_TIMER, IC_GLOBE, IC_STAR, IC_MOON, IC_PLAY};
static const uint32_t LN_COL[] = {CYAN, CORAL, 0xFF8FA8, GREEN, AMBER, 0x59D6C0, BLUE, 0xE9E2C8, 0xB48CFF};
#define LN_DEG (360.f / LN_N)
static const char *const ROOM[] = {"Living Room", "Bedroom", "Kitchen", "Office"};
static const char *const WX[] = {"", IC_SUN, IC_MOON, IC_PARTLY, IC_CLOUDMOON, IC_CLOUD, IC_RAIN, IC_SHOWERS, IC_STORM, IC_SNOW, IC_FOG, IC_WIND};

static inline float cl(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static float ease(float t) { t = cl(t, 0, 1); return 1.f - (1.f - t) * (1.f - t) * (1.f - t); }

void os_init(orb_os_t *o, os_nav_t *n) {
    memset(o, 0, sizeof *o); memset(n, 0, sizeof *n); nx_init();
    n->ripple_t0 = n->toast_t0 = n->page_t0 = -1e9; n->bright = .75f; n->overlay = OV_TIME; o->week = o->sess = o->vol = -1; o->rv_pct = -1;
    o->lights = o->ac = o->cams = o->doors = -1; for (int i = 0; i < 2; i++) o->node[i].gpu = o->node[i].mem = o->node[i].temp_f = o->node[i].up = -1;
}
void os_toast(os_nav_t *n, const char *icon, const char *text, double now) {
    snprintf(n->toast, sizeof n->toast, "%s", text); snprintf(n->toast_icon, sizeof n->toast_icon, "%s", icon); n->toast_t0 = now;
}
void os_go(os_nav_t *n, int page, double now) { if (page < 0 || page >= OS_PAGES) return; n->page = page; n->page_t0 = now; if (page == OS_MENU) n->sel = 0; }
static void ripple(os_nav_t *n, float x, float y, double now) { n->ripple_x = x; n->ripple_y = y; n->ripple_t0 = now; }

// ---------------- input ----------------
static os_out_t out(os_act_t a, int v) { return (os_out_t){a, v}; }
static os_out_t open_entry(os_nav_t *n, int k, double now) {
    if (k == LN_SPHERE) { n->reel = 1; n->undocked = 0; memset(&n->rl, 0, sizeof n->rl); os_go(n, OS_SPH0, now); return out(ACT_FACE, k); }      // the way there shows the face's name itself
    os_toast(n, LN_ICON[k], OS_LN_NAME[k], now); if (k != LN_NIGHT) n->reel = 0;
    if (k <= LN_TIMERS) { os_go(n, k, now); return out(ACT_FACE, k); }
    if (k == LN_NIGHT) { n->night = !n->night; snprintf(n->toast, sizeof n->toast, "Night light %s", n->night ? "on" : "off"); return out(ACT_NIGHT, n->night); }
    return out(ACT_FACE, k);
}
os_out_t os_open(os_nav_t *n, int k, double now) { ripple(n, C, C, now); return open_entry(n, k < 0 || k >= LN_N ? LN_HUB : k, now); }
os_out_t os_menu(os_nav_t *n, double now) { ripple(n, C, C, now); os_go(n, OS_MENU, now); return out(ACT_MENU, 0); }
// ---------------- the docked showreel ----------------
enum { DK_ALARM = 0, DK_CAMS, DK_PRINTER, DK_AC, DK_LIGHTS, DK_N };      // clockwise from the right, so Lights sits first on the left
void os_reel_tick(const orb_os_t *o, os_nav_t *n, int voice, double now) {
    if (!n->reel || n->page == OS_MENU) return;
    int mu = o->mu_on && o->mu_t > 0 && now - o->mu_t < OS_STALE_S ? 1 + (o->mu_play != 0) : 0, mv = o->mv_on && o->mv_t > 0 && now - o->mv_t < OS_STALE_S ? 1 + (o->mv_play != 0) : 0;
    rl_in_t in = {now, !n->undocked, voice, mu, mv, o->song, o->film, SPH_N}; rl_show_t w = rl_step(&n->rl, &in); if (w == RL_VOICE) return;            // the talking face is drawn over any page
    int p = w == RL_SPHERE ? OS_SPH0 + n->rl.face : w == RL_ALBUM ? OS_ART : w == RL_MARQUEE ? OS_MARQUEE : w == RL_CONTROLS ? OS_DOCK : OS_HUB;
    if (p != n->page) { n->page = p; n->page_t0 = now; if (p == OS_DOCK) { n->tile = DK_LIGHTS; n->tile_t = now; } }
}
static os_out_t controls(os_nav_t *n, double now) {        // a tap anywhere on the show
    os_out_t r = out(ACT_NONE, 0); if (!n->reel) { int f = n->page >= OS_SPH0 ? n->page - OS_SPH0 : 0; r = open_entry(n, LN_SPHERE, now); rl_in_t in = {now, 1, 0, 0, 0, 0, 0, SPH_N}; rl_step(&n->rl, &in); n->rl.face = f; }
    rl_tap(&n->rl, now); n->page = OS_DOCK; n->page_t0 = now; n->tile = DK_LIGHTS; n->tile_t = now; return r;
}
static os_out_t next_face(os_nav_t *n, int dir, double now) {
    os_out_t r = out(ACT_NONE, 0); int f = n->page >= OS_SPH0 ? n->page - OS_SPH0 : n->rl.face; if (!n->reel) r = open_entry(n, LN_SPHERE, now);
    if (!n->rl.primed) { rl_in_t in = {now, 1, 0, 0, 0, 0, 0, SPH_N}; rl_step(&n->rl, &in); } n->rl.face = f; rl_swipe(&n->rl, dir, SPH_N, now); n->page = OS_SPH0 + n->rl.face; n->page_t0 = now; return r;
}
#define DOCK_R 138.f
#define DOCK_A(i) (108.f + 36.f * (i))
static os_out_t dock_press(orb_os_t *o, os_nav_t *n, int i, double now) {
    n->tile = i; n->tile_t = now; rl_tap(&n->rl, now); int8_t *k = i == DK_LIGHTS ? &o->lights : i == DK_AC ? &o->ac : 0; if (!k) return out(ACT_NONE, 0);      // the others only tell
    int on = *k <= 0; *k = (int8_t)on; o->ho_t = now; return out(i == DK_LIGHTS ? ACT_LIGHTS : ACT_AC, on);      // shown at once; the next house report corrects it
}
os_out_t os_tap(os_nav_t *n, double now) {
    ripple(n, C, C, now); if (n->page == OS_DOCK && n->reel) { rl_close(&n->rl); return out(ACT_NONE, 0); } return controls(n, now);
}
os_out_t os_double_tap(orb_os_t *o, os_nav_t *n, double now) {
    (void)o; if (n->page > OS_MENU) return next_face(n, 1, now);
    ripple(n, C, C, now);
    if (n->page == OS_MENU) { n->sel = (n->sel + 1) % LN_N; n->page_t0 = now; return out(ACT_NONE, 0); }
    return open_entry(n, n->page >= OS_TIMERS ? LN_WORLD : n->page + 1, now);
}
static void set_volume(orb_os_t *o, os_nav_t *n, int v, double now) {
    (void)now; o->vol = v < 0 ? 0 : v > 100 ? 100 : v; (void)n;
}
static float angle_of(float x, float y) { float a = atan2f(x - C, C - y) * 57.29578f; return a < 0 ? a + 360.f : a; }
#define VOL_A0 222.f
#define VOL_SW 276.f
#define BR_A0 206.f
#define BR_SW 128.f
os_out_t os_touch(orb_os_t *o, os_nav_t *n, int down, float x, float y, double now) {
    float dx = x - C, dy = y - C, r = sqrtf(dx * dx + dy * dy);
    if (down) {
        if (!n->press) {
            n->press = 1; n->sx = n->px = x; n->sy = n->py = y; n->press_t = now; n->drag = 0;
            if (n->page == OS_MUSIC && r > 148 && r < 215 && (angle_of(x, y) >= VOL_A0 - 8 || angle_of(x, y) <= VOL_A0 + VOL_SW - 352)) n->drag = 1;
            if (n->page == OS_TIMERS && r > 148 && r < 215 && angle_of(x, y) >= BR_A0 - 8 && angle_of(x, y) <= BR_A0 + BR_SW + 8) n->drag = 2;
        }
        n->px = x; n->py = y;
        if (n->drag == 1) { float a = angle_of(x, y) - VOL_A0; if (a < -60) a += 360.f; int v = (int)(cl(a / VOL_SW, 0, 1) * 100 + .5f); if (v - o->vol > 45 || o->vol - v > 45) return out(ACT_NONE, 0);   // the finger crossed the gap at the bottom
            if (v != o->vol) { set_volume(o, n, v, now); return out(ACT_VOLUME, v); } }
        if (n->drag == 2) { float f = cl((angle_of(x, y) - BR_A0) / BR_SW, .02f, 1); if (fabsf(f - n->bright) > .004f) { n->bright = f; return out(ACT_BRIGHT, (int)(f * 100 + .5f)); } }
        return out(ACT_NONE, 0);
    }
    if (!n->press) return out(ACT_NONE, 0);
    n->press = 0; x = n->px; y = n->py; dx = x - n->sx; dy = y - n->sy;
    if (n->drag) { int d = n->drag; char b[24]; n->drag = 0; snprintf(b, sizeof b, d == 1 ? "Volume %d" : "Brightness %d%%", d == 1 ? o->vol : (int)(n->bright * 100 + .5f)); os_toast(n, d == 1 ? IC_VOLUME : IC_SUN, b, now); return out(ACT_NONE, 0); }
    if (n->page > OS_MENU && fabsf(dx) > 60 && fabsf(dx) > 1.4f * fabsf(dy)) {
        if (n->page == OS_ART && o->mu_on) { os_toast(n, dx < 0 ? IC_NEXT : IC_PREV, dx < 0 ? "Next" : "Previous", now); return out(dx < 0 ? ACT_NEXT : ACT_PREV, 0); }      // over a cover: the song
        return next_face(n, dx < 0 ? 1 : -1, now);
    }
    if (fabsf(dx) > 60 && fabsf(dx) > 1.4f * fabsf(dy)) {                            // swipe sideways: next / previous page
        int p = n->page == OS_MENU ? OS_HUB : n->page; p = dx < 0 ? (p + 1) % OS_MENU : (p + OS_MENU - 1) % OS_MENU; return open_entry(n, p, now);
    }
    if (fabsf(dy) > 60 && fabsf(dy) > 1.4f * fabsf(dx)) { if (dy < 0) { os_go(n, OS_MENU, now); return out(ACT_MENU, 0); } return open_entry(n, LN_HUB, now); }
    ripple(n, x, y, now); dx = x - C; dy = y - C; r = sqrtf(dx * dx + dy * dy);
    if (n->page > OS_MENU && n->page != OS_DOCK) return controls(n, now);
    switch (n->page) {
    case OS_DOCK:
        for (int i = 0; i < DK_N; i++) { float a = DOCK_A(i) * .0174532925f; if (hypotf(dx - sinf(a) * DOCK_R, dy + cosf(a) * DOCK_R) < 41) return dock_press(o, n, i, now); }
        if (n->reel) rl_close(&n->rl); else return open_entry(n, LN_SPHERE, now); break;
    case OS_MENU: if (r > 88) return open_entry(n, ((int)((angle_of(x, y) + LN_DEG / 2) / LN_DEG)) % LN_N, now); return open_entry(n, n->sel, now);
    case OS_HUB:
        if (dy > 70) { int run = o->ntimers > 0 ? LN_TIMERS : o->pr_st == PR_RUN || o->pr_st == PR_PAUSE ? LN_HOUSE : LN_MUSIC; return open_entry(n, run, now); }
        os_go(n, OS_MENU, now); return out(ACT_MENU, 0);
    case OS_AGENTS: if (r < 110 && dy < 20) { os_toast(n, IC_MIC, "Listening", now); return out(ACT_TALK, 1); } break;
    case OS_MUSIC:
        if (dy > 76) { o->room = (o->room + 1) % OS_ROOMS; os_toast(n, IC_VOLUME, ROOM[o->room], now); return out(ACT_ROOM, o->room); }
        if (fabsf(dy) < 50) {
            if (dx < -50) { os_toast(n, IC_PREV, "Previous", now); return out(ACT_PREV, 0); }
            if (dx > 50) { os_toast(n, IC_NEXT, "Next", now); return out(ACT_NEXT, 0); }
            o->mu_play = !o->mu_play; os_toast(n, o->mu_play ? IC_PLAY : IC_PAUSE, o->mu_play ? "Playing" : "Paused", now); return out(ACT_PLAYPAUSE, o->mu_play);
        }
        break;
    case OS_TIMERS:
        if (dy > 55) return open_entry(n, LN_NIGHT, now);
        if (o->ntimers && dy < 10) { o->timer[0].end += 60; o->timer[0].total += 60; os_toast(n, IC_TIMER, "+1 minute", now); return out(ACT_TIMER_ADD, 60); }
        break;
    }
    return out(ACT_NONE, 0);
}
os_out_t os_knob(orb_os_t *o, os_nav_t *n, int steps, double now) {
    if (n->page == OS_MENU) { n->sel = ((n->sel + steps) % LN_N + LN_N) % LN_N; n->page_t0 = now; return out(ACT_NONE, 0); }
    set_volume(o, n, (o->vol < 0 ? 30 : o->vol) + steps * 2, now);
    char b[24]; snprintf(b, sizeof b, "Volume %d", o->vol); os_toast(n, IC_VOLUME, b, now); return out(ACT_VOLUME, o->vol);
}
os_out_t os_knob_press(orb_os_t *o, os_nav_t *n, double now) {
    ripple(n, C, C, now);
    if (n->page == OS_MENU) return open_entry(n, n->sel, now);
    if (n->page == OS_DOCK) { os_go(n, OS_MENU, now); return out(ACT_MENU, 0); } if (n->page >= OS_SPH0) return controls(n, now); if (n->page == OS_MARQUEE) return controls(n, now);
    if (n->page == OS_MUSIC || n->page == OS_ART) { o->mu_play = !o->mu_play; os_toast(n, o->mu_play ? IC_PLAY : IC_PAUSE, o->mu_play ? "Playing" : "Paused", now); return out(ACT_PLAYPAUSE, o->mu_play); }
    os_go(n, OS_MENU, now); return out(ACT_MENU, 0);
}

// ---------------- pieces ----------------
static int glide(os_anim_t *an, int i, float to, float dt, float k, float near) {     // 1 while it moves
    float d = to - an->a[i]; if (fabsf(d) < near) { an->a[i] = to; return 0; }
    an->a[i] += d * (1.f - expf(-dt * k)); return 1;
}
static void bezel(nx_rec_t *r, float a) {
    nx_rim(r, C, C, 200, 30, 0, ICE, .22f * a);
    nx_rim(r, C, C, 200, 44, 180, TEAL, .30f * a);
    nx_ring(r, C, C, 203.5f, 1.1f, 0, 360, CYAN, .60f * a);
}
static void gauge(nx_rec_t *r, float R, float half, float a0, float sweep, float frac, uint32_t col) {
    nx_ring(r, C, C, R, half, a0, sweep, TRACK, 1);
    if (frac > .002f) nx_ring(r, C, C, R, half, a0, sweep * cl(frac, 0, 1), col, 1);
}
static void at(float deg, float R, float *x, float *y) { *x = C + sinf(deg * .0174532925f) * R; *y = C - cosf(deg * .0174532925f) * R; }
static void dots(nx_rec_t *r, int page) {
    for (int i = 0; i < OS_MENU; i++) { float x, y; at(180.f - (i - 2) * 6.5f, 171, &x, &y); nx_disc(r, x, y, i == page ? 4.f : 2.6f, i == page ? CYAN : DIM, 1); }
}
static const float ST_A[14] = {-4, 18, 44, 71, 99, 127, 154, 181, 207, 234, 263, 289, 313, 338}, ST_L[14] = {1.f, .66f, 1.12f, .60f, .98f, .66f, 1.02f, .62f, .92f, .60f, 1.10f, .68f, .96f, .64f};
static void star(nx_rec_t *r, float cx, float cy, float len, float lvl, float spin, double t, float a) {
    nx_glow(r, cx, cy, len * .84f, CYAN, a * (.42f + .34f * lvl));
    for (int i = 0; i < 14; i++) {
        float w = lvl > .001f ? 1.f + lvl * .34f * sinf((float)fmod(t * (5.1 + i * .37), 6.2831853) + i * 2.4f) : 1.f;
        nx_spike(r, cx, cy, ST_A[i] + spin, len * ST_L[i] * w * .86f, len * .078f, CYAN, a);
    }
    nx_glow(r, cx, cy, len * .34f, WHITE, a); nx_disc(r, cx, cy, len * .085f, WHITE, a);
}
static void glass(nx_rec_t *r, float cx, float cy, float R, float a) {                // the obsidian ball: light on its top edge, teal caustics below
    nx_disc(r, cx, cy, R, 0x020507, 1); nx_rim(r, cx, cy, R, R * .24f, 0, WHITE, .55f * a); nx_rim(r, cx, cy, R, R * .40f, 188, TEAL, .75f * a); nx_rim(r, cx, cy, R, R * .10f, 205, ICE, .5f * a);
}
static void alarm_words(char *b, size_t n, double at);
static int fresh(double t, double now) { return t > 0 && now - t < OS_STALE_S; }
static void hms(char *b, size_t n, int s) { if (s < 0) s = 0; if (s >= 3600) snprintf(b, n, "%d:%02d:%02d", s / 3600, s % 3600 / 60, s % 60); else snprintf(b, n, "%d:%02d", s / 60, s % 60); }
// a dark glass capsule, content centred: icon + text
static void chip(nx_rec_t *r, float cy, const char *icon, const char *text, uint32_t icol, uint32_t tcol, int maxw) {
    int iw = icon[0] ? nx_text_w(&NX_ICON_S, icon) + 8 : 0, tw = nx_text_w(&NX_CAP, text); if (tw > maxw) tw = maxw; float w = iw + tw + 28, x = C - w / 2;
    nx_pill(r, x - 1, cy - 17, w + 2, 34, 17, 0x2A424B, 1); nx_pill(r, x, cy - 16, w, 32, 16, 0x0D191E, 1);
    if (iw) nx_text(r, &NX_ICON_S, icon, x + 14, cy + 6.5f, NX_LEFT, icol, 1);
    nx_text_fit(r, &NX_CAP, text, x + 14 + iw, cy + 6, NX_LEFT, maxw, tcol, 1);
}

// ---------------- pages ----------------
static int page_hub(nx_rec_t *r, const os_view_t *v, os_anim_t *an, float dt) {
    const orb_os_t *o = v->os; double now = v->now; int mv = 0; char b[64], t[16];
    // what is running: a timer, else a print, else the music
    float frac = 0; uint32_t col = CYAN; const char *ic = ""; b[0] = 0;
    if (o->ntimers && o->timer[0].end > now) {
        int left = (int)(o->timer[0].end - now + .999); hms(t, sizeof t, left); frac = o->timer[0].total > 0 ? (float)((o->timer[0].end - now) / o->timer[0].total) : 0; col = AMBER; ic = IC_TIMER;
        snprintf(b, sizeof b, "%s %s", o->timer[0].label, t);
    } else if (fresh(o->pr_t, now) && (o->pr_st == PR_RUN || o->pr_st == PR_PAUSE)) {
        frac = o->pr_pct / 100.f; ic = IC_CUBE; if (o->pr_st == PR_PAUSE) { col = AMBER; snprintf(b, sizeof b, "Paused at %d%%", o->pr_pct); } else snprintf(b, sizeof b, "%d%% \xc2\xb7 %s", o->pr_pct, o->pr_eta);
    } else if (fresh(o->mu_t, now) && o->mu_on) {
        float p = o->pos + (o->mu_play ? (float)(now - o->pos_t) : 0); frac = o->dur > 0 ? p / o->dur : 0; ic = IC_MUSIC; snprintf(b, sizeof b, "%s", o->title);
    }
    mv |= glide(an, 0, frac, dt, 7, .0008f);
    gauge(r, 188, 4.5f, 0, 360, an->a[0], col);
    // today's temperatures: low to high across the top, the dot is now
    int wx = fresh(o->wx_t, now);
    if (wx && o->hi > o->lo) {
        float f = cl((o->temp - o->lo) / (float)(o->hi - o->lo), 0, 1), x, y; mv |= glide(an, 1, f, dt, 6, .002f);
        nx_ring(r, C, C, 171, 2.2f, -44, 88, 0x23424D, 1); nx_ring(r, C, C, 171, 2.2f, -44, 88 * an->a[1], 0x4FAFC4, 1);
        at(-44 + 88 * an->a[1], 171, &x, &y); nx_disc(r, x, y, 7, 0x05090B, 1); nx_disc(r, x, y, 5, WHITE, 1);
    }
    nx_text(r, &NX_CAP, v->date, C, 137, NX_CENTER, SOFT, 1);
    nx_text(r, &NX_CLOCK, v->clock, C, 226, NX_CENTER, WHITE, 1);
    if (wx) {
        snprintf(t, sizeof t, "%d\xc2\xb0", o->temp); const char *wi = WX[o->icon <= OS_WX_WIND ? o->icon : 0];
        int iw = wi[0] ? nx_text_w(&NX_ICON_M, wi) + 10 : 0, tw = nx_text_w(&NX_HEAD, t) + 10, cw = nx_text_w(&NX_BODY, o->cond), mw = 262 - iw - tw; if (cw > mw) cw = mw; float x = C - (iw + tw + cw) / 2.f;
        if (iw) nx_text(r, &NX_ICON_M, wi, x, 271, NX_LEFT, CYAN, 1);
        nx_text(r, &NX_HEAD, t, x + iw, 271, NX_LEFT, WHITE, 1); nx_text_fit(r, &NX_BODY, o->cond, x + iw + tw, 270, NX_LEFT, mw, ICE, 1);
        char hl[32]; snprintf(hl, sizeof hl, "H %d\xc2\xb0   L %d\xc2\xb0", o->hi, o->lo); nx_text(r, &NX_CAP, hl, C, 298, NX_CENTER, SOFT, 1);
    } else nx_text(r, &NX_CAP, "No weather yet", C, 271, NX_CENTER, DIM, 1);
    if (b[0]) chip(r, 332, ic, b, col, ICE, 150);
    return mv ? 16 : o->ntimers ? 100 : 250;
}
static uint32_t heat(int pct) { return pct >= 95 ? RED : pct >= 80 ? AMBER : CORAL; }
static int page_agents(nx_rec_t *r, const os_view_t *v, os_anim_t *an, float dt) {
    const orb_os_t *o = v->os; double now = v->now; int ok = fresh(o->ag_t, now), mv = 0, busy = 0; char b[64];
    mv |= glide(an, 0, o->week > 0 ? o->week / 100.f : 0, dt, 7, .0008f); mv |= glide(an, 1, o->sess > 0 ? o->sess / 100.f : 0, dt, 7, .0008f);
    gauge(r, 188, 5, 0, 360, an->a[0], ok ? heat(o->week) : DIM); gauge(r, 174, 3, 0, 360, an->a[1], ok ? 0xF7C6AE : DIM);
    glass(r, C, 189, 58, 1); nx_ring(r, C, 189, 61, 1, 0, 360, CYAN, .7f); star(r, C, 189, 46, 0, 0, 0, 1);
    if (o->alerts > 0 || (ok && o->jobs > 0)) {
        int al = o->alerts > 0; const char *js = o->jobs == 1 ? "" : "s", *as = o->alerts == 1 ? "" : "s";
        snprintf(b, sizeof b, al ? "%d alert%s" : "%d job%s", al ? o->alerts : o->jobs, al ? as : js);
        chip(r, 109, al ? IC_BELL : IC_ROBOT, b, al ? AMBER : CYAN, WHITE, 90);
    }
    float br = .55f + .45f * sinf((float)fmod(now * 3.2, 6.2831853));
    int tw = 0; for (int i = 0; i < 4; i++) tw += nx_text_w(&NX_CAP, o->agent[i].name); float gap = fminf(24, (284 - tw) / 3.f), nx = C - (tw + 3 * gap) / 2;
    for (int i = 0; i < 4; i++) {
        const os_agent_t *a = &o->agent[i]; int aw = nx_text_w(&NX_CAP, a->name); float x = nx + aw / 2.f; nx += aw + gap; uint32_t c = !ok || a->st == AG_OFF ? DIM : a->st == AG_NEEDS ? AMBER : a->st == AG_WORKING ? CYAN : GREEN;
        if (ok && a->st == AG_WORKING) { nx_glow(r, x, 262, 15, CYAN, roundf(br * 24) / 24 * .8f); busy = 1; }
        nx_disc(r, x, 262, 5, c, 1); nx_text(r, &NX_CAP, a->name, x, 289, NX_CENTER, ok && a->st != AG_OFF ? WHITE : DIM, 1);
    }
    if (ok && o->week >= 0) { if (o->sess >= 0) snprintf(b, sizeof b, "Week %d%% \xc2\xb7 5 h %d%%", o->week, o->sess); else snprintf(b, sizeof b, "Week %d%%", o->week); } else snprintf(b, sizeof b, "No usage numbers yet");
    nx_text_fit(r, &NX_BODY, b, C, 321, NX_CENTER, 236, ok ? ICE : DIM, 1);
    if (ok) {
        b[0] = 0; if (o->jobs > 0 && o->alerts > 0 && o->reset[0]) { snprintf(b, sizeof b, "%d job%s \xc2\xb7 resets %.3s", o->jobs, o->jobs == 1 ? "" : "s", o->reset); if (nx_text_w(&NX_CAP, b) > 202) b[0] = 0; }   // the pill above shows the jobs when there is no alert
        if (!b[0]) snprintf(b, sizeof b, o->reset[0] ? "Resets %s" : "%s", o->reset);
        nx_text(r, &NX_CAP, b, C, 341, NX_CENTER, SOFT, 1);
    }
    return mv ? 16 : busy ? 33 : 250;
}
static int page_music(nx_rec_t *r, const os_view_t *v, os_anim_t *an, float dt) {
    const orb_os_t *o = v->os; double now = v->now; int on = fresh(o->mu_t, now) && o->mu_on, mv = 0; char b[64], p1[16], p2[16];
    float p = on ? o->pos + (o->mu_play ? (float)(now - o->pos_t) : 0) : 0; if (p > o->dur) p = o->dur;
    if (on && o->art) nx_image(r, o->art, o->art_w, o->art_v, C, C, 160, .30f);
    mv |= glide(an, 0, on && o->dur > 0 ? p / o->dur : 0, dt, 7, .0008f); mv |= glide(an, 1, o->vol > 0 ? o->vol / 100.f : 0, dt, v->nav->drag ? 40 : 9, .002f);
    gauge(r, 191, 2.5f, 0, 360, an->a[0], WHITE); gauge(r, 173, 7, VOL_A0, VOL_SW, an->a[1], CYAN);
    if (o->vol >= 0) { float x, y; at(VOL_A0 + VOL_SW * an->a[1], 173, &x, &y); nx_disc(r, x, y, 11, 0x05090B, 1); nx_disc(r, x, y, 8.5f, WHITE, 1); }
    if (!on) nx_text(r, &NX_BODY, "Nothing playing", C, 176, NX_CENTER, SOFT, 1);
    else nx_text_fit(r, &NX_HEAD, o->title, C, 164, NX_CENTER, 232, WHITE, 1);
    if (on) nx_text_fit(r, &NX_BODY, o->artist, C, 192, NX_CENTER, 250, ICE, 1);
    nx_disc(r, C, 240, 36, on ? CYAN : 0x1B2F37, 1); nx_text(r, &NX_ICON_L, on && o->mu_play ? IC_PAUSE : IC_PLAY, C + (on && o->mu_play ? 0 : 3), 253, NX_CENTER, on ? 0x03181C : SOFT, 1);
    for (int s = -1; s <= 1; s += 2) { nx_disc(r, C + s * 84, 240, 25, 0x12222A, 1); nx_text(r, &NX_ICON_M, s < 0 ? IC_PREV : IC_NEXT, C + s * 84, 249, NX_CENTER, on ? WHITE : DIM, 1); }
    if (on && o->dur > 0) { hms(p1, sizeof p1, (int)p); hms(p2, sizeof p2, (int)o->dur); snprintf(b, sizeof b, o->vol >= 0 ? "%s / %s  \xc2\xb7  Vol %d" : "%s / %s", p1, p2, o->vol); nx_text(r, &NX_CAP, b, C, 303, NX_CENTER, SOFT, 1); }
    else if (o->vol >= 0) { snprintf(b, sizeof b, "Vol %d", o->vol); nx_text(r, &NX_CAP, b, C, 303, NX_CENTER, SOFT, 1); }
    chip(r, 332, IC_VOLUME, ROOM[o->room & 3], CYAN, ICE, 150);
    return mv || v->nav->drag ? 16 : on && o->mu_play ? 250 : 500;
}
static int page_house(nx_rec_t *r, const os_view_t *v, os_anim_t *an, float dt) {
    const orb_os_t *o = v->os; double now = v->now; int mv = 0, pr = fresh(o->pr_t, now), sp = fresh(o->sp_t, now), ho = fresh(o->ho_t, now); char b[64];
    int act = pr && (o->pr_st == PR_RUN || o->pr_st == PR_PAUSE), bad = pr && (o->pr_st == PR_ERROR || o->pr_fault[0]); uint32_t pc = bad ? RED : o->pr_st == PR_PAUSE ? AMBER : CYAN;
    mv |= glide(an, 0, act ? o->pr_pct / 100.f : pr && o->pr_st == PR_DONE ? 1 : 0, dt, 7, .0008f); gauge(r, 188, 5, 0, 360, an->a[0], pc);
    if (act) {
        snprintf(b, sizeof b, "%d%%", o->pr_pct); int w = nx_text_w(&NX_NUM, b), iw = nx_text_w(&NX_ICON_M, IC_CUBE) + 10; float x = C - (w + iw) / 2.f;
        nx_text(r, &NX_ICON_M, IC_CUBE, x, 140, NX_LEFT, pc, 1); nx_text(r, &NX_NUM, b, x + iw, 152, NX_LEFT, WHITE, 1);
        if (bad) nx_text_fit(r, &NX_CAP, o->pr_fault, C, 177, NX_CENTER, 220, RED, 1);
        else if (o->pr_st == PR_PAUSE) nx_text(r, &NX_CAP, "Print paused", C, 177, NX_CENTER, AMBER, 1);
        else { snprintf(b, sizeof b, "Layer %d/%d \xc2\xb7 %s", o->pr_layer, o->pr_layers, o->pr_eta); nx_text_fit(r, &NX_CAP, b, C, 177, NX_CENTER, 246, SOFT, 1); }
    } else {
        nx_text(r, &NX_ICON_L, IC_CUBE, C, 130, NX_CENTER, bad ? RED : pr ? CYAN : DIM, 1);
        nx_text_fit(r, &NX_BODY, bad ? (o->pr_fault[0] ? o->pr_fault : "Printer error") : !pr ? "Printer not answering" : o->pr_st == PR_DONE ? "Print done" : "Printer ready", C, 166, NX_CENTER, 220, bad ? RED : pr ? WHITE : DIM, 1);
    }
    for (int i = 0; i < 2; i++) {
        const os_node_t *s = &o->node[i]; float y = 207 + i * 49; uint32_t c = !sp || s->up < 0 ? DIM : s->up ? GREEN : RED;
        nx_disc(r, 100, y - 6, 4.5f, c, 1); snprintf(b, sizeof b, "Node %d", i + 1); int w = nx_text(r, &NX_CAP, b, 112, y, NX_LEFT, SOFT, 1);
        nx_text_fit(r, &NX_CAP, !sp ? "no data" : s->up == 0 ? "not answering" : s->model[0] ? s->model : "no model", 368, y, NX_RIGHT, 368 - 112 - w - 10, sp && s->up ? WHITE : DIM, 1);
        if (sp && s->up > 0 && s->gpu >= 0) {
            snprintf(b, sizeof b, "GPU %d%%", s->gpu); nx_text(r, &NX_CAP, b, 112, y + 21, NX_LEFT, s->gpu >= 95 ? AMBER : CYAN, 1);
            if (s->mem >= 0) { snprintf(b, sizeof b, "Mem %d%%", s->mem); nx_text(r, &NX_CAP, b, 254, y + 21, NX_CENTER, s->mem >= 92 ? AMBER : SOFT, 1); }
            if (s->temp_f > 0) { snprintf(b, sizeof b, "%d\xc2\xb0", s->temp_f); nx_text(r, &NX_CAP, b, 368, y + 21, NX_RIGHT, s->temp_f >= 185 ? RED : SOFT, 1); }
        }
    }
    struct { const char *ic; int8_t n; uint32_t on; } h[4] = {{IC_BULB, o->lights, AMBER}, {IC_SNOW, o->ac, BLUE}, {IC_VIDEO, o->cams, GREEN}, {IC_DOOR, o->doors, RED}};
    for (int i = 0; i < 4; i++) {
        float x = C + (i - 1.5f) * 56; int known = ho && h[i].n >= 0, lit = known && h[i].n > 0; uint32_t c = lit ? h[i].on : known ? SOFT : DIM;
        nx_text(r, &NX_ICON_S, h[i].ic, x - 8, 304, NX_CENTER, c, 1); if (known) snprintf(b, sizeof b, "%d", h[i].n); else strcpy(b, "\xe2\x80\x93"); nx_text(r, &NX_CAP, b, x + 9, 304, NX_LEFT, lit ? WHITE : DIM, 1);
    }
    if (fresh(o->rv_t, now)) { snprintf(b, sizeof b, "$%d in %s", o->rv_mtd, v->mon); chip(r, 336, IC_CHART, b, GREEN, ICE, 140); }
    else chip(r, 336, IC_CHART, "Sales \xe2\x80\x93", DIM, DIM, 140);
    return mv ? 16 : 250;
}
static int page_timers(nx_rec_t *r, const os_view_t *v, os_anim_t *an, float dt) {
    const orb_os_t *o = v->os; const os_nav_t *n = v->nav; double now = v->now; int mv = 0; char b[48], t[16]; int run = o->ntimers > 0;
    float left = run ? (float)(o->timer[0].end - now) : 0, frac = run && o->timer[0].total > 0 ? left / o->timer[0].total : 0; int over = run && left <= 0;
    mv |= glide(an, 0, cl(over ? 1 : frac, 0, 1), dt, 9, .0008f); gauge(r, 188, 6, 0, 360, an->a[0], over ? RED : AMBER);
    if (run) {
        nx_text_fit(r, &NX_BODY, o->timer[0].label, C, 138, NX_CENTER, 190, AMBER, 1);
        if (over) nx_text(r, &NX_NUM, "0:00", C, 208, NX_CENTER, RED, 1);
        else { int s = (int)(left + .999f); hms(t, sizeof t, s); nx_text(r, s >= 3600 ? &NX_NUM : &NX_CLOCK, t, C, s >= 3600 ? 208 : 226, NX_CENTER, WHITE, 1); }
        if (o->ntimers > 1) { hms(t, sizeof t, (int)(o->timer[1].end - now + .999)); snprintf(b, sizeof b, "%s %s", o->timer[1].label, t); nx_text_fit(r, &NX_CAP, b, C, 254, NX_CENTER, 220, SOFT, 1); }
    } else { nx_text(r, &NX_ICON_L, IC_TIMER, C, 176, NX_CENTER, DIM, 1); nx_text(r, &NX_HEAD, "No timers", C, 216, NX_CENTER, SOFT, 1); }
    if (o->alarm_at > now) {
        long m = (long)((o->alarm_at - now) / 60); snprintf(b, sizeof b, "Alarm in %ldh %02ldm", m / 60, m % 60);
        int iw = nx_text_w(&NX_ICON_S, IC_BELL) + 8, w = nx_text_w(&NX_BODY, b); nx_text(r, &NX_ICON_S, IC_BELL, C - (w + iw) / 2.f, 283, NX_LEFT, CYAN, 1); nx_text(r, &NX_BODY, b, C - (w + iw) / 2.f + iw, 284, NX_LEFT, ICE, 1);
    } else nx_text(r, &NX_CAP, "No alarm set", C, 283, NX_CENTER, DIM, 1);
    // brightness: the arc down the left side
    float x, y; mv |= glide(an, 1, n->bright, dt, n->drag ? 40 : 9, .002f); gauge(r, 171, 5, BR_A0, BR_SW, an->a[1], ICE); at(BR_A0 + BR_SW * an->a[1], 171, &x, &y); nx_disc(r, x, y, 9, 0x05090B, 1); nx_disc(r, x, y, 7, WHITE, 1);
    at(BR_A0 + BR_SW / 2, 150, &x, &y); nx_text(r, &NX_ICON_S, IC_SUN, x + 4, y + 6, NX_CENTER, SOFT, 1);
    nx_disc(r, C, 328, 23, n->night ? 0xE9E2C8 : 0x15262E, 1); nx_text(r, &NX_ICON_M, IC_MOON, C, 337, NX_CENTER, n->night ? 0x1A1A14 : SOFT, 1);
    return mv || n->drag ? 16 : run ? 50 : 500;
}
static int page_menu(nx_rec_t *r, const os_view_t *v, os_anim_t *an, float dt) {
    const os_nav_t *n = v->nav; int mv = 0; float in = ease((float)(v->now - n->page_t0) / .22f); if (an->a[2] < .99f) { an->a[2] = in; mv = 1; }
    for (int i = 0; i < LN_N; i++) {
        int s = i == n->sel; mv |= glide(an, 4 + i, s ? 1.f : 0.f, dt, 16, .01f); float k = an->a[4 + i], x, y; uint32_t c = LN_COL[i];
        nx_wedge(r, C, C, 146, 42, i * LN_DEG - LN_DEG / 2, LN_DEG, 2.5f, s ? 0x1F3B45 : 0x0F1B21, 1);
        at(i * LN_DEG, 146, &x, &y); nx_disc(r, x, y, 23 + 4 * k, c, 1);
        nx_text(r, &NX_ICON_M, LN_ICON[i], x, y + 9, NX_CENTER, 0x04090B, 1);
    }
    nx_text(r, &NX_HEAD, OS_LN_NAME[n->sel], C, 234, NX_CENTER, WHITE, 1);
    nx_text(r, &NX_CAP, n->knob ? "tap to open" : "1 tap: open", C, 260, NX_CENTER, SOFT, 1); if (!n->knob) nx_text(r, &NX_CAP, "2 taps: next", C, 282, NX_CENTER, SOFT, 1);
    return mv ? 16 : 250;
}
static int page_dock(nx_rec_t *r, const os_view_t *v, os_anim_t *an, float dt) {
    const orb_os_t *o = v->os; const os_nav_t *n = v->nav; double now = v->now; int mv = 0, wx = fresh(o->wx_t, now), ho = fresh(o->ho_t, now), pr = fresh(o->pr_t, now); char b[64], t[24];
    int run = pr && (o->pr_st == PR_RUN || o->pr_st == PR_PAUSE), bad = pr && (o->pr_st == PR_ERROR || o->pr_fault[0]), al = o->alarm_at > now; float in = ease((float)(now - n->page_t0) / .35f); if (in < 1) mv = 1;
    static const char *const IC[DK_N] = {IC_BELL, IC_VIDEO, IC_CUBE, IC_SNOW, IC_BULB}, *const NM[DK_N] = {"Alarm", "Cameras", "Printer", "AC", "Lights"}; static const uint32_t COL[DK_N] = {CORAL, GREEN, CYAN, BLUE, AMBER};
    int lit[DK_N] = {al, ho && o->cams > 0, run || (pr && o->pr_st == PR_DONE), ho && o->ac > 0, ho && o->lights > 0}, known[DK_N] = {1, ho && o->cams >= 0, pr, ho && o->ac >= 0, ho && o->lights >= 0};
    int since = (int)((now - n->tile_t) / 4), cur = since < 0 ? n->tile : ((n->tile - since) % DK_N + DK_N) % DK_N;     // the lines take turns, left to right, 4 s each
    for (int i = 0; i < DK_N; i++) {
        float x, y, e = ease((float)(now - n->page_t0 - .04 * (DK_N - 1 - i)) / .30f); at(DOCK_A(i), DOCK_R + 40 * (1 - e), &x, &y); mv |= glide(an, 4 + i, i == cur, dt, 12, .01f); mv |= glide(an, 9 + i, lit[i], dt, 10, .01f); float k = an->a[4 + i], l = an->a[9 + i]; uint32_t c = i == DK_PRINTER && bad ? RED : COL[i];
        if (l > .01f) nx_glow(r, x, y, 62, c, .34f * l * e); nx_disc(r, x, y, 33 + 3 * k, 0x101C22, e); if (l > .01f) nx_disc(r, x, y, 33 + 3 * k, c, l * e); nx_ring(r, x, y, 34 + 3 * k, 1.2f, 0, 360, l > .5f ? WHITE : c, (.25f + .55f * k) * e);
        if (i == DK_PRINTER && run) { nx_ring(r, x, y, 40 + 3 * k, 2.4f, 0, 360, TRACK, e); if (o->pr_pct) nx_ring(r, x, y, 40 + 3 * k, 2.4f, 0, 3.6f * o->pr_pct, WHITE, e); }
        nx_text(r, &NX_ICON_L, IC[i], x, y + 13, NX_CENTER, l > .5f ? 0x04090B : known[i] ? c : DIM, e);
    }
    nx_text(r, &NX_CAP, v->date, C, 113, NX_CENTER, SOFT, in); nx_text(r, &NX_CLOCK, v->clock, C, 202, NX_CENTER, WHITE, in);
    if (wx) { snprintf(b, sizeof b, "%d\xc2\xb0  %s", o->temp, o->cond); const char *wi = WX[o->icon <= OS_WX_WIND ? o->icon : 0]; int iw = wi[0] ? nx_text_w(&NX_ICON_S, wi) + 9 : 0, w = nx_text_w(&NX_BODY, b); if (w > 236 - iw) w = 236 - iw; float x = C - (iw + w) / 2.f;
        if (iw) nx_text(r, &NX_ICON_S, wi, x, 231, NX_LEFT, CYAN, in); nx_text_fit(r, &NX_BODY, b, x + iw, 232, NX_LEFT, 236 - iw, ICE, in); }
    switch (cur) {
    case DK_LIGHTS: if (!known[cur]) strcpy(b, "No answer"); else if (o->lights > 0) snprintf(b, sizeof b, "%d on", o->lights); else strcpy(b, "All off"); break;
    case DK_AC: if (!known[cur]) strcpy(b, "No answer"); else if (o->ac > 0) strcpy(b, "On"); else strcpy(b, "Off"); break;
    case DK_CAMS: if (!known[cur]) strcpy(b, "No answer"); else { int k = o->cams_of >= o->cams ? snprintf(b, sizeof b, o->cam_note[0] ? "%d/%d" : "%d/%d online", o->cams, o->cams_of) : snprintf(b, sizeof b, "%d online", o->cams); if (o->cam_note[0]) snprintf(b + k, sizeof b - k, " \xc2\xb7 %s", o->cam_note); } break;
    case DK_PRINTER: if (bad) snprintf(b, sizeof b, "%s", o->pr_fault[0] ? o->pr_fault : "Error"); else if (run) snprintf(b, sizeof b, o->pr_st == PR_PAUSE ? "Paused, %d%%" : "%d%% \xc2\xb7 %s", o->pr_pct, o->pr_eta); else strcpy(b, !pr ? "No answer" : o->pr_st == PR_DONE ? "Print done" : "Ready"); break;
    default: if (al) alarm_words(b, sizeof b, o->alarm_at); else strcpy(b, "None set"); break;
    }
    snprintf(t, sizeof t, "%s", NM[cur]); nx_text(r, &NX_CAP, t, C, 264, NX_CENTER, cur == DK_PRINTER && bad ? RED : COL[cur], in); nx_text_fit(r, nx_text_w(&NX_BODY, b) > 172 ? &NX_CAP : &NX_BODY, b, C, 288, NX_CENTER, 172, WHITE, in);
    return mv ? 16 : run ? 250 : 200;
}
static int page_art(nx_rec_t *r, const os_view_t *v, os_anim_t *an, float dt) {
    const orb_os_t *o = v->os; double now = v->now; int on = fresh(o->mu_t, now) && o->mu_on; char sub[64]; static uint32_t own, own_v; float p = o->pos + (o->mu_play ? (float)(now - o->pos_t) : 0), vol = o->vol >= 0 ? o->vol / 100.f : -1;
    if (!on) { if (v->nav->reel) return page_hub(r, v, an, dt); }
    if (vol >= 0 && fabsf(vol - an->a[1]) > .004f) { glide(an, 1, vol, dt, 9, .004f); an->a[2] = 1; } else if (an->a[2] > 0 && !v->nav->drag) { an->a[2] -= dt / 2.6f; if (an->a[2] < 0) an->a[2] = 0; }      // the volume arc shows when it moves, then goes
    const uint16_t *px = o->al_px ? o->al_px : o->art; int w = o->al_px ? 240 : o->art_w; uint32_t ver = o->al_px ? o->al_v : o->art_v ^ 0x40000000u, col = o->al_px ? o->al_col : 0; if (!col && px) { if (own_v != ver) { own = ma_accent(px, w); own_v = ver; } col = own; } if (!col) col = CYAN;
    if (o->al_year[0]) snprintf(sub, sizeof sub, "%.48s \xc2\xb7 %s", o->artist, o->al_year); else snprintf(sub, sizeof sub, "%s", o->artist);
    ma_view_t m = {px, w, ver, col, on ? o->title : "Nothing playing", on ? sub : "", on && o->dur > 0 ? cl(p / o->dur, 0, 1) : -1, on && o->mu_play, an->a[1], cl(an->a[2] * 2.2f, 0, 1), now, ease((float)(now - v->nav->page_t0) / .45f)};
    int ms = ma_album(r, &m); return an->a[2] > 0 || m.a < 1 ? 33 : ms;
}
static int page_marquee(nx_rec_t *r, const os_view_t *v) {
    const orb_os_t *o = v->os; double now = v->now; int on = fresh(o->mv_t, now) && o->mv_on; float p = o->mv_pos + (o->mv_play ? (float)(now - o->mv_pos_t) : 0);
    ma_view_t m = {o->mv_px, 240, o->mv_v, o->mv_col ? o->mv_col : 0xFFC46B, on ? o->mv_title : "Nothing playing", on ? o->mv_sub : "", on && o->mv_dur > 0 ? cl(p / o->mv_dur, 0, 1) : -1, on && o->mv_play, 0, 0, now, ease((float)(now - v->nav->page_t0) / .45f)};
    int ms = ma_marquee(r, &m); return m.a < 1 ? 33 : ms;
}
static int page_sphere(nx_rec_t *r, const os_view_t *v) {
    int ov = v->nav->overlay; sph_view_t s = {v->now, 1, ov == OV_TIME && v->nav->page != OS_SPH0 + SPH_PLASMA}; int ms = sphere_build(r, v->nav->page - OS_SPH0, &s); if (ms >= 0) os_overlay(r, v, ov); return ms;
}
// ---------------- what lies over a living picture ----------------
// One switch for every visual face: nothing, the time, or the whole house. Pure floating text in the first World Map's typefaces: no disc, no capsules, no
// boxes. What makes it readable over the Sun is a dark halo cut to the shape of each letter; the picture stays untouched between the lines.
typedef struct { const nx_font_t *f; const char *s; uint32_t col; int gap; } seg_t;      // one piece of a line: an icon or words, and the space after it
#define OV_W 240                                                          // the widest line: the dome crops what lies further out than 156 px
#define LINE_COL 0xCDEFFF
static void floating(nx_rec_t *r, int ink, const seg_t *g, int n, float base) {      // a centered line; ink 0 = its halos, 1 = the letters
    int w = 0; for (int i = 0; i < n; i++) w += nx_text_w(g[i].f, g[i].s) + (i < n - 1 ? g[i].gap : 0);
    float x = C - w / 2.f;
    for (int i = 0; i < n; i++) {
        const int ic = g[i].f == &NX_F_ICON; const float y = base + (ic ? 1 : 0);
        if (ink) nx_text(r, g[i].f, g[i].s, x, y, NX_LEFT, g[i].col, 1); else nx_halo(r, g[i].f, ic ? &NX_H_ICON : g[i].f == &NX_F_CLOCK ? &NX_H_CLOCK : g[i].f == &NX_F_SMALL ? &NX_H_SMALL : &NX_H_TEXT, g[i].s, x, y, NX_LEFT);
        x += nx_text_w(g[i].f, g[i].s) + g[i].gap;
    }
}
static void alarm_words(char *b, size_t n, double at) { static const char *const WD[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"}; time_t s = (time_t)at; struct tm tm; localtime_r(&s, &tm); snprintf(b, n, "%s %d:%02d %s", WD[tm.tm_wday % 7], (tm.tm_hour + 11) % 12 + 1, tm.tm_min, tm.tm_hour >= 12 ? "PM" : "AM"); }
#define NP_STALE_S 150.0                                                  // the house says what is playing at least once a minute
// what plays right now, fitted to maxw; returns 0 = nothing, 1 = music, 2 = a show. More than fits on one line (a song and who by, a song and a
// show) takes turns, 6 s each, like the lines of the first World Map. A line only a little too long is set one size smaller first (*f)
static int playing(const orb_os_t *o, double now, char *b, int cap, int maxw, const nx_font_t **f) {
    const int np = o->np_t > 0 && now - o->np_t < NP_STALE_S; const char *so = np ? o->np_song : o->mu_on && o->mu_play && o->mu_t > 0 && now - o->mu_t < NP_STALE_S ? o->title : "", *by = np ? o->np_by : o->artist;
    const char *sh = np && o->np_show[0] ? o->np_show : o->mv_on && o->mv_play && o->mv_t > 0 && now - o->mv_t < NP_STALE_S ? o->mv_title : "";
    char both[104]; const char *t[3]; int k[3], n = 0; snprintf(both, sizeof both, "%s \xe2\x80\x94 %s", so, by);
    if (so[0]) { const int one = by[0] && nx_text_w(&NX_F_SMALL, both) <= maxw; k[n] = 1; t[n++] = one ? both : so; if (by[0] && !one) { k[n] = 1; t[n++] = by; } }
    if (sh[0]) { k[n] = 2; t[n++] = sh; }
    if (!n) return 0; const int i = (int)fmod(now / 6, n); *f = nx_text_w(&NX_F_TEXT, t[i]) <= maxw ? &NX_F_TEXT : &NX_F_SMALL; nx_fit(b, cap, *f, t[i], maxw); return k[i];
}
void os_overlay(nx_rec_t *r, const os_view_t *v, int mode) {
    if (mode != OV_TIME && mode != OV_DASH) return;
    const orb_os_t *o = v->os; const double now = v->now; const nx_font_t *T = &NX_F_TEXT, *I = &NX_F_ICON; const int dash = mode == OV_DASH, wx = fresh(o->wx_t, now), ho = fresh(o->ho_t, now), pr = fresh(o->pr_t, now);
    seg_t L[5][6]; int n[5], k = 0; char tw[48], tc[40], li[8], ac[4], cm[12], pb[48], pl[104], al[20];
    if (wx) {                                                             // icon, degrees, the sky in words
        const char *wi = WX[o->icon <= OS_WX_WIND ? o->icon : 0]; int m = 0; if (wi[0]) L[k][m++] = (seg_t){I, wi, CYAN, 8}; snprintf(tw, sizeof tw, "%d\xc2\xb0", o->temp); L[k][m++] = (seg_t){T, tw, WHITE, 10};
        if (o->cond[0]) { nx_fit(tc, sizeof tc, T, o->cond, OV_W - nx_text_w(T, tw) - 42); L[k][m++] = (seg_t){T, tc, WHITE, 0}; } n[k++] = m;
    }
    if (dash && ho) {                                                     // lights, AC, cameras
        int m = 0;
        if (o->lights >= 0) { if (o->lights) snprintf(li, sizeof li, "%d on", o->lights); else strcpy(li, "Off"); L[k][m++] = (seg_t){I, IC_BULB, o->lights ? AMBER : LINE_COL, 6}; L[k][m++] = (seg_t){T, li, LINE_COL, 14}; }
        if (o->ac >= 0) { strcpy(ac, o->ac ? "On" : "Off"); L[k][m++] = (seg_t){I, IC_SNOW, o->ac ? BLUE : LINE_COL, 6}; L[k][m++] = (seg_t){T, ac, LINE_COL, 14}; }
        if (o->cams >= 0) { if (o->cams_of >= o->cams && o->cams_of) snprintf(cm, sizeof cm, "%d/%d", o->cams, o->cams_of); else snprintf(cm, sizeof cm, "%d", o->cams); L[k][m++] = (seg_t){I, IC_VIDEO, o->cams < o->cams_of ? AMBER : GREEN, 7}; L[k][m++] = (seg_t){T, cm, LINE_COL, 0}; }
        if (m) n[k++] = m;
    }
    const int job = pr && (o->pr_st == PR_RUN || o->pr_st == PR_PAUSE), bad = pr && dash && (o->pr_st == PR_ERROR || (job && o->pr_fault[0]));      // the printer shows while it prints; what went wrong only on the dashboard
    if (job || bad) {
        if (bad) nx_fit(pb, sizeof pb, T, o->pr_fault[0] ? o->pr_fault : "Printer error", OV_W - 28); else if (o->pr_st == PR_PAUSE) snprintf(pb, sizeof pb, "Paused %d%%", o->pr_pct); else snprintf(pb, sizeof pb, o->pr_eta[0] ? "%d%% \xc2\xb7 %s" : "%d%%", o->pr_pct, o->pr_eta);
        L[k][0] = (seg_t){I, IC_CUBE, bad ? RED : o->pr_st == PR_PAUSE ? AMBER : CYAN, 8}; L[k][1] = (seg_t){T, pb, LINE_COL, 0}; n[k++] = 2;
    }
    const nx_font_t *mf = T; const int mk = playing(o, now, pl, sizeof pl, OV_W - 24, &mf); if (mk) { L[k][0] = (seg_t){I, mk == 1 ? IC_MUSIC : IC_PLAY, mk == 1 ? 0x5FE39A : CORAL, 8}; L[k][1] = (seg_t){mf, pl, LINE_COL, 0}; n[k++] = 2; }
    if (dash && o->alarm_at > now) { alarm_words(al, sizeof al, o->alarm_at); L[k][0] = (seg_t){I, IC_BELL, AMBER, 8}; L[k][1] = (seg_t){T, al, LINE_COL, 0}; n[k++] = 2; }
    // the block stands in the middle of the ball however many lines it has
    const float gap = dash ? 31 : 35, first = dash ? 40 : 45, top = dash ? 84 : 62, tall = top + (k ? first + gap * (k - 1) : 0), y0 = roundf(C - tall / 2 + (dash ? 6 : 1));
    const seg_t date = {T, v->date, LINE_COL, 0}, clock = {&NX_F_CLOCK, v->clock, WHITE, 0};
    for (int ink = 0; ink < 2; ink++) {                                   // every halo first, so none ever darkens a letter
        if (dash) floating(r, ink, &date, 1, y0);
        floating(r, ink, &clock, 1, y0 + top); for (int i = 0; i < k; i++) floating(r, ink, L[i], n[i], y0 + top + first + gap * i);
    }
}
static int page_voice(nx_rec_t *r, const os_view_t *v) {
    const orb_voice_t *z = v->voice; float l = cl(z->lvl, 0, 1); double t = z->fx_t; const char *s = "Ready"; uint32_t c = CYAN;
    nx_rim(r, C, C, 196, 22, 0, WHITE, .55f); nx_rim(r, C, C, 196, 32, 188, TEAL, .9f); nx_ring(r, C, C, 203.5f, 1.1f, 0, 360, CYAN, .6f);
    if (v->vs == ORB_V_HEARING) { s = "Listening"; float q = roundf(l * 10) / 10; nx_ring(r, C, C, 190, 1.5f + 5 * q, 0, 360, CYAN, .45f + .5f * q); }   /* half-pixel steps: the edge is most of the disc, redraw it only when it really changed */
    else if (v->vs == ORB_V_THINKING) {
        s = "Thinking"; float a = (float)fmod(t * 200, 360); for (int i = 3; i >= 0; i--) nx_ring(r, C, C, 190, 3.5f, a - i * 24, 26, CYAN, (4 - i) * .24f);
        nx_ring(r, C, C, 190, 3.5f, a + 180, 26, ICE, .5f);
    } else if (v->vs == ORB_V_SPEAKING) { s = "Speaking"; c = ICE; for (int i = 0; i < 2; i++) { float k = (float)fmod(floor(t * 15) / 15 * .8 + i * .5, 1.0); nx_ring(r, C, C, 172 + 24 * k, 2.f, 0, 360, CYAN, (1 - k) * (.3f + .7f * roundf(l * 4) / 4)); }   /* the slow edge rings 15 times a second, the star every frame */ }
    star(r, C, 222, 98, v->vs == ORB_V_THINKING ? .12f : .06f + l, v->vs == ORB_V_THINKING ? (float)fmod(t * 14, 360) : 0, t, 1);
    nx_text(r, &NX_BODY, s, C, 352, NX_CENTER, c, 1);
    return 16;
}

// ---------------- overlay ----------------
#define TOAST_S 1.15
static int feedback(nx_rec_t *r, const os_nav_t *n, float cy, double now) {
    int ms = 0; float k = (float)(now - n->ripple_t0) / .42f;
    if (k >= 0 && k < 1) {
        float e = ease(k), f = 1 - k; ms = 16;
        nx_ring(r, n->ripple_x, n->ripple_y, 24 + 150 * e, 1 + 5 * f, 0, 360, CYAN, .75f * f); nx_glow(r, n->ripple_x, n->ripple_y, 60, CYAN, .5f * f * f);
    }
    float t = (float)(now - n->toast_t0);
    if (t >= 0 && t < TOAST_S) {
        float a = cl(t / .08f, 0, 1) * cl((float)(TOAST_S - t) / .20f, 0, 1); ms = t < .1f || t > TOAST_S - .25f ? 16 : ms ? ms : 50;
        int iw = nx_text_w(&NX_ICON_L, n->toast_icon), tw = nx_text_w(&NX_HEAD, n->toast); float w = iw + 14 + tw + 48, x = C - w / 2;
        nx_pill(r, x - 1.5f, cy - 27.5f, w + 3, 55, 27.5f, CYAN, .8f * a); nx_pill(r, x, cy - 26, w, 52, 26, 0x081216, a);
        nx_text(r, &NX_ICON_L, n->toast_icon, x + 24, cy + 13, NX_LEFT, CYAN, a); nx_text(r, &NX_HEAD, n->toast, x + 24 + iw + 14, cy + 10, NX_LEFT, WHITE, a);
    }
    return ms;
}
int os_feedback_only(nx_rec_t *r, const os_nav_t *n, double now) { nx_begin(r); bezel(r, .5f); return feedback(r, n, C, now); }

int os_build(nx_rec_t *r, const os_view_t *v, os_anim_t *an, float dt) {
    const os_nav_t *n = v->nav; int voice = v->vs != ORB_V_IDLE, id = voice ? 100 : n->page + 1, ms;
    nx_begin(r);
    if (an->seen != id) { memset(an, 0, sizeof *an); an->seen = id; }     // a page's rings sweep in from zero
    if (voice) { ms = page_voice(r, v); feedback(r, n, 327, v->now); return ms; }
    if (n->page < OS_ART) bezel(r, 1);                    // the show fills the whole dome
    switch (n->page) {
    case OS_DOCK: ms = page_dock(r, v, an, dt); break;
    case OS_ART: ms = page_art(r, v, an, dt); break;
    case OS_MARQUEE: ms = page_marquee(r, v); break;
    case OS_AGENTS: ms = page_agents(r, v, an, dt); break;
    case OS_MUSIC: ms = page_music(r, v, an, dt); break;
    case OS_HOUSE: ms = page_house(r, v, an, dt); break;
    case OS_TIMERS: ms = page_timers(r, v, an, dt); break;
    case OS_MENU: ms = page_menu(r, v, an, dt); break;
    default: if (n->page >= OS_SPH0) { ms = page_sphere(r, v); if (ms >= 0) break; nx_begin(r); bezel(r, 1); } ms = page_hub(r, v, an, dt); break;
    }
    if (n->page < OS_MENU) dots(r, n->page);
    int f = feedback(r, n, 327, v->now); return f && f < ms ? f : ms;
}
