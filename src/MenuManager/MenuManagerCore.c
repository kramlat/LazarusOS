#include <stdlib.h>
#include "MenuManager/MenuManagerCore.h"
#include <string.h>
#include "MenuManager/menu_private.h"

/*
 * MenuManagerCore.c - Core Menu Manager Implementation
 *
 * This file implements the core Menu Manager functionality including
 * menu creation, disposal, menu bar management, and the fundamental
 * menu operations. This is THE FINAL CRITICAL COMPONENT that completes
 * the essential Mac OS interface for System 7.1 compatibility.
 *
 * Copyright (c) 2025 - System 7.1 Portable Project
 * Derived from System 7 ROM analysis (Ghidra) Menu Manager
 */

#include "../include/MacTypes.h"
#include "../include/QuickDraw/QuickDraw.h"
#include "../include/QuickDraw/DisplayBezel.h"
#include "../include/QuickDrawConstants.h"
#include "../include/ResourceMgr/ResourceMgr.h"
#include "../include/MemoryMgr/MemoryManager.h"

#include "../include/MenuManager/MenuManager.h"
#include "../include/MenuManager/MenuTypes.h"
#include "../include/MenuManager/MenuLogging.h"
#include "../include/WindowManager/WindowManager.h"
#include "../include/FontManager/FontManager.h"
#include "MenuManager/MenuAppleIcon.h"
#include "MenuManager/MenuAppIcon.h"
#include "main.h"
#include "sys71_stubs.h"
#include "WindowManager/WindowPlatform.h"
#include "OSUtils/DateTime.h"
#include "OSUtils/OSUtils.h"
#include "ControlPanels/SystemSettings.h"
#include "WindowManager/WindowManagerInternal.h"
#include "stdio.h"

/* QuickDraw globals */

/* Serial printf for debugging */

/* ============================================================================
 * Menu Manager Types and Structures
 * ============================================================================ */

/* Menu list entry */
typedef struct MenuListEntry {
    short menuID;
    short menuLeft;
    short menuWidth;
} MenuListEntry;

/* Define struct Menu to match MenuHandle definition in SystemTypes.h */
struct Menu {
    SInt16   menuID;
    SInt16   menuWidth;
    SInt16   menuHeight;
    Handle   menuProc;
    SInt32   enableFlags;
    Str255   menuData;
};

/* Menu bar list structure */
typedef struct MenuBarList {
    short numMenus;
    short totalWidth;
    short lastRight;
    short mbResID;
    MenuListEntry menus[1];  /* Variable length array */
} MenuBarList;

/* Menu error codes */
#define menuInvalidErr -150
#define hierMenu -1

/* ============================================================================
 * Menu Manager State Structure
 * ============================================================================ */

typedef struct MenuManagerState {
    Boolean initialized;
    Boolean menuBarVisible;
    Ptr menuBar;               /* Non-relocatable menu bar */
    Ptr menuList;              /* Non-relocatable menu list */
    short hiliteMenu;
    Boolean menuBarInvalid;
    short currentMenuBar;
    short menuBarHeight;
    Handle menuColorTable;
    short menuFlash;
    long lastMenuChoice;
    Boolean trackingMenu;
    MenuHandle currentMenu;
    short currentItem;
    void* platformData;
} MenuManagerState;

/* ============================================================================
 * Global Menu Manager State
 * ============================================================================ */

static MenuManagerState* gMenuMgrState = NULL;
static Boolean gMenuMgrInitialized = false;

/* Menu bar constants */
#define menuBarStdHeight 20
#define kMenuBarHeight 20

/* Low memory globals (for compatibility) */
static short gMBarHeight = 20;          /* Menu bar height */
static Ptr gMenuList = NULL;            /* Current menu list (non-relocatable) */
static MCTableHandle gMCTable = NULL;   /* Menu color table */
static short gMenuFlash = 3;            /* Flash count */
static long gLastMenuChoice = 0;        /* Last menu choice */

/* Simple menu handle tracking */
#define MAX_MENUS 64
static struct {
    short menuID;
    MenuHandle handle;
} gMenuHandles[MAX_MENUS];
static int gNumMenuHandles = 0;

/* Internal function prototypes */
static MenuManagerState* AllocateMenuManagerState(void);
static void InitializeMenuManagerState(MenuManagerState* state);
static void DisposeMenuManagerState(MenuManagerState* state);
static OSErr ValidateMenuHandle(MenuHandle theMenu);
static OSErr ValidateMenuID(short menuID);
static MenuHandle FindMenuInList(short menuID);
static void UpdateMenuBarLayout(void);
static void InvalidateMenuBar(void);

/* Platform function prototypes (implemented elsewhere) */
/* Platform_DrawMenuBar declared in menu_private.h */

/* ============================================================================
 * Menu Manager Initialization and Cleanup
 * ============================================================================ */

/*
 * InitMenus - Initialize the Menu Manager
 *
 * This MUST be called before any other Menu Manager functions.
 * Sets up internal structures, initializes the menu bar, and prepares
 * the Menu Manager for use.
 */
void InitMenus(void)
{
    if (gMenuMgrInitialized) {
        return; /* Already initialized */
    }

    /* Allocate and initialize global state */
    gMenuMgrState = AllocateMenuManagerState();
    if (gMenuMgrState == NULL) {
        /* Critical failure - cannot continue */
        return;
    }

    InitializeMenuManagerState(gMenuMgrState);

    /* Initialize platform-specific menu system */
    Platform_InitMenuSystem();

    /* Set up standard menu bar */
    gMBarHeight = menuBarStdHeight;
    gMenuList = NULL;
    gMCTable = NULL;
    gMenuFlash = 3;
    gLastMenuChoice = 0;

    /* Mark as initialized */
    gMenuMgrInitialized = true;
    gMenuMgrState->initialized = true;

    /* Menu Manager initialized successfully */
}

/*
 * CleanupMenus - Clean up Menu Manager resources
 */
void CleanupMenus(void)
{
    if (!gMenuMgrInitialized) {
        return;
    }

    /* CRITICAL: Clean up menu extended data to prevent memory leaks */
    CleanupMenuExtData();

    /* CRITICAL: Clear menu handle tracking array to prevent stale pointers */
    for (int i = 0; i < gNumMenuHandles; i++) {
        gMenuHandles[i].menuID = 0;
        gMenuHandles[i].handle = NULL;
    }
    gNumMenuHandles = 0;

    /* Clean up platform-specific resources */
    Platform_CleanupMenuSystem();

    /* Dispose of menu color table */
    if (gMCTable != NULL) {
        DisposeMCInfo(gMCTable);
        gMCTable = NULL;
    }

    /* Clear menu list */
    if (gMenuList != NULL) {
        DisposePtr((Ptr)gMenuList);
        gMenuList = NULL;
    }

    /* Dispose of global state */
    if (gMenuMgrState != NULL) {
        DisposeMenuManagerState(gMenuMgrState);
        gMenuMgrState = NULL;
    }

    gMenuMgrInitialized = false;
}

