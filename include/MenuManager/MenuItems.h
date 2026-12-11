/* Declarations shared between MenuItems and its users. */
#ifndef LAZARUS_MENUITEMS_H
#define LAZARUS_MENUITEMS_H

#include "SystemTypes.h"

extern Boolean CheckMenuItemEnabled(MenuHandle theMenu, short item);
extern Boolean CheckMenuItemSeparator(MenuHandle theMenu, short item);
extern short CountMenuItems(MenuHandle);


/* Shared with other source files (formerly extern copies) */
extern void GetMenuItemText(MenuHandle, short, Str255);

#endif /* LAZARUS_MENUITEMS_H */
