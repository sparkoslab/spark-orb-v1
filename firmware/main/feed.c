void bridge_send_peer(void);
// hub feed (ws://hub:HUB_PORT/orb?id=<orb_id>): signed state for the faces, voice state, privacy, OTA. Also the privacy
// UDP listener (port 8559) and the feed watchdog: no valid signed message for 20 s = dim + mute
// until the feed is back (the persisted privacy flag is only set by a real privacy command); the feed socket is restarted
// every 20 s while it stays silent, and the orb reboots only after 180 s of that.
// was 2 s -> dark + mute and a reboot at 90 s. On a weak wireless link 2 s gaps blanked the
// screen and tore down the mic + player sockets every few seconds although the feed socket itself stayed connected.
#define FEED_STALE_US 20000000LL    // 40 missed 0.5 s heartbeats; the same 20 s the mic/player sockets get before a restart
#define FEED_REBOOT_US 180000000LL  // longer than a typical hub computer takes to reboot,
                                    // when rebooting the orb can't help; 8 socket restarts have failed by then
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <math.h>
#include <sys/time.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_websocket_client.h"
#include "esp_http_client.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "cJSON.h"
#include "mbedtls/sha256.h"
#include "lwip/sockets.h"
#include "orb_fw.h"
#include "orb_proto.h"
#include "orb_sky.h"
#include "orb_render.h"
#include "nx_jpeg.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "feed_drops.h"
#include "esp_netif_sntp.h"

static const char *TAG = "feed";
static esp_websocket_client_handle_t ws;
static char *rx; static int rx_len;
static int64_t last_ok_us; static double last_seq = -1, last_ts = 0; static bool clock_synced, ota_busy;
volatile double VOICE_T;
static feed_drops_t drops; static bool drops_held;         // six lost feed sessions in 90 s = restart (feed_drops.h)
#define DROPS_BOOT 0x44524F50u
RTC_NOINIT_ATTR static uint32_t drops_boot;                // == DROPS_BOOT -> this boot was made by that watchdog (survives a restart, not a power cut)
static uint16_t *art_buf[2], *alert_buf; static int art_i;
static double alert_until;
static char pending_ota_url[160], pending_ota_sha[65]; static int pending_ota_size;
#define RX_CAP 4096
// pictures are fetched by their own task so a slow HTTP GET never stalls the feed (and trips the 2 s watchdog)
static int http_get(const char *url, uint8_t *dst, int cap);
static TaskHandle_t fetch_h; static char want_art[160], want_img[160]; EXT_RAM_BSS_ATTR static char want_pic[2][64];
// album cover and movie picture, 240 x 240. Two buffers each, so the display never reads one that is being filled
#define PIC_FILE 32768                                      // the house sends 8 to 18 KB; a bigger file is refused
static uint16_t *pic_buf[2][2]; static uint8_t *pic_file, *pic_work; static int pic_i[2];
void feed_fetch_pic(int k, const char *name) { snprintf(want_pic[k], sizeof want_pic[k], "%s", name); if (fetch_h) xTaskNotifyGive(fetch_h); }
static void fetch_pic(int k, const char *name) {
    if (!pic_file) { pic_file = heap_caps_malloc(PIC_FILE, MALLOC_CAP_SPIRAM); pic_work = heap_caps_malloc(NX_JPEG_WORK, MALLOC_CAP_SPIRAM); for (int i = 0; i < 4; i++) pic_buf[i >> 1][i & 1] = heap_caps_malloc(240 * 240 * 2, MALLOC_CAP_SPIRAM); }
    int i = pic_i[k] ^ 1, w = 0, h = 0; char url[192]; if (!pic_file || !pic_work || !pic_buf[k][i]) return;
    snprintf(url, sizeof url, "http://%s:%d/art/%s", CFG.hub, ORB_HUB_PORT, name); int got = http_get(url, pic_file, PIC_FILE);
    int ok = got > 0 && got < PIC_FILE && nx_jpeg_size(pic_file, (size_t)got, &w, &h) == 0 && w == 240 && h == 240 && nx_jpeg_decode(pic_file, (size_t)got, pic_buf[k][i], 240 * 240, 0, pic_work) == 0;
    ESP_LOGI(TAG, "picture %s: %d bytes, %s", name, got, ok ? "shown" : "not usable"); if (!ok) return;
    xSemaphoreTake(UI_LOCK, portMAX_DELAY);
    if (!want_pic[k][0]) { pic_i[k] = i; if (k) { OS.mv_px = pic_buf[k][i]; OS.mv_v++; } else { OS.al_px = pic_buf[k][i]; OS.al_v++; } }      // unless the song changed again meanwhile
    xSemaphoreGive(UI_LOCK); display_poke();
}
static void fetch_task(void *a) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        char url[160], img[160], pic[2][64];
        xSemaphoreTake(UI_LOCK, portMAX_DELAY);
        strcpy(url, want_art); want_art[0] = 0; strcpy(img, want_img); want_img[0] = 0; memcpy(pic, want_pic, sizeof pic); want_pic[0][0] = want_pic[1][0] = 0;
        xSemaphoreGive(UI_LOCK);
        for (int k = 0; k < 2; k++) if (pic[k][0]) fetch_pic(k, pic[k]);
        if (url[0] && art_buf[0]) {
            int k = art_i ^ 1; int got = http_get(url, (uint8_t *)art_buf[k], 200 * 200 * 2);
            xSemaphoreTake(UI_LOCK, portMAX_DELAY);
            if (got == 200 * 200 * 2) { UI.art = art_buf[k]; UI.art_w = 200; art_i = k; OS.art_v++; } else UI.art = NULL;
            OS.art = UI.art; OS.art_w = 200;
            xSemaphoreGive(UI_LOCK);
        }
        if (img[0] && alert_buf) {
            int got = http_get(img, (uint8_t *)alert_buf, 200 * 200 * 2);
            xSemaphoreTake(UI_LOCK, portMAX_DELAY);
            if (got == 200 * 200 * 2) { UI.alert_img = alert_buf; UI.alert_img_w = 200; }
            xSemaphoreGive(UI_LOCK);
        }
    }
}