/* ============================================================================
 * Menu Bar Management
 * ============================================================================ */

/*
 * GetMenuBar - Get current menu list
 */
Handle GetMenuBar(void)
{
    if (!gMenuMgrInitialized) {
        return NULL;
    }

    return (Handle)gMenuList;  /* Cast Ptr to Handle for API compatibility */
}

/*
 * MenuMgr_GetMenuBarList - the menu list, as what it actually is
 *
 * gMenuList is a NewPtr block, but GetMenuBar hands it back cast to Handle,
 * and every caller then dereferenced it - reading the first four bytes of the
 * MenuBarList as if they were a master pointer. FindMenuCommand did this and
 * came away with numMenus == 0, so no command-key equivalent has ever
 * resolved: Command-N, Command-O and Command-W were silently ignored while
 * the same menus tracked correctly with the mouse, because menu tracking
 * reaches the list by a different route.
 */
/*
 * Declared here rather than in a header because this file defines its own
 * MenuBarList, distinct from the one in MenuInternalTypes.h - two structs of
 * the same name describing the same thing. Until those are reconciled a shared
 * declaration cannot name a type both sides agree on.
 */
MenuBarList* MenuMgr_GetMenuBarList(void);

MenuBarList* MenuMgr_GetMenuBarList(void)
{
    if (!gMenuMgrInitialized) {
        return NULL;
    }

    return (MenuBarList*)gMenuList;
}

/*
 * MenuMgr_NewEmptyBar / MenuMgr_SwapMenuBar - an application's own menu bar
 *
 * The menu bar belongs to whichever application is in front: it installs its menus, and when another comes forward the bar
 * changes with it. SetMenuBar disposes the list it replaces and GetMenuBar hands out the live one, so neither can park a
 * bar for later. Swap installs a list and returns the one it replaced, undisposed, for its owner to keep.
 */
Handle MenuMgr_NewEmptyBar(void);

/* An application's bar starts with what the system keeps there for every application: the Apple menu, Help and the
 * Application menu, copied from the system's bar. The application adds its own between them. */
Handle MenuMgr_NewAppBar(Handle sysBar)
{
    MenuBarList* bar = (MenuBarList*)MenuMgr_NewEmptyBar();
    MenuBarList* sys = (MenuBarList*)sysBar;
    if (!bar || !sys) return (Handle)bar;
    for (int i = 0; i < sys->numMenus && bar->numMenus < MAX_MENUS; i++) {
        short id = sys->menus[i].menuID;
        if (MenuIsAppleMenu(id) || id == (short)kHelpMenuID || id == (short)kApplicationMenuID) bar->menus[bar->numMenus++] = sys->menus[i];
    }
    return (Handle)bar;
}

Handle MenuMgr_NewEmptyBar(void)
{
    size_t size = sizeof(MenuBarList) + (MAX_MENUS - 1) * sizeof(MenuListEntry);
    MenuBarList* bar = (MenuBarList*)NewPtr(size);
    if (bar) { memset(bar, 0, size); }
    return (Handle)bar;
}

Handle MenuMgr_GetCurrentBar(void) { return gMenuMgrInitialized ? (Handle)gMenuList : NULL; }

Handle MenuMgr_SwapMenuBar(Handle newList)
{
    if (!gMenuMgrInitialized) return NULL;
    Ptr old = gMenuList;
    gMenuList = (Ptr)newList;
    gMenuMgrState->menuList = (Ptr)newList;
    gMenuMgrState->menuBar = (Ptr)newList;      /* DrawMenuBar reads the bar from here */
    UpdateMenuBarLayout();
    InvalidateMenuBar();
    return (Handle)old;
}

/*
 * GetNewMBar - Create menu list from MBAR resource
 *
 * Loads an MBAR resource by ID and creates menu list with MENU resources
 */
Handle GetNewMBar(short menuBarID)
{
    if (!gMenuMgrInitialized) {
        return NULL;
    }

    /* Load MBAR resource */
    Handle mbarHandle = GetResource(FOURCC('M','B','A','R'), menuBarID);
    if (mbarHandle == NULL) {
        MENU_LOG_WARN("GetNewMBar: MBAR resource %d not found\n", menuBarID);
        /* Return empty menu list instead of NULL */
        size_t menuBarSize = sizeof(MenuBarList) + (MAX_MENUS - 1) * sizeof(MenuListEntry);
        MenuBarList* menuBar = (MenuBarList*)NewPtr(menuBarSize);
        if (menuBar) {
            menuBar->numMenus = 0;
            menuBar->totalWidth = 0;
            menuBar->lastRight = 0;
            menuBar->mbResID = menuBarID;
        }
        return (Handle)menuBar;  /* Cast Ptr to Handle for API compatibility */
    }

    /* Parse MBAR resource to get menu ID array */

    short menuCount = 0;
    short* menuIDs = ParseMBARResource(mbarHandle, &menuCount);

    if (!menuIDs || menuCount <= 0) {
        MENU_LOG_ERROR("GetNewMBar: Failed to parse MBAR %d\n", menuBarID);
        return NULL;
    }

    /* Allocate MenuBarList for the menus */
    size_t menuBarSize = sizeof(MenuBarList) + (menuCount - 1) * sizeof(MenuListEntry);
    MenuBarList* menuBar = (MenuBarList*)NewPtr(menuBarSize);
    if (!menuBar) {
        DisposePtr((Ptr)menuIDs);
        return NULL;
    }

    menuBar->numMenus = menuCount;
    menuBar->totalWidth = 0;
    menuBar->lastRight = 0;
    menuBar->mbResID = menuBarID;

    /* Load each MENU resource and add to menu bar */
    for (int i = 0; i < menuCount; i++) {
        MenuHandle theMenu = GetMenu(menuIDs[i]);
        if (theMenu) {
            menuBar->menus[i].menuID = menuIDs[i];
            menuBar->menus[i].menuLeft = 0;
            menuBar->menus[i].menuWidth = 0;
        } else {
            MENU_LOG_WARN("GetNewMBar: Could not load MENU resource %d\n", menuIDs[i]);
            /* Skip this menu */
        }
    }

    DisposePtr((Ptr)menuIDs);

    MENU_LOG_DEBUG("GetNewMBar: Created menu bar %d with %d menus\n", menuBarID, menuCount);
    return (Handle)menuBar;  /* Cast Ptr to Handle for API compatibility */
}

/*
 * SetMenuBar - Set current menu list
 *
 * IMPORTANT: This function takes ownership of menuList. The caller should NOT
 * dispose of menuList after calling this function, as it will be disposed when
 * a new menu list is set or during CleanupMenus().
 */
