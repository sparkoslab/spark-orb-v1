// Orb OS on the orb: the pages' data and state, filled from the feed's {"t":"cfg","os":{...}} (format in
// server/PAYLOAD.md), and what taps, touch and the v2 knob do. Drawing: orbcore/orb_os.c, sending: display.c.
#include <string.h>
#include <stdio.h>
#include <math.h>
#include "esp_log.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "nvs.h"
#include "cJSON.h"
#include "orb_fw.h"

EXT_RAM_BSS_ATTR orb_os_t OS; EXT_RAM_BSS_ATTR os_nav_t NAV;
volatile bool VOICE_FAST = true, WORLD_FAST = true, TOUCH_ON = false; volatile uint8_t OVERLAY = OV_TIME;
#define MENU_S 12.0                                  // an untouched launcher closes itself

static int face_page(void) { return FACE == ORB_FACE_REEL ? OS_SPH0 + NAV.rl.face : FACE >= ORB_FACE_HUB ? FACE - ORB_FACE_HUB : OS_HUB; }       // the page to go back to when the launcher closes
void os_face_init(void) { os_init(&OS, &NAV); NAV.overlay = OVERLAY; NAV.reel = FACE == ORB_FACE_REEL; NAV.page = face_page(); NAV.knob = TOUCH_ON; }

static const struct { const char *n; int f; } FACES[] = {{"auto", ORB_FACE_AUTO}, {"sky", ORB_FACE_SKY}, {"globe", ORB_FACE_GLOBE}, {"world", ORB_FACE_WORLD}, {"hub", ORB_FACE_HUB},
    {"home", ORB_FACE_HUB}, {"agents", ORB_FACE_AGENTS}, {"music", ORB_FACE_MUSIC}, {"house", ORB_FACE_HOUSE}, {"timers", ORB_FACE_TIMERS},
    {"sphere", ORB_FACE_REEL}, {"reel", ORB_FACE_REEL}, {"controls", ORB_FACE_CONTROLS}, {"album", ORB_FACE_ALBUM}, {"movie", ORB_FACE_MOVIE}};
int orb_face_by_name(const char *n) {
    for (int i = 0; i < (int)(sizeof FACES / sizeof *FACES); i++) if (!strcmp(n, FACES[i].n)) {
        NAV.reel = 0; if (FACES[i].f == ORB_FACE_REEL) { NAV.reel = 1; memset(&NAV.rl, 0, sizeof NAV.rl); os_go(&NAV, OS_SPH0, orb_now()); }
        else if (FACES[i].f >= ORB_FACE_HUB) os_go(&NAV, FACES[i].f - ORB_FACE_HUB, orb_now()); else if (NAV.page == OS_MENU) NAV.page = OS_HUB;
        return FACES[i].f;
    }
    if (!strcmp(n, "saturn")) n = SPH_KEY[SPH_PLASMA];                                // the globe took its place; an app page still open may ask by the old name
    for (int i = 0; i < SPH_N; i++) if (!strcmp(n, SPH_KEY[i])) { NAV.reel = 0; os_go(&NAV, OS_SPH0 + i, orb_now()); return ORB_FACE_SPHERE0 + i; }
    return -1;
}

static void nvs_flag(const char *k, uint8_t v) { nvs_handle_t h; if (nvs_open("orb", NVS_READWRITE, &h) == ESP_OK) { nvs_set_u8(h, k, v); nvs_commit(h); nvs_close(h); } }
static double at(const cJSON *a, int i, double def) { const cJSON *v = cJSON_GetArrayItem(a, i); return cJSON_IsNumber(v) ? v->valuedouble : def; }
static int in(const cJSON *a, int i, int lo, int hi, int def) { double v = at(a, i, def); return v >= lo && v <= hi ? (int)v : def; }       // out of range = not known
static void str(char *d, size_t n, const cJSON *v) { const char *s = cJSON_GetStringValue(v); snprintf(d, n, "%s", s ? s : ""); }
static uint32_t mark(const char *a, const char *b) { uint32_t h = 2166136261u; for (; *a; a++) h = (h ^ (uint8_t)*a) * 16777619u; for (; *b; b++) h = (h ^ (uint8_t)*b) * 16777619u; return h | 1; }
// a picture's file name from the house: letters, digits, _ - and one dot, nothing that could name another place
static int pic_name(const char *s) { int d = 0, n = 0; for (; s && *s; s++, n++) { if (*s == '.') d++; else if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '_' || *s == '-')) return 0; } return n > 4 && n < 60 && d == 1; }
static void pic(int which, const cJSON *v, const uint16_t **px) {        // ask for it once, when the name changes; until it is here the face draws a placeholder
    EXT_RAM_BSS_ATTR static char have[2][64]; const char *s = cJSON_GetStringValue(v); if (!pic_name(s)) { have[which][0] = 0; *px = NULL; return; }
    if (strcmp(s, have[which])) { strcpy(have[which], s); *px = NULL; feed_fetch_pic(which, s); }
}
static const cJSON *arr(const cJSON *o, const char *k) { const cJSON *a = cJSON_GetObjectItem(o, k); return cJSON_IsArray(a) ? a : NULL; }

