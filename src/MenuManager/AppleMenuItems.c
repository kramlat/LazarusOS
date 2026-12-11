/* AppleMenuItems.c - the Apple menu lists what is in the System Folder's "Apple Menu Items" folder: a flat list of its
 * items, each with its small icon. Folders are listed as plain items (no hierarchical submenus: those are the Apple Menu
 * Options control panel's). Choosing an item opens it. The list is read again whenever the menu is about to be shown. */
#define _FILE_DEFINED
#include <string.h>
#include <stdio.h>
#include "SystemTypes.h"
#include "MenuManager/MenuManager.h"
#include "MenuManager/MenuBarServer.h"
#include "FS/vfs.h"
#include "FS/vfs_ops.h"
#include "Finder/Icon/icon_types.h"
#include "Finder/Icon/icon_system.h"

#define kItemIconFlag 0x4000            /* an item icon id with this bit is a slot in the table below */
#define kMaxItems 40
#define kFirstItem 3                    /* after About This Computer and the divider; "About <app>" may sit between, so items are found by icon */

static struct { VRefNum vref; DirID parent; FileID id; uint32_t type, creator; Boolean isDir; char name[34]; } g_ami[kMaxItems];
static int g_n;

extern short CountMenuItems(MenuHandle);
extern void GetItemIcon(MenuHandle, short, short*);
extern void Icon_Draw16(const IconHandle* h, int x, int y);
extern Boolean UserToolbox_PostFinderArg(unsigned cmd, long arg);
extern void UserToolbox_QueueOpen(long dir, const char* name, long id, unsigned type);

static int cmp(const void* a, const void* b) {
    const CatEntry* x = a; const CatEntry* y = b;
    for (int i = 0; ; i++) {
        int c1 = (unsigned char)x->name[i], c2 = (unsigned char)y->name[i];
        if (c1 >= 'a' && c1 <= 'z') c1 -= 32; if (c2 >= 'a' && c2 <= 'z') c2 -= 32;
        if (c1 != c2) return c1 - c2;
        if (!c1) return 0;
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
    g_n = 0;
    VRefNum v = VFS_GetBootVRef();
    CatEntry sys, dir;
    if (!VFS_Lookup(v, 2, "System Folder", &sys) || !VFS_Lookup(v, sys.id, "Apple Menu Items", &dir) || dir.kind != kNodeDir) return;
    static CatEntry e[kMaxItems]; int n = 0;
    if (!VFS_Enumerate(v, dir.id, e, kMaxItems, &n)) return;
    for (int a = 1; a < n; a++) { CatEntry t = e[a]; int b = a - 1; while (b >= 0 && cmp(&e[b], &t) > 0) { e[b + 1] = e[b]; b--; } e[b + 1] = t; }     /* by name */
    for (int i = 0; i < n; i++) {
        if (e[i].flags & kFinderFlagHidden) continue;
        int s = g_n++;
        g_ami[s].vref = v; g_ami[s].parent = dir.id; g_ami[s].id = e[i].id; g_ami[s].type = e[i].type; g_ami[s].creator = e[i].creator;
        g_ami[s].isDir = e[i].kind == kNodeDir; strncpy(g_ami[s].name, e[i].name, 33); g_ami[s].name[33] = 0;
        Str255 ps; size_t len = strlen(g_ami[s].name); ps[0] = (unsigned char)len; memcpy(&ps[1], g_ami[s].name, len);
        AppendMenu(apple, ps);
        short item = CountMenuItems(apple);
        SetMenuItemText(apple, item, ps);                            /* verbatim: AppendMenu reads metacharacters */
        SetItemIcon(apple, item, (short)(kItemIconFlag | s));
    }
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
        extern Boolean Finder_ResolveAlias(VRefNum, FileID, CatEntry*);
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
