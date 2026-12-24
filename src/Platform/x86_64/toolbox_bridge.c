/*
 * toolbox_bridge.c - the Toolbox system calls for ring-3 processes (see include/Platform/UserToolbox.h)
 *
 * Every pointer a user process passes is checked to lie in its own address space and be mapped for it, and is copied in or out
 * with the kernel's explicit user-access bracket (SMAP). A window is named by a token that only the owner's table resolves.
 */
#include "QuickDraw/ColorQuickDraw.h"
#include "Appearance/Appearance.h"
#include "FontManager/OutlineFont.h"
#include "Finder/wallpaper_menu.h"
#include "Finder/desktop_manager.h"
#include "MenuManager/ContextualMenu.h"
#include "WindowManager/WindowDisplay.h"
#include "Finder/folder_window.h"
#include "MenuManager/MenuManagerCore.h"
#include "Platform/x86_64/usermode.h"
#include "Platform/x86_64/toolbox_bridge.h"
#include "StartupScreen/BootKeys.h"
#include "FS/vfs.h"
#include "Finder/FinderLabels.h"
#include "ColorPicker/GetColor.h"
#include "FS/volcheck.h"
#include "MenuManager/AppleMenuOptions.h"
#include "ControlPanels/SystemSettings.h"
#include "FS/vfs_ops.h"
#include "Platform/UserToolbox.h"
#include "Posix/Accounts.h"
#include "QuickDraw/QuickDraw.h"
#include "MenuManager/MenuManager.h"
#include "ControlManager/ControlManager.h"
#include "EventManager/EventManager.h"
#include "WindowManager/WindowManager.h"
#include "FontManager/FontManager.h"
#include "Finder/Icon/icon_types.h"
#include "Finder/title_path.h"
#include "Finder/Icon/icon_system.h"
#include "Finder/Icon/icon_label.h"
#include "DragManager/DragManager.h"
#include "SoundManager/SoundManager.h"
#include "Finder/clipping.h"
#include "PictLite.h"
#include "main.h"
#include "Finder/Icon/icon_port.h"
#include <string.h>
#include <stdio.h>
#include "DeskManager/DeskManagerCore.h"
#include "MemoryMgr/MemoryManager.h"
#include "TextEdit/TextEdit.h"
#include "ControlManager/ControlDefProcs.h"
#include "FS/trash.h"
#include "Finder/GetInfo.h"
#include "Finder/app_list.h"
#include "Finder/finder_alias.h"
#include "Finder/finder_confirm.h"
#include "Finder/finder_main.h"
#include "Finder/force_quit.h"
#include "MenuManager/MenuAppIcon.h"
#include "Platform/x86_64/ps2.h"
#include "ProcessMgr/AppLauncher.h"
#include "QuickDraw/CursorManager.h"
#include "ScrapManager/ScrapManager.h"
#include "StandardFile/StandardFile.h"
#include "StandardFile/StandardFileHAL_Shims.h"
#include "WindowManager/WindowResizing.h"
#include "WindowManager/WindowManagerInternal.h"
#include "TimeManager/TimeBase.h"
#include "SystemInternal.h"
#include "StandardFile/StandardFileHAL.h"
#include "ProcessMgr/ProcessMgr.h"
#include "PS2Controller.h"
#include "Finder/finder.h"
#include "EventManager/MouseEvents.h"
#include "EventManager/KeyboardEvents.h"
#include "DialogManager/ModalDialogs.h"
#include "DeskManager/DeskManager.h"
#include "FolderManager/FolderManager.h"
#include "TextEdit/TextEdit.h"


const char* const kUserToolboxNames[UT_COUNT - UT_FIRST] = {
    "NewWindow", "DisposeWindow", "ShowWindow", "SelectWindow", "SetPort",
    "EraseRect", "PaintRect", "FrameRect", "MoveTo", "LineTo", "DrawString",
    "BeginUpdate", "EndUpdate", "GetNextEvent", "WaitNextEvent", "FindWindow", "DragWindow", "TrackGoAway",
    "LZGetBootVRef", "PBGetCatInfoSync", "HOpenDF", "HOpenRF", "FSRead", "FSClose",
    "PBSetCatInfoSync", "HCreate", "DirCreate", "HDelete", "HRename", "PBCatMove",
    "NewMenu", "DisposeMenu", "AppendMenu", "InsertMenu", "DeleteMenu", "DrawMenuBar", "HiliteMenu", "MenuSelect", "MenuKey",
    "EnableItem", "DisableItem", "CheckItem", "SetItemMark", "CountMItems", "SetMenuItemText", "GetMenuItemText",
    "GetMouse", "Button", "StillDown", "InitCursor", "HideCursor", "ShowCursor", "SetCursor",
    "NewControl", "DisposeControl", "DrawControls", "ShowControl", "HideControl", "HiliteControl",
    "SetControlValue", "GetControlValue", "SetControlMaximum", "GetControlMaximum", "SetControlTitle", "TrackControl", "FindControl",
    "FrontWindow", "InvalRect", "ValidRect", "GetKeys", "GlobalToLocal", "LocalToGlobal", "SetWTitle", "MoveWindow", "SizeWindow",
    "GrowWindow", "DrawGrowIcon", "HideWindow", "EventAvail", "FlushEvents",
    "TextFont", "TextSize", "TextFace", "PenSize", "PenNormal", "InvertRect", "PlotFileIcon", "LZGetVolName", "GetWindowPortBounds", "SetControlPageSize", "LZOpenFile", "LZFolderHeader", "LZWallpaper", "TrackBox", "ZoomWindow", "LZShadeWindow", "LZWindowFolder", "LZSetStdSize", "LZFinderState", "LZListBox", "LZDisclosure", "LZSmallIcon", "LZKind", "LZShadeOnDoubleClick", "LZGetInfo", "LZScreenSize", "LZTabLook", "LZWinPos", "LZContextMenu", "LZFileOp", "LZDrag", "LZScrap", "FSWrite", "GetEOF", "SetFPos", "GetFPos", "SetEOF", "StringWidth", "LZDeskHit", "LZDeskOwn", "LZDeskBegin", "LZDeskEnd", "LZPlotDesk", "LZDeskVol", "LZDeskSel", "LZDeskClip", "LZDeskInval", "LZDeskGhost",
    "TENew", "TEDispose", "TESetText", "LZTEGetText", "TEKey", "TEClick", "TEUpdate", "TEActivate", "TEDeactivate", "TEIdle",
    "TESetSelect", "LZTEGetSelect", "TECut", "TECopy", "TEPaste", "TEDelete", "TEInsert", "TECalText", "TEScroll", "TESelView",
    "TEGetOffset", "TEGetPoint", "LZTESetRects", "LZTEInfo",
    "LZStandardGetFile", "LZStandardPutFile", "LZTESetStyle", "LZConfirm3", "LZGetOpenDoc", "LZCopyBits1", "LZStandardPutFormat", "LZDrawPicture", "LZGetSystemFolder", "LZPictPixels", "LZDrawPixels", "LZGetAppFile", "LZConfirm",
    "FSMakeFSSpec", "FSpCreate", "FSpDelete", "FSpCatMove", "FSpOpenDF", "FSpOpenRF", "PBHGetVInfoSync", "LZCopyItem", "LZDeleteTree", "LZUniqueName", "UnmountVol", "FindFolder", "LZWatchFS", "LZAllocPages", "LZItemPerms", "LZLabelName", "LZSetting", "LZLabelEdit", "LZFillRGB", "GetColor", "LZClock", "LZVolCheck", "LZThemeFrame", "LZFontList", "LZAppleMenu", "LZPlaySound", "LZClipDrag", "LZGetDrop", "LZLogin", "LZTextRGB"
};

/* ---- the user's memory, safely ------------------------------------------------------------------------------------- */
static int CopyIn(void* dst, uint64_t src, size_t n) {
    if (!UserMode_RangeOK(src, n)) return 0;
    UserMode_UserAccess(1); memcpy(dst, (const void*)(uintptr_t)src, n); UserMode_UserAccess(0);
    return 1;
}
static int CopyOut(uint64_t dst, const void* src, size_t n) {
    if (!UserMode_RangeOK(dst, n)) return 0;
    UserMode_UserAccess(1); memcpy((void*)(uintptr_t)dst, src, n); UserMode_UserAccess(0);
    return 1;
}
/* a Pascal string from user memory (length byte first) */
static int CopyInPString(unsigned char* dst, uint64_t src) {
    unsigned char n;
    if (!CopyIn(&n, src, 1)) return 0;
    dst[0] = n;
    return n == 0 || CopyIn(dst + 1, src + 1, n);
}

/* ---- tokens ---------------------------------------------------------------------------------------------------------- */
static WindowPtr Resolve(UserToolbox* tb, long token) {
    long i = token - UT_TOKEN_BASE;
    if (i < 0 || i >= UT_MAX_WINDOWS) return NULL;
    return tb->win[i];
}
static long TokenOf(UserToolbox* tb, WindowPtr w) {
    for (int i = 0; i < UT_MAX_WINDOWS; i++) if (tb->win[i] == w) return UT_TOKEN_BASE + i;
    return 0;
}

/* ---- events for a process -------------------------------------------------------------------------------------------- */
static void Post(UserToolbox* tb, const EventRecord* e) {
    int next = (tb->tail + 1) % UT_QUEUE;
    if (next == tb->head) return;                        /* full: the event is dropped, as a classic queue does */
    tb->q[tb->tail] = *e;
    tb->tail = next;
}

static Boolean Take(UserToolbox* tb, unsigned mask, EventRecord* out) {
    for (int i = tb->head; i != tb->tail; i = (i + 1) % UT_QUEUE) {
        if (mask & (1u << tb->q[i].what)) {
            *out = tb->q[i];
            for (int j = i; j != tb->head; j = (j + UT_QUEUE - 1) % UT_QUEUE) tb->q[j] = tb->q[(j + UT_QUEUE - 1) % UT_QUEUE];
            tb->head = (tb->head + 1) % UT_QUEUE;
            return true;
        }
    }
    return false;
}

/* A window with a stale region needs one update event; a second one while the first still waits would only redraw it twice. */
static void PostUpdate(UserToolbox* tb, long token) {
    for (int i = tb->head; i != tb->tail; i = (i + 1) % UT_QUEUE)
        if (tb->q[i].what == 6 && tb->q[i].message == (UInt32)token) return;
    EventRecord u; memset(&u, 0, sizeof u); u.what = 6; u.message = (UInt32)token; Post(tb, &u);
}

static Boolean Peek(UserToolbox* tb, unsigned mask, EventRecord* out) {
    for (int i = tb->head; i != tb->tail; i = (i + 1) % UT_QUEUE)
        if (mask & (1u << tb->q[i].what)) { *out = tb->q[i]; return true; }
    return false;
}
static void Flush(UserToolbox* tb, unsigned mask) {
    int h = tb->head, t = tb->tail; tb->tail = tb->head;          /* keep what is not flushed, in order */
    for (int i = h; i != t; i = (i + 1) % UT_QUEUE) if (!(mask & (1u << tb->q[i].what))) Post(tb, &tb->q[i]);
}

/* Volumes mounting and folders changing reach every process that asked (LZWatchFS) as an application event in its queue. */
static void NotifyWatchers(short kind, VRefNum vref, DirID dir) {
    for (int p = 1; p <= 16; p++) {
        UserToolbox* tb = UserMode_ToolboxOfPid(p);
        if (!tb || !tb->watchFS) continue;
        EventRecord ev; memset(&ev, 0, sizeof ev);
        ev.what = 15; ev.modifiers = (UInt16)kind; ev.where.v = (short)vref; ev.message = (UInt32)dir;
        Post(tb, &ev);
    }
}
static void WatchMounted(VRefNum vref, const char* name) { (void)name; NotifyWatchers(1, vref, 0); }
static void WatchChanged(VRefNum vref, DirID dir) { NotifyWatchers(2, vref, dir); }

static UserToolbox* OwnerOf(WindowPtr w, long* tokenOut) {
    if (!w) return NULL;
    for (int p = 1; p <= 16; p++) {
        UserToolbox* tb = UserMode_ToolboxOfPid(p);
        if (!tb) continue;
        long t = TokenOf(tb, w);
        if (t) { if (tokenOut) *tokenOut = t; return tb; }
    }
    return NULL;
}

/* The kernel's event dispatcher offers every event here first: one for a user process's window goes to its queue. The event's
 * window pointer is replaced by the owner's token (the process never sees the kernel's). */
Boolean UserToolbox_RouteEvent(EventRecord* e) {
    long token = 0;
    UserToolbox* tb = NULL;
    EventRecord copy = *e;
    switch (e->what) {
        case 6:    /* updateEvt */
        case 8: {  /* activateEvt */
            tb = OwnerOf((WindowPtr)(uintptr_t)e->message, &token);
            if (tb) copy.message = (unsigned long)token;
            break;
        }
        case 1: {  /* mouseDown */
            WindowPtr hit = NULL;
            short part = FindWindow(e->where, &hit);
            if (part == 0 /* inDesk */ || part == 1 /* inMenuBar */ || !hit) return false;
            tb = OwnerOf(hit, &token);
            break;
        }
        default: {                                       /* keys and the rest go to the front window's owner */
            if (e->what != 3 && e->what != 5) return false;      /* keyDown, autoKey */
            tb = OwnerOf(FrontWindow(), &token);
            break;
        }
    }
    if (!tb) return false;
    if ((e->what == 3 || e->what == 5) && tb->isFinder && (e->modifiers & 0x0100 /* cmdKey */)) return false;   /* the Finder has no menus of its own: the kernel's bar takes the shortcut and sends the command back */
    if (e->what == 6) { PostUpdate(tb, token); return true; }       /* the kernel reports a dirty window on every call until the app has drawn: one waiting update is enough */
    Post(tb, &copy);
    return true;
}

/* A Finder menu command for the front window, when that window is a ring-3 process's: the kernel builds the menus (from 'fmn2') and
 * the process carries the command out. The command goes into its queue as an app4 event whose message is the command ID (a
 * four-letter code, so its first byte is below 0x80; the wheel's messages start with 0xFB). Returns false when the front window is
 * not a process's, or the command is one the process does not take. */
Boolean UserToolbox_ForwardFinderCommand(unsigned cmd) {
    static const unsigned kTaken[] = { 0x636F7079 /* copy */, 0x63757420 /* cut  */, 0x7670726D /* vprm */, 0x76776F77 /* vwow */, 0x76776772 /* vwgr */, 0x76776163 /* vwac */, 0x70617374 /* past */, 0x6475706C /* dupl */, 0x616C6973 /* alis */, 0x74727368 /* trsh */, 0x636C6561 /* clea */, 0x6E657766 /* newf */, 0x6F70656E /* open */, 0x636C6F73 /* clos */, 0x636C7570 /* clup */, 0x73656C61 /* sela */, 0x76776E6D /* vwnm */, 0x7677737A /* vwsz */, 0x76776B64 /* vwkd */, 0x76776C62 /* vwlb */, 0x76776474 /* vwdt */, 0x766C7374 /* vlst */, 0x7669636E /* vicn */, 0x7662746E /* vbtn */, 0x7677696E /* vwin */, 0x76706F70 /* vpop */, 0x736D6F64 /* smod */, 0x73637265 /* scre */, 0x73686F72 /* shor */, 0x70757461 /* puta */, 0x756E646F /* undo */, 0x636C616C /* clal */, 0x67696E66 /* ginf */, 0x6C626C30, 0x6C626C31, 0x6C626C32, 0x6C626C33, 0x6C626C34, 0x6C626C35, 0x6C626C36, 0x6C626C37 /* lbl0..lbl7 */ };
    int taken = 0;
    for (unsigned i = 0; i < sizeof kTaken / sizeof kTaken[0]; i++) if (kTaken[i] == cmd) taken = 1;
    if ((cmd >> 24) == 1) taken = 1;                                   /* File > New > a template */
    if (!taken) return false;
    long token = 0;
    UserToolbox* tb = OwnerOf(FrontWindow(), &token);
    if (!tb) return false;
    EventRecord ev; memset(&ev, 0, sizeof ev);
    ev.what = 15; ev.message = cmd;
    Post(tb, &ev);
    return true;
}

/* A choice from the kernel's menu bar in a menu a ring-3 process made: the process gets it as an app4 event whose message is
 * 0xFD000000 | menuID << 12 | item (a Finder command's first byte is below 0x80). False when no process owns the menu. */
static int OwnsMenuID(UserToolbox* tb, short id);
Boolean UserToolbox_PostMenuChoice(short menuID, short item) {
    {   /* the Apple menu's second item is the front application's own "About <it>": the OS leases that slot, the application answers it */

        UserToolbox* bo = UserToolbox_BarOwner();
        if (menuID == 128 && item == 2 && bo && !bo->isFinder) {
            EventRecord ev; memset(&ev, 0, sizeof ev);
            ev.what = 15; ev.message = 0xFD000000u | ((unsigned)128 << 12) | 2u;
            Post(bo, &ev); return true;
        }
    }
    for (int p = 1; p <= 16; p++) {
        UserToolbox* tb = UserMode_ToolboxOfPid(p);
        if (!tb || tb->isFinder || !OwnsMenuID(tb, menuID)) continue;
        EventRecord ev; memset(&ev, 0, sizeof ev);
        ev.what = 15; ev.message = 0xFD000000u | ((unsigned)(menuID & 0xFFF) << 12) | (unsigned)(item & 0xFFF);
        Post(tb, &ev);
        return true;
    }
    return false;
}

