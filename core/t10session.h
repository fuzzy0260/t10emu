/* t10session - a complete player for a front end: the machine, its storage, the user folder, power, saved state and the picture.
 *
 * Portable C on top of t10mach / u5folder / t10fw / t10track; the counterpart of u5emu's u5session. Not thread-safe: call everything
 * from the one thread that runs the emulator (t10fw_* may be used from others, but not while this one is installing).
 *
 * Files:  sources dir   the update files (see t10fw.h; never changed)
 *         data dir      ui/<name>/ installed versions with their settings, drive.state, resume.bin
 *         user dir      the player's drive as a folder; deleted files go to <user>/.t10trash. Names starting with a dot are not shown.
 */
#ifndef T10SESSION_H
#define T10SESSION_H
#include "t10fw.h"
#include "t10track.h"

#define T10S_W 240
#define T10S_H 320
typedef struct t10s t10s;
typedef struct t10sconf {
    const char *sources_dir, *data_dir, *user_dir;           /* UTF-8 */
    const char *ui;                                          /* name to start with; "" or not available: the best choice there is */
    int32_t seconds_east;                                    /* time zone */
    int32_t start_volume;                                    /* 1..30: start-up sound and volume after every switch-on; 0 = the firmware's own */
    void *ud;
    void (*log)(void *ud, const char *msg);                  /* may be NULL */
    void (*audio)(void *ud, const int16_t *pcm, uint32_t frames, uint32_t rate);         /* interleaved stereo; rate is a usual one (8000..48000) */
    void (*audio_in)(void *ud, int16_t *pcm, uint32_t frames, uint32_t rate);            /* may be NULL (silence); stereo, zeroed before the call */
    int32_t resume;                                          /* 1 = go on where the last session ended; 0 = start afresh, settings kept */
} t10sconf;

enum { T10S_ON, T10S_BOOTING, T10S_OFF, T10S_FAILED, T10S_INSTALLING };
/* The touch keys are T10_LEFT .. T10_DOWN (t10mach.h), one at a time; the values are those in button_map.png. */
enum { T10S_POWER = 1, T10S_HOLD = 3 };

U5API t10s *t10s_open(const t10sconf *c);                    /* NULL = out of memory or the folders cannot be used. Check t10s_state. */
U5API void  t10s_close(t10s *s);                             /* saves first */
U5API int   t10s_run(t10s *s, uint64_t ticks);               /* returns the state; does nothing when off or failed. Installs when INSTALLING. */
U5API uint64_t t10s_time(const t10s *s);                     /* ticks run since t10s_open; never goes back */
U5API int   t10s_state(const t10s *s);
U5API int   t10s_starting(const t10s *s);                    /* off, but the power switch is being held: keep calling t10s_run */
U5API const char *t10s_note(const t10s *s);                  /* short text about a problem, or "" */
U5API const char *t10s_ui(const t10s *s);                    /* name of the version in use */
U5API void  t10s_select(t10s *s, const char *name);          /* switch off, change to another version (installed when needed), switch on */
U5API void  t10s_button(t10s *s, int button, int down);      /* POWER must be held for 0.7 s, to switch on and off; pressing HOLD turns it on or off */
/* For media keys, which must work whatever is on the player's display: taps LEFT, OK or RIGHT if that means previous, pause/play or
 * next right now (waking the keys first), and returns 1. Returns 0 and does nothing in a menu, on hold, or with nothing loaded. */
U5API int   t10s_media(t10s *s, int button);
U5API int   t10s_held(const t10s *s);                        /* the hold switch */
U5API void  t10s_power_cycle(t10s *s);                       /* off and on again, e.g. to find new music */
U5API void  t10s_set_start_volume(t10s *s, int v);           /* acts at the next switch-on */
U5API int   t10s_save(t10s *s, int snapshot);                /* 0 = ok. With snapshot != 0 also the running machine (some 30 MB) */

U5API const uint32_t *t10s_screen(t10s *s, uint32_t *serial);        /* 240 x 320, 0xFFrrggbb, backlight applied; serial changes with it */
/* opacity (0..255) of each key's light: LEFT, BACK, UP, OK, MENU, RIGHT, DOWN; returns nonzero if any is on */
U5API int   t10s_lights(t10s *s, uint8_t out[7]);
U5API int   t10s_lit(t10s *s);                               /* the backlight is on */
U5API int   t10s_track(t10s *s, t10track *t);                /* 0 = nothing loaded or player off */
U5API int   t10s_recording(const t10s *s);
U5API t10  *t10s_machine(t10s *s);                           /* for tests; NULL when off */
#endif