// the mic + player streams also stop while an OTA downloads. On a lossy link the 1.47 MB download shared the air
// with the mic upload and died partway 31 times in a row on one orb; they restart if it fails.
static void apply_mute(void) { OTA_BUSY = ota_busy; audio_mute(PRIVACY || !FEED_OK || ota_busy); }

void privacy_apply(bool on, bool persist) {
    PRIVACY = on;
    if (persist) { nvs_handle_t h; if (nvs_open("orb", NVS_READWRITE, &h) == ESP_OK) { nvs_set_u8(h, "privacy", on); nvs_commit(h); nvs_close(h); } }
    apply_mute();
    ESP_LOGW(TAG, "privacy %s", on ? "ON: mics off, panel dark" : "off");
}

void ota_mark_ok_if_pending(void) {
    esp_ota_img_states_t st;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
        esp_ota_mark_app_valid_cancel_rollback(); ESP_LOGI(TAG, "new image reached the feed: marked good");
    }
}

void feed_send_event(const char *fields) {
    if (!ws || !esp_websocket_client_is_connected(ws)) return;
    static uint32_t seq; char js[300], line[400];
    snprintf(js, sizeof js, "{\"seq\":%lu,\"ts\":%.3f,\"id\":\"%s\",%s}", (unsigned long)++seq, orb_now(), CFG.orb_id, fields);
    size_t n = orb_feed_sign(CFG.key, sizeof CFG.key, js, line, sizeof line);
    if (n) esp_websocket_client_send_text(ws, line, (int)n, pdMS_TO_TICKS(200));
}

static int http_get(const char *url, uint8_t *dst, int cap) {
    esp_http_client_config_t c = {.url = url, .timeout_ms = 5000};
    esp_http_client_handle_t h = esp_http_client_init(&c); int got = -1;
    if (esp_http_client_open(h, 0) == ESP_OK && esp_http_client_fetch_headers(h) >= 0 && esp_http_client_get_status_code(h) == 200) {
        got = 0; int r;
        while (got < cap && (r = esp_http_client_read(h, (char *)dst + got, cap - got)) > 0) got += r;
    }
    esp_http_client_cleanup(h); return got;
}

