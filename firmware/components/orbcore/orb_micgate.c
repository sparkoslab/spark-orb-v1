#include "orb_micgate.h"

void orb_gate_init(orb_gate_t *g) { g->floor_e = 0; g->hang = g->held = g->pending = g->started = 0; }

orb_gate_act_t orb_gate_step(orb_gate_t *g, float e, int force) {
    orb_gate_act_t a = {0, 0, 0, 0};
    if (!g->started) { g->floor_e = e; g->started = 1; force = 1; }   // the first frame after (re)connect is always sent
    float f = g->floor_e < ORB_GATE_CAP_E ? g->floor_e : ORB_GATE_CAP_E;
    int loud = force || e > f * ORB_GATE_K;
    g->floor_e += (e - g->floor_e) * (e < g->floor_e ? ORB_GATE_DOWN : ORB_GATE_UP);
    if (loud) {
        if (!g->hang) { a.declare = g->pending; a.flush = g->held; g->pending = g->held = 0; }
        g->hang = ORB_GATE_HANG;
    }
    if (g->hang) { g->hang--; a.send = 1; return a; }
    a.hold = 1;
    if (g->held == ORB_GATE_PRE) g->pending++; else g->held++;
    if (g->pending >= ORB_GATE_DECL_EVERY) { a.declare = g->pending; g->pending = 0; }
    return a;
}
