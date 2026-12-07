/* The menu bar server - see include/MenuManager/MenuBarServer.h. */
#include "SystemTypes.h"
#include "MenuManager/MenuBarServer.h"
#include "MenuManager/MenuManager.h"
#include "LocaleManager/LocaleManager.h"
#include "LocaleManager/StringIDs.h"
#include <string.h>

#define MAX_OWNERS 8
static const MenuBarOwner* g_owner[MAX_OWNERS];
static int g_count;
static const MenuBarOwner* g_default;
static Boolean g_barBuilt;                 /* the bar has been put together once: a default owner arriving later repopulates it */

void MenuBar_InstallDefault(void);
extern void ProcessMgr_InstallApplicationMenu(void);

void MenuBar_RegisterOwner(const MenuBarOwner* owner, Boolean isDefault) {
    if (!owner) return;
    for (int i = 0; i < g_count; i++) if (g_owner[i] == owner) goto have;
    if (g_count < MAX_OWNERS) g_owner[g_count++] = owner;
have:
    if (isDefault) {
        Boolean respawn = g_barBuilt && g_default == NULL;
        g_default = owner;
        if (respawn && owner->addMenus) { owner->addMenus(); DrawMenuBar(); }   /* a respawned Finder adds its menus to the system's bar, which kept the Apple menu */
    }
}

const MenuBarOwner* MenuBar_ActiveOwner(void) {
    for (int i = g_count - 1; i >= 0; i--)
        if (g_owner[i] != g_default && g_owner[i]->isActive && g_owner[i]->isActive()) return g_owner[i];
    return g_default;
}

MenuHandle MenuBar_AppleMenu(void) {
    static MenuHandle apple;
    if (apple) return apple;
    static unsigned char title[] = { 1, 0x14 };           /* the Apple symbol */
    apple = NewMenu(128, title);
    if (!apple) return NULL;
    Str255 s;
    GetLocalizedString(s, kSTRListFinderAppleMenu, kStrAboutThisMacintosh);
    AppendMenu(apple, s);
    AppendMenu(apple, (ConstStr255Param)"\002(-");
    return apple;
}

void AppleMenuItems_Refresh(void);
void MenuBar_Update(void) {
    AppleMenuItems_Refresh();               /* the Apple menu lists the Apple Menu Items folder as it is now */
    const MenuBarOwner* o = MenuBar_ActiveOwner();
    if (o && o->update) o->update();
}

void MenuBar_Dispatch(long menuChoice) {
    if (menuChoice == 0) return;
    const MenuBarOwner* o = MenuBar_ActiveOwner();
    if (o && o->handle) o->handle((short)((menuChoice >> 16) & 0xFFFF), (short)(menuChoice & 0xFFFF));
    HiliteMenu(0);
}

/* The bar is the server's: the Apple menu first, then whatever menus the owner adds, then the draw. With no default owner the
 * Apple menu is all there is - an empty bar, as it is meant to be when the Finder is gone. */
void MenuBar_InstallDefault(void) {
    g_barBuilt = true;
    MenuHandle apple = MenuBar_AppleMenu();
    if (apple) InsertMenu(apple, 0);
    if (g_default && g_default->addMenus) g_default->addMenus();
    ProcessMgr_InstallApplicationMenu();     /* the Process Manager's menu, whoever owns the rest */
    DrawMenuBar();
}

/* An owner is gone (the Finder was killed, say): it no longer decides anything, and if it was the default the bar is
 * rebuilt without it - the Apple menu alone. */
static void MenuBarServer_ApplesOnly(void) {
    MenuHandle apple = MenuBar_AppleMenu();
    if (apple) InsertMenu(apple, 0);
    ProcessMgr_InstallApplicationMenu();
    DrawMenuBar();
}

void MenuBar_UnregisterOwner(const MenuBarOwner* owner) {
    extern void ClearMenuBar(void);
    int i = 0;
    for (; i < g_count; i++) if (g_owner[i] == owner) break;
    if (i == g_count) return;
    for (; i + 1 < g_count; i++) g_owner[i] = g_owner[i + 1];
    g_count--;
    if (g_default == owner) {
        g_default = NULL;
        ClearMenuBar();                      /* the owner's menus go; the Apple menu is the system's and stays */
        MenuBarServer_ApplesOnly();
    }
}