void os_face_cfg(const cJSON *o, double now) {
    const char *vf = cJSON_GetStringValue(cJSON_GetObjectItem(o, "vface"));          // "fast" = the new talking face, "orb" = the old voice orb
    if (vf && (!strcmp(vf, "fast") || !strcmp(vf, "orb")) && VOICE_FAST != !strcmp(vf, "fast")) { VOICE_FAST = !strcmp(vf, "fast"); nvs_flag("vfast", VOICE_FAST); }
    const cJSON *wf = cJSON_GetObjectItem(o, "world_fast"); if (cJSON_IsBool(wf)) WORLD_FAST = cJSON_IsTrue(wf);                              // until the next restart: old and new World side by side on one orb
    const cJSON *ov = cJSON_GetObjectItem(o, "overlay"); if (cJSON_IsNumber(ov) && ov->valuedouble == ov->valueint && ov->valueint >= OV_NONE && ov->valueint < OV_N && ov->valueint != OVERLAY) { NAV.overlay = OVERLAY = (uint8_t)ov->valueint; nvs_flag("overlay", OVERLAY); }      // {"overlay":0|1|2}
    const cJSON *tc = cJSON_GetObjectItem(o, "touch"); if (cJSON_IsBool(tc)) nvs_flag("touch", cJSON_IsTrue(tc));                              // from the next restart
    const cJSON *dk = cJSON_GetObjectItem(o, "dock"); if (cJSON_IsBool(dk)) NAV.undocked = !cJSON_IsTrue(dk);                                    // a watch in this shell sets it from its own dock sensor
    const cJSON *s = cJSON_GetObjectItem(o, "os"), *a, *e; if (!cJSON_IsObject(s)) return;
    if ((a = arr(s, "wx"))) { OS.wx_t = now; OS.temp = in(a, 0, -99, 150, 0); OS.hi = in(a, 1, -99, 150, OS.temp); OS.lo = in(a, 2, -99, 150, OS.temp); str(OS.cond, sizeof OS.cond, cJSON_GetArrayItem(a, 3)); OS.icon = (uint8_t)in(a, 4, 0, OS_WX_WIND, 0); }
    if ((a = arr(s, "ag"))) { OS.ag_t = now; for (int i = 0; i < 4; i++) { e = cJSON_GetArrayItem(a, i); str(OS.agent[i].name, sizeof OS.agent[i].name, cJSON_GetArrayItem(e, 0)); OS.agent[i].st = (uint8_t)in(e, 1, AG_OFF, AG_NEEDS, AG_OFF); } }
    if ((a = arr(s, "use"))) { OS.week = in(a, 0, 0, 100, -1); OS.sess = in(a, 1, 0, 100, -1); str(OS.reset, sizeof OS.reset, cJSON_GetArrayItem(a, 2)); OS.jobs = in(a, 3, 0, 999, 0); OS.alerts = in(a, 4, 0, 999, 0); }
    if ((a = arr(s, "mu"))) {
        OS.mu_t = OS.pos_t = now; OS.mu_on = at(a, 0, 0) != 0; OS.mu_play = at(a, 1, 0) != 0; str(OS.title, sizeof OS.title, cJSON_GetArrayItem(a, 2)); str(OS.artist, sizeof OS.artist, cJSON_GetArrayItem(a, 3));
        OS.pos = in(a, 4, 0, 86400, 0); OS.dur = in(a, 5, 0, 86400, 0); if (!NAV.drag) OS.vol = in(a, 6, 0, 100, -1); OS.room = in(a, 7, 0, OS_ROOMS - 1, OS.room); if (!OS.mu_on) OS.art = NULL;
        OS.song = mark(OS.title, OS.artist);
    }
    if ((a = arr(s, "art"))) { pic(0, cJSON_GetArrayItem(a, 0), &OS.al_px); OS.al_col = (uint32_t)in(a, 1, 0, 0xFFFFFF, 0); str(OS.al_year, sizeof OS.al_year, cJSON_GetArrayItem(a, 2)); }
    if ((a = arr(s, "mv"))) {
        OS.mv_t = OS.mv_pos_t = now; OS.mv_on = at(a, 0, 0) != 0; OS.mv_play = at(a, 1, 0) != 0; str(OS.mv_title, sizeof OS.mv_title, cJSON_GetArrayItem(a, 2)); str(OS.mv_sub, sizeof OS.mv_sub, cJSON_GetArrayItem(a, 3));
        OS.mv_pos = in(a, 4, 0, 86400, 0); OS.mv_dur = in(a, 5, 0, 86400, 0); if (OS.mv_on) { pic(1, cJSON_GetArrayItem(a, 6), &OS.mv_px); OS.mv_col = (uint32_t)in(a, 7, 0, 0xFFFFFF, 0); } OS.film = mark(OS.mv_title, "");
    }
    if ((a = arr(s, "np"))) { OS.np_t = now; str(OS.np_song, sizeof OS.np_song, cJSON_GetArrayItem(a, 0)); str(OS.np_by, sizeof OS.np_by, cJSON_GetArrayItem(a, 1)); str(OS.np_show, sizeof OS.np_show, cJSON_GetArrayItem(a, 2)); }
    if ((a = arr(s, "pr"))) { OS.pr_t = now; OS.pr_st = (uint8_t)in(a, 0, PR_NONE, PR_DONE, PR_NONE); OS.pr_pct = in(a, 1, 0, 100, 0); OS.pr_layer = in(a, 2, 0, 99999, 0); OS.pr_layers = in(a, 3, 0, 99999, 0); str(OS.pr_eta, sizeof OS.pr_eta, cJSON_GetArrayItem(a, 4)); str(OS.pr_fault, sizeof OS.pr_fault, cJSON_GetArrayItem(a, 5)); }
    if ((a = arr(s, "sp"))) { OS.sp_t = now; for (int i = 0; i < 2; i++) { e = cJSON_GetArrayItem(a, i); os_node_t *k = &OS.node[i]; str(k->model, sizeof k->model, cJSON_GetArrayItem(e, 0)); k->up = (int8_t)in(e, 1, 0, 1, -1); k->gpu = (int16_t)in(e, 2, 0, 100, -1); k->mem = (int16_t)in(e, 3, 0, 100, -1); k->temp_f = (int16_t)in(e, 4, 0, 300, -1); } }
    if ((a = arr(s, "ho"))) { OS.ho_t = now; OS.lights = (int8_t)in(a, 0, 0, 99, -1); OS.ac = (int8_t)in(a, 1, 0, 99, -1); OS.cams = (int8_t)in(a, 2, 0, 99, -1); OS.doors = (int8_t)in(a, 3, 0, 99, -1); OS.cams_of = (int8_t)in(a, 4, 0, 99, 0); str(OS.cam_note, sizeof OS.cam_note, cJSON_GetArrayItem(a, 5)); }
    if ((a = arr(s, "rv"))) { OS.rv_t = now; OS.rv_mtd = in(a, 0, -999999, 9999999, 0); OS.rv_pct = in(a, 1, 0, 100, -1); }
    if ((a = arr(s, "tm"))) {
        OS.tm_t = now; OS.ntimers = 0;
        cJSON_ArrayForEach(e, a) { if (OS.ntimers >= OS_TIMERS_MAX) break; os_timer_t *k = &OS.timer[OS.ntimers]; str(k->label, sizeof k->label, cJSON_GetArrayItem(e, 0)); k->end = at(e, 1, 0); k->total = in(e, 2, 1, 604800, 1); if (k->end > now - 600 && k->end < now + 604800) OS.ntimers++; }
    }
    if (cJSON_IsNumber(e = cJSON_GetObjectItem(s, "al"))) OS.alarm_at = e->valuedouble > now && e->valuedouble < now + 604800 ? e->valuedouble : 0;                    // 0 = none
    os_reel_tick(&OS, &NAV, VOICE.st != ORB_V_IDLE, now);                                                        // a song or movie takes the stage at once
}

