/* The menu bar server: the kernel owns the bar, and whoever is in charge of it says what is on it.
 *
 * Nothing here knows the Finder, SimpleText or any other application. An owner registers callbacks; the server asks the active
 * one to install its menus, to bring its enable states up to date before the bar is searched, and to carry out a choice.
 * The Apple menu is the system's: the server builds it, and every owner's bar starts with it. */
#pragma once
#include "SystemTypes.h"
#include "MenuManager/MenuTypes.h"

typedef struct MenuBarOwner {
    const char* name;
    Boolean (*isActive)(void);                       /* is this owner in charge of the bar right now? NULL: never (the default owner) */
    void    (*addMenus)(void);                       /* add this owner's menus to the bar (InsertMenu); the server does the Apple menu and the drawing */
    void    (*update)(void);                         /* enable/disable items: called before the bar is tracked or a key is matched */
    void    (*handle)(short menuID, short item);     /* carry out a choice */
} MenuBarOwner;

/* Register an owner. A later registration outranks an earlier one when both are active; the default owner is the one in
 * charge when no other is, and is what the bar falls back to when an owner lets go of it. Registering twice is harmless. */
void MenuBar_RegisterOwner(const MenuBarOwner* owner, Boolean isDefault);

MenuHandle MenuBar_AppleMenu(void);                  /* the system's Apple menu (ID 128), built on first use */
const MenuBarOwner* MenuBar_ActiveOwner(void);

void MenuBar_Update(void);                           /* the active owner brings its enable states up to date */
void MenuBar_Dispatch(long menuChoice);              /* the active owner carries out a MenuSelect/MenuKey result */
void MenuBar_InstallDefault(void);                   /* an owner lets go of the bar: Apple menu and the default owner's menus go back in, and the bar is drawn */
void MenuBar_UnregisterOwner(const MenuBarOwner* owner);   /* the owner is gone: if it was the default, the bar is the Apple menu alone */
