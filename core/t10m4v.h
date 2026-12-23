/* t10m4v - MPEG-4 Visual, Simple Profile decoder (ISO/IEC 14496-2), standing in for the program the player runs on its
 * second CPU (NOTES.md 2-11). It accepts and refuses the same streams: no interlace, quarter pel, B or sprite VOPs. */
#ifndef T10M4V_H
#define T10M4V_H
#include <stddef.h>
#include <stdint.h>

typedef struct t10m4v t10m4v;
enum { M4V_END = -1, M4V_VOL = -2,           /* no more data; a video object layer header was read (first one, or a new size) */
       M4V_I = 0, M4V_P = 1, M4V_SKIPPED = 4 /* VOP without data: repeat the reference */ };

t10m4v *t10m4v_new(void);
void t10m4v_free(t10m4v *d);
void t10m4v_reset(t10m4v *d);
/* One VOP from buf. header_only stops after the first VOL. Returns one of the values above or a negative error number.
 * Planes: 16-aligned width as stride, half of that for chroma. ref may be the picture written by the previous call. */
int t10m4v_decode(t10m4v *d, const uint8_t *buf, uint32_t size, int header_only, uint8_t *const cur[3], uint8_t *const ref[3], uint32_t *used);
/* passes everything a saved state needs to io; when loading, returns nonzero if it cannot be used */
int t10m4v_state(t10m4v *d, void (*io)(void *ctx, void *p, size_t n), void *ctx, int loading);
void t10m4v_info(const t10m4v *d, int *w, int *h, int *profile);
#endif
