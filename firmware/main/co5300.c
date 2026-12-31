// CO5300 466x466 AMOLED over QSPI at 40 MHz (datasheet TSCYC write >= 20 ns = 50 MHz max; the S3 SPI master gives
// 40 or 80, so 40). Command framing as the SH8601 family: 1-line opcode 0x02 + register for parameters, 0x32 + RAMWR
// with 4-line pixel data. RGB565, pixels sent big-endian. Column offset 6 on this panel (Waveshare's 1.75 setting).
#include <string.h>
#include "esp_log.h"
#include "esp_check.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_intr_types.h"
#include "esp_lcd_panel_io.h"
#include "esp_heap_caps.h"
#include "orb_fw.h"
#include "esp_timer.h"
volatile int64_t CO_T_ROT, CO_T_CMD, CO_T_DMAWAIT;

#define CO5300_HZ (40 * 1000 * 1000)
#define CO5300_X_GAP 6
#define CO5300_Y_GAP 0
#define MAX_TX (ORB_PANEL * 36 * 2)
static const char *TAG = "co5300";
static esp_lcd_panel_io_handle_t io;
static SemaphoreHandle_t done, te;
static volatile int inflight;

static bool on_done(esp_lcd_panel_io_handle_t h, esp_lcd_panel_io_event_data_t *e, void *u) {
    BaseType_t w = pdFALSE; inflight = 0; xSemaphoreGiveFromISR(done, &w); return w == pdTRUE;
}
static void IRAM_ATTR on_te(void *a) { BaseType_t w = pdFALSE; xSemaphoreGiveFromISR(te, &w); if (w) portYIELD_FROM_ISR(); }

static esp_err_t cmd(uint8_t reg, const uint8_t *p, size_t n) {
    return esp_lcd_panel_io_tx_param(io, (0x02u << 24) | ((uint32_t)reg << 8), p, n);
}

void co5300_brightness(uint8_t v) { cmd(0x51, &v, 1); }
void co5300_power(bool on) {
    if (on) { cmd(0x11, NULL, 0); vTaskDelay(pdMS_TO_TICKS(120)); cmd(0x29, NULL, 0); }   // same 120 ms as init
    else { cmd(0x28, NULL, 0); cmd(0x10, NULL, 0); }
}

void co5300_wait(void) { if (inflight) { int64_t a = esp_timer_get_time(); xSemaphoreTake(done, pdMS_TO_TICKS(100)); CO_T_DMAWAIT += esp_timer_get_time() - a; } }
void co5300_wait_te(int ms) { xSemaphoreTake(te, 0); xSemaphoreTake(te, pdMS_TO_TICKS(ms)); }

// window [x0,x1] x [y0,y1] inclusive; x0 even and width even (the controller writes column pairs)
static void put(int x0, int y0, int x1, int y1, const void *px, size_t bytes);
void co5300_window_send(int x0, int y0, int x1, int y1, const void *px, size_t bytes) {
    co5300_wait();
#if ORB_ROT180   // Reversing the packed block + mirroring the window = 180 deg turn.
    int64_t ta = esp_timer_get_time();
    { uint32_t *q = (uint32_t *)px; size_t n = bytes / 4;           // whole 32-bit words (2 px), halves swapped: ~2x fewer steps
      for (size_t i = 0, j = n - 1; i < j; i++, j--) { uint32_t a = q[i], b2 = q[j]; q[i] = (b2 >> 16) | (b2 << 16); q[j] = (a >> 16) | (a << 16); }
      if (n & 1) { uint32_t a = q[n / 2]; q[n / 2] = (a >> 16) | (a << 16); } }
    CO_T_ROT += esp_timer_get_time() - ta;
#endif
    put(x0, y0, x1, y1, px, bytes);
}
// the drawing code already wrote the block turned by 180 degrees; only the window is mirrored
void co5300_window_send_turned(int x0, int y0, int x1, int y1, const void *px, size_t bytes) { co5300_wait(); put(x0, y0, x1, y1, px, bytes); }

