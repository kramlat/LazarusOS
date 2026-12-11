/*
 * RE-AGENT-BANNER
 * Main Finder Implementation
 *
 * Reverse-engineered from System 7 Finder.rsrc
 * Source:  3_resources/Finder.rsrc
 *
 * Evidence sources:
 * - String analysis: "Macintosh Finder Version 7.1", "About The Finder"
 * - Functionality analysis from evidence.curated.json
 * - API mappings from mappings.json
 *
 * This is the main entry point and initialization code for the Finder.
 */

#include "Finder/FinderLabels.h"
#include "Platform/x86_64/toolbox_bridge.h"
#include "Finder/wallpaper_menu.h"
#include "StartupScreen/BootKeys.h"
#include "Finder/folder_window.h"
// #include "CompatibilityFix.h" // Removed
#include "SystemTypes.h"

#include "Finder/finder.h"
#include "DeskManager/DeskAccessory.h"
#include "Platform/Halt.h"
#include "Finder/finder_types.h"
/* Use local headers instead of system headers */
#include "MemoryMgr/memory_manager_types.h"
#include "ResourceManager.h"
#include "LocaleManager/LocaleManager.h"
#include "LocaleManager/StringIDs.h"
#include "EventManager/EventTypes.h"
#include "MenuManager/MenuTypes.h"
#include "MenuManager/MenuManager.h"
#include "DialogManager/DialogTypes.h"
#include "WindowManager/WindowTypes.h"
#include "WindowManager/WindowManager.h"
#include "FS/vfs.h"
#include "StandardFile/StandardFile.h"
#include "System71StdLib.h"
#include "ToolboxCompat.h"
#include "System71StdLib.h"
#include "Finder/AboutThisMac.h"
#include "MenuManager/MenuBarServer.h"
#include "Finder/FinderLogging.h"
#include "Finder/finder_main.h"
#include "FS/vfs_ops.h"
#include "Finder/GetInfo.h"
#include "Finder/desktop_db.h"
#include "Finder/finder_menus.h"
#include "Platform/x86_64/hal_boot.h"
#include "SoundManager/SoundManagerBareMetal.h"
#include "TimeManager/MicrosecondTimer.h"
#include "main.h"

/* External globals */

/* Global Variables */
static Boolean gFinderInitialized = false;
/* Not const: GetFinderVersion hands out a StringPtr, which is what the
 * Toolbox call returns. Nothing writes through it. */
static unsigned char gFinderVersion[] = "\x1cMacintosh Finder Version 7.1";
void Finder_SetFrontApplication(const char* name);
static MenuHandle gInfoMenu, gArrangeMenu;
static MenuHandle gAppleMenu, gFileMenu, gEditMenu, gViewMenu, gLabelMenu, gSpecialMenu, gControlPanelsMenu;



/* A label's name or colour changed (Labels control panel): the Label menu's items follow, and every
 * folder window redraws its tints and names. Items 3..9 of the menu are labels 1..7. */
static void Finder_LabelsChanged(void)
{
    if (gLabelMenu) {

        for (int i = 1; i < kFinderLabelCount; i++) {
            Str255 ps; const char* nm = FinderLabel_Name(i);
            size_t n = strlen(nm); if (n > 255) n = 255;
            ps[0] = (unsigned char)n; memcpy(&ps[1], nm, n);
            SetMenuItemText(gLabelMenu, (short)(i + 2), ps);
        }
    }
    FolderWindow_RefreshAll();
}

static MenuHandle gHelpMenu;

/*
 * Finder_AddMenus - the Finder adds its menus to the bar. The kernel's menu bar server puts the Apple menu first and draws the
 * bar; the Finder only says which menus are its own.
 *
 * The menu bar belongs to whichever application is active, so the Finder's
 * has to be re-installable, not just built once at startup: when a SimpleText
 * window closes, the Finder takes the bar back. This is the only description
 * of what the Finder's menu bar contains and in what order.
 */
void Finder_AddMenus(void)
{
    /* Hierarchical menus (File > Get Info and Label, View > Arrange) are not in the bar: NewMenu registers them for lookup. */
    InsertMenu(gFileMenu, 0);      /* File at position 1 */
    InsertMenu(gEditMenu, 0);      /* Edit at position 2 */
    InsertMenu(gViewMenu, 0);      /* View at position 3 */
    InsertMenu(gSpecialMenu, 0);   /* Special at position 5 */
    if (gHelpMenu) {
        InsertMenu(gHelpMenu, 0);  /* Balloon help "?" - System 7 standard */
    }
}

