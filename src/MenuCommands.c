#include "LoaderServices.h"
#include "MenuManager/AppleMenuItems.h"
#include "Finder/wallpaper_menu.h"
#include "Finder/desktop_manager.h"
#include "Platform/x86_64/toolbox_bridge.h"
#include "MemoryMgr/MemoryManager.h"
/*
 * MenuCommands.c - Menu Command Dispatcher
 *
 * Handles menu selections and executes appropriate commands
 * for System 7.1 menu structure.
 */

#include "SystemTypes.h"
#include "Finder/finder_commands.h"
#include "Finder/shutdown_check.h"
#include "System71StdLib.h"
#include "MenuManager/MenuManager.h"
#include "EventManager/EventManager.h"
#include "Finder/AboutThisMac.h"
#include "Finder/GetInfo.h"
#include "Finder/finder.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "FontManager/FontManager.h"
#include "SoundManager/SoundManager.h"
#include "FS/hfs_types.h"
#include "ControlPanels/DesktopPatterns.h"
#include "ControlPanels/CdevRegistry.h"
#include "ResourceMgr/SystemFileWriter.h"
#include "ControlPanels/ControlStrip.h"
#include "DeskManager/Notepad.h"
#include "DialogManager/DialogManager.h"
#include "LocaleManager/LocaleManager.h"
#include "LocaleManager/StringIDs.h"
#include "Platform/Halt.h"
#include "Platform/include/io.h"

#include <string.h>
#include "Finder/Icon/icon_system.h"
#include "Finder/Icon/icon_types.h"
#include "MenuCommands.h"
#include "Posix/Accounts.h"
#include "DeskManager/DeskManagerCore.h"
#include "FS/trash.h"
#include "FS/vfs_ops.h"
#include "Finder/app_list.h"
#include "Platform/x86_64/hal_boot.h"
#include "ScrapManager/ScrapManager.h"
#include "WindowManager/WindowDisplay.h"
#include "WindowManager/WindowManagerCore.h"
#include "main.h"
#include "DeskManager/DeskManager.h"
#include "EventManager/ModernInput.h"
#include "EventManager/MouseEvents.h"
#include "Finder/folder_window.h"
#include "PS2Controller.h"
#include "ProcessMgr/ProcessMgr.h"
#include "QuickDraw/QDRegions.h"
#include "SystemInternal.h"
#include "WindowManager/WindowManager.h"
#include "rom/rom_main.h"
#include "stdio.h"

#define MENU_LOG_DEBUG(fmt, ...) serial_logf(kLogModuleMenu, kLogLevelDebug, "[MENU] " fmt, ##__VA_ARGS__)
#define MENU_LOG_WARN(fmt, ...)  serial_logf(kLogModuleMenu, kLogLevelWarn,  "[MENU] " fmt, ##__VA_ARGS__)
#define MENU_LOG_INFO(fmt, ...)  serial_logf(kLogModuleMenu, kLogLevelInfo, fmt, ##__VA_ARGS__)

/* Forward declarations */

/* Menu IDs - Standard System 7.1 */
#define kAppleMenuID    128  /* Apple menu is ID 128 in our system */
#define kFileMenuID     129
#define kEditMenuID     130
#define kViewMenuID     131
#define kLabelMenuID    132
#define kSpecialMenuID  133
#define kHelpMenuIDLocal ((short)0xBF96)  /* Help menu "?" = -16490 */

/* Apple Menu Items */
#define kAboutItem      1
#define kDeskAccItem    2  /* Desk accessories start here */

/* File Menu Items - Finder specific (System 7.1) */
/* The File menu's items are found by command, never by position: the layout is the 'fmn2' resource's. */
static short ItemOf(short menuID, unsigned cmd) {
    for (short i = 1; i <= 32; i++) if (FinderMenu_Command(menuID, i) == cmd) return i;
    return 0;
}
#define kNewFolderItem  ItemOf(129, kCmdNewMenu)             /* the File > New item (its submenu holds Folder) */
#define kOpenItem       ItemOf(129, kCmdOpen)
#define kPrintItem      ItemOf(129, kCmdPrint)
#define kCloseItem      ItemOf(129, kCmdClose)
#define kGetInfoItem    ItemOf(129, kCmdGetInfo)
#define kSharingItem    ItemOf(135, kCmdSharing)
#define kDuplicateItem  ItemOf(129, kCmdDuplicate)
#define kMakeAliasItem  ItemOf(129, kCmdMakeAlias)
#define kPutAwayItem    ItemOf(129, kCmdPutAway)
#define kFindItem       ItemOf(129, kCmdFind)
#define kFindAgainItem  ItemOf(129, kCmdFindAgain)

/* Edit Menu Items */
#define kUndoItem       1
#define kCutItem        3
#define kCopyItem       4
#define kPasteItem      5
#define kClearItem      6
#define kSelectAllItem  ItemOf(130, kCmdSelectAll)

/* View Menu Items */
#define kBySmallIcon    1
#define kByIcon         2
#define kByName         3
#define kBySize         4
#define kByKind         5
#define kByLabel        6
#define kByDate         7

/* Shut Down and Restart work like the days of the physical power switch: no ACPI, no firmware and no
 * emulator callbacks. Shut Down shows the "safe to switch off" box; Restart pulses the reset lines. */
/* The classic "safe to switch off" box on a black screen, with a generic power-symbol icon. */
static void perform_restart(void);
static void show_safe_to_switch_off(void) {


    /* Draw on the screen itself: the current port is whichever window the menu command came from, and filling that port
     * only blackened one window. */
    {  GrafPtr wp = NULL; GetWMgrPort(&wp); if (wp) SetPort(wp); }
    ClipRect(&qd.screenBits.bounds);
    FillRect(&qd.screenBits.bounds, &qd.black);

    short cx = qd.screenBits.bounds.right / 2, cy = qd.screenBits.bounds.bottom / 2;
    Rect box; SetRect(&box, cx - 230, cy - 45, cx + 230, cy + 45);
    EraseRect(&box);
    ForeColor(blackColor);
    PenSize(1, 1);
    FrameRect(&box);
    Rect inner = box; InsetRect(&inner, 3, 3); FrameRect(&inner);

    {   /* the Note alert icon (alert_note.svg) */

        IconHandle ih; memset(&ih, 0, sizeof ih); ih.fam = IconSys_AlertNote();
        Icon_Draw32(&ih, box.left + 20, box.top + 20, false);
    }

    TextFont(0); TextSize(12);
    const char* msg = "It is now safe to switch off your computer.";
    MoveTo(box.left + 74, cy + 4);
    DrawText(msg, 0, (short)strlen(msg));

    /* Restart button, bottom right; clicking it (or Return/Enter) reboots */
    Rect btn; SetRect(&btn, box.right - 90, box.bottom - 30, box.right - 14, box.bottom - 12);
    PenSize(1, 1);
    FrameRoundRect(&btn, 10, 10);
    MoveTo(btn.left + 13, btn.top + 13);
    DrawText("Restart", 0, 7);
    hal_framebuffer_present();

    InitCursor();
    for (;;) {
        EventRecord ev;
        if (GetNextEvent(mDownMask | keyDownMask, &ev)) {
            if (ev.what == mouseDown && PtInRect(ev.where, &btn)) {
                /* track the button like any other: inverted while the pointer is inside, fires on release inside */


                Boolean inside = true, hit = false;
                InvertRoundRect(&btn, 10, 10); hal_framebuffer_present();
                for (;;) {
                    {   
                      SystemTask(); EventPumpYield(); UpdateCursorDisplay(); }   /* the button state only changes when the events are pumped */
                    Point m; GetMouse(&m);
                    Boolean now = PtInRect(m, &btn);
                    if (now != inside) { inside = now; InvertRoundRect(&btn, 10, 10); hal_framebuffer_present(); }
                    if (!StillDown()) { hit = inside; break; }
                }
                if (inside) { InvertRoundRect(&btn, 10, 10); hal_framebuffer_present(); }
                if (hit) break;
                continue;
            }
            if (ev.what == keyDown && ((ev.message & charCodeMask) == 13 || (ev.message & charCodeMask) == 3)) break;
        }
    }
    perform_restart();
}

static void restart_now(void) {
    /* Classic Mac OS shows nothing: the machine just restarts. */
    perform_restart();
}

static void perform_restart(void) {
#if defined(__x86_64__)
    hal_outb(0xCF9, 0x02); hal_outb(0xCF9, 0x06);      /* reset control register: hard reset */
    hal_outb(0xCF9, 0x0E);
    for (int i = 0; i < 100000; i++) { if (!(hal_inb(0x64) & 2)) break; }
    hal_outb(0x64, 0xFE);                               /* the keyboard controller's reset line */
    /* Load a zero-length IDT, then fault: no handler can be found, so the CPU
     * triple-faults and the machine resets. */
    __asm__ volatile(
        "pushq $0\n\t"
        "pushq $0\n\t"
        "lidt (%%rsp)\n\t"
        "int3\n\t"
        :
        :
        : "memory"
    );
#endif
    platform_halt();
}

/* Forward declarations */
static void HandleAppleMenu(short item);
static void HandleFileMenu(short item);
static void HandleFileCommand(unsigned cmd);

