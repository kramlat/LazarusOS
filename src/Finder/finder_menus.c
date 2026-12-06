/* finder_menus.c - the Finder's menus, built from 'fmn2' resources (see scripts/mkfmn2.pl for the layout).
 *
 * Each item carries a 32-bit command ID. This module remembers, per menu, which command every item index holds, so a menu
 * choice (menuID, item) becomes a command and the Finder acts on the command - it never counts items. The text is the
 * resource's English default, replaced by the localized string for the commands that have one. */
#include "SystemTypes.h"
#include "MemoryMgr/MemoryManager.h"
#include "ResourceMgr/ResourceMgr.h"
#include "LocaleManager/LocaleManager.h"
#include "LocaleManager/StringIDs.h"
#include "MenuManager/MenuManager.h"
#include "Finder/finder_commands.h"
#include <string.h>

extern void SetItemCmd(MenuHandle theMenu, short item, short cmdChar);
extern void CheckItem(MenuHandle theMenu, short item, Boolean checked);
extern void SetItemSubmenu(MenuHandle theMenu, short item, short submenuID);
extern void DisableItem(MenuHandle theMenu, short item);
extern void serial_puts(const char* s);

#define FM_MAXMENUS 8
#define FM_MAXITEMS 32
static struct { short id; short n; unsigned cmd[FM_MAXITEMS]; } gMenus[FM_MAXMENUS];
static int gMenuCount;

/* command -> localized string (list, index); the commands not listed keep the resource's text */
static const struct { unsigned cmd; short list, index; } kLoc[] = {
    { kCmdNewFolder, kSTRListFinderFileMenu, kStrNewFolder }, { kCmdOpen, kSTRListFinderFileMenu, kStrOpen }, { kCmdPrint, kSTRListFinderFileMenu, kStrPrint },
    { kCmdSharing, kSTRListFinderFileMenu, kStrSharing },
    { kCmdDuplicate, kSTRListFinderFileMenu, kStrDuplicate }, { kCmdMakeAlias, kSTRListFinderFileMenu, kStrMakeAlias }, { kCmdPutAway, kSTRListFinderFileMenu, kStrPutAway },
    { kCmdFind, kSTRListFinderFileMenu, kStrFindEllipsis }, { kCmdFindAgain, kSTRListFinderFileMenu, kStrFindAgain },
    { kCmdUndo, kSTRListFinderEditMenu, kStrUndo }, { kCmdCut, kSTRListFinderEditMenu, kStrCut }, { kCmdCopy, kSTRListFinderEditMenu, kStrCopy },
    { kCmdPaste, kSTRListFinderEditMenu, kStrPaste }, { kCmdClear, kSTRListFinderEditMenu, kStrClear }, { kCmdSelectAll, kSTRListFinderEditMenu, kStrSelectAll },
    { kCmdViewName, kSTRListFinderViewMenu, kStrByName }, { kCmdViewSize, kSTRListFinderViewMenu, kStrBySize },
    { kCmdViewKind, kSTRListFinderViewMenu, kStrByKind }, { kCmdViewLabel, kSTRListFinderViewMenu, kStrByLabel }, { kCmdViewDate, kSTRListFinderViewMenu, kStrByDate },
    { kCmdEmptyTrash, kSTRListFinderSpecialMenu, kStrEmptyTrash },
    { kCmdEject, kSTRListFinderSpecialMenu, kStrEject }, { kCmdEraseDisk, kSTRListFinderSpecialMenu, kStrEraseDisk },
    { kCmdRestart, kSTRListFinderSpecialMenu, kStrRestart }, { kCmdShutDown, kSTRListFinderSpecialMenu, kStrShutDown },
};
static const short kTitleIndex[] = { 129, kStrMenuFile, 130, kStrMenuFile + 1, 131, kStrMenuFile + 2, 132, kStrMenuFile + 3, 133, kStrMenuFile + 4 };