void SetMenuBar(Handle menuList)
{
    if (!gMenuMgrInitialized) {
        return;
    }

    /* SAFETY: Only dispose old menu list if it's different from new one */
    if (gMenuList != NULL && gMenuList != (Ptr)menuList) {
        /* Dispose old menu list - we own this memory */
        DisposePtr(gMenuList);
        gMenuList = NULL;  /* Prevent use-after-free */
    }

    /* Take ownership of new menu list */
    gMenuList = (Ptr)menuList;  /* Cast Handle to Ptr (assuming non-relocatable) */
    gMenuMgrState->menuList = (Ptr)menuList;

    /* Update menu bar display */
    UpdateMenuBarLayout();
    InvalidateMenuBar();
}

/*
 * ClearMenuBar - Remove all menus from menu bar
 */
void ClearMenuBar(void)
{
    if (!gMenuMgrInitialized) {
        return;
    }

    if (gMenuList != NULL) {
        DisposePtr((Ptr)gMenuList);
        gMenuList = NULL;
        gMenuMgrState->menuList = NULL;
    }

    /* gMenuHandles is deliberately left alone. It records which menus exist,
     * which is not the same fact as which menus are in the bar - the menus
     * themselves are untouched here and GetMenuHandle must still find them.
     * Wiping it made ClearMenuBar unrecoverable: every menu became invisible
     * to GetMenuHandle, so nothing could be inserted back and an application
     * that took over the bar could never hand it back. Entries are removed
     * when a menu is actually disposed, which is where a stale pointer would
     * come from. */

    /* Clear menu bar display */
    InvalidateMenuBar();
}

/*
 * SetupDefaultMenus - Manually populate default menus for testing
 * This is a temporary workaround to ensure menus display
 */
void SetupDefaultMenus(void)
{
    MenuBarList* menuBar;

    if (!gMenuList) {
        MENU_LOG_ERROR("SetupDefaultMenus: gMenuList is NULL, cannot setup\n");
        return;
    }

    menuBar = (MenuBarList*)gMenuList;

    /* If menus already exist (Finder populated them), leave them intact */
    if (menuBar->numMenus > 0) {
        MENU_LOG_INFO("SetupDefaultMenus: existing menu list detected (numMenus=%d), skipping fallback\n",
                      menuBar->numMenus);
        return;
    }

    /* Manually populate the 8 standard menus (Apple, File, Edit, View, Label, Special, Help, Application) */
    menuBar->numMenus = 8;
    menuBar->totalWidth = 0;
    menuBar->lastRight = 10; /* Start after left margin */

    /* Apple Menu (ID 128) */
    menuBar->menus[0].menuID = 128;
    menuBar->menus[0].menuLeft = 10;
    menuBar->menus[0].menuWidth = 30;  /* Width for Apple symbol */

    /* File Menu (ID 129) */
    menuBar->menus[1].menuID = 129;
    menuBar->menus[1].menuLeft = 40;
    menuBar->menus[1].menuWidth = 40;  /* Width for "File" */

    /* Edit Menu (ID 130) */
    menuBar->menus[2].menuID = 130;
    menuBar->menus[2].menuLeft = 80;
    menuBar->menus[2].menuWidth = 40;  /* Width for "Edit" */

    /* View Menu (ID 131) */
    menuBar->menus[3].menuID = 131;
    menuBar->menus[3].menuLeft = 120;
    menuBar->menus[3].menuWidth = 45;  /* Width for "View" */

    /* Label Menu (ID 132) */
    menuBar->menus[4].menuID = 132;
    menuBar->menus[4].menuLeft = 165;
    menuBar->menus[4].menuWidth = 50;  /* Width for "Label" */

    /* Special Menu (ID 133) */
    menuBar->menus[5].menuID = 133;
    menuBar->menus[5].menuLeft = 215;
    menuBar->menus[5].menuWidth = 65;  /* Width for "Special" */

    /* Help Menu (ID 0xBF96 = -16490) — System 7 "?" balloon help */
    menuBar->menus[6].menuID = (short)kHelpMenuID;
    menuBar->menus[6].menuLeft = 280;
    menuBar->menus[6].menuWidth = 40;  /* Width for "Help" */

    /* Application Menu (Finder icon) */
    menuBar->menus[7].menuID = (short)kApplicationMenuID;
    menuBar->menus[7].menuLeft = 300;
    menuBar->menus[7].menuWidth = 20;  /* Icon-only */

    menuBar->lastRight = 320;
    menuBar->totalWidth = 310;

    if (gMenuMgrState) {
        gMenuMgrState->menuBar = (Ptr)menuBar;
    }

    MENU_LOG_INFO("SetupDefaultMenus: Manually set up %d menus\n", menuBar->numMenus);
}

/* ============================================================================
 * Menu Bar Clock
 * ============================================================================ */

/* What the clock last showed, so it is drawn again only when it would read differently. */
static UInt32 g_lastClockKey = 0xFFFFFFFFu;

/* The text the clock shows: the system's date and time (the hardware clock plus what the Date & Time panel set), as that panel's
 * settings ask - an optional day of the week, 12 or 24 hours, seconds. Returns the length, 0 if the clock is hidden. *key is what
 * the text depends on. */
static int MenuBar_ClockText(char* out, UInt32* key) {
    static const char kDays[7][4] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    UInt32 secs = 0; DateTimeRec t;
    GetDateTime(&secs);
    Secs2Date(secs, &t);
    long show = SystemSettings_Peek(kClockShow), h24 = SystemSettings_Peek(kClock24Hour), sec = SystemSettings_Peek(kClockSeconds), dow = SystemSettings_Peek(kClockDayOfWeek);
    *key = (sec ? secs : secs / 60) * 8 + (UInt32)(show ? 1 : 0) + (UInt32)(h24 ? 2 : 0) + (UInt32)(sec ? 4 : 0) + (UInt32)(dow ? 0x40000000u : 0);
    if (!show) return 0;
    int n = 0, hour = t.hour;
    if (dow && t.dayOfWeek >= 1 && t.dayOfWeek <= 7) { memcpy(out, kDays[t.dayOfWeek - 1], 3); out[3] = ' '; n = 4; }
    if (!h24) { hour %= 12; if (hour == 0) hour = 12; }
    if (hour >= 10) out[n++] = (char)('0' + hour / 10);
    out[n++] = (char)('0' + hour % 10);
    out[n++] = ':'; out[n++] = (char)('0' + t.minute / 10); out[n++] = (char)('0' + t.minute % 10);
    if (sec) { out[n++] = ':'; out[n++] = (char)('0' + t.second / 10); out[n++] = (char)('0' + t.second % 10); }
    if (!h24) { out[n++] = ' '; out[n++] = t.hour < 12 ? 'A' : 'P'; out[n++] = 'M'; }
    out[n] = 0;
    return n;
}

/*
 * MenuBar_DrawClock - Draw the clock in the upper-right of the menu bar (nothing, if the Date & Time panel hides it).
 * Called from DrawMenuBar and from the periodic update check.
 */