static void ota_task(void *a) {
    ESP_LOGW(TAG, "OTA from %s (%d bytes)", pending_ota_url, pending_ota_size);
    apply_mute();
    const esp_partition_t *p = esp_ota_get_next_update_partition(NULL); esp_ota_handle_t oh;
    if (!p || esp_ota_begin(p, pending_ota_size, &oh) != ESP_OK) goto fail;
    esp_http_client_config_t c = {.url = pending_ota_url, .timeout_ms = 10000};
    esp_http_client_handle_t h = esp_http_client_init(&c);
    mbedtls_sha256_context sc; mbedtls_sha256_init(&sc); mbedtls_sha256_starts(&sc, 0);
    static uint8_t buf[4096]; int total = 0, r;
    if (esp_http_client_open(h, 0) != ESP_OK || esp_http_client_fetch_headers(h) < 0) { esp_http_client_cleanup(h); esp_ota_abort(oh); goto fail; }
    while ((r = esp_http_client_read(h, (char *)buf, sizeof buf)) > 0) {
        mbedtls_sha256_update(&sc, buf, r);
        if (esp_ota_write(oh, buf, r) != ESP_OK) { esp_http_client_cleanup(h); esp_ota_abort(oh); goto fail; }
        total += r;
    }
    esp_http_client_cleanup(h);
    uint8_t d[32]; char hx[65]; mbedtls_sha256_finish(&sc, d); orb_hex(d, 32, hx);
    if (total != pending_ota_size || strcmp(hx, pending_ota_sha)) { ESP_LOGE(TAG, "OTA image mismatch (%d bytes, sha %s)", total, hx); esp_ota_abort(oh); goto fail; }
    if (esp_ota_end(oh) != ESP_OK || esp_ota_set_boot_partition(p) != ESP_OK) goto fail;
    ESP_LOGW(TAG, "OTA ok, rebooting into it (rolls back by itself if it cannot reach the feed in 60 s)");
    vTaskDelay(pdMS_TO_TICKS(300)); esp_restart();
fail:
    ESP_LOGE(TAG, "OTA failed, staying on this image"); feed_send_event("\"t\":\"ota\",\"ok\":false"); ota_busy = false; apply_mute();
    vTaskDelete(NULL);
}

static orb_alert_t alert_kind(const char *k) {
    if (!k) return ORB_ALERT_NONE;
    if (!strcmp(k, "porch")) return ORB_ALERT_PORCH; if (!strcmp(k, "delivery")) return ORB_ALERT_DELIVERY;
    if (!strcmp(k, "printer")) return ORB_ALERT_PRINTER; if (!strcmp(k, "eta")) return ORB_ALERT_ETA;
    if (!strcmp(k, "fire")) return ORB_ALERT_FIRE; if (!strcmp(k, "intruder")) return ORB_ALERT_INTRUDER;
    if (!strcmp(k, "none")) return ORB_ALERT_NONE; return ORB_ALERT_INFO;
}
static void cpy(char *d, size_t n, const cJSON *o, const char *k) { const cJSON *v = cJSON_GetObjectItem(o, k); if (cJSON_IsString(v)) { strncpy(d, v->valuestring, n - 1); d[n - 1] = 0; } }
static double num(const cJSON *o, const char *k, double def) { const cJSON *v = cJSON_GetObjectItem(o, k); return cJSON_IsNumber(v) ? v->valuedouble : def; }
static int boolv(const cJSON *o, const char *k, int def) { const cJSON *v = cJSON_GetObjectItem(o, k); return cJSON_IsBool(v) ? cJSON_IsTrue(v) : def; }