/* The Finder as an owner of the menu bar: it is the default one, in charge when nothing else is. The server calls these;
 * the bar's contents, enable states and commands are decided here, not by the kernel. */
static void Finder_BarHandle(short menuID, short item) { extern void DoMenuCommand(short, short); DoMenuCommand(menuID, item); }
static const MenuBarOwner kFinderMenuBarOwner = { "Finder", NULL, Finder_AddMenus, Finder_AdjustMenus, Finder_BarHandle };

/* Forward Declarations */
OSErr InitializeFinder(void);  /* Made public for kernel integration */
static OSErr SetupMenus(void);
static OSErr InitializeWindowManager(void);
/* HandleShutDown, HandleMenuChoice, HandleMouseDown, HandleKeyDown declared in #if 0 block below */
/* DoUpdate, DoActivate, DoBackgroundTasks declared in #if 0 block below */
/* MainEventLoop declared in #if 0 block below */


/*
 * InitializeWindowManager - Initialize window management for Finder

 */
static OSErr InitializeWindowManager(void)
{
    /* Window Manager is already initialized by the kernel */
    /* This would set up Finder-specific windows like desktop */
    return noErr;
}

/*
 * OnVolumeMount - Callback when a volume is mounted
 * Adds the volume icon to the desktop
 */
void OnVolumeMount(VRefNum vref, const char* volName)
{


    FINDER_LOG_DEBUG("Finder: Volume '%s' (vRef %d) mounted - adding desktop icon\n", volName, vref);

    OSErr err = Desktop_AddVolumeIcon(volName, vref);
    if (err != noErr) {
        FINDER_LOG_DEBUG("Finder: Failed to add volume icon (err=%d)\n", err);
    }
}

/*
 * InitializeFinder - Initialize all Finder subsystems

 * Made non-static for kernel integration
 */
OSErr InitializeFinder(void)
{
    OSErr err = noErr;

    if (gFinderInitialized) {
        return noErr;
    }

    /* Toolbox managers already initialized by kernel */
    /* InitGraf(&qd.thePort); -- already done */
    /* InitFonts(); -- already done */
    FlushEvents(everyEvent, 0);
    /* InitWindows(); -- already done */
    /* InitMenus(); -- already done */
    /* TEInit(); -- already done */
    /* InitDialogs(nil); -- already done */
    InitCursor();

    /* Initialize Desk Manager so DAs are registered before menu setup */
    {

        DeskManager_Initialize();
    }

    /* Set up menus - Evidence: Menu structure from string analysis */

    MenuBar_RegisterOwner(&kFinderMenuBarOwner, true);
    serial_puts("Finder: Before SetupMenus\n");
    err = SetupMenus();
    serial_puts("Finder: After SetupMenus\n");
    if (err != noErr) {
        serial_puts("Finder: SetupMenus failed!\n");
        return err;
    }

    /* Initialize desktop database - Evidence: "Rebuilding the desktop file" */
    serial_puts("Finder: About to call InitializeDesktopDB\n");
    err = InitializeDesktopDB();
    serial_puts("Finder: InitializeDesktopDB returned\n");
    if (err != noErr) return err;

    /* The Desktop Database (creator/type -> icons, from files' own BNDL/FREF) is built as the Finder starts. Holding Alt+Windows
     * is the classic "rebuild the desktop file" key: it asks for the rebuild by name (the database is in memory for now, so it
     * is rebuilt either way; once Desktop DB / Desktop DF are files this is where the held key forces a purge). */
    {


        if (BootKeys_RebuildDesktopHeld()) serial_puts("Finder: Alt+Win held - rebuilding the desktop file\n");
        DT_Rebuild(0);
    }

    /* Set up volume mount callback */


    VFS_SetMountCallback(OnVolumeMount);
    serial_puts("Finder: Volume mount callback registered\n");

    /* Initialize window management */
    err = InitializeWindowManager();
    if (err != noErr) return err;

    /* Initialize trash folder - Evidence: "Empty Trash" functionality */
    err = InitializeTrashFolder();
    if (err != noErr) {
        serial_puts("Finder: Failed to initialize trash folder (non-fatal)\n");
        /* Non-fatal - continue without trash */
    }

    /* Initialize volume icon on desktop */
    err = InitializeVolumeIcon();
    if (err != noErr) {
        serial_puts("Finder: Failed to initialize volume icon\n");
        /* Non-fatal - continue */
    } else {
        serial_puts("Finder: Volume icon initialized\n");
    }

    /* The startup chime plays in the EFI loader now (Sound Blaster 16, else the PC speaker): nothing to play here. */

    /* The startup disk's window is opened by the ring-3 Finder (tests/user/userhello.c, mode 14), which owns folder windows. */

    gFinderInitialized = true;
    return noErr;
}