static void MenuBar_DrawClock(void) {
    char clockBuf[24]; UInt32 key;
    int clockLen = MenuBar_ClockText(clockBuf, &key);
    g_lastClockKey = key;
    if (!clockLen) return;

    /* the clock sits left of the application menu, its text ending 4 pixels short of the grip: measured in the font it is drawn in */
    TextFont(0); TextSize(12); TextFace(bold);

    short clockX = (short)(qd.screenBits.bounds.right - MenuAppIcon_Width() - 4 - TextWidth(clockBuf, 0, clockLen));

    /* Clear the clock area first to avoid overwriting */
    Rect clockRect;
    SetRect(&clockRect, clockX - 4, 0, qd.screenBits.bounds.right - MenuAppIcon_Width(), 19);
    MenuBar_PaintBackground(&clockRect);   /* the bar's skin, not white */

    ForeColor(blackColor);
    TextFont(0);
    TextSize(12);
    TextFace(bold);
    MoveTo(clockX, 14);
    DrawText(clockBuf, 0, clockLen);
}

/*
 * MenuBar_UpdateClock - redraws the clock when what it shows has changed (the minute, or the second when seconds are shown, or a
 * Date & Time setting). Called periodically from SystemTask or the main event loop; very lightweight.
 */
void MenuBar_UpdateClock(void) {
    if (!gMenuMgrInitialized) return;

    char clockBuf[24]; UInt32 key;
    int len = MenuBar_ClockText(clockBuf, &key);
    if (key == g_lastClockKey) return;

    /* Save/restore port for safe drawing from any context */
    GrafPtr savePort;
    GetPort(&savePort);

    if (!len) {                         /* hidden now: the whole bar is drawn again, without it */
        g_lastClockKey = key;
        DrawMenuBar();
        SetPort(savePort);
        return;
    }

    GrafPtr menuPort = NULL;
    GetWMgrPort(&menuPort);
    if (menuPort) {
        SetPort(menuPort);
    }

    MenuBar_DrawClock();

    SetPort(savePort);
}

/*
 * DrawMenuBar - Redraw the menu bar
 */
void DrawMenuBar(void)
{
    /* Debug output disabled - was causing severe performance issues on ARM64 */
    if (!gMenuMgrInitialized) {
        return;
    }

    GrafPtr savePort;
    GetPort(&savePort);

    /* Make sure we draw relative to the screen's coordinate space */
    GrafPtr menuPort = NULL;
    GetWMgrPort(&menuPort);
    if (menuPort && menuPort->portBits.baseAddr) {
        SetPort(menuPort);  /* Draw into Window Manager port */
    } else {
        QD_SetScreenPort();  /* fallback: the menu bar is in global coordinates */
    }

    /* Menu bar rectangle */
    Rect menuBarRect;
    SetRect(&menuBarRect, 0, 0, qd.screenBits.bounds.right, 20);

    /* The bar's background: the zinc skin (its dark bottom edge replaces the black line) */
    BackColor(whiteColor);
    ForeColor(blackColor);
    PenNormal();
    ClipRect(&menuBarRect);

    MenuBar_PaintBackground(&menuBarRect);

    /* Set proper font for menu bar text */
    TextFont(0);   /* System font (Chicago) */
    TextSize(12);  /* Standard menu bar size */
    TextFace(bold);   /* Menu text is Unifont bold */

    /* Initialize menu title tracking */


    InitMenuTitleTracking();

    /* Draw menu titles */
    short x = 0;
    UpdateMenuBarLayout();

    /* Debug output removed from loop - was causing severe performance issues */
    if (gMenuMgrState) {
        if (gMenuMgrState->menuBar) {
            MenuBarList* menuBar = (MenuBarList*)gMenuMgrState->menuBar;
            MENU_LOG_DEBUG("DrawMenuBar: numMenus = %d\n", menuBar->numMenus);

            for (int i = 0; i < menuBar->numMenus; i++) {
                MENU_LOG_DEBUG("DrawMenuBar: Processing menu %d (ID=%d)\n", i, menuBar->menus[i].menuID);
                short currentMenuID = menuBar->menus[i].menuID;
                MenuHandle menu = GetMenuHandle(currentMenuID);
                if (menu) {
                    /* CRITICAL: Lock handle before dereferencing to prevent heap compaction issues */
                    HLock((Handle)menu);

                    MenuInfo* mptr = (MenuInfo*)*menu;

                    /* Get menu title */
                    unsigned char titleLen = (**menu).menuData[0];

                    /* Use precomputed left from layout for consistent placement */
                    x = menuBar->menus[i].menuLeft;
                    short menuWidth = 0;
                    /* Use explicit memset to avoid ARM64 aggregate init hang */
                    char titleText[256];
                    memset(titleText, 0, 256);

                    /* Skip duplicated placeholder menu */
                    if (mptr->menuID == 1) {
                        continue;
                    }

                    /* Draw Apple glyph even when the menu title is blank */
                    if (MenuIsAppleMenu(mptr->menuID)) {
                        menuWidth = 24;  /* Standard icon width */
                        /* Skip drawing if highlighted - same as text menus */
                        if (!(gMenuMgrState && gMenuMgrState->hiliteMenu == mptr->menuID)) {
                            menuWidth = MenuAppleIcon_Draw(qd.thePort, x, 0, false);
                        }
                        AddMenuTitle(mptr->menuID, x, menuWidth, "Apple");
                        x += menuWidth;
                        continue;
                    }

                    /* Draw Finder application icon regardless of title length */
                    if (mptr->menuID == (short)kApplicationMenuID) {
                        /* The Application menu sits at the right end of the bar, after the
                         * clock, as the frontmost app's icon and name - not in the flow of
                         * titles from the left. It takes no room there (x does not advance). */
                        menuWidth = MenuAppIcon_Width();
                        if (!(gMenuMgrState && gMenuMgrState->hiliteMenu == mptr->menuID)) {
                            MenuAppIcon_Draw(qd.thePort, x, 0, false);   /* x is the layout's right-aligned left edge */
                        }
                        AddMenuTitle(mptr->menuID, x, menuWidth, "Application");
                        continue;
                    }

                    /*
                     * A title longer than twenty characters used to be
                     * replaced by its first four - not truncated to twenty,
                     * replaced by four, on the reasoning that "File" and
                     * "Edit" are four long. Any title that tripped it was
                     * drawn as a fragment of itself with no indication that
                     * anything had gone wrong, and twenty is not a limit
                     * anything here actually has: titleText holds 256 bytes
                     * and the length is a single byte, so 255 always fits.
                     *
                     * Menu titles are not all short. They are localised, and a
                     * language whose word for a menu runs long would have had
                     * that menu drawn as four characters of nonsense.
                     *
                     * No clamp replaces it: titleLen is an unsigned char and
                     * titleText is 256 bytes, so the copy below cannot
                     * overrun. The compiler agrees - a bound of 255 here warns
                     * as always false.
                     */
                    if (titleLen > 0) {
                        /* Get precomputed menuWidth from layout */
                        menuWidth = menuBar->menus[i].menuWidth;
                        memcpy(titleText, &(**menu).menuData[1], titleLen);
                        titleText[titleLen] = '\0';

                        /* CRITICAL FIX: Skip TEXT DRAWING (but not tracking!) if highlighted
                         * DrawMenuBar should not redraw over a menu that HiliteMenu has inverted.
                         * If we redraw now, we would erase the inverted highlight and leave
                         * BOTH black text and inverted traces visible, creating the double-text
                         * artifact.
                         *
                         * HOWEVER, we MUST still call AddMenuTitle to update the titleRect tracking,
                         * otherwise the titleRect becomes invalid and the menu can't be opened again.
                         * So we skip ONLY the text rendering, not the tracking update. */
                        Boolean isHighlighted = (gMenuMgrState && gMenuMgrState->hiliteMenu == mptr->menuID);

                        if (!isHighlighted) {
                            /* Draw normal text title - moved 4px right and 1px down */
                            ForeColor(blackColor);  /* Ensure black text */
                            MoveTo(x + 4, 14);  /* Shifted right 4px and down 1px */

                            MENU_LOG_DEBUG("DrawMenuBar: Drawing menu ID %d, title len=%d at x=%d\n", mptr->menuID, titleLen, x + 4);

                            /* Create Pascal string for DrawString */
                            unsigned char pascalStr[256];
                            pascalStr[0] = titleLen;
                            memcpy(&pascalStr[1], &(**menu).menuData[1], titleLen);
                            DrawString((ConstStr255Param)pascalStr);

                            MENU_LOG_TRACE("DrawMenuBar: Drew title '%.*s' for menu ID %d\n", titleLen, titleText, mptr->menuID);
                        }

                        /* ALWAYS update titleRect tracking, even if menu is highlighted
                         * This ensures the titleRect stays valid and the menu can be opened again */
                        AddMenuTitle(mptr->menuID, x, menuWidth, titleText);
                        x += menuWidth;
                    }

                    /* Unlock handle after use */
                    HUnlock((Handle)menu);
                } else {
                    MENU_LOG_DEBUG("DrawMenuBar: GetMenuHandle returned NULL for ID %d\n", currentMenuID);
                }
            }
        } else {
            /* serial_puts("DrawMenuBar: menuBar is NULL\n"); */
        }
    } else {
        /* serial_puts("DrawMenuBar: gMenuMgrState is NULL\n"); */
        /* Draw default Apple menu if no menus installed */
        (void)MenuAppleIcon_Draw(qd.thePort, x, 0, false);
    }

    /* NOTE: Finder icon is drawn as part of the menu list loop above (Application menu).
     * Do NOT draw it again here - that was causing a double-draw artifact. */

    /* Draw menu bar clock */
    MenuBar_DrawClock();

    QD_DrawCRTBezel();

    SetPort(savePort);
    gMenuMgrState->menuBarInvalid = false;
}

