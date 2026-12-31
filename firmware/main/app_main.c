// Glass orb firmware entry. Boot order: config -> power/board -> panel (logo) -> Wi-Fi -> feed, audio, taps.
// The orb boots dark and mute (privacy-safe) on the mic side until the hub's signed feed says privacy is off.
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <sys/time.h>
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "nvs_flash.h"
#include "esp_system.h"
#include "esp_attr.h"
#include "nvs.h"
#include "orb_fw.h"
#include "orb_render.h"
#include "orb_sky.h"

static const char *TAG = "orb";
orb_cfg_t CFG;
orb_ui_t UI;
orb_voice_t VOICE;
SemaphoreHandle_t UI_LOCK;
volatile bool PRIVACY = true, FEED_OK = false, NIGHT = false, RENDER_READY = false;
volatile int FACE = ORB_FACE_AUTO; volatile bool SLEEP = false, OTA_BUSY = false;

static void nvs_u8(const char *k, uint8_t v) {
    nvs_handle_t h; if (nvs_open("orb", NVS_READWRITE, &h) == ESP_OK) { nvs_set_u8(h, k, v); nvs_commit(h); nvs_close(h); }
}
void orb_set_face(int f) { if (!ORB_FACE_OK(f) || f == FACE) return; FACE = f; nvs_u8("face", (uint8_t)f); ESP_LOGW("orb", "face -> %d", f); }
void orb_set_sleep(bool on) { if (on == SLEEP) return; SLEEP = on; nvs_u8("sleep", on); ESP_LOGW("orb", "sleep dim %s", on ? "ON" : "off"); }
volatile float MIC_RMS, OUT_RMS, BEAT;

char BENCH[220];
// Is the CPU/memory what it should be? cycles per float madd / expf / sqrtf / atan2f, and read MB/s from internal RAM,
// PSRAM and flash (rodata), measured once at boot with the CPU cycle counter
#include <math.h>
#include "esp_cpu.h"
#include "esp_private/esp_clk.h"
#include "orb_sky.h"
static void bench(void) {
    volatile float acc = 0; float a = 1.0001f, x = .5f; uint32_t c0, c1;
    c0 = esp_cpu_get_cycle_count(); for (int i = 0; i < 20000; i++) x = x * a + .0001f; c1 = esp_cpu_get_cycle_count(); acc += x;
    float madd = (c1 - c0) / 20000.f;
    c0 = esp_cpu_get_cycle_count(); for (int i = 0; i < 2000; i++) acc += expf(-(i & 255) * .03f); c1 = esp_cpu_get_cycle_count(); float ex = (c1 - c0) / 2000.f;
    c0 = esp_cpu_get_cycle_count(); for (int i = 0; i < 2000; i++) acc += sqrtf(i + 1.f); c1 = esp_cpu_get_cycle_count(); float sq = (c1 - c0) / 2000.f;
    c0 = esp_cpu_get_cycle_count(); for (int i = 0; i < 2000; i++) acc += atan2f(i - 1000.f, 300.f); c1 = esp_cpu_get_cycle_count(); float at = (c1 - c0) / 2000.f;
    uint32_t *ps = heap_caps_malloc(512 * 1024, MALLOC_CAP_SPIRAM), *in = heap_caps_malloc(8192, MALLOC_CAP_INTERNAL); uint32_t s = 0;
    float mps = 0, mis = 0, mfl = 0;
    if (ps) { memset(ps, 1, 512 * 1024); c0 = esp_cpu_get_cycle_count(); for (int i = 0; i < 128 * 1024; i++) s += ps[i]; c1 = esp_cpu_get_cycle_count(); mps = 512.f * 1024 / ((c1 - c0) / 240.f); heap_caps_free(ps); }
    if (in) { memset(in, 1, 8192); c0 = esp_cpu_get_cycle_count(); for (int r = 0; r < 32; r++) for (int i = 0; i < 2048; i++) s += in[i]; c1 = esp_cpu_get_cycle_count(); mis = 32 * 8192.f / ((c1 - c0) / 240.f); heap_caps_free(in); }
    { const uint8_t *f = (const uint8_t *)ORB_SKY_STARS; c0 = esp_cpu_get_cycle_count(); for (int i = 0; i < 256 * 1024; i += 4) s += *(const uint32_t *)(f + i); c1 = esp_cpu_get_cycle_count(); mfl = 256.f * 1024 / ((c1 - c0) / 240.f); }
    acc += s;
    // IPC probes: a dependent integer multiply-add chain and a 4-way independent add loop (cycles per iteration)
    uint32_t ia = 1, ib = 2, ic = 3, id = 4;
    c0 = esp_cpu_get_cycle_count(); for (int i = 0; i < 20000; i++) ia = ia * 1103515245u + 12345u; c1 = esp_cpu_get_cycle_count(); float cmul = (c1 - c0) / 20000.f;
    c0 = esp_cpu_get_cycle_count(); for (int i = 0; i < 20000; i++) { ia += i; ib ^= i; ic += ib; id ^= ic; } c1 = esp_cpu_get_cycle_count(); float cadd = (c1 - c0) / 20000.f;
    acc += ia + ib + ic + id;
    snprintf(BENCH, sizeof BENCH, "\"cyc_mul\":%.1f,\"cyc_4add\":%.1f,\"mhz\":%d,\"cyc_madd\":%.1f,\"cyc_expf\":%.0f,\"cyc_sqrtf\":%.0f,\"cyc_atan2f\":%.0f,\"psram_MBs\":%.0f,\"iram_MBs\":%.0f,\"flash_MBs\":%.0f",
             cmul, cadd, esp_clk_cpu_freq() / 1000000, madd, ex, sq, at, mps, mis, mfl);
    ESP_LOGI("orb", "bench %s", BENCH);
}