/*
 * SetupMenus - Create Finder menu bar

 */
static OSErr SetupMenus(void)
{
    Str255 menuStr;

    /* The Apple menu is the system's: the menu bar server builds it (About This Computer and the divider). */
    gAppleMenu = MenuBar_AppleMenu();
    /* Nothing below the divider for now: the desk accessories and Control Panels listed there were virtual files and folders.
     * The Apple Menu Items folder will fill this in properly. */

    /* Control Panels submenu - ID 134 */
    GetLocalizedString(menuStr, kSTRListFinderMenuTitles, kStrMenuControlPanels);
    gControlPanelsMenu = NewMenu(134, menuStr);
    GetLocalizedString(menuStr, kSTRListFinderControlPanels, kStrCPDesktopPatterns);
    AppendMenu(gControlPanelsMenu, menuStr);
    GetLocalizedString(menuStr, kSTRListFinderControlPanels, kStrCPDateTime);
    AppendMenu(gControlPanelsMenu, menuStr);
    GetLocalizedString(menuStr, kSTRListFinderControlPanels, kStrCPSound);
    AppendMenu(gControlPanelsMenu, menuStr);
    GetLocalizedString(menuStr, kSTRListFinderControlPanels, kStrCPMouse);
    AppendMenu(gControlPanelsMenu, menuStr);
    GetLocalizedString(menuStr, kSTRListFinderControlPanels, kStrCPKeyboard);
    AppendMenu(gControlPanelsMenu, menuStr);
    GetLocalizedString(menuStr, kSTRListFinderControlPanels, kStrCPControlStrip);
    AppendMenu(gControlPanelsMenu, menuStr);

    /* The Apple menu's link to this submenu is established above, at whatever
     * index Control Panels sorts to. A hardcoded SetItemSubmenu(gAppleMenu, 3,
     * 134) used to live here from when Control Panels was fixed at item 3;
     * once the items were sorted alphabetically it marked Alarm Clock as
     * hierarchical instead, giving it a stray triangle.
     * Note: Do NOT insert into menu bar - keep as submenu only */

    /* File, Edit, View, Label and Special come from the Finder's 'fmn2' resources: items carry command IDs. */

    gFileMenu = FinderMenu_Load(129);

    gEditMenu = FinderMenu_Load(130);

    gViewMenu = FinderMenu_Load(131);          /* folder windows open in icon view: its item is marked in the resource */

    gLabelMenu = FinderMenu_Load(132);

    /* What the menu lists are the defaults: they seed the label model, which the Labels control
     * panel can rename and recolour. Menu, icon tint and list column all read it from there. */
    {
        static char defNames[kFinderLabelCount][kFinderLabelNameMax + 1];
        const char* names[kFinderLabelCount];
        for (int i = 0; i < kFinderLabelCount; i++) {
            Str255 ps; ps[0] = 0;
            GetLocalizedString(ps, kSTRListFinderLabelMenu, (SInt16)(i + 1));
            int n = ps[0] > kFinderLabelNameMax ? kFinderLabelNameMax : ps[0];
            memcpy(defNames[i], &ps[1], (size_t)n); defNames[i][n] = 0;
            names[i] = defNames[i];
        }
        FinderLabel_InitDefaults(names);
        FinderLabel_LoadFromResources();       /* the System file's names and colours win over the defaults */
        FinderLabel_SetChangedHook(Finder_LabelsChanged);
        Finder_LabelsChanged();
    }

    gSpecialMenu = FinderMenu_Load(133);
    gInfoMenu = FinderMenu_Load(135);
    gArrangeMenu = FinderMenu_Load(136);
    /* hierarchical menus never pass through InsertMenu, so their sizes are worked out here */
    { MenuHandle w = Wallpaper_BuildMenu(); if (w) CalcMenuSize(w); }
    CalcMenuSize(gLabelMenu); if (gInfoMenu) CalcMenuSize(gInfoMenu); if (gArrangeMenu) CalcMenuSize(gArrangeMenu);

    /* The Help menu's contents never change, so it is built once here and
     * reinstalled with the rest of the bar. */
    {
        static Str255 helpTitle;
        c2pstrcpy(helpTitle, "Help");
        gHelpMenu = NewMenu((short)0xBF96, (ConstStr255Param)helpTitle);
        if (gHelpMenu) {
            AppendMenu(gHelpMenu, (ConstStr255Param)"\023About Balloon Help\311");   /* length byte: 18 characters plus the ellipsis */
            AppendMenu(gHelpMenu, PSTR("Show Balloons"));
        }
    }

    MenuBar_InstallDefault();      /* the server puts the Apple menu and the default owner's menus in the bar */

    /* Keep open folder windows honest about changes made outside the Finder. */
    FolderWindow_ListenForVolumeChanges();


    serial_puts("Finder: About to call DrawMenuBar\n");
    DrawMenuBar();
    serial_puts("Finder: DrawMenuBar returned\n");

    /* Temporary fallback: only run if the application menu didn't stick */

    MenuHandle existingAppMenu = GetMenuHandle((short)0xBF97);
    if (existingAppMenu == NULL) {
        serial_puts("Finder: App menu handle missing, invoking SetupDefaultMenus\n");
        SetupDefaultMenus();
        serial_puts("Finder: SetupDefaultMenus returned\n");
    } else {
        serial_puts("Finder: App menu handle present, skipping SetupDefaultMenus\n");
    }

    return noErr;
}


