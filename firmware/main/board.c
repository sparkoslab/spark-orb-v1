// Board bring-up: I2C bus, AXP2101 rails, QMI8658 accelerometer at 1 kHz, the tap task. Register values are from the
// AXP2101 / QMI8658A datasheets; every write is read back and logged, and board_scan() lists what answers, so the
// first USB boot shows at once if anything differs on the real board.
#include <string.h>
#include "esp_log.h"
#include "driver/gpio.h"
#include "orb_fw.h"
#include "orb_taps.h"

static const char *TAG = "board";
i2c_master_bus_handle_t I2C_BUS;
static i2c_master_dev_handle_t axp, imu;

static esp_err_t wr(i2c_master_dev_handle_t d, uint8_t reg, uint8_t v) { uint8_t b[2] = {reg, v}; return i2c_master_transmit(d, b, 2, 50); }
static esp_err_t rd(i2c_master_dev_handle_t d, uint8_t reg, uint8_t *v, size_t n) { return i2c_master_transmit_receive(d, &reg, 1, v, n, 50); }
static i2c_master_dev_handle_t dev(uint8_t addr, uint32_t hz) {
    i2c_device_config_t c = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = addr, .scl_speed_hz = hz};
    i2c_master_dev_handle_t h = NULL; i2c_master_bus_add_device(I2C_BUS, &c, &h); return h;
}

void board_scan(void) {
    char s[160] = ""; int n = 0;
    for (uint8_t a = 0x08; a < 0x78; a++) if (i2c_master_probe(I2C_BUS, a, 20) == ESP_OK) n += snprintf(s + n, sizeof s - n, " 0x%02X", a);
    ESP_LOGI(TAG, "I2C answers:%s (expect AXP2101 0x34, ES8311 0x18, ES7210 0x40, QMI8658 0x6B, RTC 0x51, TCA9554 0x2x, touch 0x5A)", s);
}

static esp_err_t axp_init(void) {
    axp = dev(I2C_AXP2101, 400000);
    uint8_t id = 0; if (rd(axp, 0x03, &id, 1) != ESP_OK) { ESP_LOGE(TAG, "AXP2101 not answering"); return ESP_FAIL; }
    ESP_LOGI(TAG, "AXP2101 chip id 0x%02X (expect 0x4A)", id);
    // rail voltages from the schematic's rail table: ALDO1 3.3, ALDO2 3.3, ALDO3 3.0, ALDO4 1.8, BLDO1 1.2, BLDO2 2.8 (0.5 V + 0.1 V/step)
    const uint8_t regs[6] = {0x92, 0x93, 0x94, 0x95, 0x96, 0x97}, val[6] = {28, 28, 25, 13, 7, 23};
    for (int i = 0; i < 6; i++) wr(axp, regs[i], val[i]);
    uint8_t en = 0; rd(axp, 0x90, &en, 1); wr(axp, 0x90, en | 0x3F);     // ALDO1-4 + BLDO1-2 on, CPUSLDO/DLDO1 untouched
    uint8_t chk = 0; rd(axp, 0x90, &chk, 1); ESP_LOGI(TAG, "AXP2101 LDO enable 0x%02X -> 0x%02X", en, chk);
    // VBUS present -> on (default); the PWR key is left at its default so a long press can still power off on the bench
    return ESP_OK;
}

esp_err_t imu_init(void) {
    imu = dev(I2C_QMI8658, 400000);
    uint8_t who = 0; if (rd(imu, 0x00, &who, 1) != ESP_OK) { ESP_LOGE(TAG, "QMI8658 not answering"); return ESP_FAIL; }
    wr(imu, 0x60, 0xB0); vTaskDelay(pdMS_TO_TICKS(20));                // soft reset
    wr(imu, 0x02, 0x40);                                                // CTRL1: register auto-increment, little endian
    wr(imu, 0x03, (0x2 << 4) | 0x3);                                    // CTRL2: accel +-8 g, ODR 1000 Hz
    wr(imu, 0x06, 0x00);                                                // CTRL5: accel LPF off (the tap band is 150-400 Hz)
    wr(imu, 0x08, 0x01);                                                // CTRL7: accel on, gyro off
    uint8_t c2 = 0; rd(imu, 0x03, &c2, 1);
    ESP_LOGI(TAG, "QMI8658 who 0x%02X (expect 0x05), CTRL2 0x%02X", who, c2);
    return who == 0x05 ? ESP_OK : ESP_FAIL;
}