static void handle(const char *json) {
    cJSON *o = cJSON_Parse(json); if (!o) return;
    double seq = num(o, "seq", -1), ts = num(o, "ts", 0);
    // replay protection that survives reconnects (not reboots: the first line after power-up is trusted to set the clock;
    // a signature without a challenge cannot do better): seq within a session, ts never older than the newest seen (minus 5 s)
    if (seq <= last_seq || ts < last_ts - 5) { cJSON_Delete(o); return; }
    last_seq = seq; if (ts > last_ts) last_ts = ts;
    const char *t = cJSON_GetStringValue(cJSON_GetObjectItem(o, "t")); if (!t) t = "";
    double now = orb_now();
    // the clock: set at the first sync, then only small corrections or steps forward (a replayed line can't wind it back)
    if (ts > 1.7e9 && (!clock_synced || (fabs(ts - now) > 2.0 && (ts > now || now - ts < 30)))) {
        struct timeval tv = {(time_t)ts, (suseconds_t)((ts - (time_t)ts) * 1e6)}; settimeofday(&tv, NULL); now = ts; clock_synced = true;
    }
    bool fresh = fabs(ts - now) < 30;                              // privacy / ota / cfg only act on fresh lines
    last_ok_us = esp_timer_get_time();
    if (!FEED_OK) { FEED_OK = true; ota_mark_ok_if_pending(); apply_mute(); }
    xSemaphoreTake(UI_LOCK, portMAX_DELAY);
    if (!strcmp(t, "hello")) {
        const char *tz = cJSON_GetStringValue(cJSON_GetObjectItem(o, "tz")); if (tz) { setenv("TZ", tz, 1); tzset(); }
        double la = num(o, "lat", 999), lo = num(o, "lon", 999);           // the house, for the sky face
        if (la >= -90 && la <= 90 && lo >= -180 && lo <= 180) { UI.lat = la; UI.lon = lo; }
    } else if (!strcmp(t, "voice")) {
        orb_vstate_t s = orb_voice_parse(cJSON_GetStringValue(cJSON_GetObjectItem(o, "state")));
        if (s == ORB_V_HEARING && VOICE.st != ORB_V_HEARING) UI.flash_t0 = now;   // wake flash
        VOICE.st = s; VOICE_T = now;
    } else if (!strcmp(t, "glance")) {
        UI.have_glance = 1; UI.quiet = boolv(o, "quiet", 0);
        cpy(UI.weather, sizeof UI.weather, o, "weather"); cpy(UI.line3, sizeof UI.line3, o, "line3");
        UI.ring_frac = (float)num(o, "ring", -1);
    } else if (!strcmp(t, "np")) {
        UI.np_on = boolv(o, "on", 0); cpy(UI.np_title, sizeof UI.np_title, o, "title"); cpy(UI.np_artist, sizeof UI.np_artist, o, "artist");
        const char *art = cJSON_GetStringValue(cJSON_GetObjectItem(o, "art"));
        if (UI.np_on && art) { strncpy(want_art, art, sizeof want_art - 1); xTaskNotifyGive(fetch_h); }
        else if (!art) UI.art = NULL;
        OS.mu_on = OS.mu_play = UI.np_on; OS.mu_t = now; OS.art = UI.np_on ? UI.art : NULL; snprintf(OS.title, sizeof OS.title, "%s", UI.np_title); snprintf(OS.artist, sizeof OS.artist, "%s", UI.np_artist);
        OS.pos = OS.dur = 0;                                       // the times come with the next cfg "os"
    } else if (!strcmp(t, "alert")) {
        UI.alert = alert_kind(cJSON_GetStringValue(cJSON_GetObjectItem(o, "kind")));
        cpy(UI.alert_text, sizeof UI.alert_text, o, "text");
        UI.alert_t0 = num(o, "t0", now); alert_until = now + num(o, "dur", 30);
        const char *img = cJSON_GetStringValue(cJSON_GetObjectItem(o, "img"));
        UI.alert_img = NULL;
        if (img) { strncpy(want_img, img, sizeof want_img - 1); xTaskNotifyGive(fetch_h); }
    } else if (!strcmp(t, "scene")) {
        const char *n = cJSON_GetStringValue(cJSON_GetObjectItem(o, "name"));
        UI.scene = n && !strcmp(n, "theater") ? ORB_SCENE_THEATER : n && !strcmp(n, "music") ? ORB_SCENE_MUSIC : ORB_SCENE_DEFAULT;
    } else if (!strcmp(t, "alarm")) {
        ALARM_AT = num(o, "at", 0); ALARM_RAMP_S = (int)num(o, "ramp", 1200);
    } else if (!strcmp(t, "night")) {
        NIGHT = boolv(o, "on", NIGHT); UI.night_level = (float)num(o, "level", UI.night_level);
    } else if (!strcmp(t, "taps") && fresh) {             // the feed's per-orb install gate + damped threshold
        bool on = boolv(o, "on", 0); float th = (float)num(o, "thresh", 0.22);
        if (th < 0.05f) th = 0.05f;   // floor lowered so the feed can try lighter taps (resting noise measured 0.007-0.012 g)
        if (on != TAPS_ON || th != TAP_THRESH) ESP_LOGI(TAG, "taps %s, threshold %.2f g", on ? "ON (installed)" : "off", th);
        TAPS_ON = on; TAP_THRESH = th;
    } else if (!strcmp(t, "face") && fresh) {           // {"t":"face","name":"sky"|"globe"|"auto"} from /push
        const char *n = cJSON_GetStringValue(cJSON_GetObjectItem(o, "name"));
        if (n) { int f = orb_face_by_name(n); orb_set_face(f < 0 ? ORB_FACE_AUTO : f); }
    } else if (!strcmp(t, "sleep") && fresh) {          // {"t":"sleep","on":true|false}: the voice/home hook for sleep dim
        const cJSON *v = cJSON_GetObjectItem(o, "on"); if (cJSON_IsBool(v)) orb_set_sleep(cJSON_IsTrue(v));
    } else if (!strcmp(t, "privacy") && fresh) {
        int on = boolv(o, "on", 1);
        xSemaphoreGive(UI_LOCK); if (on != PRIVACY) privacy_apply(on, true); xSemaphoreTake(UI_LOCK, portMAX_DELAY);
    } else if (!strcmp(t, "ota") && fresh && !ota_busy) {
        cpy(pending_ota_url, sizeof pending_ota_url, o, "url"); cpy(pending_ota_sha, sizeof pending_ota_sha, o, "sha256");
        pending_ota_size = (int)num(o, "size", 0);
        if (pending_ota_url[0] && strlen(pending_ota_sha) == 64 && pending_ota_size > 0) { ota_busy = true; xTaskCreate(ota_task, "ota", 8192, NULL, 5, NULL); }
    } else if (!strcmp(t, "cfg") && fresh) {
        // The speaker the bridge pairs with is set remotely and kept in NVS.
        // A name no device has (e.g. "OFF") makes the bridge forget the speaker and never connect; the real name brings it back.
        char pe[32] = ""; cpy(pe, sizeof pe, o, "bt_peer");
        if (pe[0] && strcmp(pe, CFG.bt_peer)) {
            nvs_handle_t hp; if (nvs_open("orb", NVS_READWRITE, &hp) == ESP_OK) { nvs_set_str(hp, "bt_peer", pe); nvs_commit(hp); nvs_close(hp); }
            strncpy(CFG.bt_peer, pe, sizeof CFG.bt_peer - 1); CFG.bt_peer[sizeof CFG.bt_peer - 1] = 0;
            ESP_LOGW(TAG, "speaker -> %s", CFG.bt_peer); bridge_send_peer();
        }
        // face + sleep dim also ride on "cfg", which the hub relays from /push
        const char *fn = cJSON_GetStringValue(cJSON_GetObjectItem(o, "face"));
        if (fn) { int f = orb_face_by_name(fn); orb_set_face(f < 0 ? ORB_FACE_AUTO : f); }
        os_face_cfg(o, now);                                       // the pages' data and switches
        const cJSON *da = cJSON_GetObjectItem(o, "dash");          // extra dash lines, max 4
        if (cJSON_IsArray(da)) {
            int n = 0; const cJSON *it;
            cJSON_ArrayForEach(it, da) { const char *s = cJSON_GetStringValue(it); if (s && n < 4) { strncpy(UI.dash[n], s, sizeof UI.dash[n] - 1); UI.dash[n][sizeof UI.dash[n] - 1] = 0; n++; } }
            UI.ndash = n;
        }
        double ft = num(o, "fake_tap", 0); if (ft >= 1 && ft <= 4) FAKE_TAP = (int)ft;
        double wx = num(o, "wx", -1); if (wx >= 0 && wx <= 7) ORB_WORLD_X = (int)wx;
        double dg = num(o, "diag", -1); if (dg >= 0 && dg <= 3600) TAPDIAG_UNTIL_MS = esp_timer_get_time() / 1000 + (int64_t)(dg * 1000);
        const cJSON *sl = cJSON_GetObjectItem(o, "sleep"); if (cJSON_IsBool(sl)) orb_set_sleep(cJSON_IsTrue(sl));
        double roll = num(o, "sky_roll", 999);                     // sky chart roll in degrees, kept in NVS
        if (roll >= -180 && roll <= 360 && (float)roll != ORB_SKY_ROLL_DEG) {
            ORB_SKY_ROLL_DEG = (float)roll;
            nvs_handle_t hr; if (nvs_open("orb", NVS_READWRITE, &hr) == ESP_OK) { nvs_set_i16(hr, "sky_roll", (int16_t)roll); nvs_commit(hr); nvs_close(hr); }
        }
        int wi = (int)num(o, "wi", 0);
        if ((wi & 1) && wi >= 101 && wi <= 233 && wi != CFG.wi) {
            nvs_handle_t h; if (nvs_open("orb", NVS_READWRITE, &h) == ESP_OK) { nvs_set_i32(h, "wi", wi); nvs_commit(h); nvs_close(h); }
            ESP_LOGW(TAG, "renderer size -> %d, rebooting", wi); esp_restart();
        }
    }
    xSemaphoreGive(UI_LOCK);
    bool draw = strcmp(t, "hb") != 0;
    cJSON_Delete(o);
    if (draw) display_poke();
}

