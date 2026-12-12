/* The settings the control panels keep, one preferences file per panel (System Folder:Preferences:<panel>). A setting is named
 * by a key: the panel's number in the high byte and the setting's number in the low byte. Ring-3 panels reach them through
 * the Toolbox's LZSetting call; the kernel reads them back where it applies them. Values are clamped to the setting's range. */
#ifndef INCLUDE_CONTROLPANELS_SYSTEMSETTINGS_H
#define INCLUDE_CONTROLPANELS_SYSTEMSETTINGS_H

#include <stdint.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { kPanelGeneral = 0, kPanelMouse, kPanelKeyboard, kPanelCount };
#define SETTING_KEY(panel, n) (((panel) << 8) | (n))

/* The Mouse panel's settings. */
enum {
    kMouseSpeed = SETTING_KEY(kPanelMouse, 1),     /* 1 (slow) to 10 (fast): the pointer's tracking speed */
    kMouseSwapButtons,                              /* 0 or 1 */
    kMouseDoubleClickAssist                         /* 0 or 1 */
};

/* The Keyboard panel's settings. */
enum {
    kKeyboardRate = SETTING_KEY(kPanelKeyboard, 1),  /* 1 (slow) to 4 (fast): how quickly a held key repeats */
    kKeyboardDelay                                    /* 0 (no repeat), 1 (long) to 4 (short): how long a key is held before it repeats */
};

void SystemSettings_Apply(void);                   /* start-up: read every panel's file and apply what the kernel applies itself */
long SystemSettings_Peek(long key);                /* the setting as it is now, with no file access: safe in an interrupt (the default before start-up has read the file) */
long SystemSettings_Get(long key);                 /* the setting, or -1 for a key that does not exist */
long SystemSettings_Set(long key, long value);     /* keeps it (clamped) and saves the panel's file; the value kept, or -1 */

#ifdef __cplusplus
}
#endif
#endif