/*
 * Finder_OpenDesktopItem - Bulletproof window opener with immediate paint
 * Opens a desktop item window and ensures it draws immediately
 */
WindowPtr Finder_OpenDesktopItem(Boolean isTrash, ConstStr255Param title)
{
    extern WindowPtr NewWindow(void *, const Rect *, ConstStr255Param, Boolean, short,
                               WindowPtr, Boolean, long);



    {   /* the ring-3 Finder owns the folder windows once it runs */

        if (UserToolbox_PostToFinder(isTrash ? 0x6F747273u /* otrs */ : 0x6F766F6Cu /* ovol */)) return NULL;
    }

    /* One window per folder, and one Trash: an open one is brought forward. */
    {


        WindowPtr existing = isTrash ? FolderWindow_FindTrash() : FolderWindow_FindOpen(VFS_GetBootVRef(), 2);
        if (existing) { SelectWindow(existing); return existing; }
    }

    static Rect r;
    r.left = 10;
    r.top = 80;
    r.right = 490;
    r.bottom = 420;

    FINDER_LOG_DEBUG("[WIN_OPEN] Starting, isTrash=%d\n", isTrash);

    /* Build title as local Pascal string (same method as AboutThisMac) */
    static unsigned char windowTitleBuf[256];
    ConstStr255Param windowTitle = title;

    if (!windowTitle || windowTitle[0] == 0) {
        /* Build default title as Pascal string */
        const char* titleText = isTrash ? "Trash" : "LazarusOS Root";
        int tLen = 0;
        while (titleText[tLen]) tLen++;
        if (tLen > 254) tLen = 254;
        memcpy(&windowTitleBuf[1], titleText, tLen);
        windowTitleBuf[0] = (unsigned char)tLen;
        windowTitle = windowTitleBuf;
        FINDER_LOG_DEBUG("[WIN_OPEN] Built title: len=%d, first_char=0x%02x\n",
                      windowTitleBuf[0], windowTitleBuf[1]);
    } else {
        FINDER_LOG_DEBUG("[WIN_OPEN] Using provided title: len=%d\n", windowTitle[0]);
    }

    FINDER_LOG_DEBUG("[WIN_OPEN] ABOUT TO CALL NewWindow: bounds=(%d,%d,%d,%d), title_len=%d, isTrash=%d\n",
                  r.top, r.left, r.bottom, r.right, windowTitle[0], isTrash);
    FINDER_LOG_DEBUG("[WIN_OPEN] NewWindow function ptr=%p\n", NewWindow);

    WindowPtr w = NewWindow(NULL, &r, windowTitle,
                            false, zoomDocProc, (WindowPtr)-1L, true,
                            isTrash ? 0x54525348 : 0x4449534B);  /* 'TRSH' or 'DISK' */

    FINDER_LOG_DEBUG("[WIN_OPEN] NewWindow RETURNED: w=%p\n", w);

    if (!w) {
        FINDER_LOG_DEBUG("[WIN_OPEN] NewWindow returned NULL!\n");
        return NULL;
    }

    FINDER_LOG_DEBUG("[WIN_OPEN] NewWindow succeeded, calling ShowWindow\n");
    ShowWindow(w);
    FINDER_LOG_DEBUG("[WIN_OPEN] ShowWindow returned\n");

    /* Initialize folder state and populate contents from VFS */
    /* GetFolderState creates the state and calls InitializeFolderContents internally */
      /* Returns FolderWindowState* */
    FINDER_LOG_DEBUG("[WIN_OPEN] Calling GetFolderState to initialize contents\n");
    (void)GetFolderState(w);
    FINDER_LOG_DEBUG("[WIN_OPEN] GetFolderState returned\n");

    FINDER_LOG_DEBUG("[WIN_OPEN] Calling SelectWindow\n");
    SelectWindow(w);

    /* Window Manager will generate update event for content drawing */
    /* Application's update event handler (main.c) will call FolderWindowProc */

    FINDER_LOG_DEBUG("[WIN_OPEN] Complete, window created - content will be drawn via update event\n");
    return w;
}

