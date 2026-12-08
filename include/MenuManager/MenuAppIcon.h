/*
 * MenuAppIcon.h - Application menu icon drawing helper
 */
#ifndef __MENU_APP_ICON_H__
#define __MENU_APP_ICON_H__

#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Draw the application icon at menu bar position (left, top) */
short MenuAppIcon_Draw(struct GrafPort* port, short left, short top, Boolean highlighted);

/* Width of the whole menu title (icon and name) - it is right-aligned in the bar. */
short MenuAppIcon_Width(void);

/* Name of the frontmost application, shown beside its icon. */
void MenuAppIcon_SetName(const char* name);
void MenuAppIcon_SetApplicationFile(short vref, long fileID, unsigned long creator);   /* the front application's own icon, from its file (fileID 0: none) */

/* Show or hide the name (the slider handle of Mac OS 8.5+ will drive this later). */
void MenuAppIcon_SetLabelVisible(Boolean visible);

/* The grip at the menu's left edge: hit-test it (global point) and track a drag that slides the name in or out. */
Boolean MenuAppIcon_GripHit(Point where);
void MenuAppIcon_TrackGrip(Point where);
Boolean MenuAppIcon_LabelVisible(void);

#ifdef __cplusplus
}
#endif

#endif /* __MENU_APP_ICON_H__ */

