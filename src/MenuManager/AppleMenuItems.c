/* AppleMenuItems.c - the Apple menu lists what is in the System Folder's "Apple Menu Items" folder: a flat list of its
 * items, each with its small icon. Folders are listed as plain items (no hierarchical submenus: those are the Apple Menu
 * Options control panel's). Choosing an item opens it. The list is read again whenever the menu is about to be shown. */
#define _FILE_DEFINED
#include <string.h>
#include "Platform/x86_64/toolbox_bridge.h"
#include "MenuManager/AppleMenuItems.h"
#include <stdio.h>
#include "SystemTypes.h"
#include "MenuManager/MenuManager.h"
#include "MenuManager/MenuBarServer.h"
#include "FS/vfs.h"
#include "FS/vfs_ops.h"
#include "Finder/Icon/icon_types.h"
#include "Finder/Icon/icon_system.h"
#include "MenuManager/MenuItems.h"
#include "Finder/finder_alias.h"
#include "Finder/finder.h"
#include "MenuManager/menu_private.h"
#include "MenuManager/AppleMenuOptions.h"

#define kItemIconFlag 0x4000            /* an item icon id with this bit is a slot in the table below */
#define kMaxItems 160                   /* every item of the Apple menu and its submenus */
#define kPerFolder 40
#define kMaxDepth 3                     /* submenus within submenus */
#define kSubBase 300                    /* menu IDs of the submenus: kSubBase ... */
#define kMaxSub 24
#define kFirstItem 3                    /* after About This Computer and the divider; "About <app>" may sit between, so items are found by icon */

static struct { VRefNum vref; DirID parent; FileID id; uint32_t type, creator; Boolean isDir; char name[34]; } g_ami[kMaxItems];
static int g_n;
static MenuHandle g_sub[kMaxSub];       /* the submenus the last refresh made */
static int g_nsub;

static int cmp(const void* a, const void* b) {
    const CatEntry* x = a; const CatEntry* y = b;
    for (int i = 0; ; i++) {
        int c1 = (unsigned char)x->name[i], c2 = (unsigned char)y->name[i];
        if (c1 >= 'a' && c1 <= 'z') c1 -= 32;
        if (c2 >= 'a' && c2 <= 'z') c2 -= 32;
        if (c1 != c2) return c1 - c2;
        if (!c1) return 0;
    }
}

/* The folder an item opens as a submenu: a folder, or an alias of one. 0 when it is neither. */
static DirID folder_of(VRefNum v, const CatEntry* e) {
    if (e->kind == kNodeDir) return e->id;
    if (e->type == 0x616C6973u) { CatEntry t; if (Finder_ResolveAlias(v, e->id, &t) && t.kind == kNodeDir) return t.id; }
    return 0;
}

/* Puts the items of a folder into `menu`, a folder as a submenu of its own when the options ask for it. */
static void fill(MenuHandle menu, VRefNum v, DirID dir, int depth, Boolean submenus) {
    static CatEntry e[kMaxDepth + 1][kPerFolder];
    int n = 0;
    if (!VFS_Enumerate(v, dir, e[depth], kPerFolder, &n)) return;
    for (int a = 1; a < n; a++) { CatEntry t = e[depth][a]; int b = a - 1; while (b >= 0 && cmp(&e[depth][b], &t) > 0) { e[depth][b + 1] = e[depth][b]; b--; } e[depth][b + 1] = t; }     /* by name */
    for (int i = 0; i < n && g_n < kMaxItems; i++) {
        if (e[depth][i].flags & kFinderFlagHidden) continue;
        int s = g_n++;
        g_ami[s].vref = v; g_ami[s].parent = dir; g_ami[s].id = e[depth][i].id; g_ami[s].type = e[depth][i].type; g_ami[s].creator = e[depth][i].creator;
        g_ami[s].isDir = e[depth][i].kind == kNodeDir; strncpy(g_ami[s].name, e[depth][i].name, 33); g_ami[s].name[33] = 0;
        Str255 ps; size_t len = strlen(g_ami[s].name); ps[0] = (unsigned char)len; memcpy(&ps[1], g_ami[s].name, len);
        AppendMenu(menu, ps);
        short item = CountMenuItems(menu);
        SetMenuItemText(menu, item, ps);                            /* verbatim: AppendMenu reads metacharacters */
        SetItemIcon(menu, item, (short)(kItemIconFlag | s));
        DirID sub = submenus && depth < kMaxDepth && g_nsub < kMaxSub ? folder_of(v, &e[depth][i]) : 0;
        if (!sub) continue;
        MenuHandle m = NewMenu((short)(kSubBase + g_nsub), ps);
        if (!m) continue;
        g_sub[g_nsub++] = m;
        fill(m, v, sub, depth + 1, submenus);
        if (CountMenuItems(m) == 0) { DisposeMenu(m); g_sub[--g_nsub] = NULL; continue; }       /* an empty folder stays a plain item */
        CalcMenuSize(m);                                            /* a hierarchical menu never passes through InsertMenu */
        SetItemSubmenu(menu, item, (short)(kSubBase + g_nsub - 1));
    }
}