/* ---- File > New: Folder, then a divider and one item per file in System Folder:Templates ------------------------------------- */
#define kFirstTemplateItem 3                      /* after Folder and the divider */
#define kMaxTemplates 16
static DirID gTemplatesDir;
static int TemplateFiles(CatEntry* out) {          /* the files of the Templates folder, by name */
    CatEntry sys, dir, all[kMaxTemplates * 2]; int n = 0, k = 0;
    VRefNum v = VFS_GetBootVRef();
    if (!VFS_Lookup(v, 2, "System Folder", &sys) || !VFS_Lookup(v, sys.id, "Templates", &dir) || dir.kind != kNodeDir) return 0;
    gTemplatesDir = dir.id;
    if (!VFS_Enumerate(v, dir.id, all, kMaxTemplates * 2, &n)) return 0;
    for (int i = 0; i < n && k < kMaxTemplates; i++) {
        if (all[i].kind == kNodeDir || (all[i].flags & kFinderFlagHidden)) continue;
        int j = k++;
        while (j > 0 && strcmp(out[j - 1].name, all[i].name) > 0) { out[j] = out[j - 1]; j--; }
        out[j] = all[i];
    }
    return k;
}
static void RefreshNewMenu(void) {
    MenuHandle nm = GetMenuHandle(138);
    if (!nm) return;
    CatEntry t[kMaxTemplates]; int n = TemplateFiles(t);
    while (CountMItems(nm) > 1) DeleteMenuItem(nm, CountMItems(nm));
    if (n > 0) AppendMenu(nm, (ConstStr255Param)"\002(-");
    for (int i = 0; i < n; i++) {
        Str255 ps; size_t len = strlen(t[i].name); if (len > 31) len = 31;
        AppendMenu(nm, (ConstStr255Param)"\001x");                          /* the name is set afterwards: AppendMenu would read ; ^ ! < / ( in it as codes */
        ps[0] = (unsigned char)len; memcpy(&ps[1], t[i].name, len);
        SetMenuItemText(nm, CountMItems(nm), ps);
    }
    CalcMenuSize(nm);
}
long Finder_NewFromTemplate(VRefNum vref, DirID dir, int index, char* nameOut) {   /* a copy of the template in the folder, "Untitled <its name>": its file ID, or a negative error */
    CatEntry t[kMaxTemplates]; int n = TemplateFiles(t);
    if (index < 0 || index >= n) return -1;
    char base[64], name[256]; strcpy(base, "Untitled "); strncat(base, t[index].name, 40);
    if (!VFS_GenerateUniqueName(vref, dir, base, name)) return -1;
    FileID id = 0;
    if (!VFS_CopyAcross(VFS_GetBootVRef(), t[index].id, vref ? vref : VFS_GetBootVRef(), dir, name, &id)) return -1;
    if (t[index].flags & kFinderFlagStationery) {                       /* the copy is a document, not a pad */
        VRefNum dv = vref ? vref : VFS_GetBootVRef(); CatEntry c;
        if (VFS_GetByID(dv, id, &c)) VFS_SetCatEntryInfo(dv, id, c.type, c.creator, (uint16_t)(c.flags & ~kFinderFlagStationery));
    }
    if (nameOut) strcpy(nameOut, name);
    return (long)id;
}
static void NewFromTemplate(int index) {            /* File > New > <template>, in the front folder window or on the desktop, as New Folder does */
    WindowPtr front = WM_DesktopHasFocus() ? NULL : FrontWindow();
    Boolean inWindow = front && IsFolderWindow(front);
    VRefNum dv = inWindow ? FolderWindow_GetVRef(front) : 0;
    DirID dd = inWindow ? FolderWindow_GetCurrentDir(front) : 2;
    char name[256];
    if (Finder_NewFromTemplate(dv, dd, index, name) < 0) return;
    if (inWindow) {
        FolderWindow_ContentsChanged(front);
        FolderWindow_SelectByName(front, name);
        short at = FolderWindow_FindItemByName(front, name);
        if (at >= 0) FolderWindow_RenameItem(front, at);
        PostEvent(updateEvt, (unsigned long)(uintptr_t)front);
    } else { DrawDesktop(); UserToolbox_PostToFinder(0x646D6F64u /* dmod */); }      /* and a ring-3 Finder that owns the desktop reads it again */
}
static void HandleEditMenu(short item);
static void HandleViewMenu(short item);
static void HandleLabelMenu(short item);
static void HandleInfoMenu(short item);
static void HandleViewMenuFor(short menuID, short item);
static void HandleSpecialMenu(short item);
static void HandleControlPanelsMenu(short item);

/* Main menu command dispatcher */
void DoMenuCommand(short menuID, short item)
{

    serial_printf("*** DoMenuCommand: CALLED with menu=%d, item=%d\n", menuID, item);
    {   /* a menu a ring-3 application made: the application carries the choice out */

        if (UserToolbox_PostMenuChoice(menuID, item)) return;
    }
    MENU_LOG_DEBUG("DoMenuCommand: menu=%d, item=%d\n", menuID, item);

    {   /* Put Away and Eject on a selected disk icon on the desktop: unmount it, safe to remove (the boot volume has none of this) */


        unsigned c = (menuID == 129 || menuID == 133) ? FinderMenu_Command(menuID, item) : 0;
        short winSel = 0; VRefNum dv;

        if (c == kCmdMakeAlias && Desktop_SelectedAliasable() && !(UserToolbox_FrontFinderState(&winSel) && winSel > 0)) {
            Desktop_MakeAliasOfSelected();
            return;
        }
        if ((c == kCmdPutAway || c == kCmdEject) && Desktop_SelectedEjectableVolume(&dv) && !(UserToolbox_FrontFinderState(&winSel) && winSel > 0)) {
            Desktop_EjectVolume(dv);
            return;
        }
    }

    {   /* a Finder command while a ring-3 Finder window is in front: the process carries it out */

        if ((menuID >= 129 && menuID <= 136) || menuID == 138) {
            unsigned c = menuID == 138 && item >= kFirstTemplateItem ? 0x01000000u | (unsigned)(item - kFirstTemplateItem) : FinderMenu_Command(menuID, item);   /* a template: 1 in the top byte, its number below */
            Boolean toDesktop = WM_DesktopHasFocus() && (c == kCmdNewFolder || (c >> 24) == 1 || menuID == 131);       /* New Folder and New > a template go on the desktop when it has the focus */
            if (c && !toDesktop && UserToolbox_ForwardFinderCommand(c)) return;
        }
    }

    switch (menuID) {
        case kAppleMenuID:
            serial_printf("*** DoMenuCommand: Calling HandleAppleMenu(%d)\n", item);
            HandleAppleMenu(item);
            break;

        case kFileMenuID:
            HandleFileMenu(item);
            break;

        case kEditMenuID:
            HandleEditMenu(item);
            break;

        case kViewMenuID:
            HandleViewMenu(item);
            break;

        case kLabelMenuID:
            HandleLabelMenu(item);
            break;

        case kSpecialMenuID:
            HandleSpecialMenu(item);
            break;

        case (short)0xBF97: {   /* the Application menu: switch to the application chosen */

            AppList_Choose(item);
            break;
        }

        case 137: { Wallpaper_Choose(item); break; }   /* File > Finder Wallpaper */
        case 135: HandleInfoMenu(item); break;       /* File > Get Info submenu */
        case 138: if (item >= kFirstTemplateItem) NewFromTemplate(item - kFirstTemplateItem); else HandleFileCommand(FinderMenu_Command(138, item)); break;   /* File > New submenu: Folder, then one item per file in System Folder:Templates */
        case 136: HandleViewMenuFor(136, item); break;   /* View > Arrange submenu */

        case 134:  /* Control Panels submenu */
            HandleControlPanelsMenu(item);
            break;

        default:
            if (AppleMenuItems_ChooseSub(menuID, item)) break;
            if (menuID == kHelpMenuIDLocal) {
                /* Help menu: item 1 = About Balloon Help, item 2 = Show Balloons */
                if (item == 1) {
                    ParamText((ConstStr255Param)"\030About Balloon Help\311",
                              PSTR("Point at items on the screen to\rsee help balloons."),
                              PSTR(""), PSTR(""));
                    NoteAlert(128, NULL);
                }
                /* item 2 (Show Balloons) is a toggle — balloon help not implemented */
            } else {
                MENU_LOG_WARN("Unknown menu ID: %d\n", menuID);
            }
            break;
    }

    /* Clear menu highlighting after command */
    HiliteMenu(0);
}

/*
 * Finder_AdjustMenus - Enable/disable menu items based on current context.
 * Called before MenuSelect to ensure grayed items reflect selection state.
 * This is the standard System 7 menu adjustment pattern.
 */