/*
 * InvalMenuBar - Mark menu bar as needing redraw
 */
void InvalMenuBar(void)
{
    if (!gMenuMgrInitialized) {
        return;
    }

    InvalidateMenuBar();
}

/*
 * HiliteMenu - Highlight a menu title
 */
void HiliteMenu(short menuID)
{
    MENU_LOG_TRACE("HiliteMenu ENTER: menuID=%d\n", menuID);
    if (!gMenuMgrInitialized) {
        serial_puts("HiliteMenu: Not initialized\n");
        return;
    }

    MENU_LOG_TRACE("HiliteMenu: Current hilite=%d\n", gMenuMgrState->hiliteMenu);
    /* Unhighlight previous menu if any */
    if (gMenuMgrState->hiliteMenu != 0 && gMenuMgrState->hiliteMenu != menuID) {

        serial_puts("HiliteMenu: About to unhighlight previous\n");
        HiliteMenuTitle(gMenuMgrState->hiliteMenu, false);
        serial_puts("HiliteMenu: Unhighlighted previous\n");
    }

    /* Set new hilite menu */
    gMenuMgrState->hiliteMenu = menuID;

    /* Highlight new menu if not 0 */
    if (menuID != 0) {

        serial_puts("HiliteMenu: About to highlight new menu\n");
        HiliteMenuTitle(menuID, true);
        serial_puts("HiliteMenu: Highlighted new menu\n");
    }
    serial_puts("HiliteMenu EXIT\n");
}

/* GetMBarHeight is defined as a macro in MenuManager.h */

/* ============================================================================
 * Menu Creation and Management
 * ============================================================================ */

/*
 * NewMenu - Create a new menu
 */
MenuHandle NewMenu(short menuID, ConstStr255Param menuTitle)
{
    MenuHandle theMenu;
    MenuInfo* menuPtr;
    int titleLen;

    if (!gMenuMgrInitialized) {
        return NULL;
    }

    if (ValidateMenuID(menuID) != 0) {
        return NULL;
    }

    /* Check if menu ID already exists */
    if (FindMenuInList(menuID) != NULL) {
        return NULL; /* Menu ID already in use */
    }

    /* Allocate menu handle */
    theMenu = (MenuHandle)NewPtr(sizeof(MenuInfo*));
    if (theMenu == NULL) {
        return NULL;
    }

    /* Allocate menu info */
    menuPtr = (MenuInfo*)NewPtr(sizeof(MenuInfo));
    if (menuPtr == NULL) {
        DisposePtr((Ptr)theMenu);
        return NULL;
    }

    /* Initialize menu info */
    memset(menuPtr, 0, sizeof(MenuInfo));
    *theMenu = (struct Menu*)menuPtr;

    menuPtr->menuID = menuID;
    menuPtr->menuWidth = 0;  /* Will be calculated */
    menuPtr->menuHeight = 0; /* Will be calculated */
    menuPtr->menuProc = NULL; /* Standard text menu */
    menuPtr->enableFlags = 0xFFFFFFFF; /* All items enabled initially */

    /* Copy menu title */
    titleLen = menuTitle[0];
    if (titleLen > 255) titleLen = 255;
    menuPtr->menuData[0] = (unsigned char)titleLen;
    memcpy(&menuPtr->menuData[1], &menuTitle[1], titleLen);
    /* Clear rest of menuData to prevent garbage */
    memset(&menuPtr->menuData[1 + titleLen], 0, 255 - titleLen);

    /* Created menu */

    /* Add to tracking array */
    if (gNumMenuHandles < MAX_MENUS) {
        gMenuHandles[gNumMenuHandles].menuID = menuID;
        gMenuHandles[gNumMenuHandles].handle = theMenu;
        gNumMenuHandles++;

        /* Debug output */
        MENU_LOG_TRACE("NewMenu: Created menu ID %d, title '%.*s' (handle %p, total menus: %d)\n",
                      menuID, titleLen, &menuTitle[1], theMenu, gNumMenuHandles);
    }

    return theMenu;
}

/*
 * GetMenu - Load menu from MENU resource
 *
 * Loads a MENU resource by ID and returns a MenuHandle
 */
