// Display pipeline: both cores render the orb in 16-row internal bands, then both compose the matching 32 panel rows
// into a DMA buffer, which goes to the panel (only the visible disc's chord) while the next band renders.
// Voice mode targets 60 fps paced by the panel's TE line; static faces drop to 30 fps (animating) or 5 fps.
#include <string.h>
#include <math.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "orb_fw.h"
#include "freertos/idf_additions.h"
#include "orb_render.h"
#include "orb_sky.h"
#include "nx_world.h"
#include "esp_attr.h"
#include <time.h>

static const char *TAG = "display";
#define HB 8                          // internal rows per band -> 16 panel rows
#define PB (2 * HB + 2)
volatile double ALARM_AT; volatile int ALARM_RAMP_S = 1200;
volatile float DISP_FPS; volatile uint32_t DISP_FRAMES;       // frames since boot: a frozen screen keeps its last fps, this stops counting
volatile orb_perf_t PERF; volatile uint8_t DISP_DBV;
volatile int SW_MS, SW_MAX;                                    // from asking for a face to its first full picture on the glass; the last one and the longest since the last report
volatile float SKY_PH_MS[3]; volatile int SKY_PH_N[3];
volatile float RTB_CPX, RTB_LOAD; volatile int RTB_STK_INT;   // probe: in-task cycles per converted px / per internal load, stack internal?
#include "esp_cpu.h"
__attribute__((unused)) static void rt_bench(void) {   // runs on core 1 inside the display task, between frames, every 10 s
    uint16_t Lq[466 * 3]; uint16_t o[466]; volatile uint32_t sink; (void)sink;
    for (int i = 0; i < 466 * 3; i++) Lq[i] = (uint16_t)(i * 37);
    uint32_t c0 = esp_cpu_get_cycle_count();
    for (int rep = 0; rep < 8; rep++) for (int x = 0; x < 466; x++) {
        const uint16_t *q = Lq + x * 3; uint32_t r = (q[0] * 4096u) >> 12, g = (q[1] * 4096u) >> 12, bl = (q[2] * 4096u) >> 12;
        uint32_t R = (r * 31 + 2048) >> 12, G = (g * 63 + 2048) >> 12, B = (bl * 31 + 2048) >> 12; R = R > 31 ? 31 : R; G = G > 63 ? 63 : G; B = B > 31 ? 31 : B;
        uint16_t v = (uint16_t)((R << 11) | (G << 5) | B); o[x] = (uint16_t)((v >> 8) | (v << 8)); }
    uint32_t c1 = esp_cpu_get_cycle_count(); RTB_CPX = (c1 - c0) / (8.f * 466);
    uint32_t s = 0; c0 = esp_cpu_get_cycle_count(); for (int rep = 0; rep < 8; rep++) for (int i = 0; i < 466 * 3; i++) s += Lq[i]; c1 = esp_cpu_get_cycle_count();
    RTB_LOAD = (c1 - c0) / (8.f * 466 * 3); sink = s + o[5]; RTB_STK_INT = esp_ptr_internal(Lq);
}   // sky frame period by phase (full / zoom / hold), summed between perf reports
static int64_t A_PREP, A_REND1, A_COMP1, A_WAIT0, A_SEND, A_DELAY, A_W0BUSY;

typedef struct { int kind; int a, b; } job_t;  // kind 1 = render internal rows [a,b), 2 = compose panel rows [a,b), 3 = rows [a,b) of an Orb OS window, 4 = of a World window
static QueueHandle_t q0; static SemaphoreHandle_t done0; static TaskHandle_t worker_h;
static uint8_t *img; static void *scr[2]; static uint16_t *dma[2];
static orb_ui_t snap;                 // the UI as of this frame (both cores read it, nobody writes it mid-frame)
static double snap_now; static int cur_dma;
static int wi;

// compose rows [y0,y1) into dma buffer row offset (y - ybase)
static void compose_into(int y0, int y1, int ybase) {
    orb_ui_compose_rgb565be(&snap, snap.mode == ORB_MODE_VOICE ? img : NULL, wi, y0, y1, dma[cur_dma] + (size_t)(y0 - ybase) * ORB_PANEL, snap_now);
}