/*
 * DoActivate - Handle window activation events
 * (Currently unused in the integrated build.)
 */



/*
 * ShowErrorDialog - Display error message to user

 */
OSErr ShowErrorDialog(ConstStr255Param message, [[maybe_unused]] OSErr errorCode)
{
    Str255 errorText;

    /* Format error message */
    BlockMove(message, errorText, message[0] + 1);

    /* Show alert dialog */
    ParamText(errorText, PSTR(""), PSTR(""), PSTR(""));
    Alert(128, nil);  /* Error alert dialog */

    return noErr;
}

/*
 * GetFinderVersion - Return current Finder version

 */
StringPtr GetFinderVersion(void)
{
    return gFinderVersion;
}

/*-----------------------------------------------------------------------*/
/* Finder System Utilities                                              */
/*-----------------------------------------------------------------------*/

/*
 * FindFolder - Locate system folders.
 *
 * The folder is looked up by name in the file system, because that is where
 * it actually is. This used to answer from a table of directory IDs written
 * into the code - System Folder is 3, Trash is 4, and so on - and the table
 * had drifted from the volume, which creates System Folder as 16, Documents
 * as 17 and Applications as 18. So FindFolder named directories that did not
 * exist: the Trash window enumerated directory 4 and found nothing, while the
 * Trash itself put files somewhere else entirely, and the desktop's trash can
 * showed full over a window that said it was empty.
 *
 * Nested folders are resolved through their parent, as in System 7, rather
 * than assumed to sit at the root.
 */
/* The application in front names itself in two system menus: "About <it>" under "About This Computer" in the Apple menu,
 * and "Hide <it>" at the top of the Application menu. NULL (or "Finder") means the Finder is in front. */
void Finder_SetFrontApplication(const char* name) { extern void ProcessMgr_SetFrontApplication(const char*); ProcessMgr_SetFrontApplication(name); }   /* the Process Manager's */

/* FindFolder is the Folder Manager's now: src/FolderManager/FolderManager.c, driven by the System file's 'fld#' and 'nfd#'. */

/*-----------------------------------------------------------------------*/
/* Finder Event Handling Functions                                     */
/*-----------------------------------------------------------------------*/

/*
 * HandleKeyDown - Handle keyboard input in Finder
 */