MenuHandle GetMenu(short resourceID)
{
    if (!gMenuMgrInitialized) {
        return NULL;
    }

    /* Load MENU resource */
    Handle menuHandle = GetResource(FOURCC('M','E','N','U'), resourceID);
    if (menuHandle == NULL) {
        MENU_LOG_WARN("GetMenu: MENU resource %d not found\n", resourceID);
        /* Return fallback menu with generic title */
        unsigned char title[256];
        snprintf((char*)&title[1], 255, "Menu %d", resourceID);
        title[0] = strlen((char*)&title[1]);
        return NewMenu(resourceID, title);
    }

    /* Parse MENU resource to create menu */

    MenuHandle theMenu = ParseMENUResource(menuHandle);

    if (!theMenu) {
        MENU_LOG_ERROR("GetMenu: Failed to parse MENU resource %d\n", resourceID);
        return NULL;
    }

    MENU_LOG_DEBUG("GetMenu: Successfully loaded MENU resource %d\n", resourceID);
    return theMenu;
}

/*
 * DisposeMenu - Dispose of a menu
 */
void DisposeMenu(MenuHandle theMenu)
{
    if (!gMenuMgrInitialized || theMenu == NULL) {
        return;
    }

    if (ValidateMenuHandle(theMenu) != 0) {
        return;
    }

    /* Remove from menu bar if present */
    DeleteMenu((*theMenu)->menuID);
    MenuItems_ForgetMenu((*theMenu)->menuID);

    /* CRITICAL: Remove from gMenuHandles tracking array to prevent stale pointers */
    for (int i = 0; i < gNumMenuHandles; i++) {
        if (gMenuHandles[i].handle == theMenu) {
            /* Shift array down to remove this entry */
            for (int j = i; j < gNumMenuHandles - 1; j++) {
                gMenuHandles[j] = gMenuHandles[j + 1];
            }
            /* Clear last entry */
            gMenuHandles[gNumMenuHandles - 1].menuID = 0;
            gMenuHandles[gNumMenuHandles - 1].handle = NULL;
            gNumMenuHandles--;
            break;
        }
    }

    /* Free menu data */
    if (*theMenu != NULL) {
        DisposePtr((Ptr)*theMenu);
    }
    DisposePtr((Ptr)theMenu);
}

/*
 * InsertMenu - Add menu to menu bar
 */
void InsertMenu(MenuHandle theMenu, short beforeID)
{
    MenuBarList* menuBar;
    int insertIndex;

    if (!gMenuMgrInitialized || theMenu == NULL) {
        return;
    }

    if (ValidateMenuHandle(theMenu) != 0) {
        MENU_LOG_ERROR("InsertMenu: ValidateMenuHandle failed for ID %d\n", (*theMenu)->menuID);
        return;
    }

    /* Create menu list if it doesn't exist */
    if (gMenuList == NULL) {
        /* Allocate space for MenuBarList + room for MAX_MENUS menu entries */
        size_t menuBarSize = sizeof(MenuBarList) + (MAX_MENUS - 1) * sizeof(MenuListEntry);
        gMenuList = NewPtr(menuBarSize);
        if (gMenuList == NULL) {
            return;
        }
        menuBar = (MenuBarList*)gMenuList;
        menuBar->numMenus = 0;
        menuBar->totalWidth = 0;
        menuBar->lastRight = 0;
        menuBar->mbResID = 0;
    } else {
        menuBar = (MenuBarList*)gMenuList;
    }

    /* Make sure menu bar is set in state */
    if (gMenuMgrState) {
        gMenuMgrState->menuBar = gMenuList;  /* Already a Ptr */
    }

    /* Find insertion point */
    insertIndex = menuBar->numMenus; /* Default to end - but the Help and Application menus are the system's and stay at the right */
    while (insertIndex > 0 && (menuBar->menus[insertIndex - 1].menuID == (short)kHelpMenuID ||
                               menuBar->menus[insertIndex - 1].menuID == (short)kApplicationMenuID)) insertIndex--;
    if (beforeID != 0 && beforeID != hierMenu) {
        for (int i = 0; i < menuBar->numMenus; i++) {
            if (menuBar->menus[i].menuID == beforeID) {
                insertIndex = i;
                break;
            }
        }
    }

    /* Expand menu list - allocate new memory and copy */
    size_t newSize = sizeof(MenuBarList) + (menuBar->numMenus) * sizeof(MenuListEntry);
    Ptr newMenuList = NewPtr(newSize);
    if (newMenuList == NULL) {
        MENU_LOG_ERROR("InsertMenu: NewPtr failed for size %zu\n", newSize);
        return;
    }

    /* Copy existing data to new buffer BEFORE disposing old buffer */
    size_t oldSize = sizeof(MenuBarList) + (menuBar->numMenus - 1) * sizeof(MenuListEntry);
    memcpy(newMenuList, gMenuList, oldSize);

    /* CRITICAL: Dispose old buffer and immediately update all pointers */
    Ptr oldMenuList = gMenuList;  /* Save old pointer for disposal */
    gMenuList = newMenuList;      /* Update global first */
    menuBar = (MenuBarList*)gMenuList;  /* Update local pointer */
    if (gMenuMgrState) {
        gMenuMgrState->menuBar = gMenuList;  /* Update state */
    }
    DisposePtr(oldMenuList);  /* Dispose old buffer AFTER all pointers updated */

    /* Shift existing menus if inserting in middle */
    if (insertIndex < menuBar->numMenus) {
        memmove(&menuBar->menus[insertIndex + 1], &menuBar->menus[insertIndex],
                (menuBar->numMenus - insertIndex) * sizeof(MenuListEntry));
    }

    /* Insert new menu */
    menuBar->menus[insertIndex].menuID = (*theMenu)->menuID;
    menuBar->menus[insertIndex].menuLeft = 0; /* Will be calculated */
    menuBar->menus[insertIndex].menuWidth = 0; /* Will be calculated */
    menuBar->numMenus++;

    /* Debug output */
    MENU_LOG_TRACE("InsertMenu: Inserted menu ID %d at position %d (total in bar: %d)\n",
                  (*theMenu)->menuID, insertIndex, menuBar->numMenus);

    /* Update layout and display */
    UpdateMenuBarLayout();
    InvalidateMenuBar();

    /* Inserted menu */
}

/*
 * DeleteMenu - Remove menu from menu bar
 */
void DeleteMenu(short menuID)
{
    MenuBarList* menuBar;
    int menuIndex = -1;

    if (!gMenuMgrInitialized || gMenuList == NULL) {
        return;
    }

    menuBar = (MenuBarList*)gMenuList;

    /* Find menu in list */
    for (int i = 0; i < menuBar->numMenus; i++) {
        if (menuBar->menus[i].menuID == menuID) {
            menuIndex = i;
            break;
        }
    }

    if (menuIndex == -1) {
        return; /* Menu not found */
    }

    /* Remove menu from list */
    if (menuIndex < menuBar->numMenus - 1) {
        memmove(&menuBar->menus[menuIndex], &menuBar->menus[menuIndex + 1],
                (menuBar->numMenus - menuIndex - 1) * sizeof(MenuListEntry));
    }
    menuBar->numMenus--;

    /* Update layout and display */
    UpdateMenuBarLayout();
    InvalidateMenuBar();

    /* Deleted menu */
}