bool imu_read(float *ax, float *ay, float *az) {
    uint8_t b[6]; if (rd(imu, 0x35, b, 6) != ESP_OK) return false;
    const float s = 1.f / 4096.f;                                       // +-8 g
    *ax = (int16_t)(b[0] | b[1] << 8) * s; *ay = (int16_t)(b[2] | b[3] << 8) * s; *az = (int16_t)(b[4] | b[5] << 8) * s;
    return true;
}

esp_err_t board_init(void) {
    gpio_config_t pa = {.pin_bit_mask = 1ULL << PIN_PA_CTRL, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&pa); gpio_set_level(PIN_PA_CTRL, 0);                   // no speaker in the orb
    i2c_master_bus_config_t bc = {.i2c_port = I2C_NUM_0, .sda_io_num = PIN_I2C_SDA, .scl_io_num = PIN_I2C_SCL,
                                  .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7, .flags.enable_internal_pullup = true};
    ESP_ERROR_CHECK(i2c_new_master_bus(&bc, &I2C_BUS));
    board_scan();
    esp_err_t a = axp_init(), b = imu_init();
    return a == ESP_OK && b == ESP_OK ? ESP_OK : ESP_FAIL;
}

// 1 kHz accelerometer -> tap gestures. 1 = pause/play, 2 = stop talking / snooze, 3 = night light , 4 = sleep dim
// Gates (loose boards on the bench sent pause taps): taps count only while the feed says this orb is installed
// (TAPS_ON, off at every boot), after STILL_MS with the tilt steady (the assembled orb sits still on its pad), with
// the feed's threshold (TAP_THRESH, damped through dome + pad), and at most one gesture per COOLDOWN_MS
#define STILL_MS 3000
#define STILL_DEG 25.f        // was 0.5 deg; the mounted orb rocks 4-13 deg on its pad when tapped
#define COOLDOWN_MS 2200      // a firm tap rings on in the glass; at 1.5 s the bounce could wake what the tap had just dimmed
volatile bool TAPS_ON = false;
volatile int FAKE_TAP = 0;
volatile float TAP_THRESH = 0.22f;
// Tap diagnostics: every 30 s while anything moved, and every 5 min regardless, one line
// to the feed. It goes out as an "ota" event so the hub just prints it.
static orb_taps_t *DG_T; static float DG_PEAK; static int DG_BURSTS, DG_GEST, DG_OFF, DG_PRIV, DG_STILL, DG_COOL, DG_FAILS, DG_LASTG;
int64_t TAPDIAG_UNTIL_MS;
static void tapdiag_send(int64_t ms) {
    char ev[200]; snprintf(ev, sizeof ev, "\"t\":\"ota\",\"d\":\"on%d pk%.2f b%d g%d lg%d dr%d/%d/%d L%d R%d V%d md%.1f ov%d sl%d dbv%u m%d fc%d fps%.0f fr%lu sw%d/%d ps%u\"",
             TAPS_ON, DG_PEAK, DG_BURSTS, DG_GEST, DG_LASTG, DG_STILL, DG_COOL, DG_OFF + DG_PRIV, DG_T->rj_long, DG_T->rj_rumble, DG_T->rj_veto, DG_T->mx_dev, OVERLAY, SLEEP, (unsigned)DISP_DBV, (int)UI.mode, FACE, (double)DISP_FPS, (unsigned long)DISP_FRAMES, SW_MS, SW_MAX, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024)); SW_MAX = 0;
    DG_T->rj_long = DG_T->rj_rumble = DG_T->rj_veto = 0; DG_T->mx_len = DG_T->mx_dev = 0;
    feed_send_event(ev);
    snprintf(ev, sizeof ev, "\"t\":\"ota\",\"d\":\"pf m%d %.0ffps prep%.1f draw%.1f wait%.1f send%.1f dma%.1f idle%.1f w0 %.1f heap%u low%u big%u\"", PERF.mode, (double)DISP_FPS, PERF.prep / 1e3, PERF.comp1 / 1e3, PERF.wait0 / 1e3, PERF.send / 1e3, PERF.dmawait / 1e3, PERF.delay / 1e3, PERF.w0busy / 1e3,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));      // where a frame's time goes, in ms
    if (ms / 1000 < TAPDIAG_UNTIL_MS / 1000) feed_send_event(ev);
    DG_PEAK = 0; DG_BURSTS = DG_GEST = DG_OFF = DG_PRIV = DG_STILL = DG_COOL = DG_FAILS = 0; (void)ms;
}
void taps_task(void *arg) {
    static orb_taps_t T; orb_taps_init(&T); DG_T = &T;
    int64_t dg_last = 0, dg_beat = 0;
    TickType_t last = xTaskGetTickCount();
    int fails = 0; int64_t ms = 0, still_since = 0, last_gesture = -COOLDOWN_MS; bool gest_still = false;
    for (;;) {
        vTaskDelayUntil(&last, 1);                                      // CONFIG_FREERTOS_HZ=1000
        float x, y, z;
        if (!imu_read(&x, &y, &z)) { DG_FAILS++; if (++fails == 1000) ESP_LOGE(TAG, "IMU reads failing"); continue; }
        fails = 0; ms++;
        T.hp_thresh_g = TAP_THRESH;
        int was = T.in_burst;
        int g = orb_taps_feed(&T, x, y, z);
        if (T.env > DG_PEAK) DG_PEAK = T.env;
        if (T.in_burst && !was) { DG_BURSTS++; if (!T.count && !T.npend) gest_still = ms - still_since >= STILL_MS; }
        int64_t wall = esp_timer_get_time() / 1000;
        if ((ms - dg_last >= 30000 && (DG_PEAK >= 0.08f || DG_BURSTS || DG_GEST || DG_OFF || wall < TAPDIAG_UNTIL_MS)) || ms - dg_beat >= 300000) { tapdiag_send(ms); dg_last = ms; dg_beat = ms; }
        // moved (handled, picked up, set down); a tap's own ringing is left out, as the detector does
        if (!orb_taps_busy(&T) && orb_taps_tilt(&T) > STILL_DEG) still_since = ms;
        if (!g && FAKE_TAP) { g = FAKE_TAP; FAKE_TAP = 0; gest_still = true; ESP_LOGW(TAG, "fake tap %d (cfg)", g); }
        if (!g) continue;
        DG_GEST++; DG_LASTG = g;
        if (!TAPS_ON) DG_OFF++; else if (PRIVACY) DG_PRIV++; else if (!gest_still) DG_STILL++; else if (ms - last_gesture < COOLDOWN_MS) DG_COOL++;
        if (!TAPS_ON || PRIVACY || !gest_still || ms - last_gesture < COOLDOWN_MS) {
            ESP_LOGI(TAG, "tap gesture %d dropped (%s)", g, !TAPS_ON ? "taps off: orb not installed" : PRIVACY ? "privacy" :
                     !gest_still ? "not still" : "cooldown");
            continue;
        }
        last_gesture = ms;
        double now = orb_now();
        // sleep dim: 1 tap (or 4) dims; while dim any gesture only wakes (orb_tap_sleep_step in orb_taps.h).
        bool woke, sl = SLEEP, busy = UI.mode == ORB_MODE_VOICE || UI.mode == ORB_MODE_SUNRISE, alarm = UI.mode == ORB_MODE_SUNRISE;
        // taps never change the face: os_face_gesture takes none of them
        xSemaphoreTake(UI_LOCK, portMAX_DELAY); int taken = !sl && os_face_gesture(g, busy, now); xSemaphoreGive(UI_LOCK);
        if (taken) {
            char ev[96]; snprintf(ev, sizeof ev, "\"t\":\"tap\",\"n\":0,\"woke\":0,\"g\":%d,\"face\":%d", g, FACE); feed_send_event(ev); display_poke();
            continue;
        }
        int n = orb_tap_sleep_step(g, busy, &sl, &woke);
        orb_set_sleep(sl);
        xSemaphoreTake(UI_LOCK, portMAX_DELAY);
        UI.ripple_t0 = now;
        if (n == 3) { NIGHT = !NIGHT; }
        if (g == 2 && busy && UI.mode == ORB_MODE_SUNRISE) ALARM_AT += 540;   // snooze at once (9 min); the feed moves the house alarm too
        os_face_tap_toast(n, woke, alarm, now);
        xSemaphoreGive(UI_LOCK);
        if (g == 2 && busy) audio_flush();                                     // stop talking: silent at once
        char ev[112]; snprintf(ev, sizeof ev, "\"t\":\"tap\",\"n\":%d,\"woke\":%d,\"night\":%s,\"sleep\":%s", n, woke ? g : 0, NIGHT ? "true" : "false", SLEEP ? "true" : "false");
        feed_send_event(ev); display_poke();
        ESP_LOGI(TAG, "tap gesture %d", g);
    }
}