static void UpdateViewMenuCheckmarks(short activeViewMode);
void Finder_AdjustMenus(void) {
    {  AppList_UpdateMenu(); }   /* the Application menu lists what is running */






    WindowPtr front = FrontWindow();
    Boolean hasFolderWindow = (front && IsFolderWindow(front));
    Boolean hasSelection = false;
    short ring3Sel = 0;

    Boolean ring3Finder = UserToolbox_FrontFinderState(&ring3Sel);   /* a ring-3 Finder window in front: it says what is selected */
    if (ring3Finder) {
        hasFolderWindow = true;

        static const short modeOfView[3] = { 1, 2, 7 };            /* icons, list, buttons */
        short fv = UserToolbox_FrontFinderView(), popup = (short)((fv >> 3) & 1); fv &= 7; if (fv < 0 || fv > 2) fv = 0;
        {   /* as Window / as Pop-up Window: one or the other */
            MenuHandle vm = GetMenuHandle(131);
            for (short i = 1; vm && i <= 12; i++) { unsigned c = FinderMenu_Command(131, i); if (c == kCmdViewWindow) CheckItem(vm, i, !popup); else if (c == kCmdViewPopup) CheckItem(vm, i, popup); }
        }
        UpdateViewMenuCheckmarks(modeOfView[fv]);
        {   /* View > Show Permissions: ticked while the Finder shows the owner, group and access columns */
            MenuHandle vm = GetMenuHandle(131);
            for (short i = 1; vm && i <= 14; i++) if (FinderMenu_Command(131, i) == kCmdViewPerms) CheckItem(vm, i, (UserToolbox_FrontFinderFlags() & 8) != 0);
        }
        {   /* Arrange: a list window's sort column is ticked; an icon window arranges once and keeps no mode */

            short sc = UserToolbox_FrontFinderSort(); MenuHandle arr = GetMenuHandle(136);
            for (short i = 1; arr && i <= 10; i++) {
                unsigned c = FinderMenu_Command(136, i); short n = c == kCmdViewName ? 1 : c == kCmdSortModified ? 2 : c == kCmdViewSize ? 3 : c == kCmdViewKind ? 4 : c == kCmdViewLabel ? 5 : c == kCmdViewOwner ? 6 : c == kCmdViewGroup ? 7 : c == kCmdViewAccess ? 8 : 0;
                if (c) CheckItem(arr, i, fv == 1 && n && n == sc);
            }
        }
    }

    {   /* View: with the desktop focused it takes Icons or Buttons only; as List, as Window and as Pop-up Window are for windows */
        MenuHandle vm = GetMenuHandle(131);
        Boolean desk = WM_DesktopHasFocus();
        for (short i = 1; vm && i <= 12; i++) {
            unsigned c = FinderMenu_Command(131, i);
            if (c == kCmdViewList || c == kCmdViewWindow || c == kCmdViewPopup) { if (desk) { DisableItem(vm, i); CheckItem(vm, i, false); } else EnableItem(vm, i); }
            else if (desk && c == kCmdViewIcon) CheckItem(vm, i, Desktop_GetViewMode() == 1);
            else if (desk && c == kCmdViewButtons) CheckItem(vm, i, Desktop_GetViewMode() == 7);
        }
    }

    /* Check if any items are selected in the front folder window
     * or if a desktop icon is selected when no window is front */
    if (ring3Finder) {
        hasSelection = ring3Sel > 0;
    } else if (hasFolderWindow) {

        hasSelection = FolderWindow_HasSelection(front);
    } else {
        /* Check for selected desktop icon */

        hasSelection = Desktop_HasSelectedIcon();
    }

    {   /* File > Finder Wallpaper: ticked for the front folder, and nothing to choose without one */

        MenuHandle fileMenu = GetMenuHandle(129);
        Boolean can = Wallpaper_AdjustMenu();
        if (fileMenu) { if (can) EnableItem(fileMenu, ItemOf(129, kCmdWallpaper)); else DisableItem(fileMenu, ItemOf(129, kCmdWallpaper)); }
    }

    /* Adjust Edit menu */
    MenuHandle editMenu = GetMenuHandle(kEditMenuID);
    if (editMenu) {

        /* Dynamic Undo text based on undo state.
         * g_finderUndo is defined later in this file — use extern-like access
         * via a helper to avoid forward-reference issues. */


        Boolean canUndo = ring3Finder ? ((UserToolbox_FrontFinderFlags() & 1) != 0) : (Finder_GetUndoType() == 1 /* kFinderUndoTrash */);
        Str255 undoStr;

        /* These were English string literals compiled into this function, so
         * every localised build flipped the Undo item back to English the
         * moment the menus were adjusted - the same fault the Special menu's
         * Clean Up item had. They come from the Edit menu's own STR# now. */
        GetLocalizedString(undoStr, kSTRListFinderEditMenu,
                           canUndo ? kStrUndoMove : kStrCantUndo);
        SetMenuItemText(editMenu, kUndoItem, undoStr);
        if (canUndo) {
            EnableItem(editMenu, kUndoItem);
        } else {
            DisableItem(editMenu, kUndoItem);
        }

        if (hasSelection) {
            EnableItem(editMenu, kCutItem);
            EnableItem(editMenu, kCopyItem);
            EnableItem(editMenu, kClearItem);
        } else {
            DisableItem(editMenu, kCutItem);
            DisableItem(editMenu, kCopyItem);
            DisableItem(editMenu, kClearItem);
        }

        /* Paste follows the scrap. Nothing here touched it before, so it sat
         * at the enabled state it was built with and stayed that way for the
         * session - offering to paste with an empty clipboard, and still
         * offering it when the front window is not somewhere files can go.
         * Passing no destination handle asks GetScrap for the size only. */
        {

            long fileListSize = GetScrap(NULL, FOURCC('f','S','S','p'), NULL);
            Boolean canPaste = hasFolderWindow &&
                               fileListSize > (long)(sizeof(SInt16) + sizeof(UInt8));
            if (canPaste) {
                EnableItem(editMenu, kPasteItem);
            } else {
                DisableItem(editMenu, kPasteItem);
            }
        }
    }

    /* Adjust File menu */
    MenuHandle fileMenu = GetMenuHandle(kFileMenuID);
    if (fileMenu) {
        /* New Folder: disabled in Trash window (can't create folders there) */
        Boolean isTrashWindow = (front && front->refCon == FOURCC('T','R','S','H'));
        if (isTrashWindow) {
            DisableItem(fileMenu, kNewFolderItem);
        } else {
            EnableItem(fileMenu, kNewFolderItem);
        }

        if (hasSelection) {
            EnableItem(fileMenu, kOpenItem);
            EnableItem(fileMenu, kGetInfoItem);
            /* Duplicate and Make Alias disabled in Trash window */
            if (!isTrashWindow) {
                EnableItem(fileMenu, kDuplicateItem);
                EnableItem(fileMenu, kMakeAliasItem);
            } else {
                DisableItem(fileMenu, kDuplicateItem);
                DisableItem(fileMenu, kMakeAliasItem);
            }
        } else {
            DisableItem(fileMenu, kOpenItem);
            DisableItem(fileMenu, kGetInfoItem);
            DisableItem(fileMenu, kDuplicateItem);
            DisableItem(fileMenu, kMakeAliasItem);
        }
        {   /* a desktop icon can have an alias made of it */
            if (Desktop_SelectedAliasable()) EnableItem(fileMenu, kMakeAliasItem); }
        {   /* Get Info's Sharing page is not built yet */
            MenuHandle gi = GetMenuHandle(135);
            if (gi) { short a = ItemOf(135, kCmdSharing); if (a) DisableItem(gi, a); }
            RefreshNewMenu();
        }
        /* Print always disabled (no Print Manager) */
        DisableItem(fileMenu, kPrintItem);
        /* Put Away: only enabled in Trash window with items selected.
         * In System 7, Put Away restores items from Trash to original location. */

        Boolean r3Trash = ring3Finder && (UserToolbox_FrontFinderFlags() & 2);

        if (((isTrashWindow || r3Trash) && hasSelection) || Desktop_SelectedEjectableVolume(NULL)) {
            EnableItem(fileMenu, kPutAwayItem);
        } else {
            DisableItem(fileMenu, kPutAwayItem);
        }
        {   /* Show Original: one alias selected in a ring-3 Finder window */

            if (ring3Finder && (UserToolbox_FrontFinderFlags() & 4)) EnableItem(fileMenu, ItemOf(129, kCmdShowOriginal)); else DisableItem(fileMenu, ItemOf(129, kCmdShowOriginal));
        }
        /* Close: enabled when a window is front, text changes based on context.
         * System 7 shows "Close Window" for Finder windows, "Close" for others. */
        if (front) {
            EnableItem(fileMenu, kCloseItem);
            Str255 closeStr;
            GetLocalizedString(closeStr, kSTRListFinderFileMenu,
                               hasFolderWindow ? kStrCloseWindow : kStrClosePlain);
            SetMenuItemText(fileMenu, kCloseItem, closeStr);
        } else {
            DisableItem(fileMenu, kCloseItem);
        }
    }

    /* Adjust Label menu — checkmark the selected item's label */
    MenuHandle labelMenu = GetMenuHandle(kLabelMenuID);
    if (labelMenu) {

        short activeLabel = -1;

        /* Get the label of the first selected item */
        if (hasFolderWindow && hasSelection) {

            activeLabel = FolderWindow_GetSelectedLabel(front);
        }

        /* Update checkmarks: item 1 is None (label 0), item 2 the rule, items 3..9 are labels 1..7 */
        CheckItem(labelMenu, 1, activeLabel == 0);
        for (short i = 3; i <= 9; i++) {
            CheckItem(labelMenu, i, (i - 2 == activeLabel));
        }
    }

    /* Adjust Special menu */
    MenuHandle specialMenu = GetMenuHandle(kSpecialMenuID);
    if (specialMenu) {
        /* Dynamic "Clean Up" text. System 7 gives item 1 three states: the
         * selection if there is one, otherwise the front folder window,
         * otherwise the desktop.
         *
         * These used to be English string literals compiled into this
         * function, so every localised build flipped the item back to English
         * the moment a window came forward. They come from the Special menu's
         * own STR# now, like every other item in the menu. */
        Str255 cleanUpStr;
        SInt16 whichCleanUp = kStrCleanUpDesktop;
        if (hasFolderWindow && !WM_DesktopHasFocus()) {
            whichCleanUp = hasSelection ? kStrCleanUpSelection : kStrCleanUpWindow;
        }
        GetLocalizedString(cleanUpStr, kSTRListFinderSpecialMenu, whichCleanUp);
        { MenuHandle viewMenu = GetMenuHandle(kViewMenuID); short cu = ItemOf(131, kCmdCleanUp);
          if (viewMenu && cu) SetMenuItemText(viewMenu, cu, cleanUpStr); }      /* Clean Up lives in View now */

        /* Empty Trash grayed when trash is empty */

        if (Trash_IsEmptyAll()) {
            DisableItem(specialMenu, ItemOf(133, kCmdEmptyTrash));
        } else {
            EnableItem(specialMenu, ItemOf(133, kCmdEmptyTrash));
        }
        /* Eject: a disk other than the boot volume is selected on the desktop. Erase Disk stays off. */

        if (Desktop_SelectedEjectableVolume(NULL)) EnableItem(specialMenu, ItemOf(133, kCmdEject));
        else DisableItem(specialMenu, ItemOf(133, kCmdEject));
        DisableItem(specialMenu, ItemOf(133, kCmdEraseDisk));
    }
}

