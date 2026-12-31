// Generated data, do not edit. Sources and licenses: THIRD_PARTY.md
#pragma once
#include <stdint.h>
typedef struct { uint16_t cp; int16_t xoff, yoff; uint8_t w, h, adv; uint32_t off; } nx_glyph_t;
typedef struct { const nx_glyph_t *g; int n; int ascent, descent; const uint8_t *bits; } nx_font_t;   // g sorted by cp
extern const nx_font_t NX_CLOCK;
extern const nx_font_t NX_NUM;
extern const nx_font_t NX_HEAD;
extern const nx_font_t NX_BODY;
extern const nx_font_t NX_CAP;
extern const nx_font_t NX_ICON_L;
extern const nx_font_t NX_ICON_M;
extern const nx_font_t NX_ICON_S;
#define IC_HOUSE "\xef\x80\x95"
#define IC_ROBOT "\xef\x95\x84"
#define IC_MUSIC "\xef\x80\x81"
#define IC_CUBE "\xef\x86\xb2"
#define IC_SERVER "\xef\x88\xb3"
#define IC_CLOCK "\xef\x80\x97"
#define IC_MOON "\xef\x86\x86"
#define IC_SUN "\xef\x86\x85"
#define IC_BULB "\xef\x83\xab"
#define IC_VOLUME "\xef\x80\xa8"
#define IC_PLAY "\xef\x81\x8b"
#define IC_PAUSE "\xef\x81\x8c"
#define IC_NEXT "\xef\x81\x91"
#define IC_PREV "\xef\x81\x88"
#define IC_MIC "\xef\x84\xb0"
#define IC_BELL "\xef\x83\xb3"
#define IC_BOLT "\xef\x83\xa7"
#define IC_DOOR "\xef\x94\xaa"
#define IC_VIDEO "\xef\x80\xbd"
#define IC_SNOW "\xef\x8b\x9c"
#define IC_TIMER "\xef\x8b\xb2"
#define IC_GLOBE "\xef\x82\xac"
#define IC_STAR "\xef\x80\x85"
#define IC_CHECK "\xef\x80\x8c"
#define IC_WARN "\xef\x81\xb1"
#define IC_CLOUD "\xef\x83\x82"
#define IC_RAIN "\xef\x9c\xbd"
#define IC_PARTLY "\xef\x9b\x84"
#define IC_SHOWERS "\xef\x9d\x80"
#define IC_STORM "\xef\x9d\xac"
#define IC_FOG "\xef\x9d\x9f"
#define IC_WIND "\xef\x9c\xae"
#define IC_CHART "\xef\x88\x81"
#define IC_POWER "\xef\x80\x91"
#define IC_CLOUDMOON "\xef\x9b\x83"
