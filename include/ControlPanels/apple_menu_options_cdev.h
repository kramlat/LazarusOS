/* The Apple Menu Options control panel: submenus on or off, and how many recent documents, applications and servers
 * the Apple menu remembers (MenuManager/AppleMenuOptions.h keeps the settings). */
#ifndef INCLUDE_CONTROLPANELS_APPLE_MENU_OPTIONS_CDEV_H
#define INCLUDE_CONTROLPANELS_APPLE_MENU_OPTIONS_CDEV_H

#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

void AppleMenuOptionsPanel_Open(void);
Boolean AppleMenuOptionsPanel_HandleEvent(EventRecord* ev);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_CONTROLPANELS_APPLE_MENU_OPTIONS_CDEV_H */
