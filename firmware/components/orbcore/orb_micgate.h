// Mic silence gate.
// Why: the orb's constant 3-channel mic upload (~770 kbps) saturated a weak 2.4 GHz link (
// ~135 mic socket drops/hour, screen blanking, speaker reconnects). Every 64 ms frame is either sent in full or declared
// quiet; the voice server turns declared-quiet frames into digital silence, so the voice server still gets one
// sample-exact, gap-free stream. Speech is sent together with the ORB_GATE_PRE frames of audio before it.
#pragma once

#define ORB_GATE_PRE 16           // 1.02 s of audio before the trigger goes out with it (a soft lead-in "hey" may not trip the gate)
#define ORB_GATE_HANG 31          // ~2 s kept open after the last loud frame: pauses between words + the voice server's 2.0 s echo tail (ROOM_ECHO_TAIL_S)
#define ORB_GATE_DECL_EVERY 8     // quiet frames are declared 8 at a time (512 ms): fewer tiny packets on a weak link
#define ORB_GATE_K 4.0f           // open at +6 dB over the room floor (energy ratio 4)
#define ORB_GATE_CAP_E 3.162e-7f  // the floor never counts above -65 dBFS: a quiet bedroom's measured floor is -77..-67 dBFS (median,
                                  // real captures), so in any louder room every frame above -59 dBFS opens it (as before: all sent)
#define ORB_GATE_UP 0.002f        // floor rises over ~32 s (speech never holds that long without pauses), falls in ~0.3 s
#define ORB_GATE_DOWN 0.2f

typedef struct { float floor_e; int hang, held, pending, started; } orb_gate_t;
// per frame, in this order: send a quiet declaration for `declare` frames, send the `flush` oldest held frames (oldest
// first), then send this frame (send) or hold it in the pre-roll ring (hold)
typedef struct { int declare, flush, send, hold; } orb_gate_act_t;

void orb_gate_init(orb_gate_t *g);
// e = mean square of the frame (samples / 32768); force = keep it open (reply playing: the voice server's echo canceller
// and barge-in need every sample)
orb_gate_act_t orb_gate_step(orb_gate_t *g, float e, int force);
