// Voice state + level for the voice orb.
// LEVEL = {on .55, hearing .9, thinking .75, speaking 1}, mic RMS x 9,
// out RMS x 6, clamped, smoothing .5 up / .12 down, e eased toward .45 + .55*level while hearing/speaking.
#pragma once

typedef enum { ORB_V_IDLE = 0, ORB_V_ON, ORB_V_HEARING, ORB_V_THINKING, ORB_V_SPEAKING } orb_vstate_t;

typedef struct {
    orb_vstate_t st;
    double fx_t;      // shader time (advances 1.4x while thinking)
    float e, lvl, pulse;
    float mic_rms, out_rms;   // raw RMS 0..1 from the orb's own mic / the reply audio it forwards
} orb_voice_t;

void orb_voice_init(orb_voice_t *v);
void orb_voice_step(orb_voice_t *v, float dt);          // one display frame
orb_vstate_t orb_voice_parse(const char *s);             // "on" "hearing" "thinking" "speaking" "idle"
