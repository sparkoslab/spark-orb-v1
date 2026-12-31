// What a docked watch or a standing Orb shows by itself. A pure decision, no drawing and no clock
// of its own, so the simulator can walk through whole evenings.
#pragma once
#include <stdint.h>
typedef enum { RL_OFF = 0, RL_SPHERE, RL_ALBUM, RL_MARQUEE, RL_CONTROLS, RL_VOICE } rl_show_t;
typedef struct {
    double now; int docked;                                // 0 = the watch is on the wrist: the reel is off
    int voice;                                             // the assistant is hearing, thinking or speaking
    int music, movie;                                      // 0 nothing, 1 paused, 2 playing
    uint32_t song, film;                                   // changes with the song / the movie
    int nfaces;                                            // how many sphere faces there are
} rl_in_t;
typedef struct { int show, face, was_music, was_movie, browsing; uint32_t was_song, was_film; double face_t, touch_t, browse_t, music_t, movie_t; int primed; } rl_t;
#define RL_FACE_S 12.0                                     // one sphere face this long, then the next
#define RL_CONTROLS_S 20.0                                 // quick controls close themselves this long after the last touch
#define RL_BROWSE_S 60.0                                   // swiping through faces during a song: back to its cover after this
#define RL_PAUSED_SONG_S 60.0                              // a paused song keeps its cover this long
#define RL_PAUSED_FILM_S 600.0                             // a paused movie (someone is in the kitchen) keeps its marquee this long
rl_show_t rl_step(rl_t *s, const rl_in_t *in);             // call as often as you like; s->face = which sphere face
void rl_tap(rl_t *s, double now);                          // a tap: quick controls (or, there already, a little longer)
void rl_close(rl_t *s);                                    // done with the controls
void rl_swipe(rl_t *s, int dir, int nfaces, double now);   // next / previous sphere face