/* An item dropped on a window of a ring-3 program: the bytes wait here and the program is told with a 'drop' event (the program collects them with UT_GETDROP). */
static unsigned char g_dropData[128 * 1024]; static UInt32 g_dropFlavor; static long g_dropLen;
Boolean UserToolbox_DeliverDrop(WindowPtr w, UInt32 flavor, const void* data, long len) {
    if (!w || !data || len <= 0 || len > (long)sizeof g_dropData) return false;
    for (int p = 1; p <= 16; p++) {
        UserToolbox* tb = UserMode_ToolboxOfPid(p);
        if (!tb || !TokenOf(tb, w)) continue;
        memcpy(g_dropData, data, (size_t)len); g_dropFlavor = flavor; g_dropLen = len;
        EventRecord ev; memset(&ev, 0, sizeof ev);
        ev.what = 15; ev.message = 0x64726F70u;           /* 'drop' */
        Post(tb, &ev);
        return true;
    }
    return false;
}

/* A command for the ring-3 Finder whichever window is in front (the desktop's icons open its windows). False when none runs. */
Boolean UserToolbox_PostToFinder(unsigned cmd) {
    for (int p = 1; p <= 16; p++) {
        UserToolbox* tb = UserMode_ToolboxOfPid(p);
        if (!tb || !tb->isFinder) continue;
        EventRecord ev; memset(&ev, 0, sizeof ev);
        ev.what = 15; ev.message = cmd;
        Post(tb, &ev);
        return true;
    }
    return false;
}

/* A command with one number for the ring-3 Finder (the number is in the event's where). */
Boolean UserToolbox_PostFinderArg(unsigned cmd, long arg) {
    for (int p = 1; p <= 16; p++) {
        UserToolbox* tb = UserMode_ToolboxOfPid(p);
        if (!tb || !tb->isFinder) continue;
        EventRecord ev; memset(&ev, 0, sizeof ev);
        ev.what = 15; ev.message = cmd; ev.where.h = (short)(arg & 0xFFFF); ev.where.v = (short)((arg >> 16) & 0xFFFF);
        Post(tb, &ev);
        return true;
    }
    return false;
}
/* A desktop click for the ring-3 Finder, which owns the icons: 'dclk', with where, the click count and the modifiers. */
Boolean UserToolbox_PostDeskClick(Point where, unsigned clicks, unsigned mods) {
    for (int p = 1; p <= 16; p++) {
        UserToolbox* tb = UserMode_ToolboxOfPid(p);
        if (!tb || !tb->isFinder || !tb->deskOwner) continue;
        EventRecord ev; memset(&ev, 0, sizeof ev);

        ev.what = 15; ev.message = 0x64636C6Bu /* dclk */; ev.where = where; ev.modifiers = (UInt16)mods; ev.when = TickCount();
        (void)clicks;
        Post(tb, &ev);
        return true;
    }
    return false;
}

/* Is the front window a ring-3 Finder's, and how many items does it have selected? The kernel's menus enable by this. */
short UserToolbox_FrontFinderView(void) {
    UserToolbox* tb = OwnerOf(FrontWindow(), NULL);
    return (tb && tb->isFinder) ? (short)(tb->finderView & 0xF) : 0;      /* view in bits 0-2, 8 = a pop-up window */
}
short UserToolbox_FrontFinderSort(void) {          /* a list window's sort column, 1 name, 2 date, 3 size, 4 kind; 0 none */
    UserToolbox* tb = OwnerOf(FrontWindow(), NULL);
    return (tb && tb->isFinder) ? (short)((tb->finderView >> 4) & 0xF) : 0;
}
short UserToolbox_FrontFinderFlags(void) {         /* 1: Undo is available, 2: the front window is the Trash, 4: the one selected item is an alias */
    UserToolbox* tb = OwnerOf(FrontWindow(), NULL);
    return (tb && tb->isFinder) ? tb->finderFlags : 0;
}
Boolean UserToolbox_FrontFinderState(short* selected) {
    UserToolbox* tb = OwnerOf(FrontWindow(), NULL);
    if (!tb || !tb->isFinder) return false;
    if (selected) *selected = tb->finderSel;
    return true;
}

/* ---- the menu bar: the front application's -------------------------------------------------------------------------------- */

static UserToolbox* g_barOwner;      /* whose menus the bar shows; NULL = the system's (the Finder's) */
UserToolbox* UserToolbox_BarOwner(void) { return g_barOwner; }
static Handle       g_sysBar;        /* the system's menu list while a user process has the bar */

/* The Apple and Application menus name the application in front. */
static void NameFrontApplication(UserToolbox* owner) {


    Finder_SetFrontApplication(owner ? UserMode_NameOfToolbox(owner) : NULL);
    { 
      if (owner && !owner->isFinder && owner->appFileID) MenuAppIcon_SetApplicationFile(owner->appVRef, owner->appFileID, owner->appCreator);
      else MenuAppIcon_SetApplicationFile(0, 0, 0); }
}
static void BarAcquire(UserToolbox* tb) {
    if (g_barOwner == tb) return;
    if (!tb->bar) tb->bar = MenuMgr_NewAppBar(g_barOwner ? g_sysBar : (Handle)MenuMgr_GetCurrentBar());     /* the system's Apple, Help and Application menus come with it */
    Handle old = MenuMgr_SwapMenuBar((Handle)tb->bar); tb->bar = NULL;
    if (g_barOwner) g_barOwner->bar = old; else g_sysBar = old;
    g_barOwner = tb;
    NameFrontApplication(tb);
}
static void BarRelease(void) {
    if (!g_barOwner) return;
    Handle old = MenuMgr_SwapMenuBar(g_sysBar); g_sysBar = NULL;
    g_barOwner->bar = old; g_barOwner = NULL;
    NameFrontApplication(NULL);
}
/* Wheel notches arrive in interrupt context: they are only counted there (delta > 0 = up), and the main loop
 * hands them to whoever owns the front window. A ring-3 owner gets an osEvt whose message is 0xFB000000 | the
 * signed notch count; anyone else (the kernel Finder's folder windows) is called directly. */
static struct { volatile int have; long dir, id; uint32_t type; char name[64]; } g_openReq;
void UserToolbox_QueueOpen(long dir, const char* name, long id, unsigned type) {
    if (g_openReq.have) return;
    strncpy(g_openReq.name, name, sizeof g_openReq.name - 1); g_openReq.name[sizeof g_openReq.name - 1] = 0;
    g_openReq.dir = dir; g_openReq.id = id; g_openReq.type = type; g_openReq.have = 1;
}

/* A document dropped on an application's icon in the ring-3 Finder: only queued here, as the application may be started. */
static struct { volatile int have; VRefNum vref; long appID, docDir; char docName[64]; } g_dropReq;

static volatile int g_wheelPending;
void UserToolbox_Wheel(int delta) { g_wheelPending += delta; }

static void WheelDrain(WindowPtr front) {
    int d = g_wheelPending;
    if (!d) return;
    g_wheelPending -= d;
    long token = 0; UserToolbox* tb = OwnerOf(front, &token);
    if (tb) {
        EventRecord e; memset(&e, 0, sizeof e);
        e.what = 15; e.message = 0xFB000000u | ((UInt32)d & 0xFFFFu); e.when = TickCount();
        Post(tb, &e);
    } else {

        while (d) { int step = d > 0 ? 1 : -1; FolderWindow_ScrollWheel((int8_t)step); d -= step; }
    }
}

void UserToolbox_SyncMenuBar(void) {
    WindowPtr front = FrontWindow();
    if (!front) return;
    { UserMode_ReportQuits(); }      /* an application that quit on a fault: tell the user */
    {  ForceQuit_Tick(); }        /* Command-Option-Esc was pressed */
    WheelDrain(front);
    if (g_openReq.have) {                                   /* a file a ring-3 Finder asked to open */


        char nm[64]; memcpy(nm, g_openReq.name, sizeof nm);
        long dir = g_openReq.dir, id = g_openReq.id; uint32_t type = g_openReq.type;
        g_openReq.have = 0;
        AppleMenuOptions_NoteOpened(VFS_GetBootVRef(), (DirID)dir, nm, (FileID)id, type);          /* the Apple menu's Recent folders */
        FolderWindow_OpenFileAt(VFS_GetBootVRef(), (DirID)dir, nm, type, (FileID)id);
    }
    if (g_dropReq.have) {                                   /* a document dropped on an application */

        CatEntry app; VRefNum dv = g_dropReq.vref; long appID = g_dropReq.appID, docDir = g_dropReq.docDir;
        char doc[64]; memcpy(doc, g_dropReq.docName, sizeof doc);
        g_dropReq.have = 0;
        if (VFS_GetByID(dv, (FileID)appID, &app)) Finder_OpenDocWithApp(dv, app.parent, app.name, dv, (DirID)docDir, doc);
    }
    UserToolbox* owner = OwnerOf(front, NULL);
    {   /* the Application menu names whichever ring-3 application is in front (the Finder, or another process, with or without menus of its own) */
        static UserToolbox* named; static int namedOnce;
        UserToolbox* nm = (owner && !owner->isFinder) ? owner : NULL;
        if (!namedOnce || nm != named) { if (namedOnce || nm) {
                if (nm) NameFrontApplication(nm);
                else {   
                       MenuAppIcon_SetApplicationFile(0, 0, 0); Finder_SetFrontApplication(AppList_FrontmostName()); }   /* a kernel application, or the Finder */
                DrawMenuBar(); } named = nm; namedOnce = 1; }
    }
    if (owner && !owner->hasBar) owner = NULL;                 /* it has no menus of its own: the system's bar stays */
    if (owner == g_barOwner) return;
    if (owner) BarAcquire(owner); else BarRelease();
    DrawMenuBar();
}

void UserToolbox_ProcessExit(UserToolbox* tb) {
    if (g_barOwner == tb) { BarRelease(); }
    if (tb->bar) { DisposePtr((Ptr)tb->bar); tb->bar = NULL; }
    tb->hasBar = 0;
    int any_menu = 0; for (int i = 0; i < UT_MAX_MENUS; i++) if (tb->menu[i]) any_menu = 1;
    for (int i = 0; i < UT_MAX_WINDOWS; i++)
        if (tb->win[i]) { DisposeWindow(tb->win[i]); tb->win[i] = NULL; }
    for (int i = 0; i < UT_MAX_MENUS; i++) if (tb->menu[i]) { DeleteMenu(tb->menuID[i]); DisposeMenu(tb->menu[i]); tb->menu[i] = NULL; }
    if (any_menu) DrawMenuBar();
    for (int i = 0; i < UT_MAX_TES; i++) if (tb->te[i]) { TEDispose((TEHandle)tb->te[i]); tb->te[i] = NULL; }
    for (int i = 0; i < UT_MAX_FILES; i++) if (tb->files[i]) { VFS_CloseFile((VFSFile*)tb->files[i]); tb->files[i] = NULL; }
    tb->head = tb->tail = 0; tb->port = NULL;
}

/* ---- TextEdit: tokens for the process's text records ---------------------------------------------------------------- */
static TEHandle TEOf(UserToolbox* tb, long token) {
    long i = token - UT_TE_BASE;
    return (i >= 0 && i < UT_MAX_TES) ? (TEHandle)tb->te[i] : NULL;
}
static void TeEnter(UserToolbox* tb, long token) {     /* drawing goes to the window the record was made for */
    long i = token - UT_TE_BASE;
    if (i >= 0 && i < UT_MAX_TES && tb->teWin[i]) SetPort((GrafPtr)tb->teWin[i]);
}

/* ---- menus: a process names its own menus by token, and is told only about its own ------------------------------------- */
static MenuHandle MenuOf(UserToolbox* tb, long token) {
    long i = token - UT_MENU_BASE;
    return (i >= 0 && i < UT_MAX_MENUS) ? tb->menu[i] : NULL;
}
static int OwnsMenuID(UserToolbox* tb, short id) {
    for (int i = 0; i < UT_MAX_MENUS; i++) if (tb->menu[i] && tb->menuID[i] == id) return 1;
    return 0;
}

/* ---- controls: tokens again; a control belongs to one of the process's windows ----------------------------------------- */
static ControlHandle CtlOf(UserToolbox* tb, long token) {
    long i = token - UT_CTL_BASE;
    return (i >= 0 && i < UT_MAX_CONTROLS) ? tb->ctl[i] : NULL;
}
static void CtlsOfWindowGone(UserToolbox* tb, WindowPtr w) {
    for (int i = 0; i < UT_MAX_CONTROLS; i++) if (tb->ctl[i] && tb->ctlWin[i] == w) tb->ctl[i] = NULL;
}

/* ---- the File Manager --------------------------------------------------------------------------------------------- */
enum { kFnfErr = -43, kParamErr = -50, kRfNumErr = -51, kTmfoErr = -42, kNsvErr = -35 };

static void PascalFromC(unsigned char* dst, const char* src) {
    size_t n = strlen(src); if (n > 31) n = 31;
    dst[0] = (unsigned char)n; memcpy(dst + 1, src, n);
}

/* PBGetCatInfoSync: ioFDirIndex > 0 = the nth item of directory ioDirID, 0 = the item named ioNamePtr in it, < 0 = the item whose ID is ioDirID.
 * The answer fills the block as Inside Macintosh describes: ioFlAttrib bit 4 = a directory, the Finder info, sizes, dates, the name. */
static long DoGetCatInfo(uint64_t pbAddr) {
    CInfoPBRec pb;
    if (!CopyIn(&pb, pbAddr, sizeof pb)) return kParamErr;
    VRefNum v = (VRefNum)pb.ioVRefNum; if (v == 0) v = VFS_GetBootVRef();
    DirID dir = (DirID)pb.u.hFileInfo.ioDirID; if (dir == 0) dir = 2;           /* 0 = the volume's root (CNID 2) */
    int idx = pb.u.hFileInfo.ioFDirIndex;
    CatEntry e; unsigned char nm[256];
    if (idx > 0) {
        static CatEntry list[64]; int n = 0;
        if (!VFS_Enumerate(v, dir, list, 64, &n)) return kFnfErr;
        { int k = 0; for (int j = 0; j < n; j++) if (!(list[j].flags & kFinderFlagHidden)) list[k++] = list[j]; n = k; }   /* hidden items (the folder's Icon file) are never listed */
        if (idx > n) return kFnfErr;
        e = list[idx - 1];
    } else if (idx == 0) {
        if (!pb.ioNamePtr || !CopyInPString(nm, (uint64_t)(uintptr_t)pb.ioNamePtr)) return kParamErr;
        char c[34]; memcpy(c, nm + 1, nm[0]); c[nm[0]] = 0;
        if (!VFS_Lookup(v, dir, c, &e)) return kFnfErr;
    } else {
        if (!VFS_GetByID(v, (FileID)pb.u.hFileInfo.ioDirID, &e)) return kFnfErr;
    }
    unsigned char out[32]; PascalFromC(out, e.name);
    if (pb.ioNamePtr && !CopyOut((uint64_t)(uintptr_t)pb.ioNamePtr, out, 1 + out[0])) return kParamErr;
    pb.ioResult = 0;
    pb.u.hFileInfo.ioFDirIndex = (SInt16)idx;
    if (e.kind == kNodeDir) {
        static CatEntry kids[64]; int n = 0; VFS_Enumerate(v, (DirID)e.id, kids, 64, &n);
        { int k = 0; for (int j = 0; j < n; j++) if (!(kids[j].flags & kFinderFlagHidden)) k++; n = k; }
        pb.u.dirInfo.ioFlAttrib = 0x10;
        pb.u.dirInfo.ioDrDirID = (SInt32)e.id; pb.u.dirInfo.ioDrParID = (SInt32)e.parent; pb.u.dirInfo.ioDrNmFls = (UInt16)n;
        pb.u.dirInfo.ioDrCrDat = e.createTime; pb.u.dirInfo.ioDrMdDat = e.modTime;
        pb.u.dirInfo.ioDrUsrWds.frFlags = e.flags; pb.u.dirInfo.ioDrUsrWds.frLocation.h = e.locH; pb.u.dirInfo.ioDrUsrWds.frLocation.v = e.locV;
        pb.u.dirInfo.ioDrUsrWds.frRect.top = e.rectT; pb.u.dirInfo.ioDrUsrWds.frRect.left = e.rectL;
        pb.u.dirInfo.ioDrUsrWds.frRect.bottom = e.rectB; pb.u.dirInfo.ioDrUsrWds.frRect.right = e.rectR;
        pb.u.dirInfo.ioDrUsrWds.frView = e.viewMode;
        pb.u.dirInfo.ioDrFndrInfo.frScroll.v = e.scrollV; pb.u.dirInfo.ioDrFndrInfo.frScroll.h = e.scrollH;
        pb.u.dirInfo.ioDrFndrInfo.frOpenChain = (SInt32)e.openChain;
    } else {
        pb.u.hFileInfo.ioFlAttrib = 0;
        pb.u.hFileInfo.ioDirID = (SInt32)e.id;
        pb.u.hFileInfo.ioFlFndrInfo.fdType = e.type; pb.u.hFileInfo.ioFlFndrInfo.fdCreator = e.creator; pb.u.hFileInfo.ioFlFndrInfo.fdFlags = e.flags;
        pb.u.hFileInfo.ioFlFndrInfo.fdLocation.h = e.locH; pb.u.hFileInfo.ioFlFndrInfo.fdLocation.v = e.locV;
        pb.u.hFileInfo.ioFlLgLen = (SInt32)e.size; pb.u.hFileInfo.ioFlPyLen = (SInt32)e.size;
        pb.u.hFileInfo.ioFlCrDat = e.createTime; pb.u.hFileInfo.ioFlMdDat = e.modTime;
    }
    return CopyOut(pbAddr, &pb, sizeof pb) ? 0 : kParamErr;
}

