/*
 * LoginMenus.c - the menu bar owner for the login screen. Nobody is logged in, so the Apple menu's items are dimmed, the File,
 * Edit, View, Help and Application menus are not there, and Special holds only what is safe to do from here: Sleep and
 * Hibernate (not built yet, so dimmed), Restart and Shut Down.
 */
#include "Posix/LoginMenus.h"
#include "MenuManager/MenuManager.h"
#include "MenuManager/MenuBarServer.h"
#include "MenuManager/MenuItems.h"
#include "MenuManager/MenuManagerCore.h"
#include "MenuManager/menu_private.h"
#include "MenuCommands.h"
#include <string.h>

enum { kLoginSpecialID = 140, kItemSleep = 1, kItemHibernate = 2, kItemRestart = 3, kItemShutDown = 4 };

static bool       g_up;
static MenuHandle g_special;

static Boolean login_active(void) { return g_up; }

static void put(MenuHandle m, const char* s) {
    Str255 ps; size_t n = strlen(s); ps[0] = (unsigned char)n; memcpy(&ps[1], s, n);
    AppendMenu(m, ps);
    SetMenuItemText(m, CountMenuItems(m), ps);   /* verbatim: AppendMenu parses metacharacters */
}

static void login_add(void) {
    if (!g_special) {
        g_special = NewMenu(kLoginSpecialID, (ConstStr255Param)"\007Special");
        if (!g_special) return;
        put(g_special, "Sleep"); put(g_special, "Hibernate"); put(g_special, "Restart"); put(g_special, "Shut Down");
        DisableItem(g_special, kItemSleep); DisableItem(g_special, kItemHibernate);   /* deferred, as in the Finder */
    }
    InsertMenu(g_special, 0);
}

static void apple_items(bool on) {
    MenuHandle apple = MenuBar_AppleMenu();
    if (!apple) return;
    for (short i = CountMenuItems(apple); i >= 1; i--) { if (on) EnableItem(apple, i); else DisableItem(apple, i); }
}

static void login_update(void) { apple_items(false); }

static void login_handle(short menuID, short item) {
    if (menuID != kLoginSpecialID) return;
    if (item == kItemRestart) Finder_Restart();
    else if (item == kItemShutDown) Finder_PowerKey();
}

static const MenuBarOwner kLoginOwner = { "Login", login_active, login_add, login_update, login_handle };

bool LoginMenus_Up(void) { return g_up; }

void LoginMenus_Show(void) {
    g_up = true;
    MenuBar_RegisterOwner(&kLoginOwner, false);
    ClearMenuBar();
    MenuHandle apple = MenuBar_AppleMenu();
    if (apple) InsertMenu(apple, 0);
    apple_items(false);
    login_add();                 /* no Application menu: ProcessMgr_InstallApplicationMenu is not called */
    DrawMenuBar();
}

void LoginMenus_Hide(void) {
    g_up = false;
    apple_items(true);
    ClearMenuBar();
    MenuBar_InstallDefault();    /* the Finder's menus, if its owner is registered yet; else the Finder fills the bar when it starts */
}