void HandleKeyDown(EventRecord* event) {
    if (!event) return;

    /* Extract character code and key code from message */
    char charCode = (char)(event->message & charCodeMask);

    /* Key codes for special keys */
    #define kDeleteKey      0x08  /* Backspace/Delete */
    #define kReturnKey      0x0D  /* Return */
    #define kEnterKey       0x03  /* Enter */

    /* Check for command key shortcuts */
    if (event->modifiers & cmdKey) {
        /* Cmd+Shift+3 = Screenshot (classic Mac shortcut, FKEY 3) */
        if (charCode == '3' && (event->modifiers & shiftKey)) {





            /* Flash the screen white (visual feedback for screenshot) */
            InvertRect(&qd.screenBits.bounds);
            hal_framebuffer_present();

            /* Brief pause for visual effect */

            MicrosecondDelay(100000);  /* 100ms flash */

            /* Restore screen */
            InvertRect(&qd.screenBits.bounds);
            hal_framebuffer_present();

            /* Camera shutter sound */
            SysBeep(1);
            return;
        }

        /* Cmd+Shift+Delete = Empty Trash (power-user shortcut) */
        /* Cmd+Delete = Move selected to Trash */
        if (charCode == kDeleteKey) {
            if (event->modifiers & shiftKey) {

                EmptyTrash(false);  /* false = show confirmation dialog */
            } else {

                Finder_Clear();
            }
            return;
        }

        /* Cmd+Up Arrow = Navigate to parent folder */
        /* Cmd+Down Arrow = Open selected item */
        if (charCode == 0x1E || charCode == 0x1F) {



            WindowPtr front = FrontWindow();
            if (front && IsFolderWindow(front)) {
                if (charCode == 0x1F) {
                    /* Cmd+Down = Open selected (same as Return/Enter) */

                    FolderWindow_OpenSelected(front);
                } else {
                    /* Cmd+Up = Navigate to parent folder */


                    extern WindowPtr FolderWindow_OpenFolder(VRefNum vref, DirID dirID,
                                                              ConstStr255Param title);


                    VRefNum vref = FolderWindow_GetVRef(front);
                    DirID currentDir = FolderWindow_GetCurrentDir(front);

                    if (currentDir > 2) {  /* Not already at root */
                        DirID parentDir = 0;
                        if (VFS_GetParentDir(vref, currentDir, &parentDir) && parentDir >= 2) {
                            /* Build parent folder title */

                            const char* parentName = VFS_GetNameByID(vref, parentDir, parentDir);
                            unsigned char pTitle[256];
                            if (parentName) {
                                int len = 0;
                                while (parentName[len] && len < 255) len++;
                                pTitle[0] = (unsigned char)len;
                                memcpy(&pTitle[1], parentName, len);
                            } else {
                                pTitle[0] = 14;
                                memcpy(&pTitle[1], "LazarusOS Root", 14);
                            }
                            FolderWindow_OpenFolder(vref, parentDir, pTitle);
                        }
                    } else {

                        SysBeep(1);  /* Already at root */
                    }
                }
                return;
            }
        }

        /* Cmd+Option+W = Close all windows (power-user shortcut) */
        if ((charCode == 'w' || charCode == 'W') && (event->modifiers & optionKey)) {




            /* Close all folder windows */
            WindowPtr w;
            while ((w = FrontWindow()) != NULL) {
                if (!IsFolderWindow(w)) break;  /* Stop at non-folder windows */
                CloseFinderWindow(w);
            }
            return;
        }

        /* Cmd+` = Cycle to next window (standard Mac OS shortcut) */
        if (charCode == '`' || charCode == '~') {




            WindowPtr front = FrontWindow();
            if (front && front->nextWindow) {
                /* Send the front window to the back, bringing the next one forward */
                SendBehind(front, NULL);  /* NULL = send to very back */
                WindowPtr newFront = FrontWindow();
                if (newFront) {
                    SelectWindow(newFront);
                }
            }
            return;
        }

        /* Adjust menu states before MenuKey so disabled items don't trigger */

        Finder_AdjustMenus();



        /* Convert to uppercase for menu matching */
        char menuChar = charCode;
        if (menuChar >= 'a' && menuChar <= 'z') {
            menuChar = menuChar - 'a' + 'A';
        }

        /* Call MenuKey to find matching menu command */
        long menuChoice = MenuKey(menuChar);

        if (menuChoice != 0) {
            /* Found a menu command - extract menuID and item, then execute */
            short menuID = HiWord(menuChoice);
            short menuItem = LoWord(menuChoice);
            DoMenuCommand(menuID, menuItem);
            return;
        }
    }

    /* Handle special keys without command modifier */
    if (!(event->modifiers & cmdKey)) {
        /* Delete key - delete selected items */
        if (charCode == kDeleteKey) {

            Finder_Clear();
            return;
        }

        /* Return/Enter - open selected items */
        if (charCode == kReturnKey || charCode == kEnterKey) {

            OpenSelectedItems();
            return;
        }

        /* Arrow keys - navigate selection in folder windows.
         * Shift+arrow extends selection (System 7 behavior). */
        if (charCode >= 0x1C && charCode <= 0x1F) {





            WindowPtr front = FrontWindow();
            Boolean shiftExtend = (event->modifiers & shiftKey) != 0;
            if (front && IsFolderWindow(front)) {
                if (charCode == 0x1E || charCode == 0x1F) {
                    FolderWindow_ArrowKey(front, charCode == 0x1F, shiftExtend);
                } else {
                    FolderWindow_ArrowKeyLR(front, charCode == 0x1D);
                }
                return;
            }
        }

        /* Tab/Shift+Tab - cycle selection to next/previous item */
        if (charCode == 0x09) {  /* Tab */




            WindowPtr front = FrontWindow();
            if (front && IsFolderWindow(front)) {
                FolderWindow_TabKey(front, (event->modifiers & shiftKey) != 0);
                return;
            }
        }

        /* Type-ahead selection: typing letters jumps to matching file */
        if (charCode >= 0x20 && charCode <= 0x7E) {




            WindowPtr front = FrontWindow();
            if (front && IsFolderWindow(front)) {
                FolderWindow_TypeAhead(front, charCode);
                return;
            }
        }
    }

    /* If we get here, key was not handled */
}