// what an input asked for. The faces and the night light are the orb's own; the rest goes to the house as an "act" event
static void apply(os_out_t r, char *ev, size_t cap) {
    ev[0] = 0;
    switch (r.a) {
    case ACT_NONE: case ACT_MENU: return;
    case ACT_FACE: orb_set_face(r.v <= LN_TIMERS ? ORB_FACE_HUB + r.v : r.v == LN_SPHERE ? ORB_FACE_REEL : r.v == LN_SKY ? ORB_FACE_SKY : ORB_FACE_WORLD); if (r.v > LN_TIMERS && r.v != LN_SPHERE) NAV.page = OS_HUB; return;
    case ACT_NIGHT: NIGHT = r.v != 0; if (NAV.page == OS_MENU) NAV.page = face_page(); break;
    default: break;
    }
    snprintf(ev, cap, "\"t\":\"act\",\"a\":\"%s\",\"v\":%d", OS_ACT_NAME[r.a], r.v);
}

int os_face_gesture(int g, bool busy, double now) {
    if (busy || PRIVACY || NIGHT) return 0;
    os_out_t r; char ev[96]; int menu = NAV.page == OS_MENU; NAV.night = NIGHT;
    if (g == 4 && !menu) r = os_menu(&NAV, now);
    else if (g == 1 && menu) r = os_open(&NAV, NAV.sel, now);
    else if (g == 1 && FACE >= ORB_FACE_CONTROLS && NAV.page != OS_DOCK) r = os_tap(&NAV, now);      // the show: one tap = home controls; one more there = dim, as everywhere
    else if (g == 2) r = menu || FACE >= ORB_FACE_HUB ? os_double_tap(&OS, &NAV, now) : os_open(&NAV, LN_HUB, now);
    else return 0;
    apply(r, ev, sizeof ev); if (ev[0]) feed_send_event(ev);
    return 1;
}

