// On-orb faces in the Spark black-glass style: pure black, the Spark logo, the voice orb,
// everything else thin glass hairlines + faint inner glow, colour only as a glass tint, all inside the 0.90 radius
// the dome shows. Portable: the firmware calls it per panel band, the simulator per frame.
#pragma once
#include <stdint.h>

#define ORB_PANEL 466
#define ORB_VIS_R 207            // panel px: the lit radius the 60 mm dome shows (r 19.7 mm)

typedef enum {
    ORB_MODE_DARK = 0,           // privacy / feed lost: all black (panel also switched off by the firmware)
    ORB_MODE_BOOT,               // Spark logo, steady
    ORB_MODE_IDLE,               // glance face, or the breathing logo in quiet hours / with no glance data yet
    ORB_MODE_VOICE,              // the Spark voice orb (on / hearing / thinking / speaking)
    ORB_MODE_NIGHT,              // night light: cool-white disc
    ORB_MODE_SUNRISE,            // sunrise alarm ramp
    ORB_MODE_SKY,                // the real sky above the house (orb_sky.c), chosen with the feed's "face" message
    ORB_MODE_GLOBE,              // dotted glass globe (orb_globe.c)
    ORB_MODE_SLEEP,              // sleep dim: the clock only, faint, panel at its floor
    ORB_MODE_WORLD,              // the dash (time, weather, rotating lines) floating in the middle of the turning globe
} orb_mode_t;

// sleep dim: CO5300 datasheet V0.01 p.184, WRDISBV (51h): DBV 00h = 0/256 = 0 % (black), 01h = 2/256 = 0.78 %, the
// lowest level that still lights. The sleep face is the only thing drawn, at ORB_SLEEP_GAIN of full pixel level.
#define ORB_DBV_FLOOR 1
#define ORB_SLEEP_GAIN .55f

typedef enum { ORB_SCENE_DEFAULT = 0, ORB_SCENE_THEATER, ORB_SCENE_MUSIC } orb_scene_t;

typedef enum {
    ORB_ALERT_NONE = 0, ORB_ALERT_PORCH, ORB_ALERT_DELIVERY, ORB_ALERT_PRINTER, ORB_ALERT_ETA, ORB_ALERT_INFO,
    ORB_ALERT_FIRE, ORB_ALERT_INTRUDER,
} orb_alert_t;

typedef struct {
    orb_mode_t mode;
    int orb_window;              // panel px spanned by the internal orb image (2 x internal size)
    orb_scene_t scene;
    // glance (pushed by the hub; the clock itself ticks locally)
    int have_glance, quiet;      // quiet = night hours: breathing logo only, dim
    char clock[8];               // "10:42"
    char weather[40];            // "54°  rain"
    char line3[48];              // "alarm 6:30 · 7h 48m" / "timer 4:12"
    float ring_frac;             // 0..1 alarm/timer arc, <0 = no arc
    // now playing
    int np_on;
    const uint16_t *art; int art_w;   // RGB565 (native order) square image, or NULL
    char np_title[48], np_artist[48];
    float beat;                  // 0..1, drives the ring glow (never the art)
    // alert
    orb_alert_t alert; char alert_text[48];
    const uint16_t *alert_img; int alert_img_w;
    double alert_t0;             // house-wide epoch so every node pulses in sync
    // sunrise / night light
    float sunrise;               // 0..1 ramp position
    float night_level;           // 0..1
    // one-shot effects (time stamps on the same clock as `now`)
    double flash_t0, ripple_t0;
    float bright;                // global scale 0..1
    float vis_r;                 // clip radius (panel px); ORB_VIS_R on the orb, larger only for test geometry
    char dash[4][44]; int ndash; // extra dash lines from the house (cfg "dash"), rotated under the weather
    double lat, lon;             // house position for the sky face (deg, east +), from config.h
} orb_ui_t;

void orb_ui_init(orb_ui_t *ui);
// Compose panel rows [Y0,Y1) for `now` (seconds). orb_img = the renderer's internal image (wi x wi rgb24) or NULL.
void orb_ui_compose_rgb888(const orb_ui_t *ui, const uint8_t *orb_img, int wi, int Y0, int Y1, uint8_t *out, double now);
// Same into RGB565 big-endian (the CO5300's byte order on the QSPI bus), ready for DMA.
void orb_ui_compose_rgb565be(const orb_ui_t *ui, const uint8_t *orb_img, int wi, int Y0, int Y1, uint16_t *out, double now);
// once per frame before composing (sky/globe build their per-frame star/dot lists; other modes: nothing)
void orb_ui_prepare(const orb_ui_t *ui, double now);
extern volatile int64_t ORB_CS_ROW_US, ORB_CS_CONV_US, ORB_CS_CLR_US;
// true while something on screen moves (lets the firmware drop to a low frame rate on a static face)
int orb_ui_animating(const orb_ui_t *ui, double now);
// the World dash as sparse rows of lit pixels (light x 170), for the fast World path (nx_world.c)
#define ORB_WORLD_LAYERS 6
typedef struct { uint16_t x; uint8_t r, g, b; } orb_wpx_t;
void orb_ui_world_cache(const orb_ui_t *ui, double now);
const orb_wpx_t *orb_ui_world_row(int layer, int y, int *n, float *a);