static volatile int job_ybase;
// ---- a face is recorded as shapes, only the tiles that changed are drawn, already turned and in the panel's
// byte order, and sent as small windows. Same two DMA buffers: one is drawn while the other is on the bus.
EXT_RAM_BSS_ATTR static nx_rec_t REC; EXT_RAM_BSS_ATTR static uint32_t TILES[NX_ROWS * NX_COLS]; EXT_RAM_BSS_ATTR static nx_area_t AREAS[NX_AREAS];
EXT_RAM_BSS_ATTR static orb_os_t os_snap; EXT_RAM_BSS_ATTR static os_nav_t nav_snap; EXT_RAM_BSS_ATTR static os_anim_t AN;
static orb_vstate_t os_vs; static int os_draw; static bool tiles_ok, world_ok;      // os_draw: 1 = a page or the talking face, 2 = only the toast
static bool rim_lit;                                           // a space face was on: it lit the ring outside 207 px, which only the shape pages wipe by themselves
static const nx_area_t *job_area; static TaskHandle_t disp_h;
static void win_rows(int kind, int a, int b) {
    if (kind == 3) nx_draw(&REC, job_area, a, b, dma[cur_dma], ORB_ROT180); else nx_world_draw(nav_snap.overlay == OV_NONE ? NULL : &REC, job_area, a, b, dma[cur_dma], ORB_ROT180);
}
static void win_send(int kind, const nx_area_t *A) {
    int w = A->x1 - A->x0, h = A->y1 - A->y0; job_area = A;
    if (kind == 3 && w * h < 1200) { int64_t a = esp_timer_get_time(); win_rows(kind, A->y0, A->y1); A_COMP1 += esp_timer_get_time() - a; }   // small: handing half to the other core costs more than it saves
    else {
        int mid = A->y0 + h / 2; job_t j = {kind, A->y0, mid}; xQueueSend(q0, &j, portMAX_DELAY);
        int64_t a = esp_timer_get_time(); win_rows(kind, mid, A->y1); int64_t b = esp_timer_get_time(); xSemaphoreTake(done0, portMAX_DELAY);
        A_COMP1 += b - a; A_WAIT0 += esp_timer_get_time() - b;
    }
    int64_t s = esp_timer_get_time();
    co5300_window_send_turned(A->x0, A->y0, A->x1 - 1, A->y1 - 1, dma[cur_dma], (size_t)w * h * 2); cur_dma ^= 1;
    A_SEND += esp_timer_get_time() - s;
}
static os_view_t view(double now) {                                                 // what the pages and the floating text read
    static const char *const WD[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"}, *const MN[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    static char date[16]; time_t s = (time_t)now; struct tm tm; localtime_r(&s, &tm); char mu[4]; strcpy(mu, MN[tm.tm_mon % 12]); for (char *c = mu; *c; c++) if (*c >= 'a') *c -= 32;
    snprintf(date, sizeof date, "%s, %s %d", WD[tm.tm_wday % 7], mu, tm.tm_mday);
    if (os_snap.alarm_at <= now && ALARM_AT > now) os_snap.alarm_at = ALARM_AT;
    return (os_view_t){&os_snap, &nav_snap, &VOICE, os_vs, snap.clock, tm.tm_hour >= 12, date, MN[tm.tm_mon % 12], snap.quiet, now};
}
static int os_frame(double now, float dt) {                                          // returns ms until the next frame is worth drawing
    int64_t pa = esp_timer_get_time(); int ms;
    if (os_draw == 2) ms = os_feedback_only(&REC, &nav_snap, now);
    else { os_view_t v = view(now); ms = os_build(&REC, &v, &AN, dt); }
    if (!tiles_ok) { for (int i = 0; i < NX_ROWS * NX_COLS; i++) TILES[i] = ~REC.tile[i]; tiles_ok = true; }   // something else was on the panel: every tile
    int n = nx_changed(&REC, TILES, AREAS, NX_AREAS); memcpy(TILES, REC.tile, sizeof TILES);
    A_PREP += esp_timer_get_time() - pa;
    for (int i = 0; i < n; i++) { win_send(3, &AREAS[i]); if (os_draw == 1 && os_vs == ORB_V_IDLE && NAV.page != nav_snap.page) { tiles_ok = false; return 1; } }      // another face was asked for: straight to that one
    return ms ? ms : 50;
}
// before a face that never paints past 207 px: black over what a space face left there. Runs in the display task, like every use of the bus
static void rim_clear(void) {
    enum { H = 16 }; const float R = ORB_VIS_R + 1; rim_lit = false;
    for (int y = 0; y < ORB_PANEL; y += H) {
        int h = ORB_PANEL - y < H ? ORB_PANEL - y : H; float a = fabsf(y - 233.f), b = fabsf(y + h - 233.f), d = a > b ? a : b;       // the row nearest the top or bottom has the shortest chord
        int c = d < R ? (int)sqrtf(R * R - d * d) & ~1 : 0, w = c ? 232 - c : ORB_PANEL; memset(dma[cur_dma], 0, (size_t)w * h * 2);
        co5300_window_send_turned(0, y, w - 1, y + h - 1, dma[cur_dma], (size_t)w * h * 2); if (c) co5300_window_send_turned(ORB_PANEL - w, y, ORB_PANEL - 1, y + h - 1, dma[cur_dma], (size_t)w * h * 2); cur_dma ^= 1;
    }
}
static void world_frame(double now) {
    int64_t pa = esp_timer_get_time(); nx_world_prepare(&snap, now, nav_snap.overlay == OV_NONE ? 0 : 2); nx_begin(&REC); os_view_t v = view(now); os_overlay(&REC, &v, nav_snap.overlay); int n = nx_world_bands(AREAS); A_PREP += esp_timer_get_time() - pa;
    for (int i = 0; i < n; i++) win_send(4, &AREAS[i]);
}
void display_poke(void) { if (disp_h) xTaskNotifyGive(disp_h); }

static void worker(void *arg) {
    job_t j;
    for (;;) {
        if (xQueueReceive(q0, &j, portMAX_DELAY) != pdTRUE) continue;
        int64_t a = esp_timer_get_time();
        if (j.kind == 1) orb_render_rows(j.a, j.b, img, scr[0], NULL);
        else if (j.kind == 2) compose_into(j.a, j.b, job_ybase);
        else win_rows(j.kind, j.a, j.b);
        A_W0BUSY += esp_timer_get_time() - a;
        xSemaphoreGive(done0);
    }
}

// send panel rows [y0,y1) from the current dma buffer: pack each row to the disc chord, even-aligned
static void send_rows(int y0, int y1) {
    if (y1 <= y0) return;
    float vr = snap.vis_r + 1, hw = 0;
    for (int y = y0; y < y1; y++) { float dy = fabsf(y + .5f - 233.f); if (dy < vr) { float c = sqrtf(vr * vr - dy * dy); if (c > hw) hw = c; } }
    if (hw <= 0) return;
    int x0 = ((int)floorf(233.f - hw)) & ~1, x1 = ((int)ceilf(233.f + hw)) | 1;
    if (x0 < 0) x0 = 0; if (x1 > ORB_PANEL - 1) x1 = ORB_PANEL - 1;
    int w = x1 - x0 + 1; uint16_t *b = dma[cur_dma];
    // root cause #2: the per-row memmove ran ~15 ms a frame (measured); x0 even, w even, stride 466 -> every row is
    // 4-byte aligned, so pack with 32-bit words (front to back is safe: the destination never passes the source)
    for (int y = y0; y < y1; y++) {
        uint32_t *d = (uint32_t *)(b + (size_t)(y - y0) * w); const uint32_t *s = (const uint32_t *)(b + (size_t)(y - y0) * ORB_PANEL + x0);
        if (d != s) for (int i = 0; i < w / 2; i++) d[i] = s[i];
    }
    co5300_window_send(x0, y0, x1, y1 - 1, b, (size_t)w * (y1 - y0) * 2);
    cur_dma ^= 1;
}

// root cause #1: this used to co5300_wait() first, i.e. wait for the band that was just queued (the OTHER buffer) to
// finish on the bus before composing the next one, so compose and the panel transfer never overlapped. Only one transfer is
// ever in flight (co5300_window_send waits for it before queuing the next), and it is always from the other buffer, so the
// buffer we fill here is free: compose now runs while the previous band is still being sent.
static void compose_send(int y0, int y1) {           // both cores compose, then DMA
    // core 0 also carries Wi-Fi, lwIP and the 1 kHz taps task (8.6% of a core, measured), so it gets 7 of 16 rows:
    // with a 50/50 split core 1 sat waiting for it ~5 ms a frame (perf wait0)
    int mid = y0 + ((y1 - y0) * 7) / 16; job_t j = {2, y0, mid}; job_ybase = y0;
    xQueueSend(q0, &j, portMAX_DELAY);
    int64_t a = esp_timer_get_time();
    compose_into(mid, y1, y0);
    int64_t b = esp_timer_get_time();
    xSemaphoreTake(done0, portMAX_DELAY);
    int64_t c = esp_timer_get_time();
    send_rows(y0, y1);
    A_COMP1 += b - a; A_WAIT0 += c - b; A_SEND += esp_timer_get_time() - c;
}

static bool danger_alert(double now) { return (UI.alert == ORB_ALERT_FIRE || UI.alert == ORB_ALERT_INTRUDER) && now - UI.alert_t0 >= 0; }

static void pick_mode(double now) {
    xSemaphoreTake(UI_LOCK, portMAX_DELAY);
    orb_vstate_t vs = VOICE.st;
    if (vs == ORB_V_ON && now - VOICE_T > 8.0) vs = ORB_V_IDLE;   // a finished turn settles back to the faces
    if (!FEED_OK) vs = ORB_V_IDLE;                                 // no feed = no live voice state to show
    // boot logo until the feed answers; PRIVACY starts true at boot for the mics, so it may only darken the screen once
    // the feed is up (checking it first kept the panel black forever with no feed)
    // a lost feed (20 s, feed.c) keeps the last faces, dimmed below; it no longer goes dark
    if (!FEED_OK && !UI.have_glance) UI.mode = ORB_MODE_BOOT;
    else if (PRIVACY) UI.mode = ORB_MODE_DARK;
    else if (vs != ORB_V_IDLE && RENDER_READY) UI.mode = ORB_MODE_VOICE;
    else if (ALARM_AT > 0 && now >= ALARM_AT - ALARM_RAMP_S && now < ALARM_AT + 600) {
        UI.mode = ORB_MODE_SUNRISE; UI.sunrise = (float)((now - (ALARM_AT - ALARM_RAMP_S)) / ALARM_RAMP_S); if (UI.sunrise > 1) UI.sunrise = 1;
    } else if (SLEEP && !danger_alert(now)) UI.mode = ORB_MODE_SLEEP;     // fire/intruder still break through
    else if (NIGHT) UI.mode = ORB_MODE_NIGHT;
    else if (FACE == ORB_FACE_SKY) UI.mode = ORB_MODE_SKY;
    else if (FACE == ORB_FACE_GLOBE) UI.mode = ORB_MODE_GLOBE;
    else if (FACE == ORB_FACE_WORLD) UI.mode = ORB_MODE_WORLD;
    else UI.mode = ORB_MODE_IDLE;
    UI.beat = BEAT;
    // UI.mode keeps its meaning (taps, brightness, alerts); os_draw says who paints. An alert is always painted by orb_ui.
    bool al = UI.alert != ORB_ALERT_NONE && now - UI.alert_t0 >= 0, toast = now - NAV.toast_t0 >= 0 && now - NAV.toast_t0 < 1.15; orb_mode_t m = UI.mode;
    os_draw = al ? 0 : m == ORB_MODE_VOICE ? VOICE_FAST : m == ORB_MODE_DARK || m == ORB_MODE_BOOT ? 0 : toast && m != ORB_MODE_IDLE && NAV.page != OS_MENU ? 2
            : (m == ORB_MODE_IDLE && FACE >= ORB_FACE_HUB) || (NAV.page == OS_MENU && (m == ORB_MODE_IDLE || m == ORB_MODE_SKY || m == ORB_MODE_GLOBE || m == ORB_MODE_WORLD)) ? 1 : toast && m == ORB_MODE_IDLE ? 2 : 0;
    os_vs = m == ORB_MODE_VOICE ? vs : ORB_V_IDLE;
    if (os_draw || m == ORB_MODE_WORLD) { nav_snap = NAV; nav_snap.night = NIGHT; if (m == ORB_MODE_WORLD || (os_draw == 1 && os_vs == ORB_V_IDLE)) os_snap = OS; }
    snap = UI;
    xSemaphoreGive(UI_LOCK);
}

static uint8_t brightness_for(const orb_ui_t *u) {
    switch (u->mode) {
    case ORB_MODE_DARK: return 0;
    case ORB_MODE_NIGHT: return (uint8_t)(60 + 195 * u->night_level);
    case ORB_MODE_SUNRISE: { float k = u->sunrise; return (uint8_t)(8 + 247 * k * k); }
    case ORB_MODE_IDLE: case ORB_MODE_SKY: case ORB_MODE_GLOBE: case ORB_MODE_WORLD: return u->quiet ? 40 : 190;
    case ORB_MODE_SLEEP: return ORB_DBV_FLOOR;
    default: return u->quiet ? 150 : 255;
    }
}

static void display_task(void *arg) {
    int64_t last = esp_timer_get_time(), stat_t = last; int frames = 0; uint8_t bright = 255, prev_bright = 0; bool panel_on = true;
    for (;;) {
        double now = orb_now();
        int64_t t = esp_timer_get_time(); float dt = (t - last) * 1e-6f; last = t; if (dt > .1f) dt = .1f;
        VOICE.mic_rms = MIC_RMS; VOICE.out_rms = OUT_RMS;
        orb_voice_step(&VOICE, dt);
        pick_mode(now);
        snap_now = now;
        bright = brightness_for(&snap);
        if (!FEED_OK && snap.mode != ORB_MODE_BOOT && bright > 40) bright = 40;   // feed lost = dim (the quiet-idle level), not dark
        // sleep dim: everything (voice orb, boot logo, plain alerts) at the panel's lowest lit level; only the sunrise
        // alarm and a fire/intruder pulse may light the room
        if (SLEEP && snap.mode != ORB_MODE_SUNRISE && snap.mode != ORB_MODE_DARK && !danger_alert(now)) bright = ORB_DBV_FLOOR;
        if (os_draw == 2 && bright < 40) bright = 40;                              // a tap's answer must be readable while dimmed (one second)
        else if (!snap.quiet && !SLEEP && FEED_OK && (snap.mode == ORB_MODE_IDLE || snap.mode == ORB_MODE_SKY || snap.mode == ORB_MODE_GLOBE || snap.mode == ORB_MODE_WORLD)) bright = (uint8_t)(190 * NAV.bright / .75f > 255 ? 255 : 190 * NAV.bright / .75f);   // the slider; untouched = 190 as before
        if (snap.mode == ORB_MODE_DARK) {
            tiles_ok = false;
            if (panel_on) { co5300_brightness(0); co5300_power(false); panel_on = false; prev_bright = 0; }
            vTaskDelay(pdMS_TO_TICKS(50)); continue;
        }
        if (!panel_on) { co5300_power(true); panel_on = true; }
        static int64_t prev_start; static int prev_sky_ph = -1;
        if (prev_sky_ph >= 0 && prev_start) { SKY_PH_MS[prev_sky_ph] += (t - prev_start) / 1000.f; SKY_PH_N[prev_sky_ph]++; }
        prev_start = t; prev_sky_ph = -1;
        int voice = snap.mode == ORB_MODE_VOICE;
        int X0 = 233 - wi, os_ms = 0;
        if (rim_lit && os_draw != 1) rim_clear();
        if (os_draw) {
            static int pg = -1; os_ms = os_frame(now, dt); int p = os_draw == 1 ? nav_snap.page : -1;
            if (os_draw == 1) rim_lit = os_vs == ORB_V_IDLE && p >= OS_SPH0;
            if (p != pg && tiles_ok) { if (p >= 0 && now - nav_snap.page_t0 < 5) { SW_MS = (int)((orb_now() - nav_snap.page_t0) * 1000); if (SW_MS > SW_MAX) SW_MAX = SW_MS; } pg = p; }
        }
        else if (snap.mode == ORB_MODE_WORLD && WORLD_FAST && world_ok && !(snap.alert != ORB_ALERT_NONE && now - snap.alert_t0 >= 0)) { tiles_ok = false; world_frame(now); }
        else if (voice) {
            tiles_ok = false;
            int64_t pa = esp_timer_get_time();
            orb_render_prepare(VOICE.fx_t, VOICE.e, VOICE.pulse);
            co5300_wait_te(20);
            A_PREP += esp_timer_get_time() - pa;
            int composed = X0;                                         // panel rows done so far
            for (int r = 0; r < wi; r += HB) {
                int r1 = r + HB < wi ? r + HB : wi, mid = (r + r1) / 2;
                job_t j = {1, r, mid}; xQueueSend(q0, &j, portMAX_DELAY);
                int64_t ra = esp_timer_get_time();
                orb_render_rows(mid, r1, img, scr[1], NULL);
                int64_t rb = esp_timer_get_time();
                xSemaphoreTake(done0, portMAX_DELAY);
                A_REND1 += rb - ra; A_WAIT0 += esp_timer_get_time() - rb;
                int ylim = r1 >= wi ? X0 + 2 * wi : X0 + 2 * r1 - 2;   // a panel row needs the internal row below it
                while (composed < ylim) { int y1 = composed + 2 * HB < ylim ? composed + 2 * HB : ylim; compose_send(composed, y1); composed = y1; }
            }
        } else {
            tiles_ok = false;
            int64_t pa = esp_timer_get_time();
            orb_ui_prepare(&snap, now);                                // sky/globe: this frame's star/dot lists (both cores read them)
            A_PREP += esp_timer_get_time() - pa;
            if (snap.mode == ORB_MODE_SKY) prev_sky_ph = orb_sky_phase();
            for (int y = 233 - ORB_VIS_R - 1; y < 233 + ORB_VIS_R + 1; y += 2 * HB) compose_send(y, y + 2 * HB < 233 + ORB_VIS_R + 1 ? y + 2 * HB : 233 + ORB_VIS_R + 1);
        }
        if (bright != prev_bright) { co5300_brightness(bright); prev_bright = bright; }
        DISP_DBV = prev_bright;
        frames++; DISP_FRAMES++;
        if (t - stat_t > 10000000) {
            DISP_FPS = frames * 1e6f / (t - stat_t);
            { float n = frames ? frames : 1; orb_perf_t p = {frames, os_draw == 1 || os_draw == 2 ? 20 + nav_snap.page : snap.mode, (t - stat_t) * 1e-6f, A_PREP / n, A_REND1 / n, A_COMP1 / n, A_WAIT0 / n, A_SEND / n,
                A_DELAY / n, A_W0BUSY / n, CO_T_ROT / n, CO_T_CMD / n, CO_T_DMAWAIT / n};
              memcpy((void *)&PERF, &p, sizeof p); A_PREP = A_REND1 = A_COMP1 = A_WAIT0 = A_SEND = A_DELAY = A_W0BUSY = 0; CO_T_ROT = CO_T_CMD = CO_T_DMAWAIT = 0; }
            ESP_LOGI(TAG, "%.1f fps, mode %d, free internal %u, psram %u, stack left disp %u w0 %u", frames * 1e6 / (t - stat_t), snap.mode,
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                     (unsigned)uxTaskGetStackHighWaterMark(NULL), (unsigned)uxTaskGetStackHighWaterMark(worker_h));
            frames = 0; stat_t = t;
        }
        if (os_draw) {
            // paced from the frame start; a still page sleeps up to half a second, and a tap or new data wakes it at once
            int ms = (OTA_BUSY ? 200 : os_ms) - (int)((esp_timer_get_time() - t) / 1000);
            int64_t da = esp_timer_get_time(); ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ms > 1 ? ms : 1)); A_DELAY += esp_timer_get_time() - da;
        } else if (!voice) {
            // root cause #5: a fixed 33 ms sleep AFTER every frame (frame time + 33 ms); now paced from the frame start
            int ms = (orb_ui_animating(&snap, now) ? 33 : 200) - (int)((esp_timer_get_time() - t) / 1000);
            // sky/globe pace to 30 fps from the frame start (their frame itself takes ~20 ms); an OTA download gets the CPU
            if (snap.mode == ORB_MODE_SKY || snap.mode == ORB_MODE_GLOBE || snap.mode == ORB_MODE_WORLD) {
                // the still full-sky view only drifts 0.25 deg a minute: one frame a second (it is the heaviest frame, ~15 M instructions)
                int period = snap.mode == ORB_MODE_SKY && !orb_sky_animating() ? 1000 : snap.mode == ORB_MODE_WORLD && WORLD_FAST ? 25 : 33;   // the faster World may reach 40 a second
                ms = OTA_BUSY ? 200 : period - (int)((esp_timer_get_time() - t) / 1000);
            }
            int64_t da = esp_timer_get_time();
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ms > 1 ? ms : 1));                // a tap no longer waits out the 200 ms
            A_DELAY += esp_timer_get_time() - da;
        }
    }
}