/* Apple Menu Handler */
static Boolean GetMenuItemCString(short menuID, short item, char *out, size_t outSize)
{
    if (!out || outSize == 0) {
        return false;
    }

    MenuHandle menu = GetMenuHandle(menuID);
    if (!menu) {
        return false;
    }

    Str255 itemText;
    GetMenuItemText(menu, item, itemText);

    size_t len = itemText[0];
    if (len >= outSize) {
        len = outSize - 1;
    }

    memcpy(out, &itemText[1], len);
    out[len] = '\0';
    return true;
}

static void HandleAppleMenu(short item)
{
    char itemName[256];
    {   /* an entry of the Apple Menu Items folder */

        short ic = 0; GetItemIcon(GetMenuHandle(kAppleMenuID), item, &ic);
        if (AppleMenuItems_Choose(ic)) return;
    }
    if (!GetMenuItemCString(kAppleMenuID, item, itemName, sizeof(itemName))) {
        MENU_LOG_WARN("Apple Menu: unable to resolve item %d\n", item);
        return;
    }

    if (strcmp(itemName, "About This Computer") == 0) {
        MENU_LOG_DEBUG("About This Computer...\n");

        AboutWindow_ShowOrToggle();
        return;
    }

    if (strcmp(itemName, "Desktop Patterns...") == 0) {
        MENU_LOG_DEBUG("Apple Menu > Desktop Patterns...\n");
        OpenDesktopCdev();
        return;
    }

    if (strcmp(itemName, "Date & Time...") == 0) {
        MENU_LOG_DEBUG("Apple Menu > Date & Time...\n");
        Cdev_Open("Date & Time");
        return;
    }

    if (strcmp(itemName, "Mouse...") == 0) {
        MENU_LOG_DEBUG("Apple Menu > Mouse...\n");
        Cdev_Open("Mouse");
        return;
    }

    if (strcmp(itemName, "Keyboard...") == 0) {
        MENU_LOG_DEBUG("Apple Menu > Keyboard...\n");
        Cdev_Open("Keyboard");
        return;
    }

    if (strcmp(itemName, "Control Strip...") == 0) {
        MENU_LOG_DEBUG("Apple Menu > Control Strip...\n");
        ControlStrip_Toggle();
        return;
    }

    if (strcmp(itemName, "Notepad") == 0) {
        MENU_LOG_DEBUG("Apple Menu > Notepad\n");
        WindowPtr notepadWin;
        Notepad_Open(&notepadWin);
        return;
    }

    if (strcmp(itemName, "-") == 0) {
        return;
    }

    /* Try to open as a desk accessory via OpenDeskAcc.
     * This handles Calculator, Key Caps, Alarm Clock, and any
     * other DAs registered with the Desk Manager. */
    {

        SInt16 refNum = OpenDeskAcc(itemName);
        if (refNum >= 0) {
            MENU_LOG_DEBUG("Apple Menu: Opened DA '%s' (refNum=%d)\n", itemName, refNum);
            return;
        }
    }

    MENU_LOG_WARN("Unknown Apple menu item: '%s' (index %d)\n", itemName, item);
}

/* Control Panels Menu Handler */
static void HandleControlPanelsMenu(short item)
{
    char itemName[256];
    if (!GetMenuItemCString(134, item, itemName, sizeof(itemName))) {
        MENU_LOG_WARN("Control Panels Menu: unable to resolve item %d\n", item);
        return;
    }

    if (strcmp(itemName, "Desktop Patterns...") == 0) {
        MENU_LOG_DEBUG("Control Panels > Desktop Patterns...\n");
        OpenDesktopCdev();
        return;
    }

    if (strcmp(itemName, "Date & Time...") == 0) {
        MENU_LOG_DEBUG("Control Panels > Date & Time...\n");
        Cdev_Open("Date & Time");
        return;
    }

    if (strcmp(itemName, "Mouse...") == 0) {
        MENU_LOG_DEBUG("Control Panels > Mouse...\n");
        Cdev_Open("Mouse");
        return;
    }

    if (strcmp(itemName, "Keyboard...") == 0) {
        MENU_LOG_DEBUG("Control Panels > Keyboard...\n");
        Cdev_Open("Keyboard");
        return;
    }

    if (strcmp(itemName, "Control Strip...") == 0) {
        MENU_LOG_DEBUG("Control Panels > Control Strip...\n");
        ControlStrip_Toggle();
        return;
    }

    MENU_LOG_WARN("Unknown Control Panels menu item: '%s' (index %d)\n", itemName, item);
}

/* File Menu Handler - Finder specific */
static void HandleFileMenu(short item)
{
    HandleFileCommand(FinderMenu_Command(129, item));   /* the item's command, from the 'fmn2' resource: nothing here counts items */
}

static void HandleFileCommand(unsigned cmd)
{
    switch (cmd) {
        case kCmdNewFolder: {
            MENU_LOG_INFO("File > New Folder\n");
            /* Create new folder in current window or desktop */






            WindowPtr front = WM_DesktopHasFocus() ? NULL : FrontWindow();      /* the desktop has the focus: the folder goes on it */
            VRefNum targetVRef = 0;
            DirID targetDir = 2;  /* Default to desktop */

            /* If front window is a folder window, create in that folder */
            if (front && IsFolderWindow(front)) {
                targetVRef = FolderWindow_GetVRef(front);
                targetDir = FolderWindow_GetCurrentDir(front);
                MENU_LOG_DEBUG("Creating folder in folder window (vref=%d, dir=%d)\n",
                             targetVRef, targetDir);
            } else {
                MENU_LOG_DEBUG("Creating folder on desktop (dir=2)\n");
            }

            /* Generate unique name */
            char folderName[256];
            if (!VFS_GenerateUniqueName(targetVRef, targetDir, "untitled folder", folderName)) {
                MENU_LOG_DEBUG("Failed to generate unique folder name\n");
                break;
            }

            /* Create the folder */
            DirID newFolderID;
            if (VFS_CreateFolder(targetVRef, targetDir, folderName, &newFolderID)) {
                MENU_LOG_DEBUG("Created new folder '%s' with ID %d\n", folderName, (int)newFolderID);

                /* Refresh the window or desktop */
                if (front && IsFolderWindow(front)) {
                    FolderWindow_ContentsChanged(front);

                    /* Select the new folder and initiate rename.
                     * In System 7, New Folder creates the item selected
                     * with its name ready for editing. */



                    FolderWindow_SelectByName(front, folderName);
                    short newIdx = FolderWindow_FindItemByName(front, folderName);
                    if (newIdx >= 0) {
                        FolderWindow_RenameItem(front, newIdx);
                    }

                    PostEvent(updateEvt, (unsigned long)(uintptr_t)front);
                } else {
                    DrawDesktop();
                }
            } else {
                MENU_LOG_DEBUG("Failed to create folder '%s'\n", folderName);
            }
            break;
        }

        case kCmdOpen: {
            MENU_LOG_INFO("File > Open\n");
            /* Open selected item in Finder window - or open front window's selected item */

            OpenSelectedItems();
            break;
        }

        case kCmdPrint: {
            MENU_LOG_INFO("File > Print\n");
            /* Print selected item - used for printing documents from Finder */
            MENU_LOG_DEBUG("Print not implemented for Finder\n");
            break;
        }

        case kCmdClose: {
            MENU_LOG_INFO("File > Close\n");
            /* Close current window - standard close operation */

            WindowPtr front = FrontWindow();
            if (front && front->visible) {
                MENU_LOG_DEBUG("Closing front window 0x%08x\n", (unsigned int)P2UL(front));
                CloseWindow(front);
            }
            break;
        }

        case kCmdGetInfo: {
            MENU_LOG_INFO("File > Get Info\n");
            /* Show Get Info for selected item — works from folder windows and desktop */

            ShowGetInfoDialog(FrontWindow());  /* NULL = desktop selection */
            break;
        }

        case kCmdSharing: {
            MENU_LOG_INFO("File > Sharing...\n");
            /* Show Sharing settings for selected item */
            MENU_LOG_DEBUG("Sharing settings not implemented\n");
            break;
        }

        case kCmdDuplicate: {
            MENU_LOG_INFO("File > Duplicate\n");
            /* Duplicate selected items in Finder */

            WindowPtr front = FrontWindow();
            if (front) {
                DuplicateSelectedItems(front);
            }
            break;
        }

        case kCmdMakeAlias: {
            MENU_LOG_INFO("File > Make Alias\n");
            /* Create alias of selected items */

            WindowPtr front = FrontWindow();
            if (front) {
                MakeAliasOfSelectedItems(front);
            }
            break;
        }

        case kCmdPutAway: {
            MENU_LOG_INFO("File > Put Away\n");
            /* Put away selected item - move to trash or eject volume */

            WindowPtr front = FrontWindow();
            if (front) {
                PutAwaySelectedItems(front);
            }
            break;
        }

        case kCmdFind: {
            MENU_LOG_INFO("File > Find...\n");
            /* Show Find dialog to search for files */

            OSErr err = ShowFind();
            if (err != noErr) {
                MENU_LOG_DEBUG("ShowFind failed with error %d\n", err);
            }
            break;
        }

        case kCmdFindAgain: {
            MENU_LOG_INFO("File > Find Again\n");
            /* Repeat the last find operation */

            OSErr err = FindAgain();
            if (err != noErr) {
                MENU_LOG_DEBUG("FindAgain failed with error %d\n", err);
            }
            break;
        }

        default:
            MENU_LOG_WARN("Unknown File menu command: %08x\n", cmd);
            break;
    }
}