static void ws_evt(void *arg, esp_event_base_t b, int32_t id, void *d) {
    esp_websocket_event_data_t *e = d;
    if (id == WEBSOCKET_EVENT_DISCONNECTED || id == WEBSOCKET_EVENT_CLOSED || id == WEBSOCKET_EVENT_FINISH) {     // FINISH: feed_tick stopped a silent socket
        if (feed_drops_ended(&drops, esp_timer_get_time(), ota_busy, drops_held)) {
            ESP_LOGE(TAG, "rapid ws drops (6 in 90s): rebooting Wi-Fi stack"); drops_boot = DROPS_BOOT; vTaskDelay(pdMS_TO_TICKS(200)); esp_restart();
        }
        return;
    }
    if (id == WEBSOCKET_EVENT_CONNECTED) {
        feed_drops_connected(&drops);
        last_seq = -1; ESP_LOGI(TAG, "feed connected");
        char ev[160]; snprintf(ev, sizeof ev, "\"t\":\"status\",\"ver\":\"%s\",\"room\":\"%s\",\"wi\":%d,\"hub\":\"%s\"", esp_app_get_description()->version, CFG.room, CFG.wi, CFG.hub);
        feed_send_event(ev);
        return;
    }
    if (id != WEBSOCKET_EVENT_DATA || e->op_code > 0x1) return;
    if (e->payload_offset == 0) rx_len = 0;
    if (rx_len + e->data_len >= RX_CAP) { rx_len = 0; return; }
    memcpy(rx + rx_len, e->data_ptr, e->data_len); rx_len += e->data_len;
    if (rx_len < e->payload_len) return;
    rx[rx_len] = 0;
    const char *js = orb_feed_verify(CFG.key, sizeof CFG.key, rx, rx_len);
    if (js) handle(js); else ESP_LOGW(TAG, "unsigned/bad feed line dropped");
}