double orb_now(void) { struct timeval tv; gettimeofday(&tv, NULL); return tv.tv_sec + tv.tv_usec * 1e-6; }

static void heap_mark(const char *stage) {
    ESP_LOGI(TAG, "heap after %s: internal free %u largest %u, dma free %u, psram free %u", stage,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

// ORB_HUB_HOST is the first choice; after 180 s without a feed the orb restarts on ORB_HUB_HOST_ALT, if there is one (feed.c).
RTC_NOINIT_ATTR uint32_t HUB_ALT;

static int unhex(const char *s, uint8_t *out, int cap) {      // returns the bytes written, 0 = not a hex string
    int n = (int)strlen(s); if (!n || n & 1 || n / 2 > cap) return 0;
    for (int i = 0; i < n; i++) { char c = s[i]; int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; if (v < 0) return 0; out[i / 2] = (uint8_t)(i & 1 ? out[i / 2] | v : v << 4); }
    return n / 2;
}
static void cfg_load(void) {
    memset(&CFG, 0, sizeof CFG);
    strlcpy(CFG.ssid, ORB_WIFI_SSID, sizeof CFG.ssid); strlcpy(CFG.pass, ORB_WIFI_PASSWORD, sizeof CFG.pass);
    strlcpy(CFG.room, ORB_ROOM, sizeof CFG.room); strlcpy(CFG.orb_id, ORB_ID, sizeof CFG.orb_id); strlcpy(CFG.hub, ORB_HUB_HOST, sizeof CFG.hub);
    strlcpy(CFG.bt_peer, ORB_SPEAKER_NAME, sizeof CFG.bt_peer); strlcpy(CFG.player_key, ORB_VOICE_KEY, sizeof CFG.player_key);
    CFG.priv_key_len = (size_t)unhex(ORB_PRIVACY_KEY, CFG.priv_key, sizeof CFG.priv_key);
    if (CFG.hub[0] && unhex(ORB_KEY, CFG.key, sizeof CFG.key) != (int)sizeof CFG.key) { ESP_LOGE(TAG, "ORB_KEY must be 64 hex digits: running without the hub"); CFG.hub[0] = 0; }
    setenv("TZ", ORB_TIMEZONE, 1); tzset(); SPH_LAT = ORB_LATITUDE; SPH_LON = ORB_LONGITUDE;
    CFG.wi = ORB_WI_DEFAULT; FACE = ORB_FACE_REEL; OVERLAY = ORB_START_OVERLAY;
    if (esp_reset_reason() != ESP_RST_SW) HUB_ALT = 0;
    if (HUB_ALT == HUB_ALT_ON && CFG.hub[0] && ORB_HUB_HOST_ALT[0]) strlcpy(CFG.hub, ORB_HUB_HOST_ALT, sizeof CFG.hub);
    nvs_handle_t h;
    if (nvs_open("orb", NVS_READONLY, &h) != ESP_OK) { ESP_LOGI(TAG, "first start: nothing saved yet"); return; }
    size_t n;
#define GETS(k, f) n = sizeof(CFG.f); nvs_get_str(h, k, CFG.f, &n)
    GETS("bt_peer", bt_peer);                                       // the hub may have picked another speaker
    int32_t wi; if (nvs_get_i32(h, "wi", &wi) == ESP_OK && (wi & 1) && wi >= 101 && wi <= 233) CFG.wi = wi;
    uint8_t priv = 0; nvs_get_u8(h, "privacy", &priv); PRIVACY = true;   // always start mute; the feed lifts it
    uint8_t fc = ORB_FACE_REEL, sl = 0; nvs_get_u8(h, "face", &fc); nvs_get_u8(h, "sleep", &sl);
    FACE = ORB_FACE_OK(fc) ? fc : ORB_FACE_AUTO; SLEEP = sl != 0;
    int16_t roll; if (nvs_get_i16(h, "sky_roll", &roll) == ESP_OK) ORB_SKY_ROLL_DEG = roll;
    uint8_t vf = 1, tc = 0; nvs_get_u8(h, "vfast", &vf); nvs_get_u8(h, "touch", &tc); VOICE_FAST = vf != 0; TOUCH_ON = tc != 0;
    uint8_t ov = ORB_START_OVERLAY; nvs_get_u8(h, "overlay", &ov); OVERLAY = ov < OV_N ? ov : OV_TIME;
    nvs_close(h);
    ESP_LOGI(TAG, "room %s id %s hub %s peer '%s' wi %d persisted-privacy %d face %d sleep %d", CFG.room, CFG.orb_id, STANDALONE() ? "none (stand-alone)" : CFG.hub, CFG.bt_peer, CFG.wi, priv, FACE, SLEEP);
}

static void wifi_evt(void *a, esp_event_base_t base, int32_t id, void *d) {
    if (base == WIFI_EVENT && (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_DISCONNECTED)) esp_wifi_connect();
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) ESP_LOGI(TAG, "wifi up " IPSTR, IP2STR(&((ip_event_got_ip_t *)d)->ip_info.ip));
}

static void wifi_start(void) {
    esp_netif_init(); esp_event_loop_create_default(); esp_netif_create_default_wifi_sta();
    wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT(); esp_wifi_init(&ic);
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_evt, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_evt, NULL);
    wifi_config_t wc = {0};
    strncpy((char *)wc.sta.ssid, CFG.ssid, sizeof wc.sta.ssid); strncpy((char *)wc.sta.password, CFG.pass, sizeof wc.sta.password);
    wc.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    esp_wifi_set_mode(WIFI_MODE_STA); esp_wifi_set_config(WIFI_IF_STA, &wc);
    esp_wifi_start();
    esp_wifi_set_ps(WIFI_PS_NONE);        // audio both ways: no modem sleep latency
    // TX power left at default: 11/8 dBm made the mic socket drop (1006) more than it helped the bridge
}

