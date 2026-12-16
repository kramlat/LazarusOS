/* Declarations for functions defined in src/MenuManager/PopUpList.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_MENUMANAGER_POPUPLIST_H
#define INCLUDE_MENUMANAGER_POPUPLIST_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"
#include "Finder/Icon/icon_types.h"

#ifdef __cplusplus
extern "C" {
#endif

int PopUpList_Choose(short left, short top, short width, const char* const names[], int count, int current);
/* The same with a 16x16 icon at the left of each row (icons may be NULL, and any entry may be NULL). */
int PopUpList_ChooseIcons(short left, short top, short width, const char* const names[], const IconFamily* const icons[], int count, int current);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_MENUMANAGER_POPUPLIST_H */