/* find an item by (vRefNum, dirID, Pascal name) */
static long FindItem(long vref, long dirID, uint64_t nameAddr, VRefNum* vout, DirID* dout, CatEntry* e, char* cname) {
    unsigned char nm[256];
    if (!CopyInPString(nm, nameAddr)) return kParamErr;
    char tmp[34]; if (nm[0] > 31) return kParamErr;
    memcpy(tmp, nm + 1, nm[0]); tmp[nm[0]] = 0;
    VRefNum v = (VRefNum)vref; if (v == 0) v = VFS_GetBootVRef();
    DirID d = dirID ? (DirID)dirID : 2;
    *vout = v; *dout = d; if (cname) strcpy(cname, tmp);
    if (e && !VFS_Lookup(v, d, tmp, e)) return kFnfErr;
    return 0;
}

/* PBSetCatInfoSync: the Finder's own fields - type, creator, flags, icon position, a folder's window rect and view */
static long DoSetCatInfo(uint64_t pbAddr) {
    CInfoPBRec pb; CatEntry e;
    if (!CopyIn(&pb, pbAddr, sizeof pb)) return kParamErr;
    VRefNum v = (VRefNum)pb.ioVRefNum; if (v == 0) v = VFS_GetBootVRef();
    if (pb.u.hFileInfo.ioFDirIndex < 0) { if (!VFS_GetByID(v, (FileID)pb.u.hFileInfo.ioDirID, &e)) return kFnfErr; }
    else {
        unsigned char nm[256]; char c[34];
        if (!pb.ioNamePtr || !CopyInPString(nm, (uint64_t)(uintptr_t)pb.ioNamePtr) || nm[0] > 31) return kParamErr;
        memcpy(c, nm + 1, nm[0]); c[nm[0]] = 0;
        DirID d = pb.u.hFileInfo.ioDirID ? (DirID)pb.u.hFileInfo.ioDirID : 2;
        if (!VFS_Lookup(v, d, c, &e)) return kFnfErr;
    }
    if (e.kind == kNodeDir) {
        const DInfo* di = &pb.u.dirInfo.ioDrUsrWds; const DXInfo* dx = &pb.u.dirInfo.ioDrFndrInfo;
        /* each catalog edit is a write to the disk, so only what the caller changed is written */
        if (di->frFlags != e.flags) VFS_SetCatEntryInfo(v, e.id, e.type, e.creator, di->frFlags);
        if (di->frLocation.h != e.locH || di->frLocation.v != e.locV) VFS_SetItemLocation(v, e.id, di->frLocation.h, di->frLocation.v);
        if (di->frRect.top != e.rectT || di->frRect.left != e.rectL || di->frRect.bottom != e.rectB || di->frRect.right != e.rectR || di->frView != e.viewMode)
            VFS_SetFolderWindow(v, e.id, di->frRect.top, di->frRect.left, di->frRect.bottom, di->frRect.right, di->frView);
        if (dx->frScroll.v != e.scrollV || dx->frScroll.h != e.scrollH) VFS_SetFolderScroll(v, e.id, dx->frScroll.v, dx->frScroll.h);
        if ((uint32_t)dx->frOpenChain != e.openChain) VFS_SetOpenChain(v, e.id, (DirID)dx->frOpenChain);
    } else {
        const FInfo* fi = &pb.u.hFileInfo.ioFlFndrInfo;
        VFS_SetCatEntryInfo(v, e.id, fi->fdType, fi->fdCreator, fi->fdFlags);
        VFS_SetItemLocation(v, e.id, fi->fdLocation.h, fi->fdLocation.v);
    }
    return 0;
}

/* HOpenDF / HOpenRF (vRefNum, dirID, name, permission, short* refNum) */
static long DoOpenFork(UserToolbox* tb, long vref, long dirID, uint64_t nameAddr, uint64_t refOut, bool rsrc) {
    unsigned char nm[256]; CatEntry e;
    if (!CopyInPString(nm, nameAddr)) return kParamErr;
    VRefNum v = (VRefNum)vref; if (v == 0) v = VFS_GetBootVRef();
    DirID dir = dirID ? (DirID)dirID : 2;
    /* A partial path, as HFS has it: "Posix Files:etc:issue" is looked up folder by folder from dirID (a colon cannot be in a name). */
    for (unsigned at = 0; ; ) {
        char c[34]; unsigned n = 0;
        while (at < nm[0] && nm[1 + at] != ':') { if (n >= 31) return kFnfErr; c[n++] = (char)nm[1 + at]; at++; }
        c[n] = 0;
        if (!VFS_Lookup(v, dir, c, &e)) return kFnfErr;
        if (at >= nm[0]) break;
        at++;                                                   /* the colon */
        if (e.kind != kNodeDir) return kFnfErr;
        dir = (DirID)e.id;
    }
    if (e.kind != kNodeFile) return kFnfErr;
    int slot = -1; for (int i = 0; i < UT_MAX_FILES; i++) if (!tb->files[i]) { slot = i; break; }
    if (slot < 0) return kTmfoErr;
    VFSFile* f = VFS_OpenFile(v, e.id, rsrc);
    if (!f) return kFnfErr;
    tb->files[slot] = f;
    short ref = (short)(slot + 1);
    return CopyOut(refOut, &ref, sizeof ref) ? 0 : kParamErr;
}

/* ---- what the Finder in ring 3 tells the kernel about its windows -------------------------------------------------------- */
#define UT_FOLDER_SLOTS 16

static struct { WindowPtr w; DirID dir; } g_winFolder[UT_FOLDER_SLOTS];
static struct { WindowPtr w; short cw, ch; } g_winStd[UT_FOLDER_SLOTS];

Boolean UserToolbox_FolderOfWindow(WindowPtr w, VRefNum* vref, DirID* dir) {
    for (int i = 0; i < UT_FOLDER_SLOTS; i++)
        if (g_winFolder[i].w == w && WM_IsLiveWindow(w)) { *vref = VFS_GetBootVRef(); *dir = g_winFolder[i].dir; return true; }
    return false;
}

/* The standard state of a ring-3 window: the content size its owner reported, plus the window's own chrome, from where it is. */
static Boolean RingStdState(WindowPtr w, const Rect* work, Rect* wanted) {
    (void)work;
    for (int i = 0; i < UT_FOLDER_SLOTS; i++) {
        if (g_winStd[i].w != w) continue;
        short cw, ch; WM_GetWindowChromeSize(w, &cw, &ch);
        wanted->right = (short)(wanted->left + g_winStd[i].cw + cw);
        wanted->bottom = (short)(wanted->top + g_winStd[i].ch + ch);
        return true;
    }
    return false;
}