/* Edit Menu Handler - System 7.1 standard */
static void HandleEditMenu(short item)
{



    /*
     * System 7 Edit menu routing: Always call SystemEdit() first.
     * If a desk accessory is active, it handles the edit command and
     * SystemEdit returns true. If no DA is active, it returns false
     * and we fall through to the Finder's own edit handling.
     *
     * SystemEdit uses the same item codes: 1=Undo, 3=Cut, 4=Copy,
     * 5=Paste, 6=Clear.
     */
    if (item >= kUndoItem && item <= kClearItem) {
        if (SystemEdit(item)) {
            MENU_LOG_DEBUG("Edit item %d handled by desk accessory\n", item);
            return;  /* DA handled it */
        }
    }

    unsigned cmd = FinderMenu_Command(130, item);       /* the item's command, from the 'fmn2' resource: nothing here counts items */
    switch (cmd) {
        case kCmdUndo: {
            MENU_LOG_INFO("Edit > Undo\n");

            Finder_Undo();
            break;
        }

        case kCmdCut: {
            MENU_LOG_INFO("Edit > Cut\n");

            Finder_Cut();
            break;
        }

        case kCmdCopy: {
            MENU_LOG_INFO("Edit > Copy\n");

            Finder_Copy();
            break;
        }

        case kCmdPaste: {
            MENU_LOG_INFO("Edit > Paste\n");

            Finder_Paste();
            break;
        }

        case kCmdClear: {
            MENU_LOG_INFO("Edit > Clear\n");

            Finder_Clear();
            break;
        }

        case kCmdSelectAll: {
            MENU_LOG_INFO("Edit > Select All\n");

            Finder_SelectAll();
            break;
        }

        default:
            MENU_LOG_WARN("Unknown Edit menu item: %d\n", item);
            break;
    }
}

/* View Menu Handler - System 7.1 Finder views */
/*
 * UpdateViewMenuCheckmarks - Sync View menu checkmarks with current window's view mode.
 * Called when switching views and when the front window changes.
 */
static short ViewModeOfCmd(unsigned cmd) {              /* the folder-window view mode a View/Arrange command stands for, 0 if none */
    switch (cmd) {
        case kCmdViewIcon: return 1;
        case kCmdViewName: case kCmdViewList: return 2;
        case kCmdViewSize: return 3;
        case kCmdViewKind: return 4;
        case kCmdViewLabel: return 5;
        case kCmdViewDate: return 6;
        default: break;
    }
    return 0;
}

static void UpdateViewMenuCheckmarks(short activeViewMode) {



    /* View: "as Icons" is mode 1, "as List" any list mode; Arrange marks the list's sort. Found by command, not position. */
    MenuHandle viewMenu = GetMenuHandle(kViewMenuID);
    for (short i = 1; viewMenu && i <= 12; i++) {
        unsigned c = FinderMenu_Command(131, i);
        if (c == kCmdViewIcon) CheckItem(viewMenu, i, activeViewMode == 1);
        else if (c == kCmdViewList) CheckItem(viewMenu, i, activeViewMode >= 2 && activeViewMode != 7);
        else if (c == kCmdViewButtons) CheckItem(viewMenu, i, activeViewMode == 7);
    }
    MenuHandle arr = GetMenuHandle(136);
    for (short i = 1; arr && i <= 10; i++) {
        short m = ViewModeOfCmd(FinderMenu_Command(136, i));
        if (m) CheckItem(arr, i, m == activeViewMode);
    }
}

static void CleanUpFrontWindow(void) {                  /* View > Clean Up: the window's selection or all of it, or the desktop */


    WindowPtr front = WM_DesktopHasFocus() ? NULL : FrontWindow();            /* the desktop has the focus: it is what gets cleaned up */
    if (front && IsFolderWindow(front)) {


        VRefNum vref; FileID fid;
        FolderWindow_CleanUp(front, FolderWindow_GetSelectedItem(front, &vref, &fid));
    } else {
        ArrangeDesktopIcons();
    }
}

/* View (131) and its Arrange submenu (136): both resolve the item to a command first. */
static void HandleViewMenuFor(short menuID, short item)
{


    WindowPtr front = FrontWindow();
    unsigned cmd = FinderMenu_Command(menuID, item);
    if (cmd == kCmdCleanUp) { MENU_LOG_INFO("View > Clean Up\n"); CleanUpFrontWindow(); return; }
    if (WM_DesktopHasFocus() && (cmd == kCmdViewIcon || cmd == kCmdViewButtons)) {         /* the desktop has the focus: its own view, icons or buttons */
        Desktop_SetViewMode(cmd == kCmdViewIcon ? 1 : 7);
        return;                                                                           /* the ticks are set when the menu next opens */
    }
    short mode = ViewModeOfCmd(cmd);
    if (mode) {
        MENU_LOG_INFO("View > mode %d\n", mode);
        if (front) SetWindowViewMode(front, mode);
        UpdateViewMenuCheckmarks(mode);
    } else if (cmd) {
        MENU_LOG_WARN("View menu command not built yet\n");
    }
}

static void HandleViewMenu(short item) { HandleViewMenuFor(131, item); }

static void HandleInfoMenu(short item)                  /* File > Get Info > General Information, Sharing, Memory */
{


    unsigned cmd = FinderMenu_Command(135, item);
    if (cmd == kCmdGetInfoGeneral) ShowGetInfoDialog(FrontWindow());
    else if (cmd == kCmdSecurity) ShowSecurityDialog(FrontWindow());
}

/*
 * Finder_UpdateViewMenuForWindow - Update View menu checkmarks for the given window.
 * Called when a window becomes frontmost (window activation).
 */
void Finder_UpdateViewMenuForWindow(WindowPtr w) {



    if (w && IsFolderWindow(w)) {
        short mode = FolderWindow_GetViewMode(w);
        if (mode >= 1 && mode <= 6) {
            UpdateViewMenuCheckmarks(mode);
        }
    }
}

/* Label Menu Handler - System 7.1 label colors */
static void HandleLabelMenu(short item)
{



    const char* labelNames[] = {
        "None",
        "Essential",
        "Hot",
        "In Progress",
        "Cool",
        "Personal",
        "Project 1",
        "Project 2"
    };

    WindowPtr front = FrontWindow();

    /* 'lbl0' is None, 'lbl1'..'lbl7' the labels; a rule has no command */
    unsigned cmd = FinderMenu_Command(132, item);
    if (cmd >= kCmdLabel0 && cmd <= kCmdLabel0 + 7) {
        short label = (short)(cmd - kCmdLabel0);
        MENU_LOG_INFO("Label > %s\n", labelNames[label]);
        /* Apply label to selection */
        if (front) {
            ApplyLabelToSelection(front, label);
        }
    } else if (cmd == 0) {
        /* the rule */
    } else {
        MENU_LOG_WARN("Unknown Label menu item: %d\n", item);
    }
}

