// Glass orb firmware (Waveshare ESP32-S3-Touch-AMOLED-1.75), shared declarations.
// Pins from the board schematic's own pin table.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "driver/i2c_master.h"
#include "orb_ui.h"
#include "orb_state.h"
#include "orb_os.h"
#include "config.h"         // yours: copy include/config.example.h to include/config.h

#ifndef ORB_ROT180
#define ORB_ROT180 1        // the panel is mounted turned by 180 degrees
#endif

// ---- pins ----
#define PIN_QSPI_D0 4
#define PIN_QSPI_D1 5
#define PIN_QSPI_D2 6
#define PIN_QSPI_D3 7
#define PIN_QSPI_CLK 38
#define PIN_LCD_CS 12
#define PIN_LCD_TE 13
#define PIN_LCD_RST 39
#define PIN_TP_RST 40
#define PIN_I2C_SCL 14
#define PIN_I2C_SDA 15
#define PIN_I2S_MCLK 42
#define PIN_I2S_BCLK 9
#define PIN_I2S_WS 45
#define PIN_I2S_DIN 10      // ES7210 ASDOUT (mics in)
#define PIN_PA_CTRL 46      // speaker amp: no speaker in the orb, held off
#define PIN_IMU_INT2 21
#define PIN_BRIDGE_TX 43    // header "TXD" (U0TXD) -> QT Py STEMMA SDA (GPIO22). Console is on native USB, not here.

// ---- I2C addresses (7-bit) ----
#define I2C_AXP2101 0x34
#define I2C_QMI8658 0x6B
#define I2C_ES7210 0x40     // schematic: AD0/AD1 low, "0x40"
#define I2C_TCA9554 0x20

// ---- config (from config.h; NVS namespace "orb" keeps what changes at run time) ----
typedef struct {
    char ssid[33], pass[65];
    char room[24];          // the room name AND the speaker name this orb plays for
    char orb_id[24];        // e.g. "orb1"
    uint8_t key[32];        // this orb's HMAC key
    char player_key[48];    // voice server key
    uint8_t priv_key[64]; size_t priv_key_len;   // privacy UDP key
    char hub[40];           // hub address, empty = stand-alone
    char bt_peer[32];       // your speaker's Bluetooth name (sent to the bridge)
    int  wi;                // renderer internal size (OTA-flippable quality constant)
} orb_cfg_t;
extern orb_cfg_t CFG;
static inline bool STANDALONE(void) { return !CFG.hub[0]; }      // no hub in config.h: clock from the time server, no mics, no house data
extern uint32_t HUB_ALT;   // == HUB_ALT_ON -> this boot uses the other server (survives a restart, not a power cut)
#define HUB_ALT_ON 0x4F524232u

// ---- shared live state (UI fields are written by the feed/taps tasks under UI_LOCK, read by the display task) ----
extern orb_ui_t UI;
extern orb_voice_t VOICE;
extern SemaphoreHandle_t UI_LOCK;
extern volatile bool PRIVACY, FEED_OK, NIGHT, RENDER_READY;
// face picked by the feed ("face" message, kept in NVS: 0 auto = today's faces, 1 sky, 2 globe) and sleep dim (4 taps or
// the feed's "sleep" message, kept in NVS so a reboot or a feed reconnect never undoes it; nothing the feed sends by itself touches it)
enum { ORB_FACE_AUTO = 0, ORB_FACE_SKY, ORB_FACE_GLOBE, ORB_FACE_WORLD, ORB_FACE_HUB, ORB_FACE_AGENTS, ORB_FACE_MUSIC, ORB_FACE_HOUSE, ORB_FACE_TIMERS,
    ORB_FACE_CONTROLS = ORB_FACE_HUB + OS_DOCK, ORB_FACE_ALBUM, ORB_FACE_MOVIE, ORB_FACE_SPHERE0, ORB_FACE_REEL = ORB_FACE_HUB + OS_PAGES };      // sphere pack; REEL = the showreel picks (9 = the launcher, never a face)