/*
 * GetMenuHandle - Find menu by ID
 */
MenuHandle GetMenuHandle(short menuID)
{
    if (!gMenuMgrInitialized) {
        return NULL;
    }

    return FindMenuInList(menuID);
}

/* ============================================================================
 * Menu Flash and Feedback
 * ============================================================================ */

/*
 * FlashMenuBar - Flash menu bar for feedback
 */
void FlashMenuBar([[maybe_unused]] short menuID)
{
    if (!gMenuMgrInitialized) {
        return;
    }

    /* Flash the specified menu or entire menu bar */
    for (int i = 0; i < gMenuFlash; i++) {
        /* Get menu bar rectangle - standard Mac menu bar is full screen width, 20 pixels high */
        Rect menuBarRect;

        Platform_GetScreenBounds(&menuBarRect);
        menuBarRect.bottom = menuBarRect.top + 20; /* Menu bar height */

        /* Invert the menu bar for flash effect */
        InvertRect(&menuBarRect);

        /* Brief delay for visual effect */

        Platform_WaitTicks(2); /* ~33ms at 60 Hz */

        /* Invert back to restore */
        InvertRect(&menuBarRect);

        /* Delay between flashes */
        if (i < gMenuFlash - 1) {
            Platform_WaitTicks(1);
        }
    }
}

/*
 * SetMenuFlash - Set menu flash count
 */
void SetMenuFlash(short count)
{
    gMenuFlash = count;
}

/* ============================================================================
 * Menu Manager State Access
 * ============================================================================ */

/*
 * GetMenuManagerState - Get global Menu Manager state
 */
MenuManagerState* GetMenuManagerState(void)
{
    return gMenuMgrState;
}

/* ============================================================================
 * Internal Helper Functions
 * ============================================================================ */

/*
 * AllocateMenuManagerState - Allocate Menu Manager state
 */
static MenuManagerState* AllocateMenuManagerState(void)
{
    MenuManagerState* state = (MenuManagerState*)NewPtr(sizeof(MenuManagerState));
    if (state == NULL) {
        return NULL;
    }

    memset(state, 0, sizeof(MenuManagerState));
    return state;
}

/*
 * InitializeMenuManagerState - Initialize Menu Manager state
 */
static void InitializeMenuManagerState(MenuManagerState* state)
{
    if (state == NULL) {
        return;
    }

    state->menuList = NULL;
    state->currentMenuBar = 0;
    state->hiliteMenu = 0;
    state->menuBarHeight = menuBarStdHeight;
    state->menuBarVisible = true;
    state->menuBarInvalid = true;
    state->menuColorTable = NULL;
    state->menuFlash = 3;
    state->lastMenuChoice = 0;
    state->trackingMenu = false;
    state->currentMenu = NULL;
    state->currentItem = 0;
    state->platformData = NULL;
    state->initialized = false;
}

/*
 * DisposeMenuManagerState - Dispose Menu Manager state
 */
static void DisposeMenuManagerState(MenuManagerState* state)
{
    if (state == NULL) {
        return;
    }

    /* Clean up any allocated resources */
    if (state->menuColorTable != NULL) {
        DisposePtr((Ptr)state->menuColorTable);
    }

    if (state->platformData != NULL) {
        DisposePtr((Ptr)state->platformData);
    }

    DisposePtr((Ptr)state);
}

/*
 * ValidateMenuHandle - Validate menu handle
 */
static OSErr ValidateMenuHandle(MenuHandle theMenu)
{
    if (theMenu == NULL || *theMenu == NULL) {
        return menuInvalidErr;
    }

    if ((*theMenu)->menuID == 0) {
        return menuInvalidErr;
    }

    return 0;
}

/*
 * ValidateMenuID - Validate menu ID
 */
static OSErr ValidateMenuID(short menuID)
{
    if (menuID == 0) {
        return menuInvalidErr;
    }

    return 0;
}

/*
 * FindMenuInList - Find menu by ID in current menu list
 */
static MenuHandle FindMenuInList(short menuID)
{
    /* Look up in tracking array */
    for (int i = 0; i < gNumMenuHandles; i++) {
        if (gMenuHandles[i].menuID == menuID) {
            MENU_LOG_TRACE("FindMenuInList: Found menu ID %d at index %d (handle %p)\n",
                          menuID, i, gMenuHandles[i].handle);
            return gMenuHandles[i].handle;
        }
    }
    MENU_LOG_TRACE("FindMenuInList: Menu ID %d not found (searched %d menus)\n",
                  menuID, gNumMenuHandles);
    return NULL;
}

/*
 * MenuIsAppleMenu - does this menu draw as the Apple glyph?
 *
 * A menu whose title is the single character 0x14 is the Apple menu: that is
 * what the character is in Chicago, and it is how the Menu Manager knows to
 * draw an icon instead of text. This used to be decided by comparing the menu
 * ID against the literal 128 in three separate places, which tied "is this
 * the Apple menu" to one particular application's numbering - SimpleText's
 * Apple menu carries the same title but a different ID, and drew as nothing
 * at all. The title is the menu's own property, so ask it.
 */
Boolean MenuIsAppleMenu(short menuID)
{
    MenuHandle menu = GetMenuHandle(menuID);
    if (menu == NULL || *menu == NULL) {
        return false;
    }
    const unsigned char* title = (const unsigned char*)(*menu)->menuData;
    return title[0] == 1 && title[1] == 0x14;
}

static short MeasureMenuTitleWidth(short menuID)
{
    const short kIconMenuWidth = 24;
    const short kFallbackWidth = 48;
    const short kPadding = 12;

    if (MenuIsAppleMenu(menuID) || menuID == (short)kApplicationMenuID) {
        return kIconMenuWidth;
    }

    MenuHandle menu = GetMenuHandle(menuID);
    if (menu == NULL) {
        return kFallbackWidth;
    }

    /* CRITICAL: Lock handle before dereferencing to prevent heap compaction issues */
    HLock((Handle)menu);

    unsigned char titleLen = (**menu).menuData[0];
    if (titleLen == 0) {
        HUnlock((Handle)menu);
        return kFallbackWidth;
    }
    Str255 title;
    title[0] = titleLen;
    memcpy(&title[1], &(**menu).menuData[1], titleLen);

    /* Unlock handle after copying data */
    HUnlock((Handle)menu);

    GrafPtr savePort;
    GetPort(&savePort);
    QD_SetScreenPort();

    short textWidth = StringWidth((ConstStr255Param)title);

    if (savePort) {
        SetPort(savePort);
    }

    return textWidth + kPadding;
}

/*
 * UpdateMenuBarLayout - Update menu bar layout
 */
