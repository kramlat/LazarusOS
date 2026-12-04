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

/* Show or hide the name (the slider handle of Mac OS 8.5+ will drive this later). */
void MenuAppIcon_SetLabelVisible(Boolean visible);

#ifdef __cplusplus
}
#endif

#endif /* __MENU_APP_ICON_H__ */

