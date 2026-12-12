/* The General Controls settings: how the menus blink when an item is chosen, how fast the insertion point blinks, and where
 * a document dialog starts. The General Controls control panel (a ring-3 LO64 fragment) changes them through the Toolbox's
 * LZSetting call; they are kept in System Folder:Preferences:General Controls and read back at start-up. */
#ifndef INCLUDE_CONTROLPANELS_GENERALCONTROLS_H
#define INCLUDE_CONTROLPANELS_GENERALCONTROLS_H

#include <stdint.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The keys LZSetting takes. */
enum {
    kGCMenuBlink = 1,           /* 0 (off) to 3: how many times a chosen menu item blinks */
    kGCCaretTicks,              /* the insertion point's blink interval, in ticks (kGCCaretFast .. kGCCaretSlow) */
    kGCDocFolder,               /* where a document dialog starts: kGCDocApp, kGCDocLast or kGCDocDocuments */
    kGCShowDesktopInBackground, /* 0 or 1 */
    kGCCheckDisk,               /* 0 or 1 */
    kGCSettingCount
};

enum { kGCCaretFast = 10, kGCCaretSlow = 60 };
enum { kGCDocApp, kGCDocLast, kGCDocDocuments };

long GeneralControls_Get(long key);                  /* the setting, or -1 for a key that does not exist */
long GeneralControls_Set(long key, long value);      /* keeps it (clamped to its range) and saves the file; the value kept, or -1 */

#ifdef __cplusplus
}
#endif
#endif
