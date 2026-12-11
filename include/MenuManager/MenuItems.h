/* Declarations shared between MenuItems and its users. */
#ifndef LAZARUS_MENUITEMS_H
#define LAZARUS_MENUITEMS_H

#include "SystemTypes.h"

extern Boolean CheckMenuItemEnabled(MenuHandle theMenu, short item);
extern Boolean CheckMenuItemSeparator(MenuHandle theMenu, short item);
extern short CountMenuItems(MenuHandle);

#endif /* LAZARUS_MENUITEMS_H */