/* ---- the calls --------------------------------------------------------------------------------------------------------- */
long UserToolbox_Call(UserToolbox* tb, int nr, long* f) {
    long a0 = f[1], a1 = f[2], a2 = f[3], a3 = f[4], a4 = f[5], a5 = f[6];
    (void)a5;
    switch (nr) {
        case UT_NEWWINDOW: {                              /* (storage, bounds, title, visible, procID, behind, goAway, refCon) */
            Rect r; unsigned char title[256];
            if (!CopyIn(&r, (uint64_t)a1, sizeof r)) return 0;
            if (a2 && !CopyInPString(title, (uint64_t)a2)) return 0;
            if (!a2) title[0] = 0;
            uint64_t sp = UserMode_CurrentUserRsp(f);          /* the 7th and 8th arguments are on the user's stack, above the return address */
            long goAway = 0, refCon = 0;
            if (!CopyIn(&goAway, sp + 8, 8) || !CopyIn(&refCon, sp + 16, 8)) return 0;
            if (!refCon) refCon = 0x55534552;                    /* refCon 0 is how the Window Manager recognises the desktop window, which it neither fills nor repaints */
            int slot = -1;
            for (int i = 0; i < UT_MAX_WINDOWS; i++) if (!tb->win[i]) { slot = i; break; }
            if (slot < 0) return 0;
            WindowPtr w = NewWindow(NULL, &r, title, (Boolean)(a3 & 0xFF), (short)a4, (WindowPtr)-1, (Boolean)(goAway & 0xFF), refCon);
            if (!w) return 0;
            tb->win[slot] = w;
            tb->port = w;
            if (a3 & 0xFF) { GrafPtr sv; GetPort(&sv); SetPort((GrafPtr)w); Rect pr = ((GrafPtr)w)->portRect; InvalRect(&pr); SetPort(sv); }   /* the whole content is stale: BeginUpdate clips to this */
            if (a3 & 0xFF) { EventRecord u; memset(&u, 0, sizeof u); u.what = 6; u.message = UT_TOKEN_BASE + slot; Post(tb, &u); }   /* a new visible window needs its first draw */
            return UT_TOKEN_BASE + slot;
        }
        case UT_DISPOSEWINDOW: {
            WindowPtr w = Resolve(tb, a0); if (!w) return -1;
            for (int i = 0; i < UT_MAX_WINDOWS; i++) if (tb->win[i] == w) tb->win[i] = NULL;
            CtlsOfWindowGone(tb, w);
            if (tb->port == w) tb->port = NULL;
            DisposeWindow(w);
            return 0;
        }
        case UT_SHOWWINDOW:   { WindowPtr w = Resolve(tb, a0); if (!w) return -1; ShowWindow(w); { EventRecord u; memset(&u, 0, sizeof u); u.what = 6; u.message = a0; Post(tb, &u); } return 0; }
        case UT_SELECTWINDOW: { WindowPtr w = Resolve(tb, a0); if (!w) return -1; SelectWindow(w); return 0; }
        case UT_SETPORT:      { WindowPtr w = Resolve(tb, a0); if (!w) return -1; tb->port = w; SetPort((GrafPtr)w); return 0; }
        case UT_ERASERECT: case UT_PAINTRECT: case UT_FRAMERECT: {
            Rect r;
            if (!tb->port || !CopyIn(&r, (uint64_t)a0, sizeof r)) return -1;
            SetPort((GrafPtr)tb->port);
            if (nr == UT_ERASERECT) EraseRect(&r); else if (nr == UT_PAINTRECT) PaintRect(&r); else FrameRect(&r);
            return 0;
        }
        case UT_MOVETO: if (!tb->port) return -1; SetPort((GrafPtr)tb->port); MoveTo((short)a0, (short)a1); return 0;
        case UT_LINETO: if (!tb->port) return -1; SetPort((GrafPtr)tb->port); LineTo((short)a0, (short)a1); return 0;
        case UT_DRAWSTRING: {
            unsigned char s[256];
            if (!tb->port || !CopyInPString(s, (uint64_t)a0)) return -1;
            SetPort((GrafPtr)tb->port); DrawString(s);
            return 0;
        }
        case UT_BEGINUPDATE: { WindowPtr w = Resolve(tb, a0); if (!w) return -1; BeginUpdate(w); tb->port = w; SetPort((GrafPtr)w); return 0; }
        case UT_ENDUPDATE:   { WindowPtr w = Resolve(tb, a0); if (!w) return -1; EndUpdate(w); return 0; }
        case UT_GETNEXTEVENT: case UT_WAITNEXTEVENT: {         /* (mask, EventRecord*, [sleep, mouseRgn]) */
            EventRecord e;
            Boolean got = Take(tb, (unsigned)a0, &e);
            if (!got && nr == UT_WAITNEXTEVENT) UserMode_YieldProcess();       /* nothing for it: let others run */
            if (!got) { memset(&e, 0, sizeof e); }
            if (!CopyOut((uint64_t)a1, &e, sizeof e)) return -1;
            return got;
        }
        case UT_FINDWINDOW: {                                  /* (point packed as v<<16|h, WindowPtr*) */
            Point pt; pt.v = (short)(a0 & 0xFFFF); pt.h = (short)((a0 >> 16) & 0xFFFF);      /* a Point is {v, h}: v is the low half */
            WindowPtr hit = NULL;
            short part = FindWindow(pt, &hit);
            long token = (hit && Resolve(tb, TokenOf(tb, hit)) == hit) ? TokenOf(tb, hit) : 0;      /* only a window of its own is named */
            if (a1 && !CopyOut((uint64_t)a1, &token, sizeof token)) return -1;
            return part;
        }
        case UT_DRAGWINDOW: {                                  /* (window, start point packed, bounds*) */
            WindowPtr w = Resolve(tb, a0); Rect b; Point st;
            if (!w || !CopyIn(&b, (uint64_t)a2, sizeof b)) return -1;
            st.v = (short)(a1 & 0xFFFF); st.h = (short)((a1 >> 16) & 0xFFFF);
            DragWindow(w, st, &b);
            return 0;
        }
        case UT_TRACKGOAWAY: {
            WindowPtr w = Resolve(tb, a0); Point st;
            if (!w) return 0;
            st.v = (short)(a1 & 0xFFFF); st.h = (short)((a1 >> 16) & 0xFFFF);
            return TrackGoAway(w, st);
        }
        case UT_FRONTWINDOW: { WindowPtr w = FrontWindow(); long t = w ? TokenOf(tb, w) : 0; return t; }       /* only its own windows are named */
        case UT_INVALRECT: case UT_VALIDRECT: {
            Rect r; if (!tb->port || !CopyIn(&r, (uint64_t)a0, sizeof r)) return -1;
            SetPort((GrafPtr)tb->port); if (nr == UT_INVALRECT) { InvalRect(&r); long t = TokenOf(tb, (WindowPtr)tb->port); if (t) PostUpdate(tb, t); } else ValidRect(&r);
            return 0;
        }
        case UT_GETKEYS: { KeyMap k; GetKeys(k); return CopyOut((uint64_t)a0, k, sizeof k) ? 0 : -1; }
        case UT_GLOBALTOLOCAL: case UT_LOCALTOGLOBAL: {
            Point p; if (!tb->port || !CopyIn(&p, (uint64_t)a0, sizeof p)) return -1;
            SetPort((GrafPtr)tb->port); if (nr == UT_GLOBALTOLOCAL) GlobalToLocal(&p); else LocalToGlobal(&p);
            return CopyOut((uint64_t)a0, &p, sizeof p) ? 0 : -1;
        }
        case UT_SETWTITLE:  { WindowPtr w = Resolve(tb, a0); unsigned char t[256]; if (!w || !CopyInPString(t, (uint64_t)a1)) return -1; SetWTitle(w, t); return 0; }
        case UT_MOVEWINDOW: { WindowPtr w = Resolve(tb, a0); if (!w) return -1; MoveWindow(w, (short)a1, (short)a2, (Boolean)(a3 & 0xFF)); return 0; }
        case UT_SIZEWINDOW: { WindowPtr w = Resolve(tb, a0); if (!w) return -1; SizeWindow(w, (short)a1, (short)a2, (Boolean)(a3 & 0xFF)); return 0; }
        case UT_GROWWINDOW: {                                  /* (window, start point, bounds*) -> new size, height << 16 | width, or 0 */
            WindowPtr w = Resolve(tb, a0); Rect b; Point st;
            if (!w || !CopyIn(&b, (uint64_t)a2, sizeof b)) return 0;
            st.v = (short)(a1 & 0xFFFF); st.h = (short)((a1 >> 16) & 0xFFFF);
            long kr = (long)GrowWindow(w, st, &b);                 /* the kernel packs width << 16 | height; the Toolbox (and ring 3) height << 16 | width */
            if (!kr) return 0;
            return (long)((((kr) & 0xFFFF) << 16) | ((kr >> 16) & 0xFFFF));
        }
        case UT_DRAWGROWICON: { WindowPtr w = Resolve(tb, a0); if (!w) return -1; DrawGrowIcon(w); return 0; }
        case UT_HIDEWINDOW:   { WindowPtr w = Resolve(tb, a0); if (!w) return -1; HideWindow(w); return 0; }
        case UT_EVENTAVAIL: {
            EventRecord e; Boolean got = Peek(tb, (unsigned)a0, &e);
            if (!got) memset(&e, 0, sizeof e);
            return CopyOut((uint64_t)a1, &e, sizeof e) ? got : -1;
        }
        case UT_FLUSHEVENTS: Flush(tb, (unsigned)a0 & ~(unsigned)a1); return 0;      /* (whichMask, stopMask): the stop mask is not honoured beyond what is queued */
        case UT_TEXTFONT:  if (!tb->port) return -1; SetPort((GrafPtr)tb->port); TextFont((short)a0); return 0;
        case UT_TEXTSIZE:  if (!tb->port) return -1; SetPort((GrafPtr)tb->port); TextSize((short)a0); return 0;
        case UT_TEXTFACE:  if (!tb->port) return -1; SetPort((GrafPtr)tb->port); TextFace((short)a0); return 0;
        case UT_PENSIZE:   if (!tb->port) return -1; SetPort((GrafPtr)tb->port); PenSize((short)a0, (short)a1); return 0;
        case UT_PENNORMAL: if (!tb->port) return -1; SetPort((GrafPtr)tb->port); PenNormal(); return 0;
        case UT_GETPORTRECT: {    /* (window, Rect*): the content area in the window's own coordinates. NewWindow's rectangle includes the frame, so this is what an application lays out in. */
            WindowPtr w = Resolve(tb, a0); if (!w) return -1;
            Rect r = ((GrafPtr)w)->portRect;
            return CopyOut((uint64_t)a1, &r, sizeof r) ? 0 : -1;
        }
        case UT_GETVOLNAME: {     /* (vRefNum, StringPtr name): the volume's current name, as a Pascal string */
            VolumeControlBlock vcb; VRefNum v = (VRefNum)a0; if (v == 0) v = VFS_GetBootVRef();
            if (!VFS_GetVolumeInfo(v, &vcb)) return kFnfErr;
            unsigned char out[32]; PascalFromC(out, vcb.name);
            return CopyOut((uint64_t)a1, out, 1 + out[0]) ? 0 : kParamErr;
        }
        case UT_PLOTFILEICON: {   /* (vRefNum, dirID, name, centerX, topY, selected): an item's icon and its label, in the current port */
            unsigned char nm[256]; CatEntry e; char c[34];
            if (!tb->port || !a2 || !CopyInPString(nm, (uint64_t)a2)) return kParamErr;
            VRefNum v = (VRefNum)a0; if (v == 0) v = VFS_GetBootVRef();
            DirID dir = (DirID)a1; if (dir == 0) dir = 2;
            memcpy(c, nm + 1, nm[0] > 32 ? 32 : nm[0]); c[nm[0] > 32 ? 32 : nm[0]] = 0;
            if (!VFS_Lookup(v, dir, c, &e)) return kFnfErr;
            Icon_Init();
            bool folder = e.kind == kNodeDir;
            FileKind fk; memset(&fk, 0, sizeof fk);
            fk.type = e.type; fk.creator = e.creator; fk.isFolder = folder;   /* a folder's special icon comes from its Folder Manager type, in the resolver */
            fk.vref = (int16_t)v; fk.fileID = (uint32_t)e.id;
            IconHandle ih; memset(&ih, 0, sizeof ih);
            if (!Icon_ResolveForNode(&fk, &ih) || !ih.fam) ih.fam = folder ? IconSys_DefaultFolder() : IconSys_DefaultDoc();
            ih.selected = (a5 & 1) != 0;
            if (a5 & 0x10000) IconLabel_SetBackground(0xFFE1D8F8u);   /* on the desktop the labels sit on pastel purple */
            ih.italicLabel = (a5 & 2) != 0;                         /* an alias's name is in italics */
            ih.label = (uint8_t)((a5 >> 8) & 7);                    /* the label tints the icon */
            SetPort((GrafPtr)tb->port);
            Icon_SetOpenLook((a5 & 4) != 0);                        /* an open folder is a silhouette of grey checks */
            if ((a5 & 0x20000) || ((a5 & 0x10000) && Desktop_GetViewMode() == 7)) {   /* as Buttons: the icon on a button face, pressed while selected, the label clear of it */
                Desktop_DrawIconButton((int)a3, (int)a4, ih.selected);
                IconLabel_SetItalic(ih.italicLabel);
                Icon_DrawWithLabelOffset(&ih, c, (int)a3, (int)a4, 44, false);
                IconLabel_SetItalic(false);
            } else Icon_DrawWithLabel(&ih, c, (int)a3, (int)a4, ih.selected);
            Icon_SetOpenLook(false);
            IconLabel_SetBackground(0xFFFFFFFFu);
            return 0;
        }
        case UT_FOLDERHEADER: {   /* (vRefNum, itemCount, selectedCount, selectedBytes): the info header across the top of the window, as the kernel's own folder windows have it */

            if (!tb->port) return -1;
            VRefNum v = (VRefNum)a0; if (v == 0) v = VFS_GetBootVRef();
            SetPort((GrafPtr)tb->port);
            FolderWindow_DrawInfoText(&((GrafPtr)tb->port)->portRect, v, (short)a1, (short)a2, (uint64_t)a3);
            return 0;
        }
        case UT_TRACKBOX: {    /* (window, start point packed, part): follow the box until the button comes up; true if released inside it */

            WindowPtr w = Resolve(tb, a0); Point st;
            if (!w) return 0;
            st.v = (short)(a1 & 0xFFFF); st.h = (short)((a1 >> 16) & 0xFFFF);
            return TrackBox(w, st, (short)a2) ? 1 : 0;
        }
        case UT_ZOOMWINDOW: {  /* (window, part, front): between the user's size and the standard size */

            WindowPtr w = Resolve(tb, a0); if (!w) return -1;
            ZoomWindow(w, (short)a1, (Boolean)(a2 & 0xFF)); return 0;
        }
        case UT_SHADEWINDOW: { /* (window): collapse to the title bar, or open again */

            WindowPtr w = Resolve(tb, a0); if (!w) return -1;
            WindowShade_Toggle(w); return 0;
        }
        case UT_GETINFO: {  VRefNum v = (VRefNum)a0; if (v == 0) v = VFS_GetBootVRef(); GetInfo_Show(v, (FileID)a1); return 0; }   /* (vRefNum, fileID): the Get Info window for an item */
        case UT_TABLOOK: {                                /* (window, on): a pop-up window's title bar is a flat dark tab with no boxes */
            WindowPtr w = Resolve(tb, a0); if (!w) return -1;
            if (a1) { w->refCon = 0x54414254; w->goAwayFlag = 0; w->spareFlag = 0; }
            else    { w->refCon = 0x55534552; w->goAwayFlag = 1; w->spareFlag = 1; }
            return 0;
        }
        case UT_WINPOS: {                                  /* (window): the frame's global left << 16 | top */
            WindowPtr w = Resolve(tb, a0); if (!w || !w->strucRgn || !*w->strucRgn) return -1;
            Rect r = (*w->strucRgn)->rgnBBox; return (long)((((uint32_t)(uint16_t)r.left) << 16) | (uint16_t)r.top);
        }
        case UT_CONTEXTMENU: {                             /* (items, h, v): a contextual menu - AppendMenu text, items separated by ';' - at the global point; the item chosen, from 1, or 0 */
            unsigned char it[256]; if (!CopyInPString(it, (uint64_t)a0)) return 0;


            static const short kCtxID = 0x7C01;
            MenuHandle m = NewMenu(kCtxID, (ConstStr255Param)"\1c");
            if (!m) return 0;
            AppendMenu(m, it); InsertMenu(m, -1);
            Point p; p.h = (short)a1; p.v = (short)a2;
            UInt32 kind = 0; short mid = 0; unsigned short item = 0;
            ContextualMenuSelect(m, p, 0, 0, 0, 0, &kind, &mid, &item);
            DeleteMenu(kCtxID); DisposeMenu(m);
            return kind == 1 ? (long)item : 0;
        }
        case UT_FILEOP: {                                  /* (vRefNum, dirID, name, op): 1 duplicate, 2 make alias, 3 move to the Trash, 18/19 get/set a volume's first open folder, 20 Option held at start, 17 a document dropped on an application */
            VRefNum v; DirID d; CatEntry e;
            {   /* ops that name no item: 8 the Trash's folder, 11 a mark in the Trash's history, 12 put back everything trashed since the mark in a1 */

                if (a3 == 8) { DirID td = 0; return Trash_GetDir((VRefNum)a0, &td) ? (long)td : -35; }
                if (a3 == 15) {  return Desktop_EjectVolume((VRefNum)a0); }   /* eject (put away) a disk */
                if (a3 == 14) {  return (long)Desktop_FolderDir((VRefNum)(a0 ? a0 : VFS_GetBootVRef())); }   /* the Desktop Folder */
                if (a3 == 18) return (long)VFS_GetOpenHead((VRefNum)a0);                 /* the volume's first open folder (frOpenChain's anchor) */
                if (a3 == 19) return VFS_SetOpenHead((VRefNum)a0, (DirID)a1) ? 0 : -1;
                if ((a3 & 0xFF) == 21) return Finder_NewFromTemplate((VRefNum)a0, (DirID)a1, (int)(a3 >> 8), NULL);   /* a copy of a Templates file (by number) in the folder */
                if (a3 == 20) return BootKeys_OptionAtFinderStart() ? 1 : 0;              /* Option was held as the Finder started: do not reopen windows */
                if (a3 == 11) return (long)Trash_Sequence();
                if (a3 == 12) return Trash_PutBackSince((VRefNum)a0, (uint32_t)a1);
            }
            if ((a3 & 0xFF) == 16) {                       /* (disk, destination dir, disk's name, 16 | destination volume << 8): the disk's contents, in a new folder named for it */

                unsigned char nm[256]; char c[40];
                if (!a2 || !CopyInPString(nm, (uint64_t)a2)) return kParamErr;
                memcpy(c, nm + 1, nm[0] > 31 ? 31 : nm[0]); c[nm[0] > 31 ? 31 : nm[0]] = 0;
                return Desktop_CopyDiskInto((VRefNum)a0, c, (VRefNum)(a3 >> 8), (DirID)a1);
            }
            long err = FindItem(a0, a1, (uint64_t)a2, &v, &d, &e, NULL); if (err) return err;
            if ((a3 & 0xFF) == 17) {                       /* (vRefNum, dirID, name, 17 | application's file ID << 8): the document is dropped on that application, which opens it */
                if (g_dropReq.have) return -1;
                strncpy(g_dropReq.docName, e.name, sizeof g_dropReq.docName - 1); g_dropReq.docName[sizeof g_dropReq.docName - 1] = 0;
                g_dropReq.vref = v; g_dropReq.appID = (long)(a3 >> 8); g_dropReq.docDir = (long)d; g_dropReq.have = 1;
                return 0;
            }
            {   /* 5, 6: an alias's target (its folder, its ID); 7: put one item in the Trash back where it came from */

                if (a3 == 5 || a3 == 6) { CatEntry t; if (!Finder_ResolveAlias(v, e.id, &t)) return -43; return a3 == 5 ? (long)t.parent : (long)t.id; }
                if (a3 == 7) {  if (!Trash_PutBack(v, e.id)) return -43; Desktop_RefreshTrashIcon(); return 0; }
            }




            unsigned char nm[256]; if (!CopyInPString(nm, (uint64_t)a2)) return kParamErr;
            char base[300], out[300]; int n = nm[0] > 27 ? 27 : nm[0]; memcpy(base, nm + 1, n); base[n] = 0;
            if (a3 == 1) {
                strcat(base, " copy");
                if (!VFS_GenerateUniqueName(v, d, base, out)) return -48;
                FileID nid = 0; return VFS_Copy(v, d, e.id, d, out, &nid) ? 0 : -36;
            }
            if (a3 == 2) {
                strcat(base, " alias");
                if (!VFS_GenerateUniqueName(v, d, base, out)) return -48;
                return Finder_CreateAliasFile(v, d, out, &e, NULL) ? 0 : -36;
            }
            if ((a3 & 0xFF) == 4) {                                       /* copy into the folder a3 >> 8, under a free name */
                DirID to = (DirID)(a3 >> 8); strcat(base, " ");
                char nn[300]; memcpy(nn, base, strlen(base) + 1); nn[strlen(nn) - 1] = 0;
                CatEntry clash; if (VFS_Lookup(v, to, nn, &clash)) { strcat(nn, " copy"); if (!VFS_GenerateUniqueName(v, to, nn, out)) return -48; memcpy(nn, out, strlen(out) + 1); }
                FileID nid = 0; return VFS_Copy(v, d, e.id, to, nn, &nid) ? 0 : -36;
            }
            if ((a3 & 0xFF) == 13) {                                      /* onto the desktop, at the global point (h, v): into the Desktop Folder */

                Point wp; wp.h = (short)((a3 >> 8) & 0xFFFF); wp.v = (short)((a3 >> 24) & 0xFFFF);
                return Desktop_AcceptDroppedItem(v, d, e.id, e.name, wp, e.kind == kNodeDir, e.type, e.creator);
            }
            if (a3 == 3) {  if (!Trash_MoveNode(v, d, e.id)) return -45; Desktop_RefreshTrashIcon(); return 0; }
            return kParamErr;
        }
        case UT_DRAG: case UT_SCRAP: {                    /* (op, DragCall*): the Drag Manager and the Scrap Manager, through one parameter block */
            struct { long ref, item, type, size, index; uint64_t data; long flags; } c;
            if (!CopyIn(&c, (uint64_t)a1, sizeof c)) return -1;
            unsigned char buf[kDragMaxFlavorData]; long r = 0;
            if (nr == UT_SCRAP) {
                static unsigned char sbuf[128 * 1024];           /* a Clipboard item may be a picture: more than a drag flavor's few bytes */

                if (a0 == 1) { ZeroScrap(); return 0; }
                if (a0 == 2) { if (c.size < 0 || c.size > (long)sizeof sbuf || !CopyIn(sbuf, c.data, (size_t)c.size)) return -1; PutScrap(c.size, (OSType)c.type, sbuf); return 0; }
                if (a0 == 3) {                                   /* type -> data (up to size bytes); the length, or -1 */
                    Handle h = NewHandle(0); if (!h) return -1; long off = 0; long n = GetScrap(h, (OSType)c.type, &off);
                    if (n <= 0) { DisposeHandle(h); return -1; }
                    if (n > c.size) n = c.size;
                    if (n > (long)sizeof sbuf) n = sizeof sbuf;
                    memcpy(sbuf, *h, (size_t)n); DisposeHandle(h);
                    return CopyOut(c.data, sbuf, (size_t)n) ? n : -1;
                }
                return -1;
            }
            DragReference d = (DragReference)c.ref; UInt16 n16 = 0; SInt32 s32 = 0; UInt32 n32 = 0; ItemReference it = 0; FlavorType ft = 0;
            switch (a0) {
                case 1: r = NewDrag(&d); c.ref = (long)d; break;
                case 2: r = DisposeDrag(d); break;
                case 3: if (c.size < 0 || c.size > (long)sizeof buf || (c.size && !CopyIn(buf, c.data, (size_t)c.size))) return -1;
                        r = AddDragItemFlavor(d, (ItemReference)c.item, (FlavorType)c.type, buf, (SInt32)c.size, (UInt32)c.flags); break;
                case 4: r = CountDragItems(d, &n16); c.size = n16; break;
                case 5: r = GetDragItemReferenceNumber(d, (UInt16)c.index, &it); c.item = (long)it; break;
                case 6: r = CountDragItemFlavors(d, (ItemReference)c.item, &n16); c.size = n16; break;
                case 7: r = GetFlavorType(d, (ItemReference)c.item, (UInt16)c.index, &ft); c.type = (long)ft; break;
                case 8: s32 = (SInt32)c.size; if (s32 > (SInt32)sizeof buf) s32 = sizeof buf;
                        r = GetFlavorData(d, (ItemReference)c.item, (FlavorType)c.type, buf, &s32, 0);
                        if (!r) { if (s32 && !CopyOut(c.data, buf, (size_t)s32)) return -1; c.size = s32; } break;
                case 9: r = GetFlavorDataSize(d, (ItemReference)c.item, (FlavorType)c.type, &s32); c.size = s32; break;
                case 10: r = GetFlavorFlags(d, (ItemReference)c.item, (FlavorType)c.type, &n32); c.flags = (long)n32; break;
                default: return -1;
            }
            if (!CopyOut((uint64_t)a1, &c, sizeof c)) return -1;
            return r;
        }
        case UT_FSWRITE: {                                 /* (refNum, long* count, const void* buffer): count in, bytes written out - at the file mark, either fork */
            long ref = a0 - 1; long want = 0;
            if (ref < 0 || ref >= UT_MAX_FILES || !tb->files[ref]) return kRfNumErr;
            if (!CopyIn(&want, (uint64_t)a1, 8) || want < 0 || !UserMode_RangeOK((uint64_t)a2, (uint64_t)want)) return kParamErr;
            static unsigned char wbuf[4096]; long total = 0;
            while (total < want) {
                uint32_t n = (uint32_t)((want - total) > (long)sizeof wbuf ? (long)sizeof wbuf : (want - total)), put = 0;
                if (!CopyIn(wbuf, (uint64_t)a2 + total, n)) return kParamErr;
                if (!VFS_WriteFile((VFSFile*)tb->files[ref], wbuf, n, &put) || put == 0) break;
                total += put;
            }
            CopyOut((uint64_t)a1, &total, 8);
            return total < want ? -34 /* dskFulErr */ : 0;
        }
        case UT_DESKHIT: {                                                                      /* (h, v) global: 1 over the desktop's Trash icon, 2 over the volume's, else 0 */

            Point pt; pt.h = (short)a0; pt.v = (short)a1;
            return Desktop_IsOverTrash(pt) ? 1 : 0;
        }
        case UT_DESKOWN: {                                                                      /* the Finder takes the desktop's icons: the kernel paints only the backdrop */

            tb->isFinder = 1; tb->deskOwner = 1; Desktop_FinderTakes(); return 0;
        }
        case UT_DESKBEGIN: {                                                                    /* (Rect* out, max, only): the pieces of repainted backdrop no window covers (or, with only, of the rectangle in out[0]); the screen port is current */

            Rect out[32]; Rect one; int max = (int)a1; if (max > 32) max = 32; if (max < 1) max = 1;
            if (a2 && !CopyIn(&one, (uint64_t)a0, sizeof one)) return 0;
            int n = Desktop_RingBegin(out, max, a2 ? &one : NULL, a2 == 2);
            {  tb->port = (WindowPtr)QD_GetScreenPort(); }          /* the drawing calls draw on the screen, in global coordinates */
            return (n && !CopyOut((uint64_t)a0, out, sizeof(Rect) * (size_t)n)) ? 0 : n;
        }
        case UT_DESKCLIP: { Rect r; if (!CopyIn(&r, (uint64_t)a0, sizeof r)) return -1; Desktop_RingClip(&r); return 0; }   /* clip the screen port to one of the pieces */
        case UT_DESKINVAL: { Rect r; if (!CopyIn(&r, (uint64_t)a0, sizeof r)) return -1; Desktop_RingInval(&r); return 0; }   /* repaint the backdrop there; the Finder is asked to draw its icons on it */
        case UT_DESKGHOST: { Rect r; if (!CopyIn(&r, (uint64_t)a0, sizeof r)) return -1; Desktop_GhostToggle(&r); return 0; }   /* draw or erase the drag outline (XOR) */
        case UT_DESKEND: { Desktop_RingEnd(); tb->port = NULL; return 0; }
        case UT_PLOTDESK: {                                                                     /* (kind 0 disk / 1 Trash, centerX, topY, flags, name): a special desktop icon with its label */


            unsigned char nm[256]; char c[64];
            if (!a4 || !CopyInPString(nm, (uint64_t)a4)) return kParamErr;
            memcpy(c, nm + 1, nm[0] > 62 ? 62 : nm[0]); c[nm[0] > 62 ? 62 : nm[0]] = 0;
            SetPort(QD_GetScreenPort());
            Desktop_PlotSpecial((int)a0, (int)a1, (int)a2, (int)a3, c);
            return 0;
        }
        case UT_DESKVOL: {                                                                      /* (index, long out[3]): the index'th mounted volume's vRefNum and where its icon sits; -1 past the last */

            VRefNum v;
            if (a0 == -4) { Point gp; GetMouse(&gp); return CopyOut((uint64_t)a1, &gp, sizeof gp) ? 0 : kParamErr; }   /* -4: the pointer, in global coordinates */
            if (a0 == -3) { long o[3]; if (!CopyIn(o, (uint64_t)a1, sizeof o)) return kParamErr; return VFS_SetItemLocation((VRefNum)o[0], 2, (int16_t)o[1], (int16_t)o[2]) ? 0 : -1; }   /* -3: this volume's icon now sits at (h, v) */
            if (!VFS_VolumeAt((int)a0, &v)) return -1;
            int16_t lh = 0, lv = 0; long o[3];
            if (!(VFS_GetItemLocation(v, 2, &lh, &lv) && (lh || lv))) { lh = 0; lv = 0; }
            o[0] = v; o[1] = lh; o[2] = lv;
            return CopyOut((uint64_t)a1, o, sizeof o) ? 0 : kParamErr;
        }
        case UT_DESKSEL: { Desktop_FinderSelects((int)a0, (VRefNum)a1, a2); return 0; }   /* (kind, vRefNum, id): what is selected, for the kernel's menus */
        /* ---- TextEdit: a text record is a token; the kernel's TextEdit does the work, in the window it was made for ---- */
        case UT_TENEW: {                                   /* (destRect*, viewRect*) -> token, or 0 */
            Rect d, v; int slot = -1;
            if (!tb->port || !CopyIn(&d, (uint64_t)a0, sizeof d) || !CopyIn(&v, (uint64_t)a1, sizeof v)) return 0;
            for (int i = 0; i < UT_MAX_TES; i++) if (!tb->te[i]) { slot = i; break; }
            if (slot < 0) return 0;
            SetPort((GrafPtr)tb->port);
            TEHandle h = TENew(&d, &v);
            if (!h) return 0;
            tb->te[slot] = h; tb->teWin[slot] = tb->port;
            return UT_TE_BASE + slot;
        }
        case UT_TEDISPOSE: { TEHandle h = TEOf(tb, a0); if (!h) return -1; int i = (int)(a0 - UT_TE_BASE); TEDispose(h); tb->te[i] = NULL; tb->teWin[i] = NULL; return 0; }
        case UT_TESETTEXT: {                               /* (text*, length, te) */
            TEHandle h = TEOf(tb, a2); static unsigned char buf[32768];
            if (!h || a1 < 0 || a1 > (long)sizeof buf || (a1 && !CopyIn(buf, (uint64_t)a0, (size_t)a1))) return -1;
            TeEnter(tb, a2); TESetText(buf, (SInt32)a1, h); return 0;
        }
        case UT_TEGETTEXT: {                               /* (te, buf*, max) -> the length copied */
            TEHandle h = TEOf(tb, a0); if (!h) return -1;
            Handle t = TEGetText(h); long n = (*h)->teLength; if (n > a2) n = a2; if (n < 0 || !t) n = 0;
            return n == 0 || CopyOut((uint64_t)a1, *t, (size_t)n) ? n : -1;
        }
        case UT_TEKEY:      { TEHandle h = TEOf(tb, a1); if (!h) return -1; TeEnter(tb, a1); TEKey((CharParameter)a0, h); return 0; }
        case UT_TECLICK:    { TEHandle h = TEOf(tb, a2); if (!h) return -1; Point pt; pt.v = (short)(a0 & 0xFFFF); pt.h = (short)((a0 >> 16) & 0xFFFF); TeEnter(tb, a2); TEClick(pt, (Boolean)(a1 & 0xFF), h); return 0; }
        case UT_TEUPDATE:   { TEHandle h = TEOf(tb, a1); Rect r; if (!h || !CopyIn(&r, (uint64_t)a0, sizeof r)) return -1; TeEnter(tb, a1); TEUpdate(&r, h); return 0; }
        case UT_TEACTIVATE: { TEHandle h = TEOf(tb, a0); if (!h) return -1; TeEnter(tb, a0); TEActivate(h); return 0; }
        case UT_TEDEACTIVATE:{ TEHandle h = TEOf(tb, a0); if (!h) return -1; TeEnter(tb, a0); TEDeactivate(h); return 0; }
        case UT_TEIDLE:     { TEHandle h = TEOf(tb, a0); if (!h) return -1; TeEnter(tb, a0); TEIdle(h); return 0; }
        case UT_TESETSELECT:{ TEHandle h = TEOf(tb, a2); if (!h) return -1; TeEnter(tb, a2); TESetSelect((SInt32)a0, (SInt32)a1, h); return 0; }
        case UT_TEGETSELECT:{ TEHandle h = TEOf(tb, a0); long o[2]; if (!h) return -1; o[0] = (*h)->selStart; o[1] = (*h)->selEnd; return CopyOut((uint64_t)a1, o, sizeof o) ? 0 : -1; }
        case UT_TECUT:      { TEHandle h = TEOf(tb, a0); if (!h) return -1; TeEnter(tb, a0); TECut(h); TEToScrap(); return 0; }
        case UT_TECOPY:     { TEHandle h = TEOf(tb, a0); if (!h) return -1; TECopy(h); TEToScrap(); return 0; }
        case UT_TEPASTE:    { TEHandle h = TEOf(tb, a0); if (!h) return -1; TEFromScrap(); TeEnter(tb, a0); TEPaste(h); return 0; }
        case UT_TEDELETE:   { TEHandle h = TEOf(tb, a0); if (!h) return -1; TeEnter(tb, a0); TEDelete(h); return 0; }
        case UT_TEINSERT:   {                              /* (text*, length, te) */
            TEHandle h = TEOf(tb, a2); static unsigned char ibuf[4096];
            if (!h || a1 < 0 || a1 > (long)sizeof ibuf || (a1 && !CopyIn(ibuf, (uint64_t)a0, (size_t)a1))) return -1;
            TeEnter(tb, a2); TEInsert(ibuf, (SInt32)a1, h); return 0;
        }
        case UT_TECALTEXT:  { TEHandle h = TEOf(tb, a0); if (!h) return -1; TeEnter(tb, a0); TECalText(h); return 0; }
        case UT_TESCROLL:   { TEHandle h = TEOf(tb, a2); if (!h) return -1; TeEnter(tb, a2); TEScroll((SInt16)a0, (SInt16)a1, h); return 0; }
        case UT_TESELVIEW:  { TEHandle h = TEOf(tb, a0); if (!h) return -1; TeEnter(tb, a0); TESelView(h); return 0; }
        case UT_TEGETOFFSET:{ TEHandle h = TEOf(tb, a1); if (!h) return -1; Point pt; pt.v = (short)(a0 & 0xFFFF); pt.h = (short)((a0 >> 16) & 0xFFFF); TeEnter(tb, a1); return TEGetOffset(pt, h); }
        case UT_TEGETPOINT: { TEHandle h = TEOf(tb, a1); if (!h) return -1; TeEnter(tb, a1); Point p = TEGetPoint((SInt16)a0, h); return (long)(((uint32_t)(uint16_t)p.h << 16) | (uint16_t)p.v); }
        case UT_TESETRECTS: {                              /* (te, destRect*, viewRect*) */
            TEHandle h = TEOf(tb, a0); Rect d, v;
            if (!h || !CopyIn(&d, (uint64_t)a1, sizeof d) || !CopyIn(&v, (uint64_t)a2, sizeof v)) return -1;
            (*h)->destRect = d; (*h)->viewRect = v; TeEnter(tb, a0); TECalText(h); return 0;
        }
        case UT_TEINFO: {                                  /* (te, long out[8]): length, lines, line height, selStart, selEnd, dest top, dest left, active */
            TEHandle h = TEOf(tb, a0); long o[8]; if (!h) return -1;
            o[0] = (*h)->teLength; o[1] = (*h)->nLines; o[2] = (*h)->lineHeight; o[3] = (*h)->selStart; o[4] = (*h)->selEnd;
            o[5] = (*h)->destRect.top; o[6] = (*h)->destRect.left; o[7] = (*h)->active;
            return CopyOut((uint64_t)a1, o, sizeof o) ? 0 : -1;
        }
        /* ---- Standard File: the kernel's dialogs, run while this process waits; the reply is the classic StandardFileReply ---- */
        case UT_STDGETFILE: {                              /* (typeList*, numTypes, reply*): a file to open; types are OSTypes, up to 4 */

            OSType types[4] = { 0, 0, 0, 0 }; StandardFileReply r; memset(&r, 0, sizeof r);
            long n = a1 < 0 ? 0 : (a1 > 4 ? 4 : a1);
            if (n && (!a0 || !CopyIn(types, (uint64_t)a0, (size_t)n * sizeof(OSType)))) return -1;
            StandardGetFile(NULL, (short)(n ? n : -1), types, &r);
            return CopyOut((uint64_t)a2, &r, sizeof r) ? 0 : -1;
        }
        case UT_STDPUTFILE: {                              /* (prompt, defaultName, reply*): a name to save under */

            unsigned char pr[256], dn[256]; StandardFileReply r; memset(&r, 0, sizeof r);
            if (!a0 || !CopyInPString(pr, (uint64_t)a0)) pr[0] = 0;
            if (!a1 || !CopyInPString(dn, (uint64_t)a1)) dn[0] = 0;
            StandardPutFile(pr, dn, &r);
            return CopyOut((uint64_t)a2, &r, sizeof r) ? 0 : -1;
        }
        case UT_TESETSTYLE: {                              /* (te, font, size, face): the record's one style, then the text is laid out again */
            TEHandle h = TEOf(tb, a0); if (!h) return -1;
            (*h)->txFont = (SInt16)a1; (*h)->txSize = (SInt16)a2; (*h)->txFace = (UInt8)a3; TeEnter(tb, a0); TECalText(h); return 0;
        }
        case UT_CONFIRM3: {                                /* (message, default 0/1/2): "Save / Cancel / Don't Save" alert -> 1 Save, 2 Cancel, 3 Don't Save */

            unsigned char m[256]; if (!a0 || !CopyInPString(m, (uint64_t)a0)) m[0] = 0;
            return LZ_ConfirmSaveAlert(m);
        }
        case UT_CONFIRM: {                                 /* (message, OK label, Cancel label: Pascal strings): the Finder's two-button alert; 1 for OK, 0 for Cancel */

            unsigned char m[256], o[256], c[256];
            if (!a0 || !CopyInPString(m, (uint64_t)a0)) m[0] = 0;
            if (!a1 || !CopyInPString(o, (uint64_t)a1)) o[0] = 0;
            if (!a2 || !CopyInPString(c, (uint64_t)a2)) c[0] = 0;
            char ms[256], os[256], cs[256];
            memcpy(ms, m + 1, m[0]); ms[m[0]] = 0; memcpy(os, o + 1, o[0]); os[o[0]] = 0; memcpy(cs, c + 1, c[0]); cs[c[0]] = 0;
            return Finder_Confirm(ms, os, c[0] ? cs : (const char*)0) ? 1 : 0;      /* no Cancel label: an alert with just OK */
        }
        case UT_APPFILE: {                                 /* (out long[2]: vRefNum, dirID, name*): the application file this process was started from, to find its own resources; 1 if known */
            CatEntry ae; long o[2];
            if (!tb->appFileID || !VFS_GetByID((VRefNum)tb->appVRef, (FileID)tb->appFileID, &ae)) return 0;
            o[0] = tb->appVRef; o[1] = (long)ae.parent;
            unsigned char pn[64]; size_t n = strlen(ae.name); if (n > 31) n = 31; pn[0] = (unsigned char)n; memcpy(pn + 1, ae.name, n);
            if (!CopyOut((uint64_t)a0, o, sizeof o) || !CopyOut((uint64_t)a1, pn, n + 1)) return -1;
            return 1;
        }
        case UT_GETOPENDOC: {                              /* (out long[2]: vRefNum, dirID, name*): the document the Finder asked this process to open; 1 if there was one (taken once) */
            long o[2]; if (!tb->openName[0]) return 0;
            o[0] = tb->openVRef; o[1] = tb->openDir;
            unsigned char pn[64]; size_t n = strlen(tb->openName); if (n > 31) n = 31; pn[0] = (unsigned char)n; memcpy(pn + 1, tb->openName, n);
            if (!CopyOut((uint64_t)a0, o, sizeof o) || !CopyOut((uint64_t)a1, pn, n + 1)) return -1;
            tb->openName[0] = 0; return 1;
        }
        case UT_COPYBITS1: {                               /* (&args): a 1-bit bitmap of the process's, or part of it, copied into the current window (srcCopy) */
            struct { const void* bits; long rowBytes; Rect bounds, src, dst; } ca;
            static unsigned char bbuf[96 * 1024];
            if (!tb->port || !CopyIn(&ca, (uint64_t)a0, sizeof ca)) return -1;
            long h = ca.bounds.bottom - ca.bounds.top;
            if (ca.rowBytes <= 0 || ca.rowBytes > 256 || h <= 0 || ca.rowBytes * h > (long)sizeof bbuf || !CopyIn(bbuf, (uint64_t)ca.bits, (size_t)(ca.rowBytes * h))) return -1;
            SetPort((GrafPtr)tb->port); PenNormal();           /* the window's own port: erase the target, then black runs row by row (CopyBits does not take this bitmap) */
            EraseRect(&ca.dst);
            for (int y = ca.src.top; y < ca.src.bottom; y++) {
                if (y < ca.bounds.top || y >= ca.bounds.bottom) continue;
                const unsigned char* row = bbuf + (long)(y - ca.bounds.top) * ca.rowBytes;
                int x = ca.src.left;
                while (x < ca.src.right) {
                    int rel = x - ca.bounds.left;
                    if (rel < 0 || rel >= ca.rowBytes * 8 || !((row[rel >> 3] >> (7 - (rel & 7))) & 1)) { x++; continue; }
                    int x1 = x + 1;
                    while (x1 < ca.src.right && (x1 - ca.bounds.left) < ca.rowBytes * 8 && ((row[(x1 - ca.bounds.left) >> 3] >> (7 - ((x1 - ca.bounds.left) & 7))) & 1)) x1++;
                    Rect rr; rr.top = (short)(ca.dst.top + (y - ca.src.top)); rr.bottom = (short)(rr.top + 1);
                    rr.left = (short)(ca.dst.left + (x - ca.src.left)); rr.right = (short)(ca.dst.left + (x1 - ca.src.left));
                    PaintRect(&rr); x = x1;
                }
            }
            return 0;
        }
        case UT_DRAWPICT: {                                /* (&args): a PICT held in the process's memory drawn, scaled, into the current window's rectangle */
            struct { const void* pict; long len; Rect dst; } da;
            static unsigned char pbuf[256 * 1024];

            if (!tb->port || !CopyIn(&da, (uint64_t)a0, sizeof da)) return -1;
            if (da.len < 10 || da.len > (long)sizeof pbuf || !CopyIn(pbuf, (uint64_t)da.pict, (size_t)da.len)) return -1;
            Handle ph = NewHandle(da.len); if (!ph) return -1;
            memcpy(*ph, pbuf, (size_t)da.len);
            SetPort((GrafPtr)tb->port); PenNormal();
            DrawPicture((PicHandle)ph, &da.dst);
            DisposeHandle(ph);
            return 0;
        }
        case UT_PICTPIXELS: {                              /* (&args): a PICT in the process's memory decoded to w by h pixels (0xFFRRGGBB), scaled to fit, into its buffer */
            struct { const void* pict; long len; long w, h; uint64_t out; } pa;
            static unsigned char pbuf2[256 * 1024]; static uint8_t idx[256 * 1024]; static PictLiteImage img; static uint32_t row[2048];
            if (!CopyIn(&pa, (uint64_t)a0, sizeof pa) || pa.len < 40 || pa.len > (long)sizeof pbuf2 || pa.w < 1 || pa.w > 2048 || pa.h < 1 || pa.h > 2048) return -1;
            if (!CopyIn(pbuf2, (uint64_t)pa.pict, (size_t)pa.len)) return -1;
            img.idx = idx;
            if (!PictLite_Decode(pbuf2, (uint32_t)pa.len, &img, sizeof idx)) return -2;      /* not a picture this reader can do */
            for (long y = 0; y < pa.h; y++) {
                const uint8_t* src = idx + (size_t)((int64_t)y * img.h / pa.h) * img.w;
                for (long x = 0; x < pa.w; x++) { const uint8_t* c = img.pal[src[(int64_t)x * img.w / pa.w]]; row[x] = 0xFF000000u | (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2]; }
                if (!CopyOut(pa.out + (uint64_t)y * (uint64_t)pa.w * 4, row, (size_t)pa.w * 4)) return -1;
            }
            return (long)img.w << 16 | img.h;                                                /* the picture's own size */
        }
        case UT_DRAWPIXELS: {                              /* (&args): w by h pixels (0xAARRGGBB; alpha 0 leaves the window as it is) drawn at (x, y) of the window, inside its visible part; no pixels: a solid fill */
            struct { uint64_t px; long w, h, x, y; unsigned long solid; Rect clip; } da;   /* clip: where it may draw, in window coordinates (empty: anywhere) */
            static uint32_t row[2048];
            if (!tb->port || !CopyIn(&da, (uint64_t)a0, sizeof da) || da.w < 1 || da.w > 2048 || da.h < 1 || da.h > 2048) return -1;
            GrafPtr g = (GrafPtr)tb->port; SetPort(g);
            CursorLift();                                  /* the pointer is drawn in software: off the screen while pixels go in under it */
            Rect vis = g->portRect;
            if (da.clip.right > da.clip.left && da.clip.bottom > da.clip.top) { if (da.clip.left > vis.left) vis.left = da.clip.left; if (da.clip.top > vis.top) vis.top = da.clip.top; if (da.clip.right < vis.right) vis.right = da.clip.right; if (da.clip.bottom < vis.bottom) vis.bottom = da.clip.bottom; }
            for (long y = 0; y < da.h; y++) {
                if (da.y + y < vis.top || da.y + y >= vis.bottom) continue;
                if (da.px) { if (!CopyIn(row, da.px + (uint64_t)y * (uint64_t)da.w * 4, (size_t)da.w * 4)) { CursorDrop(); return -1; } }
                for (long x = 0; x < da.w; x++) {
                    uint32_t c = da.px ? row[x] : (uint32_t)da.solid | 0xFF000000u;
                    if (!(c >> 24) || da.x + x < vis.left || da.x + x >= vis.right) continue;
                    Point gp; gp.h = (short)(g->portBits.bounds.left + (da.x + x - g->portRect.left)); gp.v = (short)(g->portBits.bounds.top + (da.y + y - g->portRect.top));
                    Point lp; lp.h = (short)(da.x + x); lp.v = (short)(da.y + y);                        /* the clip region is in global coordinates, the visible region in the window's own */
                    if ((g->clipRgn && !PtInRgn(gp, g->clipRgn)) || (g->visRgn && !PtInRgn(lp, g->visRgn))) continue;
                    IconPort_WritePixel((int)(da.x + x), (int)(da.y + y), c | 0xFF000000u);
                }
            }
            CursorDrop();
            return 0;
        }
        case UT_SYSFOLDER: {                               /* (&vRefNum, &dirID): where the System Folder is, as FindFolder(kSystemFolderType) tells it */
             CatEntry sf;
            VRefNum v = VFS_GetBootVRef();
            if (!VFS_Lookup(v, 2, "System Folder", &sf)) return -1;
            int16_t vr = (int16_t)v; int64_t dir = (int64_t)sf.id;
            return (CopyOut((uint64_t)a0, &vr, sizeof vr) && CopyOut((uint64_t)a1, &dir, sizeof dir)) ? 0 : -1;
        }
        case UT_STDPUTFORMAT: {                            /* (&args): Save dialog with a "Document format:" radio group; reply, labels (';'-separated Pascal string), selected in; the reply and the chosen index out */


            struct { const unsigned char* prompt; const unsigned char* name; StandardFileReply* reply; const unsigned char* labels; long selected; long chosen; } ca;
            unsigned char pr[256], dn[256], lb[256]; StandardFileReply r; memset(&r, 0, sizeof r);
            if (!CopyIn(&ca, (uint64_t)a0, sizeof ca)) return -1;
            if (!ca.prompt || !CopyInPString(pr, (uint64_t)ca.prompt)) pr[0] = 0;
            if (!ca.name || !CopyInPString(dn, (uint64_t)ca.name)) dn[0] = 0;
            if (!ca.labels || !CopyInPString(lb, (uint64_t)ca.labels)) lb[0] = 0;
            char lab[256]; memcpy(lab, lb + 1, lb[0]); lab[lb[0]] = 0;
            StandardFile_SetPutFormats("Document format:", lab, (short)ca.selected);
            StandardPutFile(pr, dn, &r);
            ca.chosen = StandardFile_GetPutFormat(); StandardFile_ClearPutFormats();
            if (!CopyOut((uint64_t)ca.reply, &r, sizeof r)) return -1;
            return ca.chosen;
        }
        case UT_STRINGWIDTH: {                                                                  /* a Pascal string's width in the port's font */
            unsigned char s[256];
            if (!tb->port || !CopyInPString(s, (uint64_t)a0)) return -1;
            SetPort((GrafPtr)tb->port); return StringWidth(s);
        }
        case UT_SETEOF: { long ref = a0 - 1; if (ref < 0 || ref >= UT_MAX_FILES || !tb->files[ref]) return kRfNumErr; return VFS_SetFileSize((VFSFile*)tb->files[ref], (uint32_t)a1) ? 0 : -34; }
        case UT_GETEOF: { long ref = a0 - 1; if (ref < 0 || ref >= UT_MAX_FILES || !tb->files[ref]) return kRfNumErr; long n = (long)VFS_GetFileSize((VFSFile*)tb->files[ref]); return CopyOut((uint64_t)a1, &n, 8) ? 0 : kParamErr; }
        case UT_GETFPOS: { long ref = a0 - 1; if (ref < 0 || ref >= UT_MAX_FILES || !tb->files[ref]) return kRfNumErr; long n = (long)VFS_GetFilePosition((VFSFile*)tb->files[ref]); return CopyOut((uint64_t)a1, &n, 8) ? 0 : kParamErr; }
        case UT_SETFPOS: {                                 /* (refNum, mode, offset): 1 from the start, 2 from the end, 3 from the mark */
            long ref = a0 - 1; if (ref < 0 || ref >= UT_MAX_FILES || !tb->files[ref]) return kRfNumErr;
            VFSFile* file = (VFSFile*)tb->files[ref]; long pos = a2;
            if (a1 == 2) pos = (long)VFS_GetFileSize(file) + a2; else if (a1 == 3) pos = (long)VFS_GetFilePosition(file) + a2; else if (a1 != 1) return kParamErr;
            if (pos < 0) return -40 /* posErr */;
            if (pos > (long)VFS_GetFileSize(file)) return -39 /* eofErr */;
            return VFS_SeekFile(file, (uint32_t)pos) ? 0 : -40;
        }
        case UT_SCREENSIZE: {  return (long)((((uint32_t)(qd.screenBits.bounds.right - qd.screenBits.bounds.left)) << 16) | ((uint32_t)(qd.screenBits.bounds.bottom - qd.screenBits.bounds.top) & 0xFFFF)); }   /* the main screen: width << 16 | height (the desktop may span more monitors) */
        case UT_SHADEPREF: return Appearance_GetShadeOnDoubleClick();   /* 1 when a double-click on a title bar should collapse the window */
        case UT_WALLPAPER: {   /* (Rect*, dirID): paint that folder's Finder Wallpaper there if it has one; 1 when painted, 0 when the caller should paint white */

            Rect r; if (!tb->port || !CopyIn(&r, (uint64_t)a0, sizeof r)) return 0;
            SetPort((GrafPtr)tb->port);
            return Wallpaper_FillRect(&r, VFS_GetBootVRef(), (DirID)a1) ? 1 : 0;
        }
        case UT_WINFOLDER: {   /* (window, dirID): which folder this window shows, so the File menu can act on it */
            WindowPtr w = Resolve(tb, a0); if (!w) return -1;
            int slot = -1;
            for (int i = 0; i < UT_FOLDER_SLOTS; i++) { if (g_winFolder[i].w == w) { slot = i; break; } if (slot < 0 && (!g_winFolder[i].w || !WM_IsLiveWindow(g_winFolder[i].w))) slot = i; }
            if (slot < 0) return -1;
            g_winFolder[slot].w = w; g_winFolder[slot].dir = (DirID)a1;
            SetWindowProxyIcon(w, TitlePath_IconForDir(VFS_GetBootVRef(), (DirID)a1));       /* the folder's (or suitcase's) own icon, 16x16, beside the title */
            WM_RedrawWindowChrome(w);
            return 0;
        }
        case UT_LISTBOX: {   /* (&ListBoxArgs): the table control - frame, header cells, striped rows - in the current port */
            struct { Rect r; short headerH, nCols, selCol, rowH; long firstRow; short colRight[8]; } la;

            if (!tb->port || !CopyIn(&la, (uint64_t)a0, sizeof la)) return -1;
            if (la.nCols < 0 || la.nCols > 8) return -1;
            SetPort((GrafPtr)tb->port);
            CTL_DrawListBox(&la.r, la.headerH, la.nCols, la.colRight, la.selCol, la.rowH, la.firstRow);
            return 0;
        }
        case UT_DISCLOSURE: {   /* (left, top, open): the disclosure triangle, 12 x 12 */

            if (!tb->port) return -1;
            SetPort((GrafPtr)tb->port);
            CTL_DrawDisclosure((short)a0, (short)a1, a2 != 0, true, false);
            return 0;
        }
        case UT_SMALLICON: {   /* (vRefNum, dirID, name, x, y, flags): an item's 16 x 16 icon at (x, y), no label */
            unsigned char nm[256]; CatEntry e; char c[34];

            if (!tb->port || !a2 || !CopyInPString(nm, (uint64_t)a2)) return kParamErr;
            VRefNum v = (VRefNum)a0; if (v == 0) v = VFS_GetBootVRef();
            DirID dir = (DirID)a1; if (dir == 0) dir = 2;
            memcpy(c, nm + 1, nm[0] > 32 ? 32 : nm[0]); c[nm[0] > 32 ? 32 : nm[0]] = 0;
            if (!VFS_Lookup(v, dir, c, &e)) return kFnfErr;
            Icon_Init();
            bool folder = e.kind == kNodeDir;
            FileKind fk; memset(&fk, 0, sizeof fk);
            fk.type = e.type; fk.creator = e.creator; fk.isFolder = folder; fk.vref = (int16_t)v; fk.fileID = (uint32_t)e.id;
            IconHandle ih; memset(&ih, 0, sizeof ih);
            if (!Icon_ResolveForNode(&fk, &ih) || !ih.fam) ih.fam = folder ? IconSys_DefaultFolder() : IconSys_DefaultDoc();
            ih.selected = (a5 & 1) != 0;
            ih.label = (uint8_t)((a5 >> 8) & 7);
            SetPort((GrafPtr)tb->port);
            Icon_Draw16(&ih, (int)a3, (int)a4);
            return 0;
        }
        case UT_KIND: {   /* (type, isFolder, buf, size): the Finder's kind name for an item */
            const char* k = "document";
            unsigned t = (unsigned)a0;
            char clipKind[32];
            if (a1) k = "folder";
            else if (Clipping_KindName(t, clipKind, sizeof clipKind)) k = clipKind;
            else if (t == 0x4150504C) k = "application program";
            else if (t == 0x54455854) k = "text document";
            else if (t == 0x50494354) k = "picture";
            else if (t == 0x616C6973) k = "alias";
            else if (t == 0x7A737973 || t == 0x5A535953) k = "system file";
            else if (t == 0x63646576) k = "control panel";
            else if (t == 0x494E4954) k = "extension";
            else if (t == 0x736E6420) k = "sound";
            else if (t == 0x666F6E74 || t == 0x46464C54) k = "font file";
            size_t n = strlen(k); if (n + 1 > (size_t)a3) return -1;
            return CopyOut((uint64_t)a2, k, n + 1) ? (long)n : -1;
        }
        case UT_FINDERSTATE: tb->isFinder = 1; tb->finderSel = (short)(a0 & 0xFF); tb->finderView = (short)((a0 >> 8) & 0xFF); tb->finderFlags = (short)((a0 >> 16) & 0xFF); return 0;   /* (selected): what the Finder's menus need to know */
        case UT_SETSTDSIZE: {  /* (window, width, height): the content size that shows everything - what the zoom box goes to */

            WindowPtr w = Resolve(tb, a0); if (!w) return -1;
            int slot = -1;
            for (int i = 0; i < UT_FOLDER_SLOTS; i++) { if (g_winStd[i].w == w) { slot = i; break; } if (slot < 0 && (!g_winStd[i].w || !WM_IsLiveWindow(g_winStd[i].w))) slot = i; }
            if (slot < 0) return -1;
            g_winStd[slot].w = w; g_winStd[slot].cw = (short)a1; g_winStd[slot].ch = (short)a2;
            WM_SetWindowStdStateProc(w, RingStdState); return 0;
        }
        case UT_INVERTRECT: { Rect r; if (!tb->port || !CopyIn(&r, (uint64_t)a0, sizeof r)) return -1; SetPort((GrafPtr)tb->port); InvertRect(&r); return 0; }
        case UT_GETMOUSE: { Point p;  if (tb->port) SetPort((GrafPtr)tb->port); GetMouseLocal(&p); return CopyOut((uint64_t)a0, &p, sizeof p) ? 0 : -1; }
        case UT_BUTTON:    return Button();
        case UT_STILLDOWN: return StillDown();
        case UT_INITCURSOR: InitCursor(); return 0;
        case UT_HIDECURSOR: HideCursor(); return 0;
        case UT_SHOWCURSOR: ShowCursor(); return 0;
        case UT_SETCURSOR:  { Cursor c; if (!CopyIn(&c, (uint64_t)a0, sizeof c)) return -1; SetCursor(&c); return 0; }
        case UT_NEWCONTROL: {   /* (window, bounds*, title, visible, value, min; max, procID, refCon on the stack) */
            WindowPtr w = Resolve(tb, a0); Rect r; unsigned char t[256]; long more[3] = { 0, 0, 0 }; int slot = -1;
            if (!w || !CopyIn(&r, (uint64_t)a1, sizeof r)) return 0;
            if (a2) { if (!CopyInPString(t, (uint64_t)a2)) return 0; } else t[0] = 0;
            uint64_t sp = UserMode_CurrentUserRsp(f);
            if (!CopyIn(more, sp + 8, sizeof more)) return 0;
            for (int i = 0; i < UT_MAX_CONTROLS; i++) if (!tb->ctl[i]) { slot = i; break; }
            if (slot < 0) return 0;
            ControlHandle c;
            if (((SInt16)more[1] & 0xFFF0) == 16) {              /* a scroll bar needs its orientation set up: tall = vertical */


                c = (r.bottom - r.top) >= (r.right - r.left) ? NewVScrollBar(w, &r, (short)a5, (short)more[0], (short)a4)
                                                             : NewHScrollBar(w, &r, (short)a5, (short)more[0], (short)a4);
            } else
            c = NewControl(w, &r, t, (Boolean)(a3 & 0xFF), (SInt16)a4, (SInt16)a5, (SInt16)more[0], (SInt16)more[1], (SInt32)more[2]);
            if (!c) return 0;
            tb->ctl[slot] = c; tb->ctlWin[slot] = w;
            return UT_CTL_BASE + slot;
        }
        case UT_DISPOSECONTROL: { ControlHandle c = CtlOf(tb, a0); if (!c) return -1; DisposeControl(c); tb->ctl[a0 - UT_CTL_BASE] = NULL; return 0; }
        case UT_DRAWCONTROLS:   { WindowPtr w = Resolve(tb, a0); if (!w) return -1; SetPort((GrafPtr)w); DrawControls(w); return 0; }
        case UT_SHOWCONTROL:    { ControlHandle c = CtlOf(tb, a0); if (!c) return -1; ShowControl(c); return 0; }
        case UT_HIDECONTROL:    { ControlHandle c = CtlOf(tb, a0); if (!c) return -1; HideControl(c); return 0; }
        case UT_HILITECONTROL:  { ControlHandle c = CtlOf(tb, a0); if (!c) return -1; HiliteControl(c, (SInt16)a1); return 0; }
        case UT_SETCONTROLVALUE:{ ControlHandle c = CtlOf(tb, a0); if (!c) return -1; SetControlValue(c, (SInt16)a1); return 0; }
        case UT_GETCONTROLVALUE:{ ControlHandle c = CtlOf(tb, a0); return c ? GetControlValue(c) : -1; }
        case UT_SETCONTROLMAXIMUM: { ControlHandle c = CtlOf(tb, a0); if (!c) return -1; SetControlMaximum(c, (SInt16)a1); return 0; }
        case UT_SETPAGESIZE: {  ControlHandle c = CtlOf(tb, a0); if (!c) return -1; SetScrollBarPageSize(c, (SInt16)a1); return 0; }   /* a scroll bar's visible span: sizes its thumb */
        case UT_OPENFILE: {   /* (dirID, name, fileID, type): only queued - opening may run an animation or a dialog, which must not happen inside a call */
            unsigned char nm[256];
            if (g_openReq.have || !CopyInPString(nm, (uint64_t)a1)) return -1;
            unsigned n = nm[0] > 63 ? 63 : nm[0];
            memcpy(g_openReq.name, nm + 1, n); g_openReq.name[n] = 0;
            g_openReq.dir = (long)a0; g_openReq.id = (long)a2; g_openReq.type = (uint32_t)a3; g_openReq.have = 1;
            return 0;
        }
        case UT_GETCONTROLMAXIMUM: { ControlHandle c = CtlOf(tb, a0); return c ? GetControlMaximum(c) : -1; }
        case UT_SETCONTROLTITLE:{ ControlHandle c = CtlOf(tb, a0); unsigned char t[256]; if (!c || !CopyInPString(t, (uint64_t)a1)) return -1; SetControlTitle(c, t); return 0; }
        case UT_TRACKCONTROL: {                                /* (control, start point, actionProc): no action procs - they would be user code the kernel must not call */
            ControlHandle c = CtlOf(tb, a0); Point pt;
            if (!c || a2) return 0;
            pt.v = (short)(a1 & 0xFFFF); pt.h = (short)((a1 >> 16) & 0xFFFF);
            if (!Button()) { SetPort((GrafPtr)tb->ctlWin[a0 - UT_CTL_BASE]); return TestControl(c, pt); }   /* the button went up before the process asked: the click is over, report what it hit */
            return TrackControl(c, pt, NULL);
        }
        case UT_FINDCONTROL: {                                 /* (point, window, ControlHandle* out) -> part */
            WindowPtr w = Resolve(tb, a1); Point pt; ControlHandle c = NULL;
            if (!w) return 0;
            pt.v = (short)(a0 & 0xFFFF); pt.h = (short)((a0 >> 16) & 0xFFFF);
            short part = FindControl(pt, w, &c);
            long token = 0;
            for (int i = 0; c && i < UT_MAX_CONTROLS; i++) if (tb->ctl[i] == c) token = UT_CTL_BASE + i;
            if (a2 && !CopyOut((uint64_t)a2, &token, sizeof token)) return 0;
            return token ? part : 0;
        }
        case UT_PBSETCATINFO: return DoSetCatInfo((uint64_t)a0);
        case UT_HCREATE: {                                     /* (vRefNum, dirID, name, creator, fileType) */
            VRefNum v; DirID d; char c[34]; CatEntry e; FileID id = 0;
            long err = FindItem(a0, a1, (uint64_t)a2, &v, &d, NULL, c); if (err) return err;
            if (VFS_Lookup(v, d, c, &e)) return -48;           /* dupFNErr */
            return VFS_CreateFile(v, d, c, (uint32_t)a4, (uint32_t)a3, &id) ? 0 : -54;
        }
        case UT_DIRCREATE: {                                   /* (vRefNum, parentDirID, name, long* newDirID) */
            VRefNum v; DirID d; char c[34]; CatEntry e; DirID id = 0;
            long err = FindItem(a0, a1, (uint64_t)a2, &v, &d, NULL, c); if (err) return err;
            if (VFS_Lookup(v, d, c, &e)) return -48;
            if (!VFS_CreateFolder(v, d, c, &id)) return -54;
            long out = (long)id; if (a3) CopyOut((uint64_t)a3, &out, 8);
            return 0;
        }
        case UT_HDELETE: {                                     /* (vRefNum, dirID, name) */
            VRefNum v; DirID d; CatEntry e;
            long err = FindItem(a0, a1, (uint64_t)a2, &v, &d, &e, NULL); if (err) return err;
            return VFS_Delete(v, e.id) ? 0 : -45;              /* fLckdErr */
        }
        case UT_HRENAME: {                                     /* (vRefNum, dirID, oldName, newName) */
            VRefNum v; DirID d; CatEntry e; unsigned char nn[256];
            {   /* "Name:" is a volume, and a volume can be renamed like any item */
                unsigned char on[256];
                if (CopyInPString(on, (uint64_t)a2) && on[0] && on[on[0]] == ':') {
                    if (!CopyInPString(nn, (uint64_t)a3) || nn[0] > 27) return kParamErr;
                    char c[34]; memcpy(c, nn + 1, nn[0]); c[nn[0]] = 0;
                    VRefNum vr = (VRefNum)a0; if (vr == 0) vr = VFS_GetBootVRef();
                    return VFS_SetVolumeName(vr, c) ? 0 : -54;
                }
            }
            long err = FindItem(a0, a1, (uint64_t)a2, &v, &d, &e, NULL); if (err) return err;
            if (!CopyInPString(nn, (uint64_t)a3) || nn[0] > 31) return kParamErr;
            char c[34]; memcpy(c, nn + 1, nn[0]); c[nn[0]] = 0;
            CatEntry other; if (VFS_Lookup(v, d, c, &other)) return -48;
            return VFS_Rename(v, e.id, c) ? 0 : -54;
        }
        case UT_CATMOVE: {                                     /* (vRefNum, dirID, name, newDirID) */
            VRefNum v; DirID d; CatEntry e; char c[34];
            long err = FindItem(a0, a1, (uint64_t)a2, &v, &d, &e, c); if (err) return err;
            CatEntry clash; if (VFS_Lookup(v, (DirID)a3, c, &clash)) return -48;
            return VFS_MoveOverlay(v, e.id, (DirID)a3, c, &e) ? 0 : -54;
        }
        /* The FSSpec calls: an FSSpec is (vRefNum, parID, name), so each is the HFS-style call above on its fields. */
        case UT_FSMAKESPEC: {                                  /* (vRefNum, dirID, name, FSSpec*): the spec is filled in even when the item is not there (fnfErr) */
            VRefNum v; DirID d; CatEntry e; char c[34]; unsigned char nm[256];
            long err = FindItem(a0, a1, (uint64_t)a2, &v, &d, NULL, c); if (err) return err;
            if (!CopyInPString(nm, (uint64_t)a2)) return kParamErr;
            FSSpec sp; memset(&sp, 0, sizeof sp); sp.vRefNum = (SInt16)v; sp.parID = (SInt32)d; memcpy(sp.name, nm, (size_t)nm[0] + 1);
            if (!CopyOut((uint64_t)a3, &sp, sizeof sp)) return kParamErr;
            return VFS_Lookup(v, d, c, &e) ? 0 : kFnfErr;
        }
        case UT_FSPCREATE: case UT_FSPDELETE: case UT_FSPOPENDF: case UT_FSPOPENRF: {
            short vr; long par; if (!CopyIn(&vr, (uint64_t)a0 + offsetof(FSSpec, vRefNum), sizeof vr) || !CopyIn(&par, (uint64_t)a0 + offsetof(FSSpec, parID), 4)) return kParamErr;
            par = (long)(int32_t)par;
            uint64_t nameAt = (uint64_t)a0 + offsetof(FSSpec, name);
            if (nr == UT_FSPCREATE) { long g[7] = { f[0], vr, par, (long)nameAt, a2, a1 };           /* (spec, creator, fileType, script) */
                return UserToolbox_Call(tb, UT_HCREATE, g); }
            if (nr == UT_FSPDELETE) { long g[7] = { f[0], vr, par, (long)nameAt, 0, 0 };
                return UserToolbox_Call(tb, UT_HDELETE, g); }
            { long g[7] = { f[0], vr, par, (long)nameAt, a1, a2 };                                  /* (spec, permission, short* refNum) */
              return UserToolbox_Call(tb, nr == UT_FSPOPENDF ? UT_HOPENDF : UT_HOPENRF, g); }
        }
        case UT_FSPCATMOVE: {                                  /* (item spec, destination folder spec) */
            short vr, dv; long par, dp; CatEntry dir;
            if (!CopyIn(&vr, (uint64_t)a0 + offsetof(FSSpec, vRefNum), sizeof vr) || !CopyIn(&par, (uint64_t)a0 + offsetof(FSSpec, parID), 4)) return kParamErr;
            if (!CopyIn(&dv, (uint64_t)a1 + offsetof(FSSpec, vRefNum), sizeof dv) || !CopyIn(&dp, (uint64_t)a1 + offsetof(FSSpec, parID), 4)) return kParamErr;
            VRefNum v2; DirID d2;
            long err = FindItem(dv, (int32_t)dp, (uint64_t)a1 + offsetof(FSSpec, name), &v2, &d2, &dir, NULL); if (err) return err;
            if (dir.kind != kNodeDir) return kParamErr;
            long g[7] = { f[0], vr, (int32_t)par, (long)((uint64_t)a0 + offsetof(FSSpec, name)), (long)dir.id, 0 };
            return UserToolbox_Call(tb, UT_CATMOVE, g);
        }
        case UT_PBHGETVINFO: {                                 /* (HParamBlockRec*): the volume's size and block size; ioNamePtr, when given, gets its name */
            HParamBlockRec pb; if (!CopyIn(&pb, (uint64_t)a0, sizeof pb)) return kParamErr;
            StringPtr userName = pb.ioNamePtr; pb.ioNamePtr = NULL; pb.ioCompletion = NULL;
            OSErr err = PBHGetVInfoSync(&pb); if (err) return err;
            if (userName) { long g[7] = { f[0], pb.ioVRefNum, (long)(uintptr_t)userName, 0, 0, 0 }; UserToolbox_Call(tb, UT_GETVOLNAME, g); }
            pb.ioNamePtr = userName;
            return CopyOut((uint64_t)a0, &pb, sizeof pb) ? 0 : kParamErr;
        }
        case UT_COPYITEM: {                                    /* (srcVRef, srcDirID, srcName, dstVRef, dstDirID, newName): a file or a folder with what is in it, on the same volume or across */
            VRefNum sv, dv; DirID sd, dd; CatEntry e; char nn[34]; unsigned char np[256];
            long err = FindItem(a0, a1, (uint64_t)a2, &sv, &sd, &e, NULL); if (err) return err;
            if (!CopyInPString(np, (uint64_t)a5) || np[0] > 31) return kParamErr;
            memcpy(nn, np + 1, np[0]); nn[np[0]] = 0;
            dv = (VRefNum)a3; if (dv == 0) dv = VFS_GetBootVRef();
            dd = a4 ? (DirID)a4 : 2;
            CatEntry clash; if (VFS_Lookup(dv, dd, nn, &clash)) return -48;
            FileID nid = 0;
            return (sv == dv ? VFS_Copy(sv, sd, e.id, dd, nn, &nid) : VFS_CopyAcross(sv, e.id, dv, dd, nn, &nid)) ? 0 : -36;
        }
        case UT_DELETETREE: {                                  /* (vRefNum, dirID, name): the item, and everything under it when it is a folder */
            VRefNum v; DirID d; CatEntry e;
            long err = FindItem(a0, a1, (uint64_t)a2, &v, &d, &e, NULL); if (err) return err;
            return VFS_DeleteTree(v, d, e.id) ? 0 : -45;
        }
        case UT_UNIQUENAME: {                                  /* (vRefNum, dirID, base, out): a name in that folder that is free, built from the base ("name 2") */
            VRefNum v; DirID d; char base[34], out[64];
            long err = FindItem(a0, a1, (uint64_t)a2, &v, &d, NULL, base); if (err) return err;
            if (!VFS_GenerateUniqueName(v, d, base, out)) return -48;
            unsigned char pn[32]; size_t n = strlen(out); if (n > 31) return kParamErr;
            pn[0] = (unsigned char)n; memcpy(pn + 1, out, n);
            return CopyOut((uint64_t)a3, pn, n + 1) ? 0 : kParamErr;
        }
        case UT_UNMOUNTVOL: return VFS_Unmount((VRefNum)a0) ? 0 : -35;     /* (vRefNum): everything is on the medium when it returns */
        case UT_FINDFOLDER: {                                  /* (vRefNum, folderType, createFolder, short* foundVRef, long* foundDirID); the dir ID is 32 bits, as the header has it */
            SInt16 fv = 0; SInt32 fd = 0;
            OSErr err = FindFolder((SInt16)a0, (OSType)a1, (Boolean)a2, &fv, &fd); if (err) return err;
            if (a3 && !CopyOut((uint64_t)a3, &fv, sizeof fv)) return kParamErr;
            if (a4 && !CopyOut((uint64_t)a4, &fd, sizeof fd)) return kParamErr;
            return 0;
        }
        case UT_ITEMPERMS: {   /* (vRefNum, id, out[3]): owner ID, group ID, mode of an item; 0 on success */
            CatEntry ce; uint32_t out[3];
            if (!VFS_GetByID((VRefNum)a0, (FileID)a1, &ce)) return -1;
            out[0] = ce.ownerID; out[1] = ce.groupID; out[2] = ce.mode ? ce.mode : (ce.kind == kNodeDir ? 040755u : 0100644u);   /* a volume with no BSD info shows the usual defaults */
            return CopyOut((uint64_t)a2, out, sizeof out) ? 0 : -1;
        }
        case UT_LABELNAME: {   /* (index, buf, size): the Finder's name for a label, as a C string; the length, or -1 */
            const char* nm = (a0 >= 0 && a0 < kFinderLabelCount) ? FinderLabel_Name((int)a0) : "";
            size_t n = strlen(nm);
            if (a2 <= 0 || !CopyOut((uint64_t)a1, nm, n + 1 < (size_t)a2 ? n + 1 : (size_t)a2)) return -1;
            return (long)n;
        }
        case UT_VOLCHECK: {    /* (op, a, buf, size): the volume checker (FS/volcheck.h). 0: the name of the a-th mounted volume into buf, its volume reference as the result (-1 past the last); 1: begin checking volume a; 2: one step, 1 while there is more; 3: report line a into buf, its length (-1 past the last); 4: how many lines (a = 0), problems (1) or items looked at (2) */
            if (a0 == 0) {
                VRefNum v; VolumeControlBlock vcb;
                if (!VFS_VolumeAt((int)a1, &v) || !VFS_GetVolumeInfo(v, &vcb)) return -1;
                if (a3 > 0 && !CopyOut((uint64_t)a2, vcb.name, strlen(vcb.name) + 1 < (size_t)a3 ? strlen(vcb.name) + 1 : (size_t)a3)) return -1;
                return (long)v;
            }
            if (a0 == 1) return VolCheck_Begin((VRefNum)a1) ? 0 : -1;
            if (a0 == 2) return VolCheck_Step() ? 1 : 0;
            if (a0 == 3) {
                char line[kVolCheckLineMax];
                int n = VolCheck_Line((int)a1, line, (int)sizeof line);
                if (n < 0 || a3 <= 0 || !CopyOut((uint64_t)a2, line, (size_t)n + 1 < (size_t)a3 ? (size_t)n + 1 : (size_t)a3)) return -1;
                return n;
            }
            if (a0 == 4) return a1 == 0 ? VolCheck_Lines() : a1 == 1 ? VolCheck_Problems() : (long)VolCheck_Visited();
            return -1;
        }
        case UT_THEMEFRAME: {   /* (kind, rect*, arg): a piece of the Appearance theme in the current port - 0 edit text frame, 1 list box frame, 2 generic well, 3 bevel button (arg = pressed) */
            Rect r; if (!tb->port || !CopyIn(&r, (uint64_t)a1, sizeof r)) return -1;
            SetPort((GrafPtr)tb->port);
            if (a0 == 0) return DrawThemeEditTextFrame(&r, kThemeStateActive);
            if (a0 == 1) return DrawThemeListBoxFrame(&r, kThemeStateActive);
            if (a0 == 2) return DrawThemeGenericWell(&r, kThemeStateActive, true);
            if (a0 == 3) { ThemeButtonDrawInfo di = { a2 ? kThemeStatePressed : kThemeStateActive, a2 ? kThemeButtonOn : kThemeButtonOff, 0 }; return DrawThemeButton(&r, kThemeBevelButton, &di, 0, 0, 0, 0); }
            return -1;
        }
        case UT_FONTLIST: {   /* (index, buf, size): the installed fonts, as the Fonts folder holds them - the System font (Chicago) first, then each outline family; the name goes into buf as a C string and the result is the font ID, or -1 past the last */
            char* out = (char*)a1; short id; const char* nm;
            if (a0 < 0) return -1;
            if (a0 == 0) { id = 0; nm = "Chicago"; }
            else { const OutlineFamilyInfo* fam = a0 - 1 < OF_FamilyCount() ? OF_FamilyAt((short)(a0 - 1)) : NULL; if (!fam) return -1; id = fam->id; nm = fam->name; }
            if (out && a2 > 0) { size_t n = strlen(nm); if (n >= (size_t)a2) n = (size_t)a2 - 1; if (!CopyOut((uint64_t)out, nm, n) || !CopyOut((uint64_t)out + n, "", 1)) return -1; }
            return id;
        }
        case UT_LOGIN: {     /* (name, password: Pascal strings): the kernel checks them against Posix Files:etc (passwd, shadow); 0 and that user is the session's, or -1 */
            unsigned char nm[256], pw[256]; char cn[256], cp[256];
            if (!CopyInPString(nm, (uint64_t)a0) || !CopyInPString(pw, (uint64_t)a1)) return -1;
            memcpy(cn, nm + 1, nm[0]); cn[nm[0]] = 0; memcpy(cp, pw + 1, pw[0]); cp[pw[0]] = 0;
            long r = Accounts_Login(cn, cp);
            memset(cp, 0, sizeof cp); memset(pw, 0, sizeof pw);
            return r;
        }
        case UT_TEXTRGB: {   /* (argb): the colour text and lines are drawn in, in this program's port */
            if (!tb->port) return -1;
            RGBColor c; c.red = (UInt16)(((a0 >> 16) & 0xFF) * 257u); c.green = (UInt16)(((a0 >> 8) & 0xFF) * 257u); c.blue = (UInt16)((a0 & 0xFF) * 257u);
            SetPort((GrafPtr)tb->port); RGBForeColor(&c);
            return 0;
        }
        case UT_GETDROP: {   /* (flavor*, buffer, max): the item dropped on this program's window, once; its length, or 0 */
            if (g_dropLen <= 0 || g_dropLen > (long)a2) return 0;
            if (!CopyOut((uint64_t)a0, &g_dropFlavor, sizeof g_dropFlavor) || !CopyOut((uint64_t)a1, g_dropData, (size_t)g_dropLen)) return 0;
            long n = g_dropLen; g_dropLen = 0; return n;
        }
        case UT_CLIPDRAG: {  /* (flavor, outline Rect* in global coordinates, data, len): the Drag Manager follows the pointer; a drop on the desktop or a folder window makes a clipping file; 0, or an error */
            Rect r; static unsigned char cbuf[128 * 1024];
            if (a3 <= 0 || a3 > (long)sizeof cbuf || !CopyIn(&r, (uint64_t)a1, sizeof r) || !CopyIn(cbuf, (uint64_t)a2, (size_t)a3)) return -1;
            return Clipping_DragOut((UInt32)a0, &r, cbuf, (long)a3);
        }
        case UT_PLAYSND: {   /* (data, len): play a 'snd ' resource held in the caller's memory (up to 128 KB), without waiting for it to finish; 0, or -1 */
            if (a1 < 8 || a1 > 128 * 1024) return -1;
            Handle sh = NewHandle((Size)a1);
            if (!sh) return -1;
            if (!CopyIn(*sh, (uint64_t)a0, (size_t)a1)) { DisposeHandle(sh); return -1; }
            OSErr pe = SndPlay(NULL, (SndListHandle)sh, true);
            DisposeHandle(sh);
            return pe == noErr ? 0 : -1;
        }
        case UT_APPLEMENU: {   /* (set, packed): the Apple Menu Options (MenuManager/AppleMenuOptions.h) packed as submenus | remember << 1 | documents << 8 | applications << 16 | servers << 24; with set = 1 the packed value is made the options (the Apple menu is rebuilt), and the result is the options now */
            if (a0) {
                AppleMenuOptions n = { (a1 & 1) != 0, (a1 & 2) != 0, (uint8_t)(a1 >> 8), (uint8_t)(a1 >> 16), (uint8_t)(a1 >> 24) };
                AppleMenuOptions_Set(&n);
            }
            AppleMenuOptions o = AppleMenuOptions_Get();
            return (long)((o.submenus ? 1 : 0) | (o.remember ? 2 : 0) | (o.documents << 8) | (o.applications << 16) | ((long)o.servers << 24));
        }
        case UT_CLOCK:      /* (set, secs): the system's date and time in seconds since 1904 (ControlPanels/SystemSettings.h); with set = 1 the clock is made to read secs first */
            if (a0) SystemClock_Set((UInt32)a1);
            return (long)SystemClock_Now();
        case UT_SETTING:    /* (key, value, set): a control panel setting (ControlPanels/SystemSettings.h); with set = 0 the value is ignored and the current one is returned */
            return a2 ? SystemSettings_Set(a0, a1) : SystemSettings_Get(a0);
        case UT_LABELEDIT: {   /* (op, label, name, argb): 0 = the label's colour (0xAARRGGBB), 1 = set its name (C string; NULL keeps it) and colour (0 keeps it), 2 = back to the defaults; 0 or -1 */
            if (a0 == 2) { FinderLabel_ResetAll(); return 0; }
            if (a1 < 1 || a1 >= kFinderLabelCount) return -1;
            if (a0 == 0) return (long)FinderLabel_Color((int)a1);
            if (a0 != 1) return -1;
            char nm[kFinderLabelNameMax + 1];
            if (a2 && !CopyIn(nm, (uint64_t)a2, sizeof nm)) return -1;
            nm[kFinderLabelNameMax] = 0;
            FinderLabel_Set((int)a1, a2 ? nm : NULL, (uint32_t)a3);
            return 0;
        }
        case UT_FILLRGB: {     /* (rect, argb): paints the rectangle in that colour in the current port */
            Rect r;
            if (!tb->port || !CopyIn(&r, (uint64_t)a0, sizeof r)) return -1;
            SetPort((GrafPtr)tb->port); Appearance_PaintRectRGB(&r, (uint32_t)a1);
            return 0;
        }
        case UT_GETCOLOR: {    /* (point packed as v<<16|h, prompt: a Pascal string, RGBColor* in, RGBColor* out): the Color Picker, modal like Standard File; 1 for OK (out written), 0 for Cancel */
            Point pt; pt.v = (short)(a0 & 0xFFFF); pt.h = (short)((a0 >> 16) & 0xFFFF);
            unsigned char pr[256]; RGBColor in, out;
            if (!a1 || !CopyInPString(pr, (uint64_t)a1)) pr[0] = 0;
            if (!CopyIn(&in, (uint64_t)a2, sizeof in)) return -1;
            if (!GetColor(pt, pr, &in, &out)) return 0;
            return CopyOut((uint64_t)a3, &out, sizeof out) ? 1 : -1;
        }
        case UT_ALLOCPAGES: return (long)UserMode_AllocPages((size_t)a0);         /* (bytes): the address of new zeroed memory in this process, 0 if none */
        case UT_WATCHFS: {                                     /* (): from now on, mounts and folder changes arrive as events */
            VFS_SetMountCallback(WatchMounted); VFS_SetChangeCallback(WatchChanged);
            tb->watchFS = 1; return 0;
        }
        case UT_NEWMENU: {                                     /* (menuID, title) -> token */
            unsigned char t[256]; int slot = -1;
            if (a1) { if (!CopyInPString(t, (uint64_t)a1)) return 0; } else t[0] = 0;
            for (int i = 0; i < UT_MAX_MENUS; i++) if (!tb->menu[i]) { slot = i; break; }
            if (slot < 0 || OwnsMenuID(tb, (short)a0)) return 0;
            MenuHandle m = NewMenu((short)a0, t);
            if (!m) return 0;
            tb->menu[slot] = m; tb->menuID[slot] = (short)a0;
            return UT_MENU_BASE + slot;
        }
        case UT_DISPOSEMENU: { MenuHandle m = MenuOf(tb, a0); if (!m) return -1; DeleteMenu(tb->menuID[a0 - UT_MENU_BASE]); tb->menu[a0 - UT_MENU_BASE] = NULL; DisposeMenu(m); return 0; }
        case UT_APPENDMENU:  { MenuHandle m = MenuOf(tb, a0); unsigned char t[256]; if (!m || !CopyInPString(t, (uint64_t)a1)) return -1; AppendMenu(m, t); return 0; }
        case UT_INSERTMENU:  { MenuHandle m = MenuOf(tb, a0); if (!m) return -1; if (!tb->hasBar) { tb->hasBar = 1; BarAcquire(tb); }   /* its first menu takes the bar for itself */
                               InsertMenu(m, (short)a1); return 0; }
        case UT_DELETEMENU:  { if (!OwnsMenuID(tb, (short)a0)) return -1; DeleteMenu((short)a0); return 0; }
        case UT_DRAWMENUBAR: DrawMenuBar(); return 0;
        case UT_HILITEMENU:  if (a0 && !OwnsMenuID(tb, (short)a0)) return -1; HiliteMenu((short)a0); return 0;
        case UT_MENUSELECT: {                                  /* (start point) -> menuID << 16 | item; only for this process's own menus */
            Point pt; pt.v = (short)(a0 & 0xFFFF); pt.h = (short)((a0 >> 16) & 0xFFFF);
            long r = MenuSelect(pt);
            if (r && !OwnsMenuID(tb, (short)(r >> 16)) && !((short)(r >> 16) == 128 && (short)(r & 0xFFFF) == 2 && tb == g_barOwner)) { HiliteMenu(0); return 0; }   /* its own menus, and "About <it>" in the Apple menu */
            return r;
        }
        case UT_MENUKEY: {
            long r = MenuKey((short)a0);
            if (r && !OwnsMenuID(tb, (short)(r >> 16))) { HiliteMenu(0); return 0; }
            return r;
        }
        case UT_ENABLEITEM:  { MenuHandle m = MenuOf(tb, a0); if (!m) return -1; EnableItem(m, (short)a1); return 0; }
        case UT_DISABLEITEM: { MenuHandle m = MenuOf(tb, a0); if (!m) return -1; DisableItem(m, (short)a1); return 0; }
        case UT_CHECKITEM:   { MenuHandle m = MenuOf(tb, a0); if (!m) return -1; CheckItem(m, (short)a1, (Boolean)(a2 & 0xFF)); return 0; }
        case UT_SETITEMMARK: { MenuHandle m = MenuOf(tb, a0); if (!m) return -1; SetItemMark(m, (short)a1, (short)a2); return 0; }
        case UT_COUNTMITEMS: { MenuHandle m = MenuOf(tb, a0); return m ? CountMItems(m) : -1; }
        case UT_SETMENUITEMTEXT: { MenuHandle m = MenuOf(tb, a0); unsigned char t[256]; if (!m || !CopyInPString(t, (uint64_t)a2)) return -1; SetMenuItemText(m, (short)a1, t); return 0; }
        case UT_GETMENUITEMTEXT: { MenuHandle m = MenuOf(tb, a0); unsigned char t[256]; if (!m) return -1; GetMenuItemText(m, (short)a1, t); return CopyOut((uint64_t)a2, t, 1 + t[0]) ? 0 : -1; }
        case UT_GETBOOTVREF:  return VFS_GetBootVRef();
        case UT_PBGETCATINFO: return DoGetCatInfo((uint64_t)a0);
        case UT_HOPENDF:      return DoOpenFork(tb, a0, a1, (uint64_t)a2, (uint64_t)a4, false);
        case UT_HOPENRF:      return DoOpenFork(tb, a0, a1, (uint64_t)a2, (uint64_t)a4, true);
        case UT_FSREAD: {                                      /* (refNum, long* count, void* buffer): count in, bytes read out */
            long ref = a0 - 1; long want = 0;
            if (ref < 0 || ref >= UT_MAX_FILES || !tb->files[ref]) return kRfNumErr;
            if (!CopyIn(&want, (uint64_t)a1, 8) || want < 0 || !UserMode_RangeOK((uint64_t)a2, (uint64_t)want)) return kParamErr;
            static unsigned char buf[4096]; long total = 0;
            while (total < want) {                             /* in pieces: the kernel never holds more than a page of it */
                uint32_t got = 0, n = (uint32_t)((want - total) > (long)sizeof buf ? (long)sizeof buf : (want - total));
                if (!VFS_ReadFile((VFSFile*)tb->files[ref], buf, n, &got) || got == 0) break;
                if (!CopyOut((uint64_t)a2 + total, buf, got)) return kParamErr;
                total += got;
            }
            CopyOut((uint64_t)a1, &total, 8);
            return total < want ? -39 /* eofErr */ : 0;
        }
        case UT_FSCLOSE: {
            long ref = a0 - 1;
            if (ref < 0 || ref >= UT_MAX_FILES || !tb->files[ref]) return kRfNumErr;
            VFS_CloseFile((VFSFile*)tb->files[ref]); tb->files[ref] = NULL;
            return 0;
        }
        default: return -38;
    }
}

