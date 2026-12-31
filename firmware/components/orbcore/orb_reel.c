#include "orb_reel.h"
void rl_tap(rl_t *s, double now) { s->touch_t = now; }
void rl_close(rl_t *s) { s->touch_t = -1e9; }
void rl_swipe(rl_t *s, int dir, int n, double now) { if (n < 1) return; s->face = ((s->face + dir) % n + n) % n; s->face_t = now; s->browsing = 1; s->browse_t = now; rl_close(s); }
rl_show_t rl_step(rl_t *s, const rl_in_t *in) {
    double now = in->now;
    if (!s->primed) { s->primed = 1; s->face_t = now; s->touch_t = -1e9; s->music_t = s->movie_t = now; s->was_music = in->music; s->was_movie = in->movie; s->was_song = in->song; s->was_film = in->film; }
    if (!in->docked) { s->face_t = now; s->browsing = 0; rl_close(s); return s->show = RL_OFF; }
    // something started, stopped or changed: note when. A new song or movie ends the browsing
    if (in->music != s->was_music || in->song != s->was_song) { if (in->music == 2) s->browsing = 0; s->music_t = now; s->was_music = in->music; s->was_song = in->song; }
    if (in->movie != s->was_movie || in->film != s->was_film) { if (in->movie == 2) s->browsing = 0; s->movie_t = now; s->was_movie = in->movie; s->was_film = in->film; }
    if (s->browsing && now - s->browse_t > RL_BROWSE_S) s->browsing = 0;
    int film = in->movie == 2 || (in->movie == 1 && now - s->movie_t < RL_PAUSED_FILM_S), song = in->music == 2 || (in->music == 1 && now - s->music_t < RL_PAUSED_SONG_S);
    rl_show_t w = in->voice ? RL_VOICE : now - s->touch_t < RL_CONTROLS_S ? RL_CONTROLS : s->browsing ? RL_SPHERE
        : in->movie == 2 && in->music == 2 ? (s->music_t > s->movie_t ? RL_ALBUM : RL_MARQUEE)      // both playing: whichever came last, the movie on a tie
        : in->movie == 2 ? RL_MARQUEE : in->music == 2 ? RL_ALBUM : film ? RL_MARQUEE : song ? RL_ALBUM : RL_SPHERE;
    if (w == RL_SPHERE && s->show != RL_SPHERE) { if (!s->browsing && (s->show == RL_ALBUM || s->show == RL_MARQUEE) && in->nfaces > 0) s->face = (s->face + 1) % in->nfaces; s->face_t = now; }     // back from a song: a fresh face, a full turn
    if (w == RL_SPHERE && in->nfaces > 0 && now - s->face_t >= RL_FACE_S) { s->face = (s->face + 1) % in->nfaces; s->face_t = now; }
    return s->show = w;
}
