/* Declarations for functions defined in src/MenuManager/ContextualMenu.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_MENUMANAGER_CONTEXTUALMENU_H
#define INCLUDE_MENUMANAGER_CONTEXTUALMENU_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

Boolean IsShowContextualMenuClick(const EventRecord* evt);
long ContextualMenuSelect(MenuHandle menu, Point where, Boolean reserved, UInt32 helpType, ConstStr255Param helpItem, const void* selection, UInt32* userSelectionType, short* menuID, unsigned short* menuItem);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_MENUMANAGER_CONTEXTUALMENU_H */