/* Special Menu Handler - System 7.1 Special menu */
static void HandleSpecialMenu(short item)
{



    unsigned cmd = FinderMenu_Command(133, item);       /* the item's command, from the 'fmn2' resource: nothing here counts items */
    switch (cmd) {
        case kCmdEmptyTrash: {  /* Empty Trash */
            MENU_LOG_INFO("Special > Empty Trash\n");
            OSErr err = EmptyTrash(false);
            if (err == noErr) {
                MENU_LOG_DEBUG("Trash emptied successfully\n");

                UserToolbox_PostToFinder(0x72667368u /* rfsh */);        /* a Trash window empties */
                Desktop_RefreshTrashIcon();                               /* and the can on the desktop is empty again */
            } else {
                MENU_LOG_WARN("Failed to empty trash (error %d)\n", err);
            }
            break;
        }

        case 0: {  /* a rule */
            return;
        }

        case kCmdEject: {  /* Eject */
            MENU_LOG_INFO("Special > Eject\n");
            /* Eject removable media - platform specific */
            MENU_LOG_DEBUG("Eject: Ejecting removable media\n");
            break;
        }

        case kCmdEraseDisk: {  /* Erase Disk */
            MENU_LOG_INFO("Special > Erase Disk\n");
            /* Show erase disk confirmation dialog */
            MENU_LOG_DEBUG("Erase Disk: Confirmation dialog would appear\n");
            break;
        }

        case kCmdRestart: {  /* Restart */
            MENU_LOG_INFO("Special > Restart\n");
            Finder_Restart();
            break;
        }

        case kCmdLogOff: {   /* Log Off: the session ends and Login asks again */
            MENU_LOG_INFO("Special > Log Off\n");
            Accounts_RequestLogOff();
            break;
        }

        case kCmdShutDown: {  /* Shut Down */
            MENU_LOG_INFO("Special > Shut Down\n");
            Finder_PowerKey();
            break;
        }

        default:
            MENU_LOG_WARN("Unknown Special menu item: %d\n", item);
            break;
    }
}

/* Special > Restart (and the login screen's): real System 7 asks before restarting. */
void Finder_Restart(void) {
    if (CautionAlert(9011, NULL) != 1) return;  /* Cancel */
    SystemFile_Flush(); ShutdownCheck_Clean();
    restart_now();
}

/* Special > Shut Down, and the power key. Real System 7 asks first. */
void Finder_PowerKey(void) {
    ParamText(PSTR(""), PSTR(""), PSTR(""), PSTR(""));
    short hit = CautionAlert(9010, NULL);                /* Shut Down, Cancel, Restart, Sleep */
    if (hit == 3) { SystemFile_Flush(); ShutdownCheck_Clean(); restart_now(); return; }
    /* Sleep (hit 4) waits for ACPI sleep states (AML); until then it behaves as Cancel. */
    if (hit != 1) return;
    SystemFile_Flush(); ShutdownCheck_Clean();
    show_safe_to_switch_off();
    platform_halt();
}

/* ========================================================================
 * FINDER OPERATION STUBS - implementations provided by Finder module
 * ======================================================================== */

/* File Operations */
void OpenSelectedItems(void) {
    MENU_LOG_DEBUG("OpenSelectedItems called\n");

    /* Get front window */

    WindowPtr frontWin = FrontWindow();

    /* If no folder window is front, try to open the selected desktop icon */

    if (!frontWin || !IsFolderWindow(frontWin)) {

        Desktop_OpenSelectedIcon();
        return;
    }

    /* Call folder window open helper - simulates double-click on selected item */

    FolderWindow_OpenSelected(frontWin);
    MENU_LOG_DEBUG("OpenSelectedItems: Opened selected item\n");
}

void ShowGetInfoDialog(WindowPtr w) {
    MENU_LOG_DEBUG("ShowGetInfoDialog called\n");





    VRefNum vref;
    FileID fileID;

    if (w && IsFolderWindow(w)) {
        /* Get selected item from folder window */
        if (!FolderWindow_GetSelectedItem(w, &vref, &fileID)) {
            MENU_LOG_DEBUG("ShowGetInfoDialog: No item selected\n");
            return;
        }
    } else {
        /* Try desktop icon selection */

        if (!Desktop_GetSelectedIconInfo(&vref, &fileID)) {
            MENU_LOG_DEBUG("ShowGetInfoDialog: No desktop icon selected\n");
            return;
        }
    }

    GetInfo_Show(vref, fileID);
    MENU_LOG_DEBUG("ShowGetInfoDialog: Displayed Get Info for fileID=%d\n", (int)fileID);
}

void ShowSecurityDialog(WindowPtr w) {
    VRefNum vref; FileID fileID;
    if (w && IsFolderWindow(w)) { if (!FolderWindow_GetSelectedItem(w, &vref, &fileID)) return; }
    else if (!Desktop_GetSelectedIconInfo(&vref, &fileID)) return;
    GetInfo_ShowSecurity(vref, fileID);
}

void DuplicateSelectedItems(WindowPtr w) {
    MENU_LOG_DEBUG("DuplicateSelectedItems called\n");

    if (!w) {
        /* Get front window if not specified */

        w = FrontWindow();
    }

    if (!w) {
        MENU_LOG_DEBUG("DuplicateSelectedItems: No window\n");
        return;
    }

    /* Check if it's a folder window */

    if (!IsFolderWindow(w)) {
        MENU_LOG_DEBUG("DuplicateSelectedItems: Window is not a folder window\n");
        return;
    }

    /* Call folder window duplicate helper */

    FolderWindow_DuplicateSelected(w);
    MENU_LOG_DEBUG("DuplicateSelectedItems: Duplicated selected items\n");
}

void MakeAliasOfSelectedItems(WindowPtr w) {
    MENU_LOG_DEBUG("MakeAliasOfSelectedItems called\n");

    if (!w) {
        /* Get front window if not specified */

        w = FrontWindow();
    }

    if (!w) {
        MENU_LOG_DEBUG("MakeAliasOfSelectedItems: No window\n");
        return;
    }

    /* Check if it's a folder window */

    if (!IsFolderWindow(w)) {
        MENU_LOG_DEBUG("MakeAliasOfSelectedItems: Window is not a folder window\n");
        return;
    }

    /* Get selected items as FSSpec array */

    FSSpec* specs = NULL;
    short count = FolderWindow_GetSelectedAsSpecs(w, &specs);

    if (count == 0 || !specs) {
        MENU_LOG_DEBUG("MakeAliasOfSelectedItems: No items selected\n");
        return;
    }

    MENU_LOG_DEBUG("MakeAliasOfSelectedItems: Creating aliases for %d items\n", count);

    /* Get current folder location */


    VRefNum vref = FolderWindow_GetVRef(w);
    DirID dirID = FolderWindow_GetCurrentDir(w);

    /* Create alias for each selected item.
     *
     * This used to go through FSMakeFSSpec and CreateAlias, which are built
     * on the classic File Manager. That layer's volume registry is a stub, so
     * FSMakeFSSpec returned nsvErr before an alias was ever attempted and the
     * command silently did nothing. Aliases are created on the VFS now, like
     * every other Finder operation that works. */



    for (short i = 0; i < count; i++) {
        unsigned char nameLen = specs[i].name[0];
        char cName[256];
        if (nameLen > 0) {
            memcpy(cName, &specs[i].name[1], nameLen);
        }
        cName[nameLen] = '\0';

        CatEntry target;
        if (!VFS_Lookup(vref, dirID, cName, &target)) {
            MENU_LOG_DEBUG("MakeAlias: '%s' is not in this folder any more\n", cName);
            continue;
        }

        char wanted[256];
        snprintf(wanted, sizeof(wanted), "%s alias", cName);

        char aliasName[256];
        if (!VFS_GenerateUniqueName(vref, dirID, wanted, aliasName)) {
            MENU_LOG_DEBUG("MakeAlias: no free name for '%s'\n", wanted);
            continue;
        }

        if (Finder_CreateAliasFile(vref, dirID, aliasName, &target, NULL)) {
            MENU_LOG_INFO("Made alias '%s' for '%s'\n", aliasName, cName);
        }
    }

    /* Free the specs array */
    DisposePtr((Ptr)specs);

    FolderWindow_ContentsChanged(w);

    MENU_LOG_DEBUG("MakeAliasOfSelectedItems: Complete\n");
}

void PutAwaySelectedItems(WindowPtr w) {
    MENU_LOG_DEBUG("PutAwaySelectedItems called\n");

    /* Put Away restores selected items from Trash to their original location.
     * This mirrors Finder_Undo's trash restore logic. */






    if (!w) w = FrontWindow();
    if (!w || !IsFolderWindow(w)) return;

    /* Only works in Trash window */
    if (w->refCon != FOURCC('T','R','S','H')) {
        MENU_LOG_DEBUG("PutAwaySelectedItems: Not a trash window\n");
        return;
    }




    VRefNum vref = FolderWindow_GetVRef(w);
    if (vref == 0) vref = VFS_GetBootVRef();

    DirID trashDir = 0;
    if (!Trash_GetDir(vref, &trashDir)) return;

    FileID selectedIDs[32];
    short count = 0;
    FolderWindow_GetSelectedFileIDs(w, selectedIDs, &count);

    if (count == 0) return;

    short restored = 0;
    for (short i = 0; i < count; i++) {
        /* Get entry to find its original parent (stored in CatEntry.parent) */
        CatEntry entry;
        if (VFS_GetByID(vref, selectedIDs[i], &entry)) {
            /* Move back to root directory (original parent tracking not yet available) */
            DirID destDir = 2;  /* Root directory as fallback */
            if (VFS_Move(vref, trashDir, selectedIDs[i], destDir, NULL)) {
                restored++;
            }
        }
    }

    MENU_LOG_DEBUG("PutAwaySelectedItems: Restored %d of %d items\n", restored, count);

    FolderWindow_ContentsChanged(w);
}

