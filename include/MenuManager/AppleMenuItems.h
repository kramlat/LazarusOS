/* Declarations for functions defined in src/MenuManager/AppleMenuItems.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_MENUMANAGER_APPLEMENUITEMS_H
#define INCLUDE_MENUMANAGER_APPLEMENUITEMS_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

void AppleMenuItems_Refresh(void);
void AppleMenuItems_DrawIcon(short iconID, int x, int y);
Boolean AppleMenuItems_Choose(short iconID);
Boolean AppleMenuItems_ChooseSub(short menuID, short item);      /* an item of a submenu: folders in Apple Menu Items, when the options make them submenus */

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_MENUMANAGER_APPLEMENUITEMS_H */