static void put(int x0, int y0, int x1, int y1, const void *px, size_t bytes) {
#if ORB_ROT180
    { int t0 = x0; x0 = ORB_PANEL - 1 - x1; x1 = ORB_PANEL - 1 - t0;
      t0 = y0; y0 = ORB_PANEL - 1 - y1; y1 = ORB_PANEL - 1 - t0; }
#endif
    x0 += CO5300_X_GAP; x1 += CO5300_X_GAP; y0 += CO5300_Y_GAP; y1 += CO5300_Y_GAP;
    uint8_t c[4] = {x0 >> 8, x0 & 0xFF, x1 >> 8, x1 & 0xFF}, r[4] = {y0 >> 8, y0 & 0xFF, y1 >> 8, y1 & 0xFF};
    int64_t tc = esp_timer_get_time();
    cmd(0x2A, c, 4); cmd(0x2B, r, 4);
    inflight = 1; xSemaphoreTake(done, 0);
    esp_lcd_panel_io_tx_color(io, (0x32u << 24) | (0x2Cu << 8), px, bytes);
    CO_T_CMD += esp_timer_get_time() - tc;
}

esp_err_t co5300_init(void) {
    done = xSemaphoreCreateBinary(); te = xSemaphoreCreateBinary();
    gpio_config_t rst = {.pin_bit_mask = 1ULL << PIN_LCD_RST, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&rst);
    gpio_set_level(PIN_LCD_RST, 0); vTaskDelay(pdMS_TO_TICKS(10)); gpio_set_level(PIN_LCD_RST, 1); vTaskDelay(pdMS_TO_TICKS(120));
    spi_bus_config_t bus = {.data0_io_num = PIN_QSPI_D0, .data1_io_num = PIN_QSPI_D1, .sclk_io_num = PIN_QSPI_CLK,
                            .data2_io_num = PIN_QSPI_D2, .data3_io_num = PIN_QSPI_D3, .max_transfer_sz = MAX_TX,
                            .flags = SPICOMMON_BUSFLAG_QUAD,
                            // ESP-IDF 5.4.2's bus lock (spi_bus_lock.c) loses the wake-up when a task asks for the bus
                            // while the "transfer done" interrupt is still finishing on the OTHER core, and the task then sleeps forever.
                            // Turned windows ask within microseconds of that interrupt (the old path spent ~0.3 ms rotating first). On the
                            // display task's own core the interrupt always finishes before the task runs again, so they cannot overlap.
                            .isr_cpu_id = ESP_INTR_CPU_AFFINITY_1};
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO), TAG, "spi bus");
    esp_lcd_panel_io_spi_config_t ioc = {.cs_gpio_num = PIN_LCD_CS, .dc_gpio_num = -1, .spi_mode = 0, .pclk_hz = CO5300_HZ,
                                         .trans_queue_depth = 4, .on_color_trans_done = on_done, .lcd_cmd_bits = 32, .lcd_param_bits = 8,
                                         .flags.quad_mode = true};
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &ioc, &io), TAG, "panel io");
    cmd(0x11, NULL, 0); vTaskDelay(pdMS_TO_TICKS(120));               // sleep out
    uint8_t v;
    v = 0x80; cmd(0xC4, &v, 1);                                        // QSPI interface mode
    v = 0x55; cmd(0x3A, &v, 1);                                        // RGB565
    v = 0x00; cmd(0x35, &v, 1);                                        // tearing effect on (V-blank), pacing the frames
    v = 0x20; cmd(0x53, &v, 1);                                        // brightness control on
    v = 0x00; cmd(0x51, &v, 1);                                        // start dark, the display task fades up
    v = 0xFF; cmd(0x63, &v, 1);                                        // HBM brightness ceiling
    // clear the whole panel to black once; afterwards only the visible disc is ever written
    uint16_t *z = heap_caps_calloc(ORB_PANEL * 18, 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    for (int y = 0; y < ORB_PANEL; y += 18) { int y1 = y + 17 < ORB_PANEL - 1 ? y + 17 : ORB_PANEL - 1; co5300_window_send(0, y, ORB_PANEL - 1, y1, z, (size_t)(y1 - y + 1) * ORB_PANEL * 2); }
    co5300_wait(); vTaskDelay(1); heap_caps_free(z);                    // this runs on core 0: let the last interrupt finish (see isr_cpu_id)
    cmd(0x29, NULL, 0);                                                // display on
    gpio_config_t tc = {.pin_bit_mask = 1ULL << PIN_LCD_TE, .mode = GPIO_MODE_INPUT, .intr_type = GPIO_INTR_POSEDGE};
    gpio_config(&tc); gpio_install_isr_service(0); gpio_isr_handler_add(PIN_LCD_TE, on_te, NULL);
    ESP_LOGI(TAG, "CO5300 up: QSPI %d MHz, 466x466 RGB565, x gap %d", CO5300_HZ / 1000000, CO5300_X_GAP);
    return ESP_OK;
}
