// Generated data, do not edit. Sources and licenses: THIRD_PARTY.md
#pragma once
#include <stdint.h>

typedef struct { uint16_t cp; int8_t xoff, yoff; uint8_t w, h, adv; uint32_t off; } orb_glyph_t;
typedef struct { const orb_glyph_t *g; int n; int ascent, descent; const uint8_t *bits; } orb_font_t;
extern const orb_font_t ORB_FONT_CLOCK;
extern const orb_font_t ORB_FONT_LINE;
extern const orb_font_t ORB_FONT_SMALL;
#define ORB_LOGO_SIZE 200
extern const uint8_t ORB_LOGO_RGB[120000];
