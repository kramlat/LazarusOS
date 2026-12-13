/* The Apple Menu Options settings: whether folders in Apple Menu Items are submenus of the Apple menu, and the recent
 * items the Apple menu remembers (Documents, Applications, Servers: how many of each). The control panel edits them
 * (src/Apps/AppleMenuOptions, through the LZAppleMenu bridge call); they are kept in System Folder:Preferences:Apple Menu Options Prefs. */
#ifndef INCLUDE_MENUMANAGER_APPLEMENUOPTIONS_H
#define INCLUDE_MENUMANAGER_APPLEMENUOPTIONS_H

#include <stdint.h>
#include "SystemTypes.h"
#include "FS/hfs_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define kAppleMenuRecentMax 99          /* the most of each kind the panel accepts */

typedef struct {
    Boolean submenus;                   /* folders in Apple Menu Items open as submenus */
    Boolean remember;                   /* opened documents and applications are remembered */
    uint8_t documents, applications, servers;     /* how many of each to keep (0 to kAppleMenuRecentMax) */
} AppleMenuOptions;

AppleMenuOptions AppleMenuOptions_Get(void);
void AppleMenuOptions_Set(const AppleMenuOptions* options);    /* keeps them, trims the recent folders, and rebuilds the Apple menu */

/* A document or application was opened: it goes to the top of its Recent folder (when the options remember). */
void AppleMenuOptions_NoteOpened(VRefNum vref, DirID parent, const char* name, FileID id, uint32_t type);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_MENUMANAGER_APPLEMENUOPTIONS_H */
