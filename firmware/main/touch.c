// The panel's touch chip (CST9217, I2C 0x5A), for Orb v2. OFF unless cfg {"touch":true} was sent: a v1 orb has
// 28 mm of solid glass over the panel, a finger can't reach it. NOT TESTED ON HARDWARE YET: the register use follows the
// maker's public driver (point report at 0xD000, 0xAB = valid / acknowledge).
#include "esp_log.h"
#include "driver/gpio.h"
#include "orb_fw.h"
static const char *TAG = "touch";
static i2c_master_dev_handle_t tp;

static void touch_task(void *a) {
    int was = 0, fails = 0; float x = 233, y = 233;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(was ? 16 : 30));
        uint8_t reg[2] = {0xD0, 0x00}, ack[3] = {0xD0, 0x00, 0xAB}, d[10] = {0}; int down = 0;
        if (i2c_master_transmit_receive(tp, reg, 2, d, sizeof d, 20) != ESP_OK) { if (++fails > 200) { ESP_LOGE(TAG, "touch chip not answering: off"); vTaskDelete(NULL); } continue; }
        fails = 0;
        if (d[6] == 0xAB) {
            i2c_master_transmit(tp, ack, 3, 20);
            if ((d[5] & 0x7F) >= 1 && (d[0] & 0x0F) == 0x06) {
                int px = d[1] << 4 | d[3] >> 4, py = d[2] << 4 | (d[3] & 0x0F);
                if (px < ORB_PANEL && py < ORB_PANEL) {
                    down = 1; x = px; y = py;
#if ORB_ROT180
                    x = ORB_PANEL - 1 - x; y = ORB_PANEL - 1 - y;
#endif
                }
            }
        }
        if (down || was) os_face_touch(down, x, y);
        was = down;
    }
}
void touch_start(void) {
    gpio_config_t rst = {.pin_bit_mask = 1ULL << PIN_TP_RST, .mode = GPIO_MODE_OUTPUT}; gpio_config(&rst);
    gpio_set_level(PIN_TP_RST, 0); vTaskDelay(pdMS_TO_TICKS(10)); gpio_set_level(PIN_TP_RST, 1); vTaskDelay(pdMS_TO_TICKS(60));
    i2c_device_config_t c = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = 0x5A, .scl_speed_hz = 400000};
    if (i2c_master_bus_add_device(I2C_BUS, &c, &tp) != ESP_OK) { ESP_LOGE(TAG, "no touch device"); return; }
    xTaskCreatePinnedToCore(touch_task, "touch", 4096, NULL, 6, NULL, 0);
}