/* ============================================================================
 * Finder Undo State — tracks the last undoable operation
 * Currently supports "Undo Move to Trash" (restore from Trash)
 * ============================================================================ */

#define kFinderUndoNone     0
#define kFinderUndoTrash    1   /* Last operation was move-to-trash */
#define kMaxUndoItems       32

static struct {
    short   type;                       /* kFinderUndoNone or kFinderUndoTrash */
    VRefNum vref;                       /* Volume of original location */
    DirID   parentDir;                  /* Original parent directory */
    FileID  fileIDs[kMaxUndoItems];     /* IDs of trashed items */
    short   count;                      /* Number of trashed items */
} g_finderUndo = { kFinderUndoNone, 0, 0, {0}, 0 };

/*
 * Finder_GetUndoType - Return the current undo type for menu text adjustment.
 */
short Finder_GetUndoType(void) {
    return (g_finderUndo.type == kFinderUndoTrash && g_finderUndo.count > 0)
           ? kFinderUndoTrash : kFinderUndoNone;
}

/*
 * Finder_RecordTrashUndo - Record items that were moved to Trash.
 * Called from FolderWindow_DeleteSelected after successful Trash_MoveNode.
 */
void Finder_RecordTrashUndo(VRefNum vref, DirID parentDir, FileID fileID) {
    /* If this is a new undo batch (different parent or first item), reset */
    if (g_finderUndo.type != kFinderUndoTrash ||
        g_finderUndo.vref != vref ||
        g_finderUndo.parentDir != parentDir) {
        g_finderUndo.type = kFinderUndoTrash;
        g_finderUndo.vref = vref;
        g_finderUndo.parentDir = parentDir;
        g_finderUndo.count = 0;
    }

    if (g_finderUndo.count < kMaxUndoItems) {
        g_finderUndo.fileIDs[g_finderUndo.count++] = fileID;
    }
}

/* Edit Operations */
void Finder_Undo(void) {


    if (g_finderUndo.type == kFinderUndoNone || g_finderUndo.count == 0) {
        SysBeep(1);  /* Nothing to undo */
        return;
    }

    if (g_finderUndo.type == kFinderUndoTrash) {
        /* Undo Move to Trash: move items back from Trash to original location */



        DirID trashDir = 0;
        if (!Trash_GetDir(g_finderUndo.vref, &trashDir)) {
            SysBeep(1);
            g_finderUndo.type = kFinderUndoNone;
            return;
        }

        short restored = 0;
        for (short i = 0; i < g_finderUndo.count; i++) {
            FileID id = g_finderUndo.fileIDs[i];
            const char* name = VFS_GetNameByID(g_finderUndo.vref, trashDir, id);
            if (name && VFS_Move(g_finderUndo.vref, trashDir, id,
                                 g_finderUndo.parentDir, name)) {
                restored++;
            }
        }

        MENU_LOG_INFO("Finder_Undo: Restored %d of %d items from Trash\n",
                      restored, g_finderUndo.count);

        /* Refresh the front window to show restored items */


        WindowPtr front = FrontWindow();
        if (front && IsFolderWindow(front)) {
            FolderWindow_ContentsChanged(front);
        }

        /* Refresh trash icon */

        Desktop_RefreshTrashIcon();

        /* Clear undo state */
        g_finderUndo.type = kFinderUndoNone;
        g_finderUndo.count = 0;
    }
}

void Finder_Cut(void) {
    MENU_LOG_DEBUG("Finder_Cut called\n");

    /* Get front window */

    WindowPtr frontWin = FrontWindow();
    if (!frontWin) {
        MENU_LOG_DEBUG("Finder_Cut: No front window\n");
        return;
    }

    /* Check if it's a folder window */

    if (!IsFolderWindow(frontWin)) {
        MENU_LOG_DEBUG("Finder_Cut: Front window is not a folder window\n");
        return;
    }

    /* Get selected items as FSSpec array */

    FSSpec* specs = NULL;
    short count = FolderWindow_GetSelectedAsSpecs(frontWin, &specs);

    if (count == 0 || !specs) {
        MENU_LOG_DEBUG("Finder_Cut: No items selected\n");
        return;
    }

    MENU_LOG_DEBUG("Finder_Cut: Cutting %d items to clipboard\n", count);

    /* Copy to clipboard with CUT flag set */
    /* Format: [count:2 bytes][cutMode:1 byte][FSSpec array] */



    ZeroScrap();  /* Clear clipboard */

    /* Calculate total size: count + cutMode + FSSpec array */
    /* Check for integer overflow: count and sizeof multiplication */
    if ((size_t)(count) > (SIZE_MAX / sizeof(FSSpec))) {   /* as size_t: a negative count is caught too */
        MENU_LOG_DEBUG("Finder_Cut: Integer overflow in clipboard data size calculation\n");
        DisposePtr((Ptr)specs);
        return;
    }
    long dataSize = sizeof(SInt16) + sizeof(UInt8) + (sizeof(FSSpec) * count);
    void* data = NewPtr(dataSize);
    if (!data) {
        MENU_LOG_DEBUG("Finder_Cut: malloc failed\n");
        DisposePtr((Ptr)specs);
        return;
    }

    /* Pack data: count, cutMode=1, FSSpec array */
    *(SInt16*)data = count;
    *((UInt8*)data + sizeof(SInt16)) = 1;  /* cutMode = 1 for Cut */
    memcpy((char*)data + sizeof(SInt16) + sizeof(UInt8), specs, sizeof(FSSpec) * count);

    /* Put to scrap with 'fSSp' type */
    PutScrap(dataSize, FOURCC('f','S','S','p'), data);

    MENU_LOG_DEBUG("Finder_Cut: Successfully cut %d items to clipboard\n", count);

    /* Free buffers */
    DisposePtr((Ptr)data);
    DisposePtr((Ptr)specs);
}

void Finder_Copy(void) {
    MENU_LOG_DEBUG("Finder_Copy called\n");

    /* Get front window */

    WindowPtr frontWin = FrontWindow();
    if (!frontWin) {
        MENU_LOG_DEBUG("Finder_Copy: No front window\n");
        return;
    }

    /* Check if it's a folder window */

    if (!IsFolderWindow(frontWin)) {
        MENU_LOG_DEBUG("Finder_Copy: Front window is not a folder window\n");
        return;
    }

    /* Get selected items as FSSpec array */

    FSSpec* specs = NULL;
    short count = FolderWindow_GetSelectedAsSpecs(frontWin, &specs);

    if (count == 0 || !specs) {
        MENU_LOG_DEBUG("Finder_Copy: No items selected\n");
        return;
    }

    MENU_LOG_DEBUG("Finder_Copy: Copying %d items to clipboard\n", count);

    /* Copy to clipboard using basic Scrap Manager */
    /* Format: [count:2 bytes][cutMode:1 byte][FSSpec array] */



    ZeroScrap();  /* Clear clipboard */

    /* Calculate total size: count + cutMode + FSSpec array */
    /* Check for integer overflow: count and sizeof multiplication */
    if ((size_t)(count) > (SIZE_MAX / sizeof(FSSpec))) {   /* as size_t: a negative count is caught too */
        MENU_LOG_DEBUG("Finder_Copy: Integer overflow in clipboard data size calculation\n");
        DisposePtr((Ptr)specs);
        return;
    }
    long dataSize = sizeof(SInt16) + sizeof(UInt8) + (sizeof(FSSpec) * count);
    void* data = NewPtr(dataSize);
    if (!data) {
        MENU_LOG_DEBUG("Finder_Copy: malloc failed\n");
        DisposePtr((Ptr)specs);
        return;
    }

    /* Pack data: count, cutMode=0, FSSpec array */
    *(SInt16*)data = count;
    *((UInt8*)data + sizeof(SInt16)) = 0;  /* cutMode = 0 for Copy */
    memcpy((char*)data + sizeof(SInt16) + sizeof(UInt8), specs, sizeof(FSSpec) * count);

    /* Put to scrap with 'fSSp' type (file FSSpec) */
    PutScrap(dataSize, FOURCC('f','S','S','p'), data);

    MENU_LOG_DEBUG("Finder_Copy: Successfully copied %d items to clipboard\n", count);

    /* Free buffers */
    DisposePtr((Ptr)data);
    DisposePtr((Ptr)specs);
}