static void privacy_udp_task(void *a) {
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in ad = {.sin_family = AF_INET, .sin_port = htons(8559), .sin_addr.s_addr = htonl(INADDR_ANY)};
    bind(s, (struct sockaddr *)&ad, sizeof ad);
    static char buf[1024]; static char seen[8][32]; int si = 0;
    for (;;) {
        struct sockaddr_in from; socklen_t fl = sizeof from;
        int n = recvfrom(s, buf, sizeof buf - 1, 0, (struct sockaddr *)&from, &fl); if (n <= 0) continue; buf[n] = 0;
        char cmd[12], nonce[32];
        if (!CFG.priv_key_len || !orb_privacy_verify(CFG.priv_key, CFG.priv_key_len, buf, n, FEED_OK ? orb_now() : 0, cmd, sizeof cmd, nonce, sizeof nonce)) continue;
        int dup = 0; for (int i = 0; i < 8; i++) if (!strcmp(seen[i], nonce)) dup = 1;
        if (dup) continue;
        strcpy(seen[si], nonce); si = (si + 1) & 7;
        if (!strcmp(cmd, "on")) privacy_apply(true, true); else if (!strcmp(cmd, "off")) privacy_apply(false, true);
        char out[160]; int m = snprintf(out, sizeof out, "{\"n\":\"%s\",\"out\":{\"privacy\":%s,\"capture_procs\":%d,\"node\":\"%s\"}}", nonce, PRIVACY ? "true" : "false", PRIVACY ? 0 : 1, CFG.orb_id);
        sendto(s, out, m, 0, (struct sockaddr *)&from, fl);
    }
}

