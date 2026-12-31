#include "orb_state.h"
#include <string.h>

static float target(orb_vstate_t s) {
    switch (s) { case ORB_V_HEARING: return .9f; case ORB_V_THINKING: return .75f; case ORB_V_SPEAKING: return 1.f; default: return .55f; }
}

void orb_voice_init(orb_voice_t *v) { memset(v, 0, sizeof(*v)); v->fx_t = 12.345; v->st = ORB_V_IDLE; }

void orb_voice_step(orb_voice_t *v, float dt) {
    float tg = target(v->st);
    float k = dt * 5.f; v->e += (tg - v->e) * (k < 1.f ? k : 1.f);
    v->fx_t += dt * (v->st == ORB_V_THINKING ? 1.4 : 1.0);
    float mic = v->st == ORB_V_HEARING ? v->mic_rms * 9.f : 0.f; if (mic > 1.f) mic = 1.f;
    float out = v->st == ORB_V_SPEAKING ? v->out_rms * 6.f : 0.f; if (out > 1.f) out = 1.f;
    float x = v->st == ORB_V_SPEAKING ? out : (mic > out * .6f ? mic : out * .6f);
    v->lvl += (x - v->lvl) * (x > v->lvl ? .5f : .12f);
    v->pulse = v->lvl;
    int live = v->st == ORB_V_SPEAKING || v->st == ORB_V_HEARING;
    v->e += ((live ? .45f + .55f * v->lvl : tg) - v->e) * .15f;
}

orb_vstate_t orb_voice_parse(const char *s) {
    if (!s) return ORB_V_IDLE;
    if (!strcmp(s, "on")) return ORB_V_ON;
    if (!strcmp(s, "hearing")) return ORB_V_HEARING;
    if (!strcmp(s, "thinking")) return ORB_V_THINKING;
    if (!strcmp(s, "speaking")) return ORB_V_SPEAKING;
    return ORB_V_IDLE;
}