/* Commands whose action is not built yet: their items are dimmed rather than silently doing nothing. */
static const unsigned kNotYet[] = { kCmdTrash, kCmdAddFavorites, kCmdShowOriginal, kCmdPageSetup, kCmdPrintWindow, kCmdMemory, kCmdSharing,
    kCmdShowClipboard, kCmdPreferences, kCmdSleep, kCmdHibernate, kCmdViewButtons, kCmdResetColumns, kCmdViewOptions, kCmdSortModified, kCmdSortCreated, kCmdPrint };

static unsigned BE32(const unsigned char* p) { return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) | ((unsigned)p[2] << 8) | p[3]; }
static unsigned BE16(const unsigned char* p) { return ((unsigned)p[0] << 8) | p[1]; }

extern MenuHandle FinderMenu_Load(short id);
/* Builds menu `id` from its 'fmn2'. NULL if the System file has none. */
MenuHandle FinderMenu_Load(short id) {
    Handle h = GetResource('fmn2', id);
    if (!h || !*h) { serial_puts("[FinderMenus] no 'fmn2' resource for a Finder menu\n"); return NULL; }
    const unsigned char* p = (const unsigned char*)*h; long n = GetHandleSize(h), i = 0;
    if (n < 14 || BE16(p) != 1) return NULL;
    short menuID = (short)BE16(p + 2); i = 10;                          /* version, menuID, procID, enableFlags */
    unsigned tl = p[i]; Str255 title; memcpy(title, p + i, tl + 1); i += 1 + tl; if ((1 + tl) & 1) i++;
    for (unsigned k = 0; k + 1 < sizeof kTitleIndex / sizeof kTitleIndex[0]; k += 2)
        if (kTitleIndex[k] == menuID) { Str255 t; t[0] = 0; GetLocalizedString(t, kSTRListFinderMenuTitles, kTitleIndex[k + 1]); if (t[0]) memcpy(title, t, t[0] + 1); }
    if (i + 2 > n) return NULL;
    unsigned count = BE16(p + i); i += 2;
    MenuHandle m = NewMenu(menuID, title);
    if (!m) return NULL;
    int slot = gMenuCount < FM_MAXMENUS ? gMenuCount++ : FM_MAXMENUS - 1;
    gMenus[slot].id = menuID; gMenus[slot].n = 0;
    for (unsigned it = 0; it < count && gMenus[slot].n < FM_MAXITEMS; it++) {
        if (i + 12 > n) break;
        unsigned cmd = BE32(p + i), mods = BE16(p + i + 4); unsigned char key = p[i + 6], mark = p[i + 7];
        unsigned tlen = p[i + 12]; Str255 text; memcpy(text, p + i + 12, tlen + 1);
        i += 12 + 1 + tlen; if ((1 + tlen) & 1) i++;
        if (cmd == 0 && tlen == 1 && text[1] == '-') { AppendMenu(m, (ConstStr255Param)"\002(-"); }
        else {
            for (unsigned k = 0; k < sizeof kLoc / sizeof kLoc[0]; k++)
                if (kLoc[k].cmd == cmd) { Str255 t; t[0] = 0; GetLocalizedString(t, kLoc[k].list, kLoc[k].index); if (t[0]) memcpy(text, t, t[0] + 1); break; }
            AppendMenu(m, text);
        }
        short item = (short)(gMenus[slot].n + 1);
        gMenus[slot].cmd[gMenus[slot].n++] = cmd;
        if (key == 0x1B) SetItemSubmenu(m, item, (short)mark);          /* hierarchical: the mark byte is the submenu's ID */
        else {
            if (key && (mods & 1)) SetItemCmd(m, item, (short)key);
            if (mark) CheckItem(m, item, true);
        }
        for (unsigned k = 0; k < sizeof kNotYet / sizeof kNotYet[0]; k++) if (kNotYet[k] == cmd) DisableItem(m, item);
    }
    return m;
}

unsigned FinderMenu_Command(short menuID, short item) {
    for (int k = 0; k < gMenuCount; k++)
        if (gMenus[k].id == menuID) return (item >= 1 && item <= gMenus[k].n) ? gMenus[k].cmd[item - 1] : 0;
    return 0;
}