void os_face_tap_toast(int n, bool woke, bool alarm, double now) {
    NAV.ripple_x = NAV.ripple_y = 233; NAV.ripple_t0 = now; NAV.night = NIGHT;
    if (woke) os_toast(&NAV, IC_SUN, "Awake", now);
    else if (n == 4) { os_toast(&NAV, IC_MOON, "Dimmed", now); if (NAV.page == OS_MENU) NAV.page = face_page(); }
    else if (n == 3) os_toast(&NAV, IC_MOON, NIGHT ? "Night light on" : "Night light off", now);
    else if (n == 2) os_toast(&NAV, alarm ? IC_BELL : IC_MIC, alarm ? "Snoozed 9 min" : "Stopped", now);
}

void os_face_tick(double now) {
    os_reel_tick(&OS, &NAV, VOICE.st != ORB_V_IDLE, now);
    if (NAV.page == OS_MENU && !NAV.press && now - NAV.page_t0 > MENU_S) NAV.page = face_page();
}

void os_face_touch(int down, float x, float y) {
    static int64_t sent; static os_out_t held; char ev[96]; double now = orb_now(); os_out_t r;
    if (PRIVACY) return;
    xSemaphoreTake(UI_LOCK, portMAX_DELAY);
    if (SLEEP) { if (down) { orb_set_sleep(false); os_face_tap_toast(0, true, false, now); NAV.press = 0; } xSemaphoreGive(UI_LOCK); if (down) display_poke(); return; }
    NAV.night = NIGHT;
    if (FACE < ORB_FACE_HUB && NAV.page != OS_MENU) {                                // World, sky and globe have nothing to touch: a tap opens the launcher
        static int was; if (!down && was) os_menu(&NAV, now); was = down; xSemaphoreGive(UI_LOCK); display_poke(); return;
    }
    r = os_touch(&OS, &NAV, down, x, y, now); apply(r, ev, sizeof ev);
    // a dragged ring reports at most 5 times a second, and always its last value
    int64_t t = esp_timer_get_time(); if (r.a == ACT_VOLUME) { if (t - sent < 200000) { held = r; ev[0] = 0; } else { sent = t; held.a = ACT_NONE; } }
    if (!down && held.a) { apply(held, ev, sizeof ev); held.a = ACT_NONE; }
    if (r.a == ACT_BRIGHT) ev[0] = 0;                                                // the orb's own panel
    xSemaphoreGive(UI_LOCK);
    if (ev[0]) feed_send_event(ev);
    display_poke();
}
void os_face_knob(int steps) { char ev[96]; xSemaphoreTake(UI_LOCK, portMAX_DELAY); apply(os_knob(&OS, &NAV, steps, orb_now()), ev, sizeof ev); xSemaphoreGive(UI_LOCK); if (ev[0]) feed_send_event(ev); display_poke(); }
void os_face_knob_press(void) { char ev[96]; xSemaphoreTake(UI_LOCK, portMAX_DELAY); apply(os_knob_press(&OS, &NAV, orb_now()), ev, sizeof ev); xSemaphoreGive(UI_LOCK); if (ev[0]) feed_send_event(ev); display_poke(); }
