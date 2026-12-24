/* ApplicationMenu.c - the Application menu (top right) belongs to the Process Manager, not to the Finder.
 * It is installed with the system's menu bar and survives the Finder being killed and respawned. */
#define _FILE_DEFINED
#include <string.h>
#include "ProcessMgr/ApplicationMenu.h"
#include <stdio.h>
#include "SystemTypes.h"
#include "MenuManager/MenuManager.h"
#include "MenuManager/MenuBarServer.h"
#include "MenuManager/MenuAppIcon.h"
#include "MenuManager/MenuItems.h"
#include "MenuManager/menu_private.h"
#include "Posix/LoginMenus.h"



static char g_front[48] = "Finder";
static MenuHandle g_appMenu;

static void put(MenuHandle m, const char* s) {
    Str255 ps; size_t n = strlen(s); if (n > 254) n = 254;
    ps[0] = (unsigned char)n; memcpy(&ps[1], s, n);
    AppendMenu(m, ps);
    SetMenuItemText(m, CountMenuItems(m), ps);   /* verbatim: AppendMenu parses metacharacters */
}

static void rebuild(void) {
    if (!g_appMenu) return;
    char buf[64];
    int isFinder = !strcmp(g_front, "Finder");
    while (CountMenuItems(g_appMenu) > 0) DeleteMenuItem(g_appMenu, 1);
    snprintf(buf, sizeof buf, "Hide %s", g_front); put(g_appMenu, buf);
    put(g_appMenu, "Hide Others"); put(g_appMenu, "Show All");
    AppendMenu(g_appMenu, (ConstStr255Param)"\002(-");
    put(g_appMenu, "Finder");
    if (!isFinder) put(g_appMenu, g_front);
}

/* Put the Application menu in the bar (only onto a bar that lacks it). Called by the menu bar server whenever it builds or rebuilds the bar. */
void ProcessMgr_InstallApplicationMenu(void) {
    if (LoginMenus_Up()) return;                 /* the login screen has no Application menu */
    if (!g_appMenu) {
        g_appMenu = NewMenu(kApplicationMenuID, (ConstStr255Param)"\000");
        if (!g_appMenu) return;
        rebuild();
    }
    InsertMenu(g_appMenu, 0);                    /* the server calls this only on an empty bar: GetMenuHandle says the menu exists, not that it is in the bar */
    ProcessMgr_SetFrontApplication(g_front);
}

/* The application in front names itself in the Apple menu ("About <it>") and the Application menu ("Hide <it>"). */
void ProcessMgr_SetFrontApplication(const char* name) {
    static int hasAppAbout;
    int isFinder = !name || !strcmp(name, "Finder");
    snprintf(g_front, sizeof g_front, "%s", isFinder ? "Finder" : name);
    MenuAppIcon_SetName(g_front);
    MenuHandle apple = MenuBar_AppleMenu();
    if (apple) {
        if (hasAppAbout) { DeleteMenuItem(apple, 2); hasAppAbout = 0; }
        if (!isFinder) {
            char buf[64]; snprintf(buf + 1, sizeof buf - 1, "About %s\311", g_front); buf[0] = (char)strlen(buf + 1);
            InsertMenuItem(apple, (ConstStr255Param)buf, 1);
            hasAppAbout = 1;
        }
    }
    rebuild();
}