/*
 * HandleContentClick - Handle mouse click in window content area
 */
OSErr HandleContentClick(WindowPtr window, EventRecord* event) {
    if (!window || !event) {
        return paramErr;
    }

    /* Check if this is a folder window */



    if (IsFolderWindow(window)) {
        /* Extract double-click flag from event message */
        UInt16 clickCount = (event->message >> 16) & 0xFFFF;
        Boolean doubleClick = (clickCount >= 2);

        /* Delegate to folder window handler */
        HandleFolderWindowClick(window, event, doubleClick);
        return noErr;
    }

    /* For now, other window types (applications, control panels) handle their own clicks
     * through their event loops or will be implemented as needed */
    return noErr;
}

/*
 * CloseFinderWindow - Close a Finder window
 */
OSErr CloseFinderWindow(WindowPtr window) {
    if (!window) {
        return paramErr;
    }

    /* Try to close special windows first */






    /* Each of these disposes the window itself when it owns it, so the first
     * one that claims it ends the sequence - falling through to the dispose
     * below would free the window a second time. */
    if (AboutWindow_CloseIf(window)) return noErr;
    if (GetInfo_CloseIf(window))     return noErr;
    if (Find_CloseIf(window))        return noErr;

    /* Check folder window */
    if (IsFolderWindow(window)) {
        CleanupFolderWindow(window);
        DisposeWindow(window);
        return noErr;
    }

    /* Default: just dispose */
    DisposeWindow(window);
    return noErr;
}

/*
 * DoUpdate - Handle window update events
 */
/*
 * Finder_DrawWindowContents - draw the content of whichever Finder window
 * this is. Returns false if it is not one the Finder knows.
 *
 * The caller owns BeginUpdate/EndUpdate; this only paints. That split is the
 * point: the live update path in EventDispatcher already brackets the draw,
 * and it only knew how to paint folder windows - so About This Macintosh,
 * Get Info and Find opened, got their content erased, and stayed blank. Each
 * of them has had a working draw handler the whole time and nothing called
 * it, because the dispatch that knew about them lived in DoUpdate, which no
 * longer has any callers.
 */
Boolean Finder_DrawWindowContents(WindowPtr window) {
    if (!window) return false;







    if (AboutWindow_HandleUpdate(window)) return true;
    if (GetInfo_HandleUpdate(window))     return true;
    if (Find_HandleUpdate(window))        return true;

    if (IsFolderWindow(window)) {
        FolderWindow_Draw(window);
        return true;
    }

    return false;
}

void DoUpdate(WindowPtr window) {
    if (!window) return;

    BeginUpdate(window);

    GrafPtr savePort;
    GetPort(&savePort);
    SetPort((GrafPtr)window);

    if (!Finder_DrawWindowContents(window)) {
        /* Not a Finder window - clear the content so stale pixels do not
         * survive a drag or resize. */
        Rect contentRect = window->port.portRect;
        EraseRect(&contentRect);
    }

    SetPort(savePort);
    EndUpdate(window);
}

/*
 * CleanUpWindow - Clean up items in a window
 */
OSErr CleanUpWindow(WindowPtr window, SInt16 cleanupType) {
    if (!window) return paramErr;

    /* Check if it's a folder window */



    if (IsFolderWindow(window)) {
        /* cleanupType: 0 = all items, 1 = selected only */
        Boolean selectedOnly = (cleanupType == 1);
        FolderWindow_CleanUp(window, selectedOnly);
    }

    return noErr;
}
