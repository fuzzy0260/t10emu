/* t10mach - Telechips TCC7801 machine model for the Samsung YP-T10.
 * Time: one instruction = one tick, T10_TPS ticks per emulated second. */
#ifndef T10MACH_H
#define T10MACH_H
#include "u5cpu.h"

#define T10_TPS 96000000u

typedef struct t10 t10;
/* kind: 'R' or 'W' = first access to an unmodelled register from this address,
 *       'D' = refused disk request, 'X' = bus error, 'H' = watch point (t10_watch),
 *       'B' = Bluetooth command (addr = opcode, val = parameter length) */
typedef void (*t10_trace_fn)(void *ud, int kind, uint32_t addr, uint32_t val, uint32_t pc, uint64_t tick);

U5API t10     *t10_new(const uint8_t *rom, uint32_t size);
U5API void     t10_free(t10 *m);
U5API u5cpu   *t10_cpu(t10 *m);
U5API void     t10_set_trace(t10 *m, t10_trace_fn fn, void *ud);
U5API const char *t10_firmware(const t10 *m);            /* recognised version, NULL if unknown (then t10_set_disk has no effect) */
U5API int      t10_run(t10 *m, uint64_t ticks);           /* returns the U5_STOP_* reason */
U5API uint64_t t10_ticks(const t10 *m);                    /* includes time skipped while idle */
U5API int      t10_read(t10 *m, uint32_t pa, void *dst, uint32_t n);
U5API int      t10_write(t10 *m, uint32_t pa, const void *src, uint32_t n);
U5API uint32_t t10_reg(t10 *m, uint32_t pa);               /* last value of a register, no side effects */
U5API void     t10_set_reg(t10 *m, uint32_t pa, uint32_t v);
U5API void     t10_watch(t10 *m, uint32_t pc);             /* trace 'H' (val = r0) each time pc is reached */
U5API void     t10_pin(t10 *m, int port, int bit, int level);  /* outside level of a GPIO pin; port 0 = A */
/* touch pad: the buttons being touched. MENU opens the options of the music player. */
enum { T10_LEFT = 0x02, T10_BACK = 0x04, T10_UP = 0x08, T10_OK = 0x10, T10_MENU = 0x20, T10_RIGHT = 0x40, T10_DOWN = 0x80 };
/* samples sent to the codec since the last call, interleaved 16-bit stereo; returns the number of frames (dst may be NULL to drop them) */
U5API uint32_t t10_audio(t10 *m, int16_t *dst, uint32_t frames);
U5API uint32_t t10_audio_hz(t10 *m);                        /* current sample rate */
/* microphone: while t10_recording is non-zero the player takes stereo frames at t10_audio_hz; silence if t10_mic does not keep up */
U5API int      t10_recording(t10 *m);
U5API void     t10_mic(t10 *m, const int16_t *src, uint32_t frames);
enum { T10_MUTE = -1000, T10_LOUDEST = -3 };                /* T10_LOUDEST: what the firmware sets at its highest volume */
/* t10_audio with the player's volume applied; its highest volume leaves the samples as they are. */
U5API uint32_t t10_play(t10 *m, int16_t *dst, uint32_t frames);
/* The firmware plays its start-up sound at volume 12 and starts with the last volume, but never above 15. v = 1..30: use v for both;
 * 0 = leave it. Call before running; the player's buttons change the volume as usual afterwards. */
U5API void     t10_set_start_volume(t10 *m, int v);
U5API uint32_t t10_codec(const t10 *m, uint32_t reg);        /* last value written to a codec register */
U5API int      t10_volume(const t10 *m, int channel);       /* the codec's gain in dB, not applied to the samples above; T10_MUTE = silent */
U5API void     t10_touch(t10 *m, uint32_t buttons);
U5API int      t10_backlight(t10 *m);     /* LCD backlight current in microamperes per LED, 0 = off; the brightness menu gives 8550..26700 */
U5API int      t10_light(t10 *m, uint32_t button);            /* brightness of one button now, fading included; 16 << 8 is what the firmware normally sets */
U5API uint32_t t10_lights(t10 *m);        /* the buttons whose light is on, same bits. The firmware puts out the light of a button being touched. */
U5API void     t10_set_clock(t10 *m, int64_t local_seconds);   /* real-time clock, seconds since 1970 in local time; the firmware takes 2005..2030 */
U5API int64_t  t10_clock(const t10 *m);
U5API void     t10_adc(t10 *m, int ch, int value);         /* ADC input level, 0..1023; channel 0 = battery */
/* Storage: the firmware's own NAND driver is replaced at its sector interface.
 * drive 0 = user drive, 1 = hidden area (fonts, images, settings). 512-byte sectors, 0 = ok. */
enum { T10_USER = 0, T10_HIDDEN = 1 };
typedef int (*t10_disk_fn)(void *ud, int drive, int write, uint32_t lba, uint32_t n, uint8_t *buf);
U5API void     t10_set_disk(t10 *m, t10_disk_fn fn, void *ud, uint32_t user_sectors);
/* The whole machine as a block of memory, between two t10_run calls; the disk is not part of it. Loading needs a new machine with
 * the same ROM and the same disk, and no trace points. 0 = ok; after a failure free the machine. */
U5API uint8_t *t10_save(t10 *m, uint32_t *len);
U5API void     t10_buf_free(void *p);
U5API int      t10_load(t10 *m, const uint8_t *data, uint32_t len);
U5API uint32_t t10_irq_count(const t10 *m, int n);
#endif
