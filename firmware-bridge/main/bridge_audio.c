// Bridge audio: UART frames from the orb (GPIO22 = the STEMMA QT SDA pin, 2 Mbit/s) -> mono ring -> A2DP source stereo.
// Clock drift between the orb's 10 ms pacing and the Bluetooth clock is absorbed here: the ring is held near 60 ms
// by dropping or repeating one sample in 400 when it drifts outside 30-120 ms (inaudible). -60 dBFS TPDF dither is
// always added so the speaker never sees digital silence (its auto-off timer).
#include <string.h>
#include <strings.h>
#include "esp_log.h"
#include "nvs.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "bridge_audio.h"
#include "orb_proto.h"

static const char *TAG = "bridge";
#define UARTN UART_NUM_1
#define PIN_RX 22
#define RING 16384                     // 0.37 s; a power of two so the free-running counters wrap cleanly
#define TARGET_LO (44100 * 30 / 1000)
#define TARGET_HI (44100 * 120 / 1000)
#define START_FILL (44100 * 40 / 1000)
static int16_t ring[RING]; static volatile uint32_t w, r;
static volatile int running, flush_req; static volatile uint16_t gain_q8 = 256;   // flush only by bridge_fill (the consumer)
static uint32_t rng = 0x1234567;
static uint32_t frames, bad, lost;

void bridge_load_peer(char *name, size_t cap) {
    nvs_handle_t h; size_t n = cap;
    if (nvs_open("bridge", NVS_READONLY, &h) == ESP_OK) { nvs_get_str(h, "peer", name, &n); nvs_close(h); }
}
bool bridge_load_peer_bda(uint8_t bda[6]) {
    nvs_handle_t h; size_t n = 6; bool ok = false;
    if (nvs_open("bridge", NVS_READONLY, &h) == ESP_OK) { ok = nvs_get_blob(h, "bda", bda, &n) == ESP_OK && n == 6; nvs_close(h); }
    return ok;
}
void bridge_save_peer_bda(const uint8_t bda[6]) {
    nvs_handle_t h; if (nvs_open("bridge", NVS_READWRITE, &h) == ESP_OK) { nvs_set_blob(h, "bda", bda, 6); nvs_commit(h); nvs_close(h); }
}
// the orb names the speaker; a different name than the stored one = forget the old address and rediscover
static void set_peer(const char *name) {
    char cur[32] = "My Speaker"; bridge_load_peer(cur, sizeof cur);
    if (!strcasecmp(cur, name)) return;
    nvs_handle_t h;
    if (nvs_open("bridge", NVS_READWRITE, &h) == ESP_OK) { nvs_set_str(h, "peer", name); nvs_erase_key(h, "bda"); nvs_commit(h); nvs_close(h); }
    ESP_LOGW(TAG, "speaker changed '%s' -> '%s': restarting to pair with it", cur, name);
    vTaskDelay(pdMS_TO_TICKS(200)); esp_restart();
}

static inline int16_t dither(void) {
    rng = rng * 1664525u + 1013904223u; int a = (int)((rng >> 16) & 31); rng = rng * 1664525u + 1013904223u; int b = (int)((rng >> 16) & 31);
    return (int16_t)(a - b);                                         // TPDF, +-31 LSB peak ~ -60 dBFS
}

void bridge_fill(int16_t *st, int n) {
    if (flush_req) { flush_req = 0; r = w; running = 0; }
    uint32_t have = w - r;                                             // after the flush, so a flush never looks like an underrun
    if (!running && have >= START_FILL) running = 1;
    static int drift_ctr;
    for (int i = 0; i < n; i++) {
        int32_t v = 0;
        if (running && w != r) {
            v = ring[r & (RING - 1)]; r++;
            have = w - r;
            if (++drift_ctr >= 400) {
                drift_ctr = 0;
                if (have > TARGET_HI && w != r) r++;                   // drop one
                else if (have < TARGET_LO && r > 0) r--;               // repeat one
            }
            v = (v * gain_q8) >> 8; if (v > 32767) v = 32767; if (v < -32768) v = -32768;
        } else if (running) { running = 0; lost++; }
        int16_t s = (int16_t)(v + dither());
        st[i * 2] = s; st[i * 2 + 1] = s;
    }
}

static void rx_task(void *a) {
    static orb_uart_rx_t rx; static uint8_t buf[1024];
    int64_t t0 = 0;
    for (;;) {
        int n = uart_read_bytes(UARTN, buf, sizeof buf, pdMS_TO_TICKS(50));
        for (int i = 0; i < n; i++) {
            if (!orb_uart_rx_byte(&rx, buf[i])) continue;
            frames++;
            switch (rx.type) {
            case ORB_U_PCM: {
                const int16_t *p = (const int16_t *)rx.pl; int k = rx.len / 2;
                for (int j = 0; j < k; j++) { if (w - r < RING) ring[w++ & (RING - 1)] = p[j]; }
                break;
            }
            case ORB_U_FLUSH: flush_req = 1; break;
            case ORB_U_GAIN: if (rx.len == 2) gain_q8 = (uint16_t)(rx.pl[0] | rx.pl[1] << 8); break;
            case ORB_U_PEER: if (rx.len > 0 && rx.len < 32) { char nm[32]; memcpy(nm, rx.pl, rx.len); nm[rx.len] = 0; set_peer(nm); } break;
            default: break;
            }
        }
        bad = rx.bad_crc;
        if (++t0 % 1200 == 0) ESP_LOGI(TAG, "uart frames %lu, bad crc %lu, underruns %lu, ring %lu ms", (unsigned long)frames, (unsigned long)bad,
                                      (unsigned long)lost, (unsigned long)((w - r) * 1000 / 44100));
    }
}

void bridge_audio_start(void) {
    uart_config_t c = {.baud_rate = 2000000, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE, .stop_bits = UART_STOP_BITS_1,
                       .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT};
    uart_driver_install(UARTN, 16384, 0, 0, NULL, 0);
    uart_param_config(UARTN, &c);
    uart_set_pin(UARTN, UART_PIN_NO_CHANGE, PIN_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_pullup_en(PIN_RX);                                           // idle-high line even before the orb drives it
    xTaskCreatePinnedToCore(rx_task, "orb_rx", 6144, NULL, 15, NULL, 1);
    ESP_LOGI(TAG, "listening to the orb on GPIO%d at 2 Mbit/s", PIN_RX);
}