static void UpdateMenuBarLayout(void)
{
    MenuBarList* menuBar;
    short currentLeft = 0;
    short systemRight;

    if (gMenuList == NULL) {
        return;
    }

    menuBar = (MenuBarList*)gMenuList;

    /* Position application (non-system) menus from left, system menus from right */
    short screenWidth = qd.screenBits.bounds.right;

    const short kClockReserve = 84;              /* the clock sits just left of the application menu */
    short appWidth = MenuAppIcon_Width();
    systemRight = (short)(screenWidth - appWidth - kClockReserve);   /* other system menus (Help) go left of the clock */

    const short kMenuSpacing = 12;
    for (int i = 0; i < menuBar->numMenus; i++) {
        short id = menuBar->menus[i].menuID;
        short menuWidth = MeasureMenuTitleWidth(id);

        /* The Application menu is the far-right title: the frontmost app's icon and name */
        if (id == (short)0xBF97) {
            menuBar->menus[i].menuLeft = (short)(screenWidth - appWidth);
            menuBar->menus[i].menuWidth = appWidth;
            continue;
        }

        /* Help flows with the other titles, right after Special (as in Mac OS 8), so
         * it is never repositioned when other menus come and go. Any other classic
         * system menu IDs stay right-aligned, from the clock leftwards. */
        if (id >= (short)0xB000 && id <= (short)0xBFFF && id != (short)0xBF96) {
            systemRight -= menuWidth;
            menuBar->menus[i].menuLeft = systemRight;
            menuBar->menus[i].menuWidth = menuWidth;
            systemRight -= kMenuSpacing;
        } else {
            menuBar->menus[i].menuLeft = currentLeft;
            menuBar->menus[i].menuWidth = menuWidth;
            currentLeft += menuWidth + kMenuSpacing;
        }
    }

    if (currentLeft > 0 && currentLeft >= kMenuSpacing) {
        currentLeft -= kMenuSpacing; /* remove trailing spacing */
    }

    short usedRight = screenWidth - systemRight;
    if (usedRight >= kMenuSpacing) {
        usedRight -= kMenuSpacing;
    }

    menuBar->totalWidth = currentLeft + usedRight;
    menuBar->lastRight = systemRight >= 0 ? systemRight + kMenuSpacing : screenWidth;
}

/*
 * InvalidateMenuBar - Mark menu bar as needing redraw
 */
static void InvalidateMenuBar(void)
{
    if (gMenuMgrState != NULL) {
        gMenuMgrState->menuBarInvalid = true;
    }
}

/* ============================================================================
 * Menu Color Support
 * ============================================================================ */

/*
 * GetMCInfo - Get menu color table
 */
MCTableHandle GetMCInfo(void)
{
    return gMCTable;
}

/*
 * SetMCInfo - Set menu color table
 */
void SetMCInfo(MCTableHandle menuCTbl)
{
    if (gMCTable != NULL && gMCTable != menuCTbl) {
        DisposeMCInfo(gMCTable);
    }

    gMCTable = menuCTbl;
    if (gMenuMgrState != NULL) {
        gMenuMgrState->menuColorTable = (Handle)menuCTbl;
    }

    /* Redraw menu bar with new colors */
    InvalidateMenuBar();
}

/*
 * DisposeMCInfo - Dispose menu color table
 */
void DisposeMCInfo(MCTableHandle menuCTbl)
{
    if (menuCTbl != NULL) {
        DisposePtr((Ptr)menuCTbl);
    }
}

/* Global menu color table - simple implementation for basic color support */
static MCTable* gMenuColorTable = NULL;

/*
 * GetMCEntry - Get menu color entry
 */
MCEntryPtr GetMCEntry(short menuID, short menuItem)
{
    /* Return NULL if no color table exists (use default colors) */
    if (gMenuColorTable == NULL) {
        return NULL;
    }

    /* Search for matching menu color entry */
    for (short i = 0; i < gMenuColorTable->mctCount; i++) {
        MCEntry* entry = &gMenuColorTable->mctTable[i];
        if (entry->mctID == menuID && entry->mctItem == menuItem) {
            return entry;
        }
    }

    return NULL;  /* No custom colors for this menu/item */
}

/*
 * SetMCEntries - Set multiple menu color entries
 */
void SetMCEntries(short numEntries, MCTablePtr menuCEntries)
{
    if (numEntries <= 0 || menuCEntries == NULL) {
        return;
    }

    /* Allocate or reallocate color table */
    if (gMenuColorTable == NULL) {
        gMenuColorTable = (MCTable*)NewPtrClear(sizeof(MCTable) + (numEntries * sizeof(MCEntry)));
        if (gMenuColorTable == NULL) {
            return;  /* Allocation failed */
        }
        gMenuColorTable->mctCount = numEntries;
    }

    /* Copy color entries */
    for (short i = 0; i < numEntries && i < gMenuColorTable->mctCount; i++) {
        gMenuColorTable->mctTable[i] = menuCEntries->mctTable[i];
    }
}

/*
 * DeleteMCEntries - Delete menu color entries
 */
void DeleteMCEntries(short menuID, short menuItem)
{
    if (gMenuColorTable == NULL) {
        return;
    }

    /* Find and remove matching entries by shifting array */
    short writeIndex = 0;
    for (short readIndex = 0; readIndex < gMenuColorTable->mctCount; readIndex++) {
        MCEntry* entry = &gMenuColorTable->mctTable[readIndex];
        /* Keep entry if it doesn't match the deletion criteria */
        if (!(entry->mctID == menuID &&
              (menuItem == 0 || entry->mctItem == menuItem))) {
            if (writeIndex != readIndex) {
                gMenuColorTable->mctTable[writeIndex] = gMenuColorTable->mctTable[readIndex];
            }
            writeIndex++;
        }
    }
    gMenuColorTable->mctCount = writeIndex;
}

short Menu_IDOf(MenuHandle m) { return (m && *m) ? (*m)->menuID : 0; }   /* for the Contextual Menu Manager: struct Menu is private to this file */

/* The menu bar and the open menus, for the Compositing Extension, which draws them as the top layer (MenuManagerCore.h). */
Boolean Menu_BarRect(Rect *out) {
    if (!out || !gMenuMgrState || !gMenuMgrState->menuBarVisible || gMenuMgrState->menuBarHeight <= 0) return false;
    SetRect(out, 0, 0, (short)qd.screenBits.bounds.right, gMenuMgrState->menuBarHeight);
    return true;
}

SInt16 Menu_OpenMenus(MenuLayer *out, SInt16 max) {
    enum { kMax = 16 };
    Rect bounds[kMax], body[kMax];
    const UInt32 *under[kMax];
    SInt16 n = SaveBits_OpenMenus(bounds, body, under, (SInt16)(max < kMax ? max : kMax));
    for (SInt16 i = 0; i < n; i++) { out[i].bounds = bounds[i]; out[i].body = body[i]; out[i].under = under[i]; }
    return n;
}
