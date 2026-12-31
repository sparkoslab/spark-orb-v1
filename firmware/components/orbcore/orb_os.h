// Orb OS: the round-face pages, one input layer for taps (Orb v1), touch and a rotary knob (Orb v2), and the
// "what just happened" toast. Portable: firmware and simulator build the same file; drawing is nx_gfx.
#pragma once
#include <stdint.h>
#include "nx_gfx.h"
#include "orb_state.h"
#include "orb_reel.h"
#include "sphere.h"

typedef enum { OS_HUB = 0, OS_AGENTS, OS_MUSIC, OS_HOUSE, OS_TIMERS, OS_MENU,
    OS_DOCK, OS_ART, OS_MARQUEE, OS_SPH0, OS_PAGES = OS_SPH0 + SPH_N } os_page_t;      // home controls, album cover, movie, then the eight space faces in sphere.h's order
#define OS_ROOMS 4
#define OS_TIMERS_MAX 2
#define OS_STALE_S 600.0          // a section older than this is shown greyed, never as if it were live

enum { AG_OFF = 0, AG_IDLE, AG_WORKING, AG_NEEDS };                      // an agent's state
typedef struct { char name[10]; uint8_t st; } os_agent_t;
typedef struct { char label[20]; double end; int total; } os_timer_t;     // end = epoch s
typedef struct { char model[24]; int8_t up; int16_t gpu, mem, temp_f; } os_node_t;   // -1 = not known
// every section carries the epoch it was filled at (0 = never): the feed fills them from {"t":"cfg","os":{...}}
typedef struct {
    double wx_t; int temp, hi, lo; char cond[24]; uint8_t icon;           // icon: OS_WX_*
    double ag_t; os_agent_t agent[4]; int week, sess, jobs, alerts; char reset[20];
    double mu_t; uint8_t mu_on, mu_play; char title[48], artist[48]; float pos, dur; double pos_t; int vol, room;
    const uint16_t *art; int art_w; uint32_t art_v;
    const uint16_t *al_px; uint32_t al_v, al_col, song; char al_year[6];  // 240 x 240 cover of the song; song: changes with it
    double mv_t; uint8_t mv_on, mv_play; char mv_title[48], mv_sub[12]; float mv_pos, mv_dur; double mv_pos_t; const uint16_t *mv_px; uint32_t mv_v, mv_col, film;
    double np_t; char np_song[48], np_by[48], np_show[48];                // what plays anywhere in the house right now, "" = nothing: a song and who by, a movie or show
    double pr_t; uint8_t pr_st; int pr_pct, pr_layer, pr_layers; char pr_eta[12], pr_fault[24];   // pr_st: PR_*
    double sp_t; os_node_t node[2];
    double ho_t; int8_t lights, ac, cams, doors, cams_of; char cam_note[20];     // cams_of: how many there are; cam_note: the last person at the porch, "Porch 9:41"
                            // lights/ac on, cameras answering, doors open; -1 = not known
    double rv_t; int rv_mtd, rv_pct;                                      // sales: dollars this month, % of the month gone (-1 = none)
    double tm_t; os_timer_t timer[OS_TIMERS_MAX]; int ntimers; double alarm_at;
} orb_os_t;
enum { PR_NONE = 0, PR_IDLE, PR_RUN, PR_PAUSE, PR_ERROR, PR_DONE };
enum { OS_WX_NONE = 0, OS_WX_SUN, OS_WX_MOON, OS_WX_PARTLY, OS_WX_CLOUDMOON, OS_WX_CLOUD, OS_WX_RAIN, OS_WX_SHOWERS, OS_WX_STORM, OS_WX_SNOW, OS_WX_FOG, OS_WX_WIND };

// what an input asks of the house; the firmware sends it to the feed as {"t":"act","a":"<name>","v":n}
typedef enum { ACT_NONE = 0, ACT_PLAYPAUSE, ACT_NEXT, ACT_PREV, ACT_VOLUME, ACT_ROOM, ACT_TALK, ACT_NIGHT, ACT_BRIGHT, ACT_TIMER_ADD, ACT_TIMER_STOP, ACT_FACE, ACT_MENU, ACT_LIGHTS, ACT_AC } os_act_t;   // FACE: v = LN_*; both stay on the orb
extern const char *const OS_ACT_NAME[];
typedef struct { os_act_t a; int v; } os_out_t;

enum { OV_NONE = 0, OV_TIME, OV_DASH, OV_N };                             // only the picture / the time / the house
typedef struct {                                                          // on-screen state, owned by the display side under the UI lock
    int page, sel;                                                        // sel: the launcher's highlighted entry
    double page_t0, ripple_t0, toast_t0; float ripple_x, ripple_y;
    char toast[28]; char toast_icon[4];
    int knob;                                                             // 1 = a knob or touch is present (v2): hints and handles show
    int overlay;                                                          // OV_*: what lies over the space faces and the World map
    float bright;                                                         // 0..1, the slider on the Timers page
    int night;
    int drag; int press; float px, py, sx, sy; double press_t;            // touch
    rl_t rl; int reel, undocked;                                          // the docked showreel: on, and the watch's dock sensor (0 = docked; an Orb always is)
    int tile; double tile_t;                                              // home controls: the tile whose line is shown, and since when
} os_nav_t;

typedef struct { float a[14]; int seen; } os_anim_t;                      // values gliding to their targets

void os_init(orb_os_t *o, os_nav_t *n);
void os_toast(os_nav_t *n, const char *icon, const char *text, double now);
void os_go(os_nav_t *n, int page, double now);
os_out_t os_open(os_nav_t *n, int entry, double now);                     // open a launcher entry (LN_*)
os_out_t os_menu(os_nav_t *n, double now);                                // open the launcher; os_open(n, n->sel) picks from it
extern const char *const OS_PAGE_NAME[]; extern const char *const OS_PAGE_ICON[];
// launcher entries: the pages, the two full-screen skies, the night light and the sphere showreel
enum { LN_HUB = 0, LN_AGENTS, LN_MUSIC, LN_HOUSE, LN_TIMERS, LN_WORLD, LN_SKY, LN_NIGHT, LN_SPHERE, LN_N };
extern const char *const OS_LN_NAME[];

// input -> state + a request for the house. All of them show a ripple and a toast.
os_out_t os_double_tap(orb_os_t *o, os_nav_t *n, double now);             // v1: next page (in the launcher: next entry)
os_out_t os_tap(os_nav_t *n, double now);                                // v1: one tap during the show: the home controls, or away with them
os_out_t os_touch(orb_os_t *o, os_nav_t *n, int down, float x, float y, double now);   // v2: panel px, called on every touch reading
os_out_t os_knob(orb_os_t *o, os_nav_t *n, int steps, double now);        // v2: turn
os_out_t os_knob_press(orb_os_t *o, os_nav_t *n, double now);             // v2: push

typedef struct { const orb_os_t *os; const os_nav_t *nav; const orb_voice_t *voice; orb_vstate_t vs; const char *clock; int pm; const char *date, *mon; int quiet; double now; } os_view_t;
void os_reel_tick(const orb_os_t *o, os_nav_t *n, int voice, double now); // the showreel picks the page; call often
// records this moment's picture. returns the ms until the next frame is worth drawing (16 = moving fast, 33 = moving, 250 = still)
int os_build(nx_rec_t *r, const os_view_t *v, os_anim_t *an, float dt);
void os_overlay(nx_rec_t *r, const os_view_t *v, int mode);               // draws OV_* over what is recorded so far
int os_feedback_only(nx_rec_t *r, const os_nav_t *n, double now);         // ripple + toast on black, for faces drawn elsewhere