/* Read the folder again and put its items after the divider (every item above it is the system's). */
void AppleMenuItems_Refresh(void) {
    MenuHandle apple = MenuBar_AppleMenu();
    if (!apple) return;
    for (short i = CountMenuItems(apple); i >= 1; i--) {            /* the previous list goes */
        short ic = 0; GetItemIcon(apple, i, &ic);
        if (ic & kItemIconFlag) DeleteMenuItem(apple, i);
    }
    for (int i = 0; i < g_nsub; i++) if (g_sub[i]) { DisposeMenu(g_sub[i]); g_sub[i] = NULL; }
    g_nsub = 0; g_n = 0;
    VRefNum v = VFS_GetBootVRef();
    CatEntry sys, dir;
    if (!VFS_Lookup(v, 2, "System Folder", &sys) || !VFS_Lookup(v, sys.id, "Apple Menu Items", &dir) || dir.kind != kNodeDir) return;
    AppleMenuOptions opt = AppleMenuOptions_Get();
    if (opt.remember) {                                             /* the recent folders exist from the first time the menu is built */
        static const char* const rf[3] = { "Recent Documents", "Recent Applications", "Recent Servers" };
        for (int k = 0; k < 3; k++) { CatEntry r; DirID nd; if (!VFS_Lookup(v, dir.id, rf[k], &r)) VFS_CreateFolder(v, dir.id, rf[k], &nd); }
    }
    fill(apple, v, dir.id, 0, opt.submenus);
}

/* The small icon of the item in a slot, at (x, y) in the current port. */
void AppleMenuItems_DrawIcon(short iconID, int x, int y) {
    int s = iconID & ~kItemIconFlag;
    if (!(iconID & kItemIconFlag) || s < 0 || s >= g_n) return;
    Icon_Init();
    FileKind fk; memset(&fk, 0, sizeof fk);
    fk.type = g_ami[s].type; fk.creator = g_ami[s].creator; fk.isFolder = g_ami[s].isDir; fk.vref = (int16_t)g_ami[s].vref; fk.fileID = (uint32_t)g_ami[s].id;
    IconHandle ih; memset(&ih, 0, sizeof ih);
    if (!Icon_ResolveForNode(&fk, &ih) || !ih.fam) ih.fam = g_ami[s].isDir ? IconSys_DefaultFolder() : IconSys_DefaultDoc();
    Icon_Draw16(&ih, x, y);
}

/* An item chosen (by its icon id): a folder opens in the Finder, anything else opens as if double-clicked. */
Boolean AppleMenuItems_Choose(short iconID) {
    int s = iconID & ~kItemIconFlag;
    if (!(iconID & kItemIconFlag) || s < 0 || s >= g_n) return false;
    if (g_ami[s].type == 0x616C6973u /* alis */) {                  /* an alias of a folder opens that folder */

        CatEntry t;
        if (Finder_ResolveAlias(g_ami[s].vref, g_ami[s].id, &t)) {
            if (t.kind == kNodeDir) UserToolbox_PostFinderArg(0x616F706Eu, (long)t.id);
            else UserToolbox_QueueOpen((long)t.parent, t.name, (long)t.id, t.type);          /* an alias of an application or document opens it */
            return true;
        }
    }
    if (g_ami[s].isDir) UserToolbox_PostFinderArg(0x616F706Eu /* aopn */, (long)g_ami[s].id);
    else UserToolbox_QueueOpen((long)g_ami[s].parent, g_ami[s].name, (long)g_ami[s].id, g_ami[s].type);
    return true;
}

/* An item chosen in one of the submenus. */
Boolean AppleMenuItems_ChooseSub(short menuID, short item) {
    if (menuID < kSubBase || menuID >= kSubBase + kMaxSub) return false;
    MenuHandle m = GetMenuHandle(menuID);
    short ic = 0;
    if (!m) return false;
    GetItemIcon(m, item, &ic);
    return AppleMenuItems_Choose(ic);
}
