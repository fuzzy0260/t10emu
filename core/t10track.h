/* t10track - what the player is playing: state, times, position in the list, names.
 * Portable C99. Only reads the firmware's own variables, so the names are the ones on its screen; changes nothing.
 * Made for a window title or a phone's media controls. */
#ifndef T10TRACK_H
#define T10TRACK_H
#include "t10mach.h"

enum { T10_PLAY_STOPPED = 0, T10_PLAY_PLAYING = 1, T10_PLAY_PAUSED = 3 };      /* other values: treat as busy */

typedef struct t10track {
    uint32_t state;                     /* T10_PLAY_* */
    uint32_t elapsed_ms, total_ms;
    uint32_t index, count;              /* 1-based position in the play list, its length */
    uint32_t rate, kbps;                /* kbps: of the moment for variable bit rates */
    char title[768], artist[768], album[768], file[768];    /* UTF-8. The title is the file name when there is no tag; the others may be empty */
} t10track;

/* Returns 1 if a song is loaded (playing or paused), 0 if not (all cleared). Call between t10_run calls. */
U5API int t10_track(t10 *m, t10track *t);

/* Which screen the firmware shows (T10_SCREEN_* or another number), or -1 if this firmware is not known. */
enum { T10_SCREEN_MAIN = 5, T10_SCREEN_LIST = 7, T10_SCREEN_MUSIC = 10, T10_SCREEN_POPUP = 16, T10_SCREEN_GOODBYE = 21 };
U5API int t10_screen(t10 *m);

#endif