/* ---- the "Save changes?" alert a ring-3 application asks for: the kernel runs the dialog while the process waits ---------- */
#include "DialogManager/DialogManager.h"
#include "DialogManager/DITLBuilder.h"
short LZ_ConfirmSaveAlert(const unsigned char* pmsg) {         /* 1 Save, 2 Cancel, 3 Don't Save */
    char msg[256]; size_t n = pmsg[0]; memcpy(msg, pmsg + 1, n); msg[n] = 0;
    DITLBuilder b;
    if (!DITL_Begin(&b, 512)) return 2;
    DITL_AddText(&b, 10, 10, 50, 286, msg);
    DITL_AddButton(&b, 60, 210, 80, 286, "Save");
    DITL_AddButton(&b, 60, 110, 80, 200, "Cancel");
    DITL_AddButton(&b, 60, 10, 80, 100, "Don\xD5t Save");
    Handle ditl = DITL_Finish(&b); if (!ditl) return 2;
    Rect bounds = {140, 120, 240, 420};
    static unsigned char title[] = {0};
    DialogPtr dlg = NewDialog(NULL, &bounds, title, true, 1, (WindowPtr)-1, false, 0, ditl);
    if (!dlg) { DisposeHandle(ditl); return 2; }
    ShowWindow((WindowPtr)dlg);
    short hit = 0;

    CursorManager_ForceVisible();
    while (!hit) {
        EventRecord ev;
        UpdateCursorDisplay();
        if (GetNextEvent(0xFFFF, &ev)) {
            if (IsDialogEvent(&ev)) {
                DialogPtr wd; short item;
                if (DialogSelect(&ev, &wd, &item) && wd == dlg && item >= 2 && item <= 4) hit = item;
            }
            if (ev.what == 3) {
                char ch = ev.message & 0xFF;
                if (ch == '\r' || ch == 0x03) hit = 2; else if (ch == 0x1B) hit = 3; else if (ch == 'd' || ch == 'D') hit = 4;
            }
        }
        SystemTask();
    }
    DisposeDialog(dlg);
    {  CursorManager_ForceVisible(); }
    return hit == 2 ? 1 : hit == 3 ? 2 : 3;
}

/* ---- the ring-3 applications, for the Application menu, the palette and About This Computer ---------------------------------- */
int UserToolbox_RunningApps(UserToolbox** out, int max) {          /* every process started from an application file, not the Finder */
    int n = 0;
    for (int p = 1; p <= 16 && n < max; p++) { UserToolbox* tb = UserMode_ToolboxOfPid(p); if (tb && !tb->isFinder && tb->appFileID) out[n++] = tb; }
    return n;
}
const char* UserToolbox_AppName(UserToolbox* tb) { return UserMode_NameOfToolbox(tb); }
void UserToolbox_ActivateApp(UserToolbox* tb) {                    /* its frontmost window comes forward */
    for (WindowPtr w = FrontWindow(); w; w = w->nextWindow) if (OwnerOf(w, NULL) == tb) { SelectWindow(w); return; }
}
UserToolbox* UserToolbox_OwnerOfFront(void) { UserToolbox* tb = OwnerOf(FrontWindow(), NULL); return (tb && !tb->isFinder && tb->appFileID) ? tb : NULL; }
void UserToolbox_AppFileOf(UserToolbox* tb, short* vref, long* id, unsigned long* creator) { *vref = tb->appVRef; *id = tb->appFileID; *creator = tb->appCreator; }