// The space faces' tables: all eight are built here right after a start, below everything else on core 0, and stay in PSRAM for
// good. Its stack is in PSRAM too: internal memory is spent. Afterwards it only wakes to renew the moon's shadow
static void sph_side(void) {} static void sph_rest(void) { vTaskDelay(1); }
static void sphere_task(void *arg) {
    int64_t a = esp_timer_get_time(); int was = 0;
    for (;;) {
        if (sphere_work(orb_now())) { display_poke(); vTaskDelay(1); was = 1; continue; }
        if (was) ESP_LOGI(TAG, "space faces up to date after %d ms, %u KB, stack left %u, free psram %u KB", (int)((esp_timer_get_time() - a) / 1000), (unsigned)(sphere_used() / 1024), (unsigned)uxTaskGetStackHighWaterMark(NULL), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
        was = 0; ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(60000)); a = esp_timer_get_time();
    }
}
#define PSRAM_KEEP (1500u * 1024u)        // what the other faces still take the first time they are shown: covers 496 KB, old sky 560 KB, old World's text 300 KB, globe 130 KB
void display_spheres_start(void) {         // after the voice and the feed have taken their memory, so they always come first
    size_t f = heap_caps_get_free_size(MALLOC_CAP_SPIRAM); sphere_wake = sph_side; sphere_rest = sph_rest;
    if (sphere_init(f > SPH_ARENA + SPH_EARTH_BYTES + PSRAM_KEEP ? SPH_EARTH_BYTES : 0)) { ESP_LOGE(TAG, "space faces: no memory (%u KB free)", (unsigned)(f / 1024)); return; }
    xTaskCreatePinnedToCoreWithCaps(sphere_task, "sphere", 8192, NULL, 3, NULL, 0, MALLOC_CAP_SPIRAM);
}

