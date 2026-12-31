// Spark voice orb renderer for the ESP32-S3:
// single-pass wedge renderer at a reduced internal size, bilinear 2x up to the panel.
// Portable C: the same file builds into the firmware and into the desktop simulator.
#pragma once
#include <stdint.h>
#include <stddef.h>

// One constant flips quality vs speed (plan: "one resolution constant, flippable OTA").
// 215 internal px x 2 = a 430 px window on the 466 panel: orb disc radius 0.965*215 = 207 panel px = 19.7 mm,
// the part of the lit area the 60 mm dome shows (plan section 1.2). 233 = the prototype's measured geometry.
#ifndef ORB_WI_DEFAULT
#define ORB_WI_DEFAULT 215
#endif

typedef struct {
    uint64_t accepted, tested_rows, disc;
} orb_render_stats_t;

int  orb_render_init(int wi);                    // odd internal size; allocates tables. 0 = ok
int  orb_render_wi(void);
int  orb_render_where(void);                     // bit set = table in internal RAM: 1 polR 2 polA 4 spans 8 prof_cur 16 spikes 32 tone
extern volatile int64_t ORB_RT_SPIKE_US, ORB_RT_FINAL_US;
void orb_render_prepare(double t, float e, float pulse);   // per-frame tables; once per frame, before any rows
size_t orb_render_scratch_bytes(int rows);
// renders internal rows [y0,y1) into rgb (wi*wi*3, row-major). scratch from orb_render_scratch_bytes(y1-y0).
// Two cores may call this at once on disjoint row ranges with their own scratch.
void orb_render_rows(int y0, int y1, uint8_t *rgb, void *scratch, orb_render_stats_t *st);