// perf report : where a frame's time goes + which tasks use the CPU, every 30 s next to the status.
// The example hub prints it with --verbose.
static void feed_send_perf(void) {
    if (!ws || !esp_websocket_client_is_connected(ws)) return;
    EXT_RAM_BSS_ATTR static char js[1100], line[1200], cpu[520], last_nm[48][16]; EXT_RAM_BSS_ATTR static configRUN_TIME_COUNTER_TYPE last_rt[48]; static configRUN_TIME_COUNTER_TYPE last_total;      // once every 30 s, so PSRAM; pays for the sphere pack's internal RAM
    orb_perf_t p; memcpy(&p, (const void *)&PERF, sizeof p);
    int n = 0; cpu[0] = 0;
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
    UBaseType_t nt = uxTaskGetNumberOfTasks() + 4; TaskStatus_t *st = heap_caps_malloc(nt * sizeof(TaskStatus_t), MALLOC_CAP_SPIRAM);
    if (st) {
        configRUN_TIME_COUNTER_TYPE total; nt = uxTaskGetSystemState(st, nt, &total);
        configRUN_TIME_COUNTER_TYPE dt = total - last_total; last_total = total;
        for (UBaseType_t i = 0; i < nt && dt; i++) {
            configRUN_TIME_COUNTER_TYPE prev = 0; int slot = -1;
            for (int s = 0; s < 48; s++) if (!strncmp(last_nm[s], st[i].pcTaskName, 15)) { prev = last_rt[s]; slot = s; break; }
            if (slot < 0) for (int s = 0; s < 48; s++) if (!last_nm[s][0]) { slot = s; strncpy(last_nm[s], st[i].pcTaskName, 15); break; }
            configRUN_TIME_COUNTER_TYPE d = st[i].ulRunTimeCounter - prev; if (slot >= 0) last_rt[slot] = st[i].ulRunTimeCounter;
            float pct = 100.f * (float)d / (float)dt;               // of one core
            if (pct >= 0.5f && n < (int)sizeof cpu - 40) n += snprintf(cpu + n, sizeof cpu - n, "%s\"%s\":%.1f", n ? "," : "", st[i].pcTaskName, pct);
        }
        heap_caps_free(st);
    }
#endif
    static uint32_t seq2 = 100000000;
    snprintf(js, sizeof js, "{\"seq\":%lu,\"ts\":%.3f,\"id\":\"%s\",\"t\":\"perf\",\"mode\":%d,\"frames\":%d,\"win\":%.1f,"
             "\"us\":{\"prep\":%.0f,\"render1\":%.0f,\"comp1\":%.0f,\"wait0\":%.0f,\"send\":%.0f,\"delay\":%.0f,\"w0busy\":%.0f,\"rot\":%.0f,\"cmd\":%.0f,\"dmawait\":%.0f},"
             "\"cpu\":{%s},\"bench\":{%s},\"dbv\":%u,\"rt\":{\"where\":%d,\"spike_ms\":%.1f,\"final_ms\":%.1f,\"heap_int\":%u,\"heap_int_big\":%u,\"cs_row\":%.1f,\"cs_conv\":%.1f,\"cs_clr\":%.1f,\"tb_cpx\":%.1f,\"tb_load\":%.2f,\"stk_int\":%d},\"sky\":{\"full\":[%d,%.1f],\"zoom\":[%d,%.1f],\"hold\":[%d,%.1f]}}",
             (unsigned long)++seq2, orb_now(), CFG.orb_id, p.mode, p.frames, p.win_s, p.prep, p.render1, p.comp1, p.wait0, p.send, p.delay, p.w0busy, p.rot, p.cmd, p.dmawait,
             cpu, BENCH, (unsigned)DISP_DBV, orb_render_where(), p.frames ? ORB_RT_SPIKE_US / 1000.f / p.frames / 3.f : 0.f, p.frames ? ORB_RT_FINAL_US / 1000.f / p.frames / 3.f : 0.f,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             p.frames ? ORB_CS_ROW_US / 1000.f / p.frames / 3.f : 0.f, p.frames ? ORB_CS_CONV_US / 1000.f / p.frames / 3.f : 0.f, p.frames ? ORB_CS_CLR_US / 1000.f / p.frames / 3.f : 0.f, RTB_CPX, RTB_LOAD, RTB_STK_INT, SKY_PH_N[0], SKY_PH_N[0] ? SKY_PH_MS[0] / SKY_PH_N[0] : 0.f, SKY_PH_N[1], SKY_PH_N[1] ? SKY_PH_MS[1] / SKY_PH_N[1] : 0.f,
             SKY_PH_N[2], SKY_PH_N[2] ? SKY_PH_MS[2] / SKY_PH_N[2] : 0.f);
    for (int i = 0; i < 3; i++) { SKY_PH_MS[i] = 0; SKY_PH_N[i] = 0; }
    ORB_RT_SPIKE_US = 0; ORB_RT_FINAL_US = 0; ORB_CS_ROW_US = ORB_CS_CONV_US = ORB_CS_CLR_US = 0;
    size_t m = orb_feed_sign(CFG.key, sizeof CFG.key, js, line, sizeof line);
    if (m) esp_websocket_client_send_text(ws, line, (int)m, pdMS_TO_TICKS(200));
}