void display_start(void) {
    wi = CFG.wi;
    img = heap_caps_calloc(1, (size_t)wi * wi * 3, MALLOC_CAP_SPIRAM);
    // sized from wi, not orb_render_scratch_bytes(): this runs before orb_render_init() sets the renderer width (it was 0 -> NULL)
    size_t scr_bytes = (size_t)(HB / 2 + 1) * wi * 4 * sizeof(float), dma_bytes = (size_t)ORB_PANEL * PB * 2;
    for (int i = 0; i < 2; i++) {
        // PSRAM: voice-only accumulators that sit in the 64 KB data cache; internal RAM is spent (measured: Wi-Fi 64 KB,
        // feed+websocket ~28 KB of stacks), and holding these internally left 5 KB free, too little for the 8 KB OTA task
        scr[i] = heap_caps_malloc(scr_bytes, MALLOC_CAP_SPIRAM);
        dma[i] = heap_caps_malloc(dma_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    }
    if (!img || !scr[0] || !scr[1] || !dma[0] || !dma[1]) {
        ESP_LOGE(TAG, "display buffers: out of memory (img %p scr %p %p dma %p %p; scr %u dma %u B; free internal %u dma-largest %u)",
                 img, scr[0], scr[1], dma[0], dma[1], (unsigned)scr_bytes, (unsigned)dma_bytes,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
        return;
    }
    ESP_LOGI(TAG, "display buffers ok: scr %u B x2 (%s), dma %u B x2, free internal %u", (unsigned)scr_bytes,
             esp_ptr_internal(scr[0]) ? "internal" : "psram", (unsigned)dma_bytes, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    world_ok = !nx_world_init();
    sphere_wake = sph_side;                                        // built by the side task, never inside a frame
    q0 = xQueueCreate(2, sizeof(job_t)); done0 = xSemaphoreCreateBinary();
    xTaskCreatePinnedToCore(worker, "orb_w0", 12288, NULL, 12, &worker_h, 0);   // 18 -> 12, below lwIP (18) and the sockets: the render starved the network
    xTaskCreatePinnedToCore(display_task, "orb_disp", 16384, NULL, 12, &disp_h, 1);   // 18 -> 12 (see worker)
}