// OTA safety: a new image that does not reach the feed within 60 s rolls back to the previous one
static void stack_report(void) {   // every task's unused stack (bytes) at 25 s and 55 s, to keep the stacks sized
    UBaseType_t n = uxTaskGetNumberOfTasks() + 4;
    TaskStatus_t *st = heap_caps_malloc(n * sizeof(TaskStatus_t), MALLOC_CAP_SPIRAM);
    if (!st) return;
    n = uxTaskGetSystemState(st, n, NULL);
    for (UBaseType_t i = 0; i < n; i++) ESP_LOGI(TAG, "stack %-16s prio %2u free %5u", st[i].pcTaskName, (unsigned)st[i].uxCurrentPriority, (unsigned)st[i].usStackHighWaterMark);
    heap_caps_free(st);
    ESP_LOGI(TAG, "stack report end, internal free %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}

static void rollback_guard(void *arg) {
    vTaskDelay(pdMS_TO_TICKS(25000)); stack_report();
    vTaskDelay(pdMS_TO_TICKS(30000)); stack_report();
    vTaskDelay(pdMS_TO_TICKS(5000));
    esp_ota_img_states_t st;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
        ESP_LOGE(TAG, "new image never reached the feed in 60 s: rolling back");
        esp_ota_mark_app_invalid_rollback_and_reboot();
    }
    vTaskDelete(NULL);
}

void app_main(void) {
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    cfg_load();
    UI_LOCK = xSemaphoreCreateMutex();
    orb_ui_init(&UI); orb_voice_init(&VOICE); os_face_init(); UI.lat = ORB_LATITUDE; UI.lon = ORB_LONGITUDE;
    UI.orb_window = 2 * CFG.wi;
    if (board_init() != ESP_OK) ESP_LOGE(TAG, "board init incomplete (see I2C scan above)");
    if (co5300_init() != ESP_OK) ESP_LOGE(TAG, "panel init failed");
    heap_mark("panel");
    bench();
    display_start();
    heap_mark("display");                      // boot logo right away; takes its DMA + band buffers from internal RAM first
    if (orb_render_init(CFG.wi)) ESP_LOGE(TAG, "renderer init failed (memory)");   // tables: internal RAM if left, else PSRAM
    RENDER_READY = true;
    heap_mark("renderer");
    wifi_start();
    heap_mark("wifi");
    if (ORB_VOICE_PORT && !STANDALONE()) audio_start();      // no voice server = the microphones are never switched on
    heap_mark("audio");
    feed_start();
    heap_mark("feed");
    display_spheres_start();
    heap_mark("spheres");
    xTaskCreatePinnedToCore(taps_task, "taps", 4096, NULL, 19, NULL, 0);   // above the render worker: 1 kHz sampling must not stall
    xTaskCreate(rollback_guard, "rbguard", 3072, NULL, 2, NULL);
    if (TOUCH_ON) touch_start();
    heap_mark("boot");
}
