/* LoginMenus.h - the menu bar while the login screen is up: the Apple menu greyed, and a Special menu with only the power
 * commands. The Finder's menus come back when someone has logged in. */
#ifndef POSIX_LOGINMENUS_H
#define POSIX_LOGINMENUS_H
#include <stdbool.h>

void LoginMenus_Show(void);   /* the login bar */
void LoginMenus_Hide(void);   /* the Apple menu usable again; the bar is left for the Finder to fill */
bool LoginMenus_Up(void);

#endif