static void feed_tick(void *a) {
    int k = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(250));
        int64_t t = esp_timer_get_time();
        if (STANDALONE()) {      // the boot star stays until the clock is right, or 60 s if no time server answers
            if (!FEED_OK && (time(NULL) > 1700000000 || t > 60000000)) { FEED_OK = true; PRIVACY = false; TAPS_ON = true; ota_mark_ok_if_pending(); display_poke(); ESP_LOGI(TAG, "stand-alone: faces and taps on, mics never on"); }
        } else {
        if (FEED_OK && t - last_ok_us > FEED_STALE_US) { FEED_OK = false; TAPS_ON = false; apply_mute(); ESP_LOGW(TAG, "feed silent 20 s: dim + mute until it is back"); }
        // an orb sat dark on the network with no feed socket at all (ws client never reconnected): restart the socket
        // first; reboot only if that never brings the feed back
        static int64_t kicked;
        if (!ota_busy && t - last_ok_us > FEED_STALE_US && t - kicked > FEED_STALE_US) {
            esp_websocket_client_stop(ws); esp_websocket_client_start(ws); kicked = t; ESP_LOGW(TAG, "no feed for %lld s: restarted the feed socket", (long long)((t - last_ok_us) / 1000000));
        }
        if (!ota_busy && t - last_ok_us > FEED_REBOOT_US) { HUB_ALT = HUB_ALT == HUB_ALT_ON ? 0 : HUB_ALT_ON; ESP_LOGE(TAG, "no feed for 180 s: restarting"); vTaskDelay(pdMS_TO_TICKS(200)); esp_restart(); }
        }
        double now = orb_now();
        xSemaphoreTake(UI_LOCK, portMAX_DELAY);
        time_t s = (time_t)now; struct tm tm; localtime_r(&s, &tm);
        snprintf(UI.clock, sizeof UI.clock, "%d:%02d", tm.tm_hour % 12 ? tm.tm_hour % 12 : 12, tm.tm_min);
        if (UI.alert != ORB_ALERT_NONE && now > alert_until) UI.alert = ORB_ALERT_NONE;
        os_face_tick(now);
        xSemaphoreGive(UI_LOCK);
        if (k % 4 == 3) audio_ws_check();
        if (++k % 120 == 0) {   // status every 30 s
            wifi_ap_record_t ap = {0}; esp_wifi_sta_get_ap_info(&ap);
            char ev[320]; snprintf(ev, sizeof ev, "\"t\":\"status\",\"rssi\":%d,\"heap\":%u,\"privacy\":%s,\"night\":%s,\"face\":%d,\"sleep\":%s,\"fps\":%.1f,\"dbv\":%u,\"up\":%lld,\"au\":[%lu,%lu,%lu,%lu,%lu,%lu,%u]", ap.rssi,
                                   (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), PRIVACY ? "true" : "false", NIGHT ? "true" : "false", FACE, SLEEP ? "true" : "false", (double)DISP_FPS, (unsigned)DISP_DBV, (long long)(t / 1000000), (unsigned long)AU_CHUNKS, (unsigned long)AU_UNDER, (unsigned long)AU_LATE, (unsigned long)AU_RESET, (unsigned long)AU_UART_MAX_US, (unsigned long)AU_DROP, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
            feed_send_event(ev);
            feed_send_perf();
        }
    }
}

// stacks sized from measured high-water marks with the feed up (used: ws 3.0K, fetch 1.1K, feedtick 3.0K and growing, privudp 1.3K)
static void *js_alloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }
void feed_start(void) {
    cJSON_InitHooks(&(cJSON_Hooks){.malloc_fn = js_alloc, .free_fn = heap_caps_free});   // a parsed message is dozens of small blocks; they took internal RAM
    drops_held = esp_reset_reason() == ESP_RST_SW && drops_boot == DROPS_BOOT; drops_boot = 0;
    rx = heap_caps_malloc(RX_CAP, MALLOC_CAP_SPIRAM);
    for (int i = 0; i < 2; i++) art_buf[i] = heap_caps_malloc(200 * 200 * 2, MALLOC_CAP_SPIRAM);
    alert_buf = heap_caps_malloc(200 * 200 * 2, MALLOC_CAP_SPIRAM);
    if (STANDALONE()) {
        esp_sntp_config_t sc = ESP_NETIF_SNTP_DEFAULT_CONFIG(ORB_TIME_SERVER); esp_netif_sntp_init(&sc);
        xTaskCreatePinnedToCore(feed_tick, "feedtick", 6144, NULL, 8, NULL, 0); return;
    }
    char uri[160]; snprintf(uri, sizeof uri, "ws://%s:%d/orb?id=%s", CFG.hub, ORB_HUB_PORT, CFG.orb_id);
    esp_websocket_client_config_t c = {.uri = uri, .buffer_size = 2048, .reconnect_timeout_ms = 1000, .network_timeout_ms = 4000, .ping_interval_sec = 5, .task_stack = 6144, .task_prio = 17};   // same starvation (feed went silent -> dark)
    ws = esp_websocket_client_init(&c);
    esp_websocket_register_events(ws, WEBSOCKET_EVENT_ANY, ws_evt, NULL);
    esp_websocket_client_start(ws);
    xTaskCreatePinnedToCore(fetch_task, "fetch", 4096, NULL, 4, &fetch_h, 0);
    xTaskCreatePinnedToCore(feed_tick, "feedtick", 6144, NULL, 8, NULL, 0);
    xTaskCreatePinnedToCore(privacy_udp_task, "privudp", 3072, NULL, 9, NULL, 0);
}
