/*
 * ContextualMenu.c - the Contextual Menu Manager
 *
 * What Mac OS 8's Contextual Menu Extension offers an application: IsShowContextualMenuClick says whether a mouse-down asks
 * for a menu (the Control key held; the second mouse button reads as that, see MouseRightHeld), and ContextualMenuSelect
 * pops the application's menu up at the click and reports what was chosen. Plug-ins that add items of their own (the
 * 'cmnu' resources of the extension) are a later step.
 */
#include "MenuManager/MenuManager.h"
#include "MenuManager/MenuManagerCore.h"
#include "MenuManager/MenuTrack.h"
#include "MenuManager/ContextualMenu.h"
#include "EventManager/EventTypes.h"

enum { kCMNothingSelected = 0, kCMMenuItemSelected = 1, kCMShowHelpSelected = 3 };



Boolean IsShowContextualMenuClick(const EventRecord* evt) {
    return evt && evt->what == mouseDown && (evt->modifiers & controlKey) != 0;
}

/* The menu must be installed in the menu list (as a pop-up: InsertMenu(menu, -1)) before it can be tracked. */
long ContextualMenuSelect(MenuHandle menu, Point where, Boolean reserved, UInt32 helpType, ConstStr255Param helpItem,
                          const void* selection, UInt32* userSelectionType, short* menuID, unsigned short* menuItem) {
    (void)reserved; (void)helpType; (void)helpItem; (void)selection;
    if (userSelectionType) *userSelectionType = kCMNothingSelected;
    if (menuID) *menuID = 0;
    if (menuItem) *menuItem = 0;
    if (!menu) return -50;
    
    long r = TrackPopupMenuAt(Menu_IDOf(menu), &where);
    short id = (short)(r >> 16), item = (short)(r & 0xFFFF);
    if (id && item) {
        if (userSelectionType) *userSelectionType = kCMMenuItemSelected;
        if (menuID) *menuID = id;
        if (menuItem) *menuItem = (unsigned short)item;
    }
    return 0;
}
