/* SystemPreferences.h - the System Preferences file (System Folder:Preferences:System Preferences) as an open resource file */
#ifndef LAZARUS_SYSTEMPREFERENCES_H
#define LAZARUS_SYSTEMPREFERENCES_H

#include <stdbool.h>

/* Reads the file's resource fork and opens it with the Resource Manager, so its resources (the desktop patterns, the 'ppat's)
 * are found next to the System file's. False if the file is not there. Call once the volume is mounted. */
bool SystemPreferences_Open(void);

#endif /* LAZARUS_SYSTEMPREFERENCES_H */