static inline bool ORB_FACE_OK(int f) { return f >= ORB_FACE_AUTO && f <= ORB_FACE_REEL && f != ORB_FACE_HUB + OS_MENU; }
// HUB + page (orb_os.h); older firmware reads them as auto
extern volatile int FACE; extern volatile bool SLEEP, OTA_BUSY;
extern volatile float DISP_FPS;  extern volatile uint32_t DISP_FRAMES;
// perf instrumentation (root cause of the low frame rates): per-frame phase times over the last 10 s window, us
typedef struct { int frames, mode; float win_s, prep, render1, comp1, wait0, send, delay, w0busy, rot, cmd, dmawait; } orb_perf_t;
extern volatile orb_perf_t PERF; extern volatile uint8_t DISP_DBV;
extern volatile int64_t CO_T_ROT, CO_T_CMD, CO_T_DMAWAIT;   // co5300.c accumulators (us)
extern char BENCH[220];
extern volatile float RTB_CPX, RTB_LOAD; extern volatile int RTB_STK_INT;
extern volatile float SKY_PH_MS[3]; extern volatile int SKY_PH_N[3];           // the display's measured frame rate over the last 10 s (sent in the 30 s status)
void orb_set_face(int face);
void orb_set_sleep(bool on);
extern volatile bool TAPS_ON;
extern volatile int FAKE_TAP;       // board.c: cfg "fake_tap" injects one gesture through the real tap path (test)
extern int64_t TAPDIAG_UNTIL_MS;
extern int ORB_WORLD_X;             // orbcore/orb_globe.c: world-face test switches (cfg wx)    // board.c: 30-s tap/fps diag lines until then (cfg "diag": seconds)      // board.c: the feed's install gate for taps
extern volatile float TAP_THRESH;
extern volatile float MIC_RMS, OUT_RMS, BEAT;
extern volatile double ALARM_AT; extern volatile int ALARM_RAMP_S;   // sunrise alarm (epoch s, ramp length)
extern volatile double VOICE_T;          // when the last voice state arrived
extern double orb_now(void);           // seconds, monotonic-ish wall clock (set from the feed)

// board.c
extern i2c_master_bus_handle_t I2C_BUS;
esp_err_t board_init(void);
void board_scan(void);
esp_err_t imu_init(void);
bool imu_read(float *ax, float *ay, float *az);
void taps_task(void *arg);
// co5300.c
esp_err_t co5300_init(void);
void co5300_brightness(uint8_t v);
void co5300_power(bool on);
void co5300_window_send(int x0, int y0, int x1, int y1, const void *px, size_t bytes);   // async (DMA)
void co5300_window_send_turned(int x0, int y0, int x1, int y1, const void *px, size_t bytes);   // pixels already turned
void co5300_wait(void);
void co5300_wait_te(int timeout_ms);
// display.c
void display_start(void);
void display_spheres_start(void);      // once, after voice and feed: builds all space faces
extern volatile int SW_MS, SW_MAX;
void display_poke(void);              // something changed: draw now instead of at the next slow tick
// os_face.c (Orb OS)
struct cJSON;
extern orb_os_t OS; extern os_nav_t NAV;                 // under UI_LOCK
extern volatile bool VOICE_FAST, WORLD_FAST, TOUCH_ON; extern volatile uint8_t OVERLAY;      // OVERLAY: OV_*, kept in NVS
void os_face_init(void);
void os_face_cfg(const struct cJSON *o, double now);     // the "cfg" message's Orb OS keys; call with UI_LOCK held
int  orb_face_by_name(const char *name);                 // -1 = not a face
int  os_face_gesture(int g, bool busy, double now);      // a tap gesture the pages take; 1 = taken. UI_LOCK held
void os_face_tap_toast(int n, bool woke, bool alarm, double now);   // what the other gestures did. UI_LOCK held
void os_face_touch(int down, float x, float y);          // touch chip (touch.c)
void os_face_knob(int steps); void os_face_knob_press(void);        // Orb v2's knob: call these from its driver
void os_face_tick(double now);                           // launcher closes itself; UI_LOCK held
void touch_start(void);
// audio.c
void audio_start(void);
void audio_mute(bool mute);           // privacy: codec powered down, streams dropped
void bridge_send_peer(void);
void audio_flush(void);
// feed.c
void feed_start(void);
void feed_fetch_pic(int which, const char *name);  // 0 album cover, 1 movie: a 240 x 240 JPEG from the server's /art/ folder. UI_LOCK held
void feed_send_event(const char *json_fields);    // e.g. "\"t\":\"tap\",\"n\":2"
void privacy_apply(bool on, bool persist);
void ota_mark_ok_if_pending(void);
void audio_ws_check(void);
extern volatile uint32_t AU_CHUNKS, AU_UNDER, AU_LATE, AU_RESET, AU_UART_MAX_US, AU_DROP;
