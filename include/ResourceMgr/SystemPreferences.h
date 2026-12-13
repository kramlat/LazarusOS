/* SystemPreferences.h - the System Preferences file (System Folder:Preferences:System Preferences) as an open resource file */
#ifndef LAZARUS_SYSTEMPREFERENCES_H
#define LAZARUS_SYSTEMPREFERENCES_H

#include <stdbool.h>
#include <stdint.h>

#define kDesktopPatternID 16     /* the 'ppat' the desktop shows; it lives in the System file (zsys), and choosing a pattern overwrites it there, so the choice is remembered. The marble is seeded there */

/* Reads the file's resource fork and opens it with the Resource Manager, so its resources (the desktop patterns, the 'ppat's)
 * are found next to the System file's. False if the file is not there. Call once the volume is mounted. */
bool SystemPreferences_Open(void);

/* Makes ppat 16 the desktop's pattern (at boot, before the picture is laid out over it). */
bool SystemPreferences_ApplyDesktopPattern(void);

#endif /* LAZARUS_SYSTEMPREFERENCES_H */
