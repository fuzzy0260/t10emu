/* t10zip - reads zip archives (stored and deflated entries, no encryption, no zip64), from a file or from memory. */
#ifndef T10ZIP_H
#define T10ZIP_H
#include "u5cpu.h"

typedef struct t10zip t10zip;
U5API t10zip *t10zip_open(const char *path);                          /* UTF-8 path; NULL if it is not a zip archive */
U5API t10zip *t10zip_open_mem(uint8_t *data, uint32_t len);           /* takes over malloc'd data, also when it fails */
U5API void t10zip_close(t10zip *z);
U5API int t10zip_count(const t10zip *z);
U5API const char *t10zip_name(const t10zip *z, int i);
U5API uint32_t t10zip_size(const t10zip *z, int i);
U5API uint8_t *t10zip_read(t10zip *z, int i, uint32_t *len);          /* checked against the CRC; release with t10zip_buf_free; NULL if damaged */
U5API void t10zip_buf_free(void *p);
#endif
