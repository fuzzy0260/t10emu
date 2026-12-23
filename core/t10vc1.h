/* t10vc1 - VC-1 / WMV3 Simple Profile picture decoder. It stands in for the program that YP-T10 firmware runs on the second CPU.
 * The code tables are not in this file: they are read from the table block the firmware itself passes to that program. */
#ifndef T10VC1_H
#define T10VC1_H
#include <stddef.h>
#include <stdint.h>
typedef struct t10vc1 t10vc1;
#define T10VC1_TABLES 0x5500                 /* bytes needed at the table address */
t10vc1 *t10vc1_new(void);
void t10vc1_free(t10vc1 *d);
void t10vc1_reset(t10vc1 *d);
/* as t10m4v_state */
int t10vc1_state(t10vc1 *d, void (*io)(void *ctx, void *p, size_t n), void *ctx, int loading);
/* sequence header (STRUCT_C, 4 bytes) and picture size; 0 = ok, -1 = not Simple Profile or not supported */
int t10vc1_start(t10vc1 *d, const uint8_t *struct_c, int w, int h);
/* one picture. cur: Y, U, V planes, rows of (w rounded up to 16) and half of that. returns 0 = I, 1 = P, -1 = error */
int t10vc1_decode(t10vc1 *d, const uint8_t *tables, const uint8_t *buf, uint32_t size, uint8_t *const cur[3]);
#endif
