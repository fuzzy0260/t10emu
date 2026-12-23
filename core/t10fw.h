/* t10fw - firmware versions and user interfaces: finds them in the update files, and installs one.
 *
 * Sources: a folder with the archives as published (T10V306MSC.zip, or an archive of archives like T10V307MSC_FreeGUIs.zip),
 * or T10.ROM + T10.RSC (T10J.* for MTP) lying loose in it.
 * Installed: <dir>/<name>/rom and <dir>/<name>/hidden.img. Names look like T10V306MSC or T10V307MSC_Night. */
#ifndef T10FW_H
#define T10FW_H
#include "t10mach.h"

#define T10FW_NAME 48
#define T10_HIDDEN_BYTES (0x2A20Au * 512u)
typedef struct t10fw { char name[T10FW_NAME]; int installed, available; } t10fw;       /* available: a source for it was found */

/* Everything installed or available, newest version first; returns how many there are (at most max are stored). */
U5API int t10fw_list(const char *sources, const char *installed, t10fw *out, int max);
U5API int t10fw_installed(const char *installed, const char *name);
/* Lets the firmware set itself up on an empty storage (about 5 emulated seconds). NULL = ok, else what went wrong. */
U5API const char *t10fw_install(const char *sources, const char *installed, const char *name);
/* T10V307MSC_Night -> "V3.07 MSC", "Night"; out: 48 bytes each */
U5API void t10fw_split(const char *name, char *version, char *ui);
#endif