void Finder_Paste(void) {
    MENU_LOG_DEBUG("Finder_Paste called\n");

    /* Get front window */

    WindowPtr frontWin = FrontWindow();
    if (!frontWin) {
        MENU_LOG_DEBUG("Finder_Paste: No front window\n");
        return;
    }

    /* Check if it's a folder window */

    if (!IsFolderWindow(frontWin)) {
        MENU_LOG_DEBUG("Finder_Paste: Front window is not a folder window\n");
        return;
    }

    /* Get files from clipboard using basic Scrap Manager */

    /* NewHandle, DisposeHandle now provided by MemoryManager.h */

    Handle scrapHandle = NewHandle(0);
    if (!scrapHandle) {
        MENU_LOG_DEBUG("Finder_Paste: Failed to allocate handle\n");
        return;
    }

    long scrapSize = GetScrap(scrapHandle, FOURCC('f','S','S','p'), NULL);
    if (scrapSize <= (long)((sizeof(SInt16) + sizeof(UInt8)))) {
        MENU_LOG_DEBUG("Finder_Paste: No files on clipboard (size=%ld)\n", scrapSize);
        DisposeHandle(scrapHandle);
        return;
    }

    /* Unpack data: count, cutMode, FSSpec array */
    void* scrapData = *scrapHandle;
    SInt16 sourceCount = *(SInt16*)scrapData;
    UInt8 cutMode = *((UInt8*)scrapData + sizeof(SInt16));
    FSSpec* sourceSpecs = (FSSpec*)((char*)scrapData + sizeof(SInt16) + sizeof(UInt8));

    if (sourceCount == 0) {
        MENU_LOG_DEBUG("Finder_Paste: Empty file list on clipboard\n");
        DisposeHandle(scrapHandle);
        return;
    }

    MENU_LOG_DEBUG("Finder_Paste: Pasting %d items from clipboard (cutMode=%d)\n", sourceCount, cutMode);

    /* Get destination folder info */


    VRefNum destVRef = FolderWindow_GetVRef(frontWin);
    DirID destDir = FolderWindow_GetCurrentDir(frontWin);

    if (destVRef == 0 || destDir == 0) {
        /* sourceSpecs points into the scrap handle's block, three bytes past
         * its start - it is not its own allocation. Disposing it handed the
         * allocator an address in the middle of a live block, and leaked the
         * handle that actually needed freeing. */
        MENU_LOG_DEBUG("Finder_Paste: Failed to get destination folder info\n");
        DisposeHandle(scrapHandle);
        return;
    }

    /* Copy each file to the destination folder */




    /* Names of what actually landed, so the selection can be put on them
     * after the reload below. */
    #define kMaxPastedTracked 32
    char pastedNames[kMaxPastedTracked][256];
    SInt16 pastedCount = 0;

    for (SInt16 i = 0; i < sourceCount; i++) {
        FSSpec* src = &sourceSpecs[i];

        /* Convert Pascal string name to C string */
        char sourceName[256];
        int len = src->name[0];
        if (len > 255) len = 255;
        memcpy(sourceName, &src->name[1], len);
        sourceName[len] = '\0';

        MENU_LOG_DEBUG("Finder_Paste: Processing '%s' from vref=%d parID=%d\n",
                     sourceName, src->vRefNum, src->parID);

        /* Get source file's catalog entry to get its FileID */
        CatEntry sourceEntry;
        if (!VFS_Lookup(src->vRefNum, src->parID, sourceName, &sourceEntry)) {
            MENU_LOG_DEBUG("Finder_Paste: Failed to get catalog entry for '%s'\n", sourceName);
            continue;
        }

        /* Generate unique name in destination */
        char destName[256];
        if (!VFS_GenerateUniqueName(destVRef, destDir, sourceName, destName)) {
            MENU_LOG_DEBUG("Finder_Paste: Failed to generate unique name for '%s'\n", sourceName);
            continue;
        }

        MENU_LOG_DEBUG("Finder_Paste: Copying '%s' to '%s' in dir=%d\n",
                     sourceName, destName, destDir);

        /* Copy the file */
        FileID newID = 0;
        bool copied = VFS_Copy(src->vRefNum, src->parID, sourceEntry.id,
                              destDir, destName, &newID);

        if (copied) {
            MENU_LOG_DEBUG("Finder_Paste: Successfully pasted '%s' as '%s' (newID=%d)\n",
                         sourceName, destName, newID);
            if (pastedCount < kMaxPastedTracked) {
                strncpy(pastedNames[pastedCount], destName,
                        sizeof(pastedNames[0]) - 1);
                pastedNames[pastedCount][sizeof(pastedNames[0]) - 1] = '\0';
                pastedCount++;
            }
        } else {
            MENU_LOG_DEBUG("Finder_Paste: Failed to copy '%s'\n", sourceName);
        }
    }

    /* If this was a CUT operation, delete the source files */
    if (cutMode == 1) {
        MENU_LOG_DEBUG("Finder_Paste: Cut mode - deleting source files\n");



        for (SInt16 i = 0; i < sourceCount; i++) {
            FSSpec* src = &sourceSpecs[i];

            /* Convert Pascal string name to C string */
            char sourceName[256];
            int len = src->name[0];
            if (len > 255) len = 255;
            memcpy(sourceName, &src->name[1], len);
            sourceName[len] = '\0';

            /* Get source file's catalog entry to get its FileID */
            CatEntry sourceEntry;
            if (!VFS_Lookup(src->vRefNum, src->parID, sourceName, &sourceEntry)) {
                MENU_LOG_DEBUG("Finder_Paste: Failed to lookup '%s' for deletion\n", sourceName);
                continue;
            }

            /* Delete the source file */
            bool deleted = VFS_Delete(src->vRefNum, sourceEntry.id);
            if (deleted) {
                MENU_LOG_DEBUG("Finder_Paste: Deleted source file '%s'\n", sourceName);
            } else {
                MENU_LOG_DEBUG("Finder_Paste: Failed to delete source file '%s'\n", sourceName);
            }
        }

        /* Clear the clipboard after cut/paste */

        ZeroScrap();
    }

    /* Free the scrap handle */
    DisposeHandle(scrapHandle);

    /* Re-read the directory before repainting.
     *
     * Posting an update event only repaints what the window already has in
     * state->items, and that list was built when the folder was opened - so
     * the pasted files were created on disk and then not shown. Paste looked
     * like it had done nothing at all. Finder_Undo already reloads this way
     * for the same reason. */
    /* The folder's files changed; one call reloads, keeps positions and
     * selection by identity, and repaints. */
    FolderWindow_ContentsChanged(frontWin);

    /* Then select what was pasted, as System 7 does. */
    FolderWindow_ClearSelection(frontWin);
    for (SInt16 i = 0; i < pastedCount; i++) {
        FolderWindow_AddToSelectionByName(frontWin, pastedNames[i]);
    }
    #undef kMaxPastedTracked

    PostEvent(updateEvt, (unsigned long)(uintptr_t)frontWin);

    MENU_LOG_DEBUG("Finder_Paste: Paste operation complete\n");
}

void Finder_Clear(void) {
    MENU_LOG_DEBUG("Finder_Clear called\n");

    /* Get front window */

    WindowPtr frontWin = FrontWindow();
    if (!frontWin) {
        MENU_LOG_DEBUG("Finder_Clear: No front window\n");
        return;
    }

    /* Check if it's a folder window */

    if (!IsFolderWindow(frontWin)) {
        MENU_LOG_DEBUG("Finder_Clear: Front window is not a folder window\n");
        return;
    }

    /* Call folder window delete helper */

    FolderWindow_DeleteSelected(frontWin);
    MENU_LOG_DEBUG("Finder_Clear: Deleted selected items\n");
}

void Finder_SelectAll(void) {
    MENU_LOG_DEBUG("Finder_SelectAll called\n");




    WindowPtr frontWin = FrontWindow();

    if (frontWin && IsFolderWindow(frontWin)) {
        /* Select all items in the folder window */

        FolderWindow_SelectAll(frontWin);
        MENU_LOG_DEBUG("Finder_SelectAll: Selected all items in folder window\n");
    } else {
        /* No folder window front — select all desktop icons */

        Desktop_SelectAllIcons();
        MENU_LOG_DEBUG("Finder_SelectAll: Selected all desktop icons\n");
    }
}

/* View Operations */
void SetWindowViewMode(WindowPtr w, short viewMode) {
    if (!w) return;

    MENU_LOG_DEBUG("SetWindowViewMode called with mode=%d\n", viewMode);

    /* Check if it's a folder window */



    if (IsFolderWindow(w)) {
        /* viewMode: 1=by Icon, 2=by Name, 3=by Size, 4=by Kind, 5=by Label, 6=by Date */
        FolderWindow_SortAndArrange(w, viewMode);
        MENU_LOG_DEBUG("SetWindowViewMode: Sorted folder window by mode %d\n", viewMode);
    } else {
        MENU_LOG_DEBUG("SetWindowViewMode: Window is not a folder window\n");
    }
}

/* Label Operations */
void ApplyLabelToSelection(WindowPtr w, short labelIndex) {
    if (!w) return;

    MENU_LOG_DEBUG("ApplyLabelToSelection called with label=%d\n", labelIndex);

    /* Check if it's a folder window */

    if (!IsFolderWindow(w)) {
        MENU_LOG_DEBUG("ApplyLabelToSelection: Window is not a folder window\n");
        return;
    }

    /* Apply label to selected items */

    FolderWindow_SetLabelOnSelected(w, labelIndex);

    MENU_LOG_DEBUG("ApplyLabelToSelection: Applied label %d to selected items\n", labelIndex);
}
