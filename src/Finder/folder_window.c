/*
 * folder_window.c - Folder window content display with double-click support
 *
 * Displays folder contents in windows opened from desktop icons.
 * Supports single-click selection and double-click to open items.
 */

/* Include stdio.h first to avoid FILE type conflict with SystemTypes.h */
#include "Finder/launch_anim.h"
#include "ProcessMgr/ProcessManager.h"
#include "ProcessMgr/AppLauncher.h"
#include "StartupScreen/BootKeys.h"
#include "Finder/wallpaper_menu.h"
#include "Finder/desktop_manager.h"
#include "Finder/folder_window.h"
#include "Finder/finder_confirm.h"
#include "FS/trash.h"
#include "Finder/desktop_db.h"
#include "Finder/FinderLabels.h"
#include "ControlPanels/CdevRegistry.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* Define _FILE_DEFINED to prevent SystemTypes.h from redefining FILE */
#define _FILE_DEFINED

#include "SystemTypes.h"
#include "MemoryMgr/MemoryManager.h"
#include "ToolboxCompat.h"
#include "WindowManager/WindowManager.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"   /* blackColor / whiteColor */
#include "LocaleManager/LocaleManager.h"
#include "LocaleManager/StringIDs.h"
#include "Finder/Icon/icon_types.h"
#include "Finder/Icon/icon_label.h"
#include "Finder/Icon/icon_system.h"
#include "Finder/finder.h"
#include "Finder/clipping.h"
#include "Finder/clipping_window.h"
#include "FS/vfs.h"
#include "QuickDraw/ColorQuickDraw.h"
#include "ControlManager/ControlManager.h"   /* ZincScrollBar_* */
#include "ControlManager/ControlDefProcs.h"
#include "Appearance/Appearance.h"
#include "FS/vfs_ops.h"
#include "FS/hfs_types.h"
#include "System71StdLib.h"
#include "Finder/FinderLogging.h"
#include "DialogManager/DITLBuilder.h"
#include "EventManager/EventManager.h"
#include "SoundManager/SoundManager.h"
#include "DialogManager/DialogManager.h"
#include "ControlPanels/DesktopPatterns.h"
#include "ControlPanels/ControlStrip.h"
#include "ProcessMgr/ProcessTypes.h"
#include "EventManager/EventGlobals.h"
#include "FontManager/FontManagerCore.h"
#include "main.h"
#include "Apps/MacPaint/MacPaint_Main.h"
#include "Apps/SimpleText.h"
#include "Finder/font_suitcase.h"
#include "Finder/suitcase.h"
#include "Finder/suitcase_ops.h"
#include "QuickDraw/Coordinates.h"
#include "WindowManager/WindowResizing.h"
#include "FontManager/FontManager.h"
#include "Apps/MacPaint.h"
#include "EventManager/ModernInput.h"
#include "FolderManager/FolderManager.h"
#include "PS2Controller.h"
#include "ProcessMgr/ProcessMgr.h"
#include "QuickDraw/QuickDrawInternal.h"
#include "TimeManager/TimeBase.h"
#include "WindowManager/WindowManagerInternal.h"
#include "QuickDraw/CursorManager.h"
/* PostEvent declared in EventManager.h */


/* Drag threshold for distinguishing clicks from drags */
#define kDragThreshold 4

#define kControlPanelsDirID    (-100)
#define kControlPanelDesktopID (-101)
#define kControlPanelTimeID    (-102)
#define kControlPanelMouseID   (-104)
#define kControlPanelKeyboardID (-105)
#define kControlStripID         (-106)
#define kControlPanelLabelsID   (-107)

/* Folder item representation with file system integration */
typedef struct FolderItem {
    char name[256];
    Boolean isFolder;      /* true = folder, false = document/app */
    uint32_t size;         /* File size in bytes (0 for folders) */
    uint32_t modTime;      /* Modification time (seconds since 1904) */
    short label;           /* Label color index (0-7: None, Essential, Hot, etc.) */
    Boolean selected;      /* Selection travels with the item - see FolderWindowState */
    Point position;        /* position in window (for icon view) */
    FileID fileID;         /* File system ID (CNID) */
    DirID parentID;        /* Parent directory ID */
    uint32_t type;         /* File type (OSType) */
    uint32_t creator;      /* Creator code (OSType) */
    Boolean isAlias;       /* Drawn with an italic name, as System 7 does */
    short depth;           /* list view outline level: 0 = top level, 1 = inside an expanded folder... */
    Boolean expanded;      /* list view: this folder's contents are listed below it */
} FolderItem;

/* View mode constants matching System 7 Finder view menu */
#define kViewByIcon     1   /* Icon view (default) */
#define kViewByName     2   /* List sorted by name */
#define kViewBySize     3   /* List sorted by size */
#define kViewByKind     4   /* List sorted by kind */
#define kViewByLabel    5   /* List sorted by label */
#define kViewByDate     6   /* List sorted by date */

/* List view layout constants matching classic Mac OS Finder */
#define kListRowHeight      16  /* Height of each row in list view */
#define kListHeaderHeight   16  /* Height of the column header bar */
#define kListIconSize       16  /* Small icon size in list view */
#define kListLeftMargin      4  /* Left margin before icon */
/* Columns in the real Finder's order (fcol 4512): Name, Date Modified, Size, Kind, Label. */
#define kListNameColWidth  190  /* Width of the Name column: triangle, icon, name */
#define kListDateColWidth  112  /* Width of the Date Modified column */
#define kListSizeColWidth   62  /* Width of the Size column */
#define kListKindColWidth  112  /* Width of the Kind column */
#define kListLabelColWidth  70  /* Width of the Label column */
#define kListIndent         16  /* How far each outline level moves right */
#define kListTriW           12  /* the disclosure triangle's box */
#define kListScrollBarWidth 16  /* Width of the list view's vertical scroll bar: the zinc scroll bar's 16 px */
#define kListBarCorner      19  /* the resize box's height: the list's bar stops above it */
#define kFWInfoH            18  /* the info header ("n items / in disk / available") across the top */

/* Folder window state (per window) */
typedef struct FolderWindowState {
    FolderItem* items;     /* Array of items in this folder */
    short itemCount;       /* Number of items */
    /* Selection.
     *
     * The flag lives in FolderItem, not in an array indexed by position, and
     * the keyboard anchor is a file's identity rather than its row. Both used
     * to be positional, so anything that rearranged items[] - a sort, a
     * reload after pasting, a delete - left the selection pointing at
     * whichever unrelated file had moved into that slot. That was fixed twice
     * in two different places before it was fixed here, which is the argument
     * for storing it this way: there is no longer a position to go stale. */
    FileID anchorID;       /* Primary item for keyboard navigation, 0 = none */
    Boolean isDragging;    /* Currently dragging an item */
    UInt32 lastClickTime;  /* For double-click detection */
    Point lastClickPos;    /* Last click position */
    short lastClickIndex;  /* Index of last clicked item */
    VRefNum vref;          /* Volume reference for this folder */
    DirID currentDir;      /* Directory ID being displayed */
    Point dragStartGlobal; /* Global coordinates where drag started */
    short draggingIndex;   /* Index of item being dragged (-1 = none) */
    short viewMode;        /* Current view mode (kViewByIcon..kViewByDate) */
    short scrollOffset;    /* Scroll offset in items for list view */
    short scrollX, scrollY; /* icon view: how far the icons have been scrolled, in pixels.
                             * Scrolling shifts every item's position, so drawing, hit
                             * testing and dragging need no knowledge of it. */
    short barPressed;      /* 0 none, 1 vertical bar, 2 horizontal bar (for the pressed look) */
    short barPart;         /* the part of that bar held down */
    char typeAheadBuf[16]; /* Type-ahead search buffer */
    short typeAheadLen;    /* Characters in type-ahead buffer */
    UInt32 typeAheadTime;  /* Tick count of last type-ahead keystroke */
} FolderWindowState;

/* Global folder window states (indexed by window pointer for now) */
#define MAX_FOLDER_WINDOWS 16
static struct {
    WindowPtr window;
    FolderWindowState state;
} gFolderWindows[MAX_FOLDER_WINDOWS] = {0};

/* Get or create state for a folder window */
static void InitializeFolderContentsEx(WindowPtr w, Boolean isTrash, VRefNum vref, DirID dirID);
static void FolderWindow_OpenFileNamed(FolderWindowState* state,
                                       const char* itemName, uint32_t itemType);
static void FolderWindow_OpenItem(WindowPtr w, FolderWindowState* state,
                                  const char* itemName, uint32_t itemType,
                                  FileID itemID, Boolean isFolder);
void InitializeFolderContents(WindowPtr w, Boolean isTrash);
static void GhostEraseIf(void);  /* Forward declaration for ghost system */
static short FW_ListColX(int col);
static void FW_SortByMode(FolderItem* items, short n, short mode);

/* Draw a simple file/folder icon */
/* DrawFileIcon removed: it drew a placeholder folder or document shape and
 * nothing called it. Icons come from Icon_DrawWithLabel, which resolves the
 * real family for the node. */

/* Draw folder window contents - Content Only, No Chrome */
/* DrawFolderWindowContents() was removed: it was dead code.
 * It rendered a hardcoded placeholder folder ("System Folder",
 * "Applications", a "5 items ... MB in disk" status line) with a layout
 * that disagreed with FolderWindow_Draw, but nothing had called it in a
 * long time - only two stale extern declarations referred to it. It cost
 * real debugging time by looking like a live second renderer. See ARCH-001. */


/* Items the Finder flags invisible (the Desktop Folder, the Trash folder) are
 * never listed. Squeezes them out of an enumeration in place. */
static void FW_DropHiddenEntries(CatEntry* entries, int* count) {
    int keep = 0;
    for (int i = 0; i < *count; i++) {
        if (entries[i].flags & kFinderFlagHidden) continue;
        if (keep != i) entries[keep] = entries[i];
        keep++;
    }
    *count = keep;
}



/* Helper: Find folder window state slot */
/* ============================================================================
 * Icon grid
 *
 * One definition of where icons sit. The pitch and margins were written out
 * separately at six sites - the four content loaders, the duplicate path and
 * the clean-up - so "the grid" was six agreeing copies that nothing kept in
 * agreement. Anything that places an icon goes through here.
 * ============================================================================ */

#define kFWIconWidth    80   /* icon plus its label */
#define kFWIconHeight   64
#define kFWLeftMargin   20
#define kFWTopMargin    40   /* below the title bar */
#define kFWSpacingH     10
#define kFWSpacingV     10
#define kFWGridPitchH   (kFWIconWidth + kFWSpacingH)
#define kFWGridPitchV   (kFWIconHeight + kFWSpacingV)
#define kFWBarW         16   /* width of the icon view's scroll bars */

/* How many icons fit across this window. Never less than one. */
static short FW_GridColumns(WindowPtr w) {
    short width = w ? (w->port.portRect.right - w->port.portRect.left) : 0;
    short cols = (short)((width - kFWBarW - kFWLeftMargin) / kFWGridPitchH);
    return (cols < 1) ? 1 : cols;
}

/* Where the icon in the given slot belongs, filling rows left to right. */
static Point FW_GridPosition(WindowPtr w, short slot) {
    short cols = FW_GridColumns(w);
    Point pt;
    pt.h = kFWLeftMargin + (slot % cols) * kFWGridPitchH;
    pt.v = kFWTopMargin + (slot / cols) * kFWGridPitchV;
    return pt;
}

/* ============================================================================
 * Item storage
 *
 * Allocation always clears. NewPtr does not, and the loaders here fill items
 * in field by field, so any field a loader forgot - or any field added to
 * FolderItem later - would start as whatever was in the heap. That is how a
 * duplicate ended up drawn at the window's top-left corner: its position was
 * simply never assigned. Clearing at the allocation makes the mistake
 * unavailable rather than asking five call sites to remember.
 * ============================================================================ */

static FolderItem* FW_AllocItems(short count) {
    if (count <= 0) return NULL;
    FolderItem* items = (FolderItem*)NewPtr(sizeof(FolderItem) * count);
    if (items) {
        memset(items, 0, sizeof(FolderItem) * count);
    }
    return items;
}

/* First grid slot no item is sitting on, ignoring the item at skipIndex. */
static short FW_FreeSlot(WindowPtr w, FolderWindowState* state, short skipIndex) {
    for (short slot = 0; slot < state->itemCount + 1; slot++) {
        Point candidate = FW_GridPosition(w, slot);
        Boolean taken = false;
        for (short k = 0; k < state->itemCount; k++) {
            if (k == skipIndex) continue;
            if (state->items[k].position.h == candidate.h &&
                state->items[k].position.v == candidate.v) {
                taken = true;
                break;
            }
        }
        if (!taken) return slot;
    }
    return state->itemCount;
}

/* ============================================================================
 * Contents changed
 *
 * One way to say "this folder is not what it was". Callers that create,
 * remove or rename files call this and nothing else; they do not reload, do
 * not repair items[] by hand, and do not have to know that a repaint alone
 * would show a stale list.
 *
 * There were two strategies before, chosen per call site. Delete shifted the
 * array down and fixed up indices; duplicate grew the array and appended.
 * Paste did neither and only posted an update, so pasted files were created
 * on disk and never appeared - the window was repainting a list built when
 * the folder was opened. Each of those had its own bugs, and the in-place
 * surgery is where the stale-index faults kept coming from.
 *
 * Reloading alone is not enough either: an icon dragged to a chosen spot has
 * that position only in memory, so a plain reload would shuffle every icon
 * back onto the grid. Positions and selection are carried across by file ID,
 * and anything genuinely new takes a free slot.
 * ============================================================================ */

/*
 * FolderWindow_VolumeChanged - a directory's contents changed; refresh any
 * window showing it.
 *
 * A folder window's item list is a snapshot taken when the window opened. The
 * Finder refreshes after its own operations, but nothing told it about a
 * change made anywhere else - saving a new document from SimpleText left an
 * open window still listing what had been there before. The VFS announces
 * every change now; this is the Finder listening.
 */
static void FolderWindow_VolumeChanged(VRefNum vref, DirID dir)
{
    WindowPtr w = FrontWindow();
    int guard = 0;

    while (w && guard++ < 64) {
        WindowPtr next = w->nextWindow;   /* the refresh may repaint w */
        if (IsFolderWindow(w)) {
            FolderWindowState* state = GetFolderState(w);
            if (state && state->vref == vref && state->currentDir == dir) {
                FolderWindow_ContentsChanged(w);
            }
        }
        w = next;
    }
}

void FolderWindow_ListenForVolumeChanges(void)
{
    VFS_SetChangeCallback(FolderWindow_VolumeChanged);
}

void FolderWindow_ContentsChanged(WindowPtr w) {
    if (!w || !IsFolderWindow(w)) return;

    FolderWindowState* state = GetFolderState(w);
    if (!state) return;

    /* Remember where things were, and what was selected, by identity. */
    typedef struct { FileID id; Point pos; Boolean selected; } FWCarry;
    FWCarry* carried = NULL;
    short carriedCount = 0;

    if (state->items && state->itemCount > 0) {
        carried = (FWCarry*)NewPtr(sizeof(FWCarry) * state->itemCount);
        if (carried) {
            for (short i = 0; i < state->itemCount; i++) {
                carried[i].id = state->items[i].fileID;
                carried[i].pos = state->items[i].position;
                carried[i].selected = state->items[i].selected;
            }
            carriedCount = state->itemCount;
        }
    }

    FileID priorAnchor = state->anchorID;
    Boolean isTrash = (w->refCon == FOURCC('T','R','S','H'));

    InitializeFolderContentsEx(w, isTrash, state->vref, state->currentDir);

    /* Put back what survived, then give anything new a slot nothing is on.
     *
     * These have to be two passes. Placing a new item while later items still
     * hold the positions the reload just handed them means asking "is this
     * slot free?" against a half-restored layout - the answer is wrong, and
     * the new icon lands on top of one that had not been moved back yet. */
    if (carried) {
        Boolean* isNew = (Boolean*)NewPtr(sizeof(Boolean) * (state->itemCount + 1));

        for (short i = 0; i < state->itemCount; i++) {
            Boolean known = false;
            for (short k = 0; k < carriedCount; k++) {
                if (carried[k].id != state->items[i].fileID) continue;
                state->items[i].position = carried[k].pos;
                state->items[i].selected = carried[k].selected;
                known = true;
                break;
            }
            if (isNew) isNew[i] = !known;
        }

        if (isNew) {
            for (short i = 0; i < state->itemCount; i++) {
                if (!isNew[i]) continue;
                state->items[i].position = FW_GridPosition(w, FW_FreeSlot(w, state, i));
            }
            DisposePtr((Ptr)isNew);
        }

        DisposePtr((Ptr)carried);
    }

    state->anchorID = 0;
    for (short i = 0; i < state->itemCount; i++) {
        if (state->items[i].fileID == priorAnchor) {
            state->anchorID = priorAnchor;
            break;
        }
    }

    PostEvent(updateEvt, (unsigned long)(uintptr_t)w);
}

/* ============================================================================
 * Selection
 *
 * Every item carries its own flag, so sorting or reloading items[] moves the
 * selection with the files rather than leaving it on whatever ends up in the
 * same row. The anchor - the item keyboard navigation works from - is stored
 * as a FileID for the same reason and resolved to an index only when one is
 * needed.
 * ============================================================================ */

/* Index of the anchor item, or -1 if there is not one any more. */
static short FW_AnchorIndex(FolderWindowState* state) {
    if (!state || !state->items || state->anchorID == 0) return -1;
    for (short i = 0; i < state->itemCount; i++) {
        if (state->items[i].fileID == state->anchorID) return i;
    }
    return -1;
}

/* Make items[idx] the anchor, or clear it with idx < 0. */
static void FW_SetAnchor(FolderWindowState* state, short idx) {
    if (!state) return;
    if (idx < 0 || !state->items || idx >= state->itemCount) {
        state->anchorID = 0;
        return;
    }
    state->anchorID = state->items[idx].fileID;
}

static void FW_DeselectAll(FolderWindowState* state) {
    if (!state || !state->items) return;
    for (short i = 0; i < state->itemCount; i++) {
        state->items[i].selected = false;
    }
    state->anchorID = 0;
}

/* ============================================================================
 * Zoom: the standard state of a folder window is "show every icon".
 *
 * Icon view picks the grid (columns x rows) that holds all the items inside the
 * work area and whose window is closest to 4:3; if even the whole work area is
 * too small the window simply takes all of it and the rest scrolls. List view
 * is as wide as its columns and as tall as its rows.
 * ============================================================================ */

#define kFWRightMargin   10
#define kFWInfoBarHeight 20   /* the "n items, k in disk" line */


static Boolean FolderWindow_StdState(WindowPtr w, const Rect* work, Rect* wanted) {
    FolderWindowState* state = GetFolderState(w);
    if (!state) return false;

    short chromeW, chromeH;
    WM_GetWindowChromeSize(w, &chromeW, &chromeH);
    short availW = (short)((work->right - work->left) - chromeW);
    short availH = (short)((work->bottom - work->top) - chromeH);
    short items = state->itemCount < 1 ? 1 : state->itemCount;
    short cw, ch;

    if (state->viewMode <= kViewByIcon) {
        short maxCols = (short)((availW - kFWBarW - kFWLeftMargin - kFWRightMargin) / kFWGridPitchH);
        short maxRows = (short)((availH - kFWBarW - kFWTopMargin - kFWInfoBarHeight) / kFWGridPitchV);
        if (maxCols < 1) maxCols = 1;
        if (maxRows < 1) maxRows = 1;

        short bestCols = 0;
        long bestScore = 0;
        for (short cols = 1; cols <= maxCols; cols++) {
            short rows = (short)((items + cols - 1) / cols);
            if (rows > maxRows) continue;
            long wpx = kFWLeftMargin + (long)cols * kFWGridPitchH + kFWRightMargin + kFWBarW;
            long hpx = kFWTopMargin + (long)rows * kFWGridPitchV + kFWInfoBarHeight + kFWBarW;
            long score = wpx * 3 - hpx * 4;
            if (score < 0) score = -score;
            if (!bestCols || score < bestScore) { bestCols = cols; bestScore = score; }
        }
        if (!bestCols) {                       /* does not all fit: take everything */
            bestCols = maxCols;
            cw = availW;
            ch = availH;
        } else {
            short rows = (short)((items + bestCols - 1) / bestCols);
            cw = (short)(kFWLeftMargin + bestCols * kFWGridPitchH + kFWRightMargin + kFWBarW);
            ch = (short)(kFWTopMargin + rows * kFWGridPitchV + kFWInfoBarHeight + kFWBarW);
        }
    } else {
        cw = (short)(kListLeftMargin + kListIconSize + kListNameColWidth + kListSizeColWidth +
                     kListKindColWidth + kListLabelColWidth + kListDateColWidth +
                     kListScrollBarWidth);
        ch = (short)(kListHeaderHeight + items * kListRowHeight + kFWInfoBarHeight);
    }

    wanted->right = (short)(wanted->left + cw + chromeW);
    wanted->bottom = (short)(wanted->top + ch + chromeH);
    return true;
}

void* GetFolderState(WindowPtr w) {
        FINDER_LOG_DEBUG("GetFolderState: ENTRY\n");
    if (!w) {
        FINDER_LOG_DEBUG("GetFolderState: w is NULL\n");
        return NULL;
    }

    /* Search for existing slot */
    for (int i = 0; i < MAX_FOLDER_WINDOWS; i++) {
        if (gFolderWindows[i].window == w) {
            FINDER_LOG_DEBUG("GetFolderState: Found existing slot %d\n", i);
            return &gFolderWindows[i].state;
        }
    }

    /* Find empty slot */
    for (int i = 0; i < MAX_FOLDER_WINDOWS; i++) {
        if (gFolderWindows[i].window == NULL) {
            FINDER_LOG_DEBUG("GetFolderState: Creating new slot %d, refCon=0x%08x\n", i, (unsigned int)w->refCon);
            gFolderWindows[i].window = w;
            WM_SetWindowStdStateProc(w, FolderWindow_StdState);
            gFolderWindows[i].state.items = NULL;
            gFolderWindows[i].state.itemCount = 0;
            gFolderWindows[i].state.anchorID = 0;
            gFolderWindows[i].state.isDragging = false;
            gFolderWindows[i].state.lastClickTime = 0;
            gFolderWindows[i].state.lastClickPos.h = 0;
            gFolderWindows[i].state.lastClickPos.v = 0;
            gFolderWindows[i].state.lastClickIndex = -1;
            gFolderWindows[i].state.vref = 0;
            gFolderWindows[i].state.currentDir = 0;
            gFolderWindows[i].state.dragStartGlobal.h = 0;
            gFolderWindows[i].state.dragStartGlobal.v = 0;
            gFolderWindows[i].state.draggingIndex = -1;
            gFolderWindows[i].state.viewMode = kViewByIcon;
            gFolderWindows[i].state.scrollOffset = 0;
            gFolderWindows[i].state.scrollX = gFolderWindows[i].state.scrollY = 0;
            gFolderWindows[i].state.barPressed = gFolderWindows[i].state.barPart = 0;
            gFolderWindows[i].state.typeAheadLen = 0;
            gFolderWindows[i].state.typeAheadTime = 0;

            /* Initialize folder contents */
            FINDER_LOG_DEBUG("GetFolderState: About to call InitializeFolderContents\n");
            InitializeFolderContents(w, (w->refCon == FOURCC('T','R','S','H')));
            FINDER_LOG_DEBUG("GetFolderState: InitializeFolderContents returned\n");
            return &gFolderWindows[i].state;
        }
    }

    FINDER_LOG_DEBUG("GetFolderState: No slots available!\n");
    return NULL;  /* No slots available */
}

/*
 * FW_ControlPanelsDir - the volume's Control Panels folder.
 *
 * Asked of FindFolder, which resolves it by name in the file system, so this
 * cannot drift from where the folder actually is.
 */
static DirID FW_ControlPanelsDir(void)
{
    SInt16 vref = 0;
    SInt32 dir = 0;

    if (FindFolder(kOnSystemDisk, FOURCC('c','t','r','l'), false, &vref, &dir) == noErr && dir != 2) {
        return (DirID)dir;
    }
    return (DirID)0;
}

/* Initialize folder contents from VFS - Extended version with custom dirID */
static void InitializeFolderContentsEx_Impl(WindowPtr w, Boolean isTrash, VRefNum vref, DirID dirID);
static Boolean FW_IsRealDir(WindowPtr w, const FolderWindowState* s);
static Boolean FW_HasBars(const FolderWindowState* s);

/* Fill a folder window, then put each icon where its catalog record says it was left (fdLocation). {0,0} means the Finder
 * was never given a place for it, and the layout's own placement stands. The saved place is in the folder's scroll space, so
 * the window's current scroll is taken off to get a position on screen. */
static void InitializeFolderContentsEx(WindowPtr w, Boolean isTrash, VRefNum vref, DirID dirID) {
    InitializeFolderContentsEx_Impl(w, isTrash, vref, dirID);
    FolderWindowState* st = NULL;
    for (int i = 0; i < MAX_FOLDER_WINDOWS; i++) if (gFolderWindows[i].window == w) { st = &gFolderWindows[i].state; break; }
    if (!st || !st->items || !FW_IsRealDir(w, st)) return;
    if (!GetWindowProxyIcon(w) && (st->currentDir & kSuitcaseDirTag) == 0) {   /* the folder's own icon, 16x16, beside the title */
        FileKind fk; memset(&fk, 0, sizeof fk);
        fk.vref = (int16_t)st->vref; fk.fileID = (uint32_t)st->currentDir;
        if (st->currentDir == HFS_ROOT_DIR_ID) fk.isVolume = true; else fk.isFolder = true;
        IconHandle ih; memset(&ih, 0, sizeof ih);
        if (Icon_ResolveForNode(&fk, &ih) && ih.fam) SetWindowProxyIcon(w, ih.fam);
    }
    for (short i = 0; i < st->itemCount; i++) {
        CatEntry e;
        if (VFS_GetByID(st->vref, st->items[i].fileID, &e) && (e.locH || e.locV)) {
            st->items[i].position.h = (short)(e.locH - st->scrollX);
            st->items[i].position.v = (short)(e.locV - st->scrollY);
        }
    }
}

static void InitializeFolderContentsEx_Impl(WindowPtr w, Boolean isTrash, VRefNum vref, DirID dirID) {
        FolderWindowState* state = NULL;

    FINDER_LOG_DEBUG("InitializeFolderContentsEx: ENTRY, w=0x%08x isTrash=%d vref=%d dirID=%d\n",
                 (unsigned int)(uintptr_t)w, (int)isTrash, (int)vref, (int)dirID);

    /* Find the state we just created */
    for (int i = 0; i < MAX_FOLDER_WINDOWS; i++) {
        if (gFolderWindows[i].window == w) {
            state = &gFolderWindows[i].state;
            break;
        }
    }

    if (!state) {
        return;
    }

    state->vref = vref;
    state->currentDir = dirID;

    if (state->items) {
        DisposePtr((Ptr)state->items);
        state->items = NULL;
        state->itemCount = 0;
    }


    if (isTrash) {
        /* Trash folder - enumerate actual trash directory */
        FINDER_LOG_DEBUG("InitializeFolderContentsEx: enumerating trash folder\n");

        /* Get trash directory ID using FindFolder */

        SInt16 trashVRefNum;
        SInt32 trashDirID;
        OSErr err = FindFolder(kOnSystemDisk, kTrashFolderType, kDontCreateFolder, &trashVRefNum, &trashDirID);

        if (err != noErr || trashDirID == 0) {
            FINDER_LOG_DEBUG("InitializeFolderContentsEx: FindFolder failed or returned invalid ID, err=%d dirID=%d\n",
                         err, (int)trashDirID);
            state->itemCount = 0;
            state->items = NULL;
            return;
        }

        FINDER_LOG_DEBUG("InitializeFolderContentsEx: trash folder found, vref=%d dirID=%d\n",
                     (int)trashVRefNum, (int)trashDirID);

        /* Update state with actual trash directory info */
        state->vref = trashVRefNum;
        state->currentDir = trashDirID;

        /* Enumerate trash directory contents using VFS */
        #define MAX_TRASH_ITEMS 128
        CatEntry entries[MAX_TRASH_ITEMS];
        int count = 0;

        if (!VFS_Enumerate(trashVRefNum, trashDirID, entries, MAX_TRASH_ITEMS, &count)) {
            FINDER_LOG_DEBUG("InitializeFolderContentsEx: VFS_Enumerate failed for trash\n");
            state->itemCount = 0;
            state->items = NULL;
            return;
        }

        FINDER_LOG_DEBUG("InitializeFolderContentsEx: trash contains %d items\n", count);

        if (count == 0) {
            state->itemCount = 0;
            state->items = NULL;
            return;
        }

        /* Allocate item array */
        state->items = FW_AllocItems(count);
        if (!state->items) {
            FINDER_LOG_WARN("InitializeFolderContentsEx: allocation failed for %d trash items\n", count);
            state->itemCount = 0;
            return;
        }

        state->itemCount = count;

        /* Convert CatEntry to FolderItem */
        for (int i = 0; i < count; i++) {
            /* Copy name (ensure null termination) */
            size_t nameLen = strlen(entries[i].name);
            if (nameLen >= 256) nameLen = 255;
            memcpy(state->items[i].name, entries[i].name, nameLen);
            state->items[i].name[nameLen] = '\0';

            /* File system metadata */
            state->items[i].isFolder = (entries[i].kind == kNodeDir);
            state->items[i].size = entries[i].size;
            state->items[i].modTime = entries[i].modTime;
            state->items[i].label = FinderLabel_FromFlagsBits((entries[i].flags >> 1) & 0x07);  /* Finder flags bits 1-3: 0x0E = first label */
            state->items[i].fileID = entries[i].id;
            state->items[i].parentID = entries[i].parent;
            state->items[i].type = entries[i].type;
            state->items[i].isAlias = Finder_IsAliasEntry(&entries[i]);
            state->items[i].creator = entries[i].creator;

            FINDER_LOG_DEBUG("InitializeFolderContentsEx: trash item %d: %s (id=%d, folder=%d)\n",
                         i, state->items[i].name, (int)state->items[i].fileID, state->items[i].isFolder);
        }

        /* Lay the icons out on the shared grid. */
        for (int i = 0; i < count; i++) {
            Point p_ = FW_GridPosition(w, (short)i);
            state->items[i].position.h = p_.h;
            state->items[i].position.v = p_.v;
        }

        FW_DeselectAll(state);

        FINDER_LOG_DEBUG("InitializeFolderContentsEx: trash folder populated with %d items\n", count);
        return;
    }

    /* A suitcase's window (a System file, any version): one virtual item per safe resource in its resource fork */
    if (((uint32_t)dirID & 0xFF000000u) == kSuitcaseDirTag) {
        static SuitcaseItem items[96];
        CatEntry sce; SuitcaseDest sd = VFS_GetByID(state->vref, (FileID)((uint32_t)dirID & 0x00FFFFFFu), &sce) ? Suitcase_DestOfFileType(sce.type) : kDestNone;
        int n = Suitcase_List(state->vref, (FileID)((uint32_t)dirID & 0x00FFFFFFu), sd, items, 96);
        state->itemCount = n;
        state->items = n ? FW_AllocItems(n) : NULL;
        if (!state->items) { state->itemCount = 0; return; }
        for (int i = 0; i < n; i++) {
            FolderItem* it = &state->items[i];
            memset(it, 0, sizeof *it);
            strncpy(it->name, items[i].name, sizeof it->name - 1);
            it->isFolder = false;
            it->fileID = (FileID)(kSuitcaseDirTag + (unsigned)i + 1);
            it->parentID = dirID;
            it->type = items[i].type == 0x44525652 ? FOURCC('d','f','i','l') : items[i].type;     /* a desk accessory shows as one */
            it->creator = FOURCC('M','O','V','R');
        }
        state->scrollX = state->scrollY = 0;
        for (int i = 0; i < state->itemCount; i++) {
            Point p_ = FW_GridPosition(w, (short)i);
            state->items[i].position.h = p_.h;
            state->items[i].position.v = p_.v;
        }
        FW_DeselectAll(state);
        return;
    }

    /* A font suitcase's window: one virtual 'tfil' item per style the family holds */
    if (((uint32_t)dirID & 0xFF000000u) == 0x40000000u) {

        FontSuitcaseEntry entries[4];
        int n = FontSuitcase_ListStyles((short)((uint32_t)dirID & 0xFFFFu), entries, 4);
        state->itemCount = n;
        state->items = n ? FW_AllocItems(n) : NULL;
        if (!state->items) { state->itemCount = 0; return; }
        for (int i = 0; i < n; i++) {
            FolderItem* it = &state->items[i];
            memset(it, 0, sizeof *it);
            strncpy(it->name, entries[i].name, sizeof it->name - 1);
            it->isFolder = false;
            it->fileID = (FileID)(0x40000000u + (unsigned)i);
            it->parentID = dirID;
            it->type = FOURCC('t','f','i','l');
            it->creator = FOURCC('D','M','O','V');
        }
        state->scrollX = state->scrollY = 0;
        for (int i = 0; i < state->itemCount; i++) {
            Point p_ = FW_GridPosition(w, (short)i);
            state->items[i].position.h = p_.h;
            state->items[i].position.v = p_.v;
        }
        FW_DeselectAll(state);
        return;
    }

    /*
     * The built-in control panels have no files behind them, so the Finder
     * lists them itself - but it was listing them under a "Control Panels"
     * folder it invented at the root of the volume, which is not where System
     * 7 keeps them and left a second Control Panels beside the real one in the
     * System Folder. The invented one carried no dates either, so it was the
     * one item in a by-Date listing with an empty column. They are listed in
     * the real folder now, found the same way everything else finds it.
     */
    if (dirID == kControlPanelsDirID || dirID == FW_ControlPanelsDir()) {
        state->itemCount = 6;
        state->items = FW_AllocItems(state->itemCount);
        if (!state->items) {
            state->itemCount = 0;
            return;
        }

        /* Desktop Patterns */
        FolderItem *desktop = &state->items[0];
        memset(desktop, 0, sizeof(FolderItem));
        strncpy(desktop->name, "Appearance", sizeof(desktop->name) - 1);
        desktop->isFolder = false;
        desktop->fileID = kControlPanelDesktopID;
        desktop->parentID = dirID;
        desktop->type = FOURCC('A','P','P','C');       /* application + CDEV resources: opens as a control panel */
        desktop->creator = FOURCC('M','A','C','S');

        /* Date & Time */
        FolderItem *dateTime = &state->items[1];
        memset(dateTime, 0, sizeof(FolderItem));
        strncpy(dateTime->name, "Date & Time", sizeof(dateTime->name) - 1);
        dateTime->isFolder = false;
        dateTime->fileID = kControlPanelTimeID;
        dateTime->parentID = dirID;
        dateTime->type = FOURCC('A','P','P','L');
        dateTime->creator = FOURCC('c','d','e','v');

        /* Mouse */
        FolderItem *mouse = &state->items[2];
        memset(mouse, 0, sizeof(FolderItem));
        strncpy(mouse->name, "Mouse", sizeof(mouse->name) - 1);
        mouse->isFolder = false;
        mouse->fileID = kControlPanelMouseID;
        mouse->parentID = dirID;
        mouse->type = FOURCC('A','P','P','L');
        mouse->creator = FOURCC('c','d','e','v');

        /* Keyboard */
        FolderItem *keyboard = &state->items[3];
        memset(keyboard, 0, sizeof(FolderItem));
        strncpy(keyboard->name, "Keyboard", sizeof(keyboard->name) - 1);
        keyboard->isFolder = false;
        keyboard->fileID = kControlPanelKeyboardID;
        keyboard->parentID = dirID;
        keyboard->type = FOURCC('A','P','P','L');
        keyboard->creator = FOURCC('c','d','e','v');

        FolderItem *strip = &state->items[4];
        memset(strip, 0, sizeof(FolderItem));
        strncpy(strip->name, "Control Strip", sizeof(strip->name) - 1);
        strip->isFolder = false;
        strip->fileID = kControlStripID;
        strip->parentID = dirID;
        strip->type = FOURCC('A','P','P','C');           /* the Control Strip control panel: an application carrying CDEV resources */
        strip->creator = FOURCC('s','d','e','v');

        /* Labels: names and colours of the Finder's labels */
        FolderItem *labels = &state->items[5];
        memset(labels, 0, sizeof(FolderItem));
        strncpy(labels->name, "Labels", sizeof(labels->name) - 1);
        labels->isFolder = false;
        labels->fileID = kControlPanelLabelsID;
        labels->parentID = dirID;
        labels->type = FOURCC('c','d','e','v');          /* treated as a control panel: opened through the registry */
        labels->creator = FOURCC('M','A','C','S');

        /* Lay the icons out on the shared grid. */
        state->scrollX = state->scrollY = 0;   /* a fresh layout starts unscrolled */
        for (int i = 0; i < state->itemCount; i++) {
            Point p_ = FW_GridPosition(w, (short)i);
            state->items[i].position.h = p_.h;
            state->items[i].position.v = p_.v;
        }

        FW_DeselectAll(state);

        FINDER_LOG_DEBUG("InitializeFolderContentsEx: populated Control Panels folder with %d items\n",
                         state->itemCount);
        return;
    } else {
        /* Use provided directory ID */
        /* Enumerate directory contents using VFS */
        #define MAX_ITEMS 128
        CatEntry entries[MAX_ITEMS];
        int count = 0;

        FINDER_LOG_DEBUG("InitializeFolderContents: calling VFS_Enumerate\n");

        if (!VFS_Enumerate(vref, state->currentDir, entries, MAX_ITEMS, &count)) {
            FINDER_LOG_DEBUG("InitializeFolderContents: VFS_Enumerate failed\n");
            state->itemCount = 0;
            state->items = NULL;
            return;
        }
        FW_DropHiddenEntries(entries, &count);

        FINDER_LOG_DEBUG("InitializeFolderContents: VFS_Enumerate OK, count=%d\n", count);

        int totalItems = count;
        if (totalItems == 0) {
            state->itemCount = 0;
            state->items = NULL;
            return;
        }

        /* Allocate item array */
        state->items = FW_AllocItems(totalItems);
        if (!state->items) {
            FINDER_LOG_WARN("FW: malloc failed for %d items\n", count);
            state->itemCount = 0;
            return;
        }

        state->itemCount = totalItems;

        /* Convert CatEntry to FolderItem and lay out in grid
         * Grid: 3 columns, spacing 100px horizontal, 90px vertical
         * Start at (80, 30) for margins */
        for (int i = 0; i < count; i++) {
            /* Copy name (ensure null termination) */
            size_t nameLen = strlen(entries[i].name);
            if (nameLen >= 256) nameLen = 255;
            memcpy(state->items[i].name, entries[i].name, nameLen);
            state->items[i].name[nameLen] = '\0';

            /* File system metadata */
            state->items[i].isFolder = (entries[i].kind == kNodeDir);
            state->items[i].size = entries[i].size;
            state->items[i].modTime = entries[i].modTime;
            state->items[i].label = FinderLabel_FromFlagsBits((entries[i].flags >> 1) & 0x07);  /* Finder flags bits 1-3: 0x0E = first label */
            state->items[i].fileID = entries[i].id;
            state->items[i].parentID = entries[i].parent;
            state->items[i].type = entries[i].type;
            state->items[i].isAlias = Finder_IsAliasEntry(&entries[i]);
            state->items[i].creator = entries[i].creator;
        }

        /* Lay the icons out on the shared grid. */
        state->scrollX = state->scrollY = 0;   /* a fresh layout starts unscrolled */
        for (int i = 0; i < state->itemCount; i++) {
            Point p_ = FW_GridPosition(w, (short)i);
            state->items[i].position.h = p_.h;
            state->items[i].position.v = p_.v;
        }

        FW_DeselectAll(state);

        FINDER_LOG_DEBUG("FW: Initialized %d items from VFS\n", count);
    }
}

/* Backward-compatible wrapper for InitializeFolderContentsEx - opens root directory */
void InitializeFolderContents(WindowPtr w, Boolean isTrash) {
    VRefNum vref = VFS_GetBootVRef();
    DirID rootDir = 2;  /* HFS root directory CNID is always 2 */
    InitializeFolderContentsEx(w, isTrash, vref, rootDir);
}

/* Open a folder window for a specific directory */
/* Where a folder's window is now (its frRect, in global coordinates) and its view, written to the folder's catalog record.
 * Called when the window is moved, resized or closed. A window rolled up to its title bar is not a size worth keeping. */
void FolderWindow_SaveBounds(WindowPtr w) {

    if (!w || !IsFolderWindow(w) || !w->strucRgn || !*w->strucRgn || WindowShade_IsShaded(w)) return;
    FolderWindowState* st = NULL;
    for (int i = 0; i < MAX_FOLDER_WINDOWS; i++) if (gFolderWindows[i].window == w) { st = &gFolderWindows[i].state; break; }
    if (!st || !FW_IsRealDir(w, st)) return;
    Rect b = (*w->strucRgn)->rgnBBox;
    VFS_SetFolderWindow(st->vref, st->currentDir, b.top, b.left, b.bottom, b.right, st->viewMode);
}

/* Save where every icon of a folder window is (fdLocation), after a Clean Up or an arrangement. */
static void FW_SaveAllPositions(WindowPtr w, FolderWindowState* st) {
    if (!st || !st->items || !FW_IsRealDir(w, st)) return;
    for (short i = 0; i < st->itemCount; i++) {
        int h = st->items[i].position.h + st->scrollX, v = st->items[i].position.v + st->scrollY;
        if (h == 0 && v == 0) h = 1;                      /* {0,0} would mean "not placed" */
        VFS_SetItemLocation(st->vref, st->items[i].fileID, (int16_t)h, (int16_t)v);
    }
}

/* ---- which folder windows are open ---------------------------------------------------------------------
 * A folder has at most one window, and while it is open its icon is drawn as a silhouette of grey checks. */
WindowPtr FolderWindow_FindOpen(VRefNum vref, DirID dirID) {
    for (int i = 0; i < MAX_FOLDER_WINDOWS; i++)
        if (gFolderWindows[i].window != NULL && gFolderWindows[i].window->refCon != FOURCC('T','R','S','H') &&
            gFolderWindows[i].state.vref == vref && gFolderWindows[i].state.currentDir == dirID)
            return gFolderWindows[i].window;
    return NULL;
}
Boolean FolderWindow_IsOpen(VRefNum vref, DirID dirID) { return FolderWindow_FindOpen(vref, dirID) != NULL; }

/* The Trash is one window. It is found through the window list, since it exists before it has been drawn once. */
WindowPtr FolderWindow_FindTrash(void) {

    for (WindowPtr w = FrontWindow(); w; w = (WindowPtr)((WindowRecord*)w)->nextWindow)
        if (w->visible && w->refCon == FOURCC('T','R','S','H')) return w;
    return NULL;
}
Boolean FolderWindow_IsTrashOpen(void) { return FolderWindow_FindTrash() != NULL; }

WindowPtr FolderWindow_OpenFolder(VRefNum vref, DirID dirID, ConstStr255Param title) {



    FINDER_LOG_DEBUG("FolderWindow_OpenFolder: vref=%d dirID=%d\n", (int)vref, (int)dirID);

    /* Check if a window for this directory is already open — System 7
     * enforces one window per folder. Bring existing window to front. */
    for (int i = 0; i < MAX_FOLDER_WINDOWS; i++) {
        if (gFolderWindows[i].window != NULL &&
            gFolderWindows[i].state.vref == vref &&
            gFolderWindows[i].state.currentDir == dirID) {
            FINDER_LOG_DEBUG("FolderWindow_OpenFolder: Window already open, bringing to front\n");
            SelectWindow(gFolderWindows[i].window);
            return gFolderWindows[i].window;
        }
    }

    /* Where the window goes: where it was last left (the folder's frRect, kept in its catalog record), else cascaded - each
     * new window offsets by 20px so they don't stack directly on top of each other (classic System 7 behavior). */
    static short sCascadeOffset = 0;
    static Rect r;

    Boolean placed = false;
    {
        CatEntry d;
        if (VFS_GetByID(vref, dirID, &d) && d.kind == kNodeDir &&
            d.rectR - d.rectL >= 120 && d.rectB - d.rectT >= 80 &&
            d.rectT >= 20 && d.rectL > -200 && d.rectL < (short)fb_width - 60 && d.rectT < (short)fb_height - 40) {
            r.top = d.rectT; r.left = d.rectL; r.bottom = d.rectB; r.right = d.rectR;
            placed = true;
        }
    }
    if (!placed) {
        r.left = 10 + sCascadeOffset;
        r.top = 80 + sCascadeOffset;
        r.right = 490 + sCascadeOffset;
        r.bottom = 420 + sCascadeOffset;

        /* Advance cascade, wrap before windows go off screen */
        sCascadeOffset += 20;
        if (r.bottom > (short)fb_height - 40 || r.right > (short)fb_width - 40) {
            sCascadeOffset = 0;
        }
    }

    WindowPtr w = NewWindow(NULL, &r, title, true, zoomDocProc, (WindowPtr)-1, true, FOURCC('D','I','S','K'));

    if (!w) {
        FINDER_LOG_DEBUG("FolderWindow_OpenFolder: Failed to create window\n");
        return NULL;
    }

    /* Initialize folder state with specific directory */
    FolderWindowState* state = GetFolderState(w);
    if (!state) {
        /* No folder window slots available — close the empty window and alert */
        FINDER_LOG_WARN("FolderWindow_OpenFolder: No window slots (limit=%d)\n",
                        MAX_FOLDER_WINDOWS);

        DisposeWindow(w);
        SysBeep(10);  /* Audible feedback */
        return NULL;
    }

    /* Override the default initialization with specific directory */
    InitializeFolderContentsEx(w, false, vref, dirID);

    ShowWindow(w);
    SelectWindow(w);

    FINDER_LOG_DEBUG("FolderWindow_OpenFolder: Window created successfully\n");
    return w;
}

/* Icon hit-testing: find icon at point (local window coordinates)
 * Returns index of item or -1 if no hit.
 * Icon rect is 32x32, label is below with 20px left/right padding.
 */
/*
 * FW_LabelRect - where an item's name is drawn, in window-local coordinates.
 *
 * The hit test needs this to know an item was clicked, and the rename gate
 * needs it to know the *name* was clicked rather than the icon, so it is
 * worked out once. The baseline is at iconTop + 40 and the background runs
 * from twelve above it to two below.
 */
static void FW_LabelRect(FolderWindowState* state, short i, Rect* out)
{
    int textWidth, textHeight;
    IconLabel_Measure(state->items[i].name, &textWidth, &textHeight);

    int centerX = state->items[i].position.h + 16;
    out->left   = centerX - (textWidth / 2) - 2;
    out->top    = state->items[i].position.v + 28;
    out->right  = centerX + (textWidth / 2) + 2;
    out->bottom = state->items[i].position.v + 42;
}

static void FW_RedrawNow(WindowPtr w);
/* A click in the list view's scroll bar. The bar is the zinc scroll bar (ZincScrollBar_*) in rows: arrows step one row,
 * the track pages, the thumb drags; the action repeats while the button stays down. */
static void FW_ListBarClick(WindowPtr w, FolderWindowState* s, Point pt) {


    short top = (short)(w->port.portRect.top + kFWInfoH + kListHeaderHeight);
    short visibleRows = (short)((w->port.portRect.bottom - w->port.portRect.top - kFWInfoH - kListHeaderHeight) / kListRowHeight);
    if (visibleRows < 1) visibleRows = 1;
    long maxScroll = s->itemCount > visibleRows ? s->itemCount - visibleRows : 0;
    Rect bar;
    SetRect(&bar, (short)(w->port.portRect.right - kListScrollBarWidth), top, w->port.portRect.right, (short)(w->port.portRect.bottom - kListBarCorner));

    short part = ZincScrollBar_HitTest(&bar, true, s->scrollOffset, maxScroll, visibleRows, s->itemCount, pt);
    if (part == 0) return;
    long startScroll = s->scrollOffset, ratio = ZincScrollBar_DragRatio(&bar, true, maxScroll, visibleRows, s->itemCount);
    Point startPt = pt;
    UInt32 nextAction = 0;
    Boolean first = true;
    s->barPressed = 3; s->barPart = part;

    while ((gCurrentButtons & 1) != 0) {
        ProcessModernInput();
        Point cur; GetMouse(&cur); GlobalToLocalWindow(w, &cur);
        long target = s->scrollOffset;
        if (part == 5) {
            target = startScroll + ((cur.v - startPt.v) * ratio) / 1024;
        } else {
            UInt32 now = TickCount();
            short under = ZincScrollBar_HitTest(&bar, true, s->scrollOffset, maxScroll, visibleRows, s->itemCount, cur);
            s->barPart = (under == part) ? part : 0;
            if (under == part && (first || now >= nextAction)) {
                long step = (part == 1 || part == 2) ? 1 : (visibleRows > 1 ? visibleRows - 1 : 1);
                target = s->scrollOffset + ((part == 1 || part == 3) ? -step : step);
                nextAction = now + (first ? 15 : 3);
                first = false;
            }
        }
        if (target < 0) target = 0;
        if (target > maxScroll) target = maxScroll;
        if (target != s->scrollOffset) { s->scrollOffset = (short)target; FW_RedrawNow(w); }
    }
    s->barPressed = 0; s->barPart = 0;
    FW_RedrawNow(w);
}

/* ---- Outline: folders opened in place in the list view ------------------------------------------------------------------
 * Children sit right below their folder in items[] with depth + 1, so rows, hit testing, selection and scrolling stay index
 * based. A sort or a change of view folds everything back (FW_CollapseAll). */
static void FW_SortSlice(FolderItem* items, short n, short mode) {
    FW_SortByMode(items, n, mode);
}

static void FW_CollapseAll(FolderWindowState* st) {
    if (!st || !st->items) return;
    short keep = 0;
    for (short i = 0; i < st->itemCount; i++) {
        if (st->items[i].depth != 0) continue;
        st->items[i].expanded = false;
        if (keep != i) st->items[keep] = st->items[i];
        keep++;
    }
    st->itemCount = keep;
}

static void FW_Collapse(FolderWindowState* st, short idx) {
    short d = st->items[idx].depth, end = (short)(idx + 1);
    while (end < st->itemCount && st->items[end].depth > d) end++;
    short n = (short)(end - idx - 1);
    for (short i = end; i < st->itemCount; i++) st->items[i - n] = st->items[i];
    st->itemCount = (short)(st->itemCount - n);
    st->items[idx].expanded = false;
}

static void FW_Expand(FolderWindowState* st, short idx) {
    #define FW_OUTLINE_MAX 128
    static CatEntry entries[FW_OUTLINE_MAX];
    int count = 0;
    if (!VFS_Enumerate(st->vref, (DirID)st->items[idx].fileID, entries, FW_OUTLINE_MAX, &count)) return;
    FW_DropHiddenEntries(entries, &count);
    if (count <= 0) { st->items[idx].expanded = true; return; }
    FolderItem* ni = FW_AllocItems((short)(st->itemCount + count));
    if (!ni) return;
    memcpy(ni, st->items, sizeof(FolderItem) * (idx + 1));
    FolderItem* kids = ni + idx + 1;
    for (int i = 0; i < count; i++) {
        size_t nl = strlen(entries[i].name); if (nl >= 256) nl = 255;
        memcpy(kids[i].name, entries[i].name, nl); kids[i].name[nl] = 0;
        kids[i].isFolder = (entries[i].kind == kNodeDir);
        kids[i].size = entries[i].size;
        kids[i].modTime = entries[i].modTime;
        kids[i].label = FinderLabel_FromFlagsBits((entries[i].flags >> 1) & 0x07);
        kids[i].fileID = entries[i].id;
        kids[i].parentID = entries[i].parent;
        kids[i].type = entries[i].type;
        kids[i].creator = entries[i].creator;
        kids[i].isAlias = Finder_IsAliasEntry(&entries[i]);
        kids[i].depth = (short)(st->items[idx].depth + 1);
    }
    FW_SortSlice(kids, (short)count, st->viewMode);
    memcpy(ni + idx + 1 + count, st->items + idx + 1, sizeof(FolderItem) * (st->itemCount - idx - 1));
    ni[idx].expanded = true;
    DisposePtr((Ptr)st->items);
    st->items = ni;
    st->itemCount = (short)(st->itemCount + count);
}

static short FW_IconAtPoint(WindowPtr w, Point localPt) {
    FolderWindowState* state = GetFolderState(w);
    if (!state || !state->items) return -1;

    FINDER_LOG_DEBUG("FW: hit test at local (%d,%d), itemCount=%d, viewMode=%d\n",
                 localPt.h, localPt.v, state->itemCount, state->viewMode);

    /* List view hit testing with scroll offset and scrollbar handling */
    if (state->viewMode >= kViewByName) {
        short top = w->port.portRect.top + kFWInfoH;
        short right = w->port.portRect.right;
        short bottom = w->port.portRect.bottom;
        short contentHeight = bottom - top - kListHeaderHeight;
        short visibleRows = contentHeight / kListRowHeight;
        if (visibleRows < 1) visibleRows = 1;

        /* A click in the scroll bar: arrows step a row, the track pages, the thumb drags (see FW_ListBarClick) */
        if (localPt.h >= right - kListScrollBarWidth && localPt.v >= top + kListHeaderHeight && localPt.v < bottom - kListBarCorner) {
            FW_ListBarClick(w, state, localPt);
            return -1;  /* Scrollbar click, not an item */
        }

        short contentY = localPt.v - top - kListHeaderHeight;

        if (contentY < 0) {
            /* Click in column header area — sort by that column */
            short left = w->port.portRect.left;
            short clickX = localPt.h - left;
            short sortMode = 0;

            /* Which column was clicked: the real Finder's order, Name / Date Modified / Size / Kind / Label */
            if (clickX < FW_ListColX(1))      sortMode = kViewByName;
            else if (clickX < FW_ListColX(2)) sortMode = kViewByDate;
            else if (clickX < FW_ListColX(3)) sortMode = kViewBySize;
            else if (clickX < FW_ListColX(4)) sortMode = kViewByKind;
            else                              sortMode = kViewByLabel;

            if (sortMode > 0) {


                FolderWindow_SortAndArrange(w, sortMode);
                Finder_UpdateViewMenuForWindow(w);
                FINDER_LOG_DEBUG("FW: column header click -> sort mode %d\n", sortMode);
            }
            return -1;
        }

        short rowIndex = (contentY / kListRowHeight) + state->scrollOffset;
        if (rowIndex >= 0 && rowIndex < state->itemCount) {
            /* A click on a folder's disclosure triangle opens or closes it in place */
            if (state->items[rowIndex].isFolder) {
                short triX = (short)(w->port.portRect.left + kListLeftMargin + state->items[rowIndex].depth * kListIndent);
                if (localPt.h >= triX && localPt.h < triX + kListTriW) {
                    if (state->items[rowIndex].expanded) FW_Collapse(state, rowIndex); else FW_Expand(state, rowIndex);
                    PostEvent(updateEvt, (unsigned long)(uintptr_t)w);
                    return -1;
                }
            }
            FINDER_LOG_DEBUG("FW: list hit row %d name='%s'\n", rowIndex, state->items[rowIndex].name);
            return rowIndex;
        }
        return -1;
    }

    /* Icon view hit testing */
    for (short i = 0; i < state->itemCount; i++) {
        /* Icon rect (32x32 centered at position.h+16) */
        Rect iconRect;
        iconRect.left = state->items[i].position.h;
        iconRect.top = state->items[i].position.v;
        iconRect.right = state->items[i].position.h + 32;
        iconRect.bottom = state->items[i].position.v + 32;

        Rect labelRect;
        FW_LabelRect(state, i, &labelRect);

        /* Check if point is in icon or label */
        if ((localPt.h >= iconRect.left && localPt.h < iconRect.right &&
             localPt.v >= iconRect.top && localPt.v < iconRect.bottom) ||
            (localPt.h >= labelRect.left && localPt.h < labelRect.right &&
             localPt.v >= labelRect.top && localPt.v < labelRect.bottom)) {
            FINDER_LOG_DEBUG("FW: hit index %d name='%s'\n", i, state->items[i].name);
            return i;
        }
    }

    return -1;
}

/* Track folder item drag - detects drag threshold and sets drag state
 * Returns true if drag was started, false if click (button released before threshold)
 */
/* A directory a drop can land in: a real folder, not one of the Finder's virtual listings
 * (Control Panels, Applications, the Trash, a font suitcase). */
/* Reloads every open folder window from the volume (a move changed two directories, and a control panel
 * put into Control Panels may change a third). */
static void FW_ReloadAllWindows(void) {
    for (int i = 0; i < MAX_FOLDER_WINDOWS; i++)
        if (gFolderWindows[i].window) FolderWindow_ContentsChanged(gFolderWindows[i].window);
}

static Boolean FW_IsRealDir(WindowPtr w, const FolderWindowState* s) {
    if (!w || !s || w->refCon == FOURCC('T','R','S','H')) return false;
    if ((uint32_t)s->currentDir >= 0x40000000u || (int32_t)s->currentDir <= 0 || s->currentDir == 18) return false;
    return true;
}

/* The folder a window shows, when things can be dropped into it (not the Trash, a suitcase or a special view). */
Boolean FolderWindow_DropTarget(WindowPtr w, VRefNum* vref, DirID* dir) {
    FolderWindowState* s = (w && IsFolderWindow(w)) ? GetFolderState(w) : NULL;
    if (!s || !FW_IsRealDir(w, s)) return false;
    *vref = s->vref; *dir = s->currentDir;
    return true;
}

/* ============================================================================
 * Suitcases: dragging resources out of a suitcase window, and files onto one
 * ========================================================================== */
static Boolean FW_IsSuitcaseDir(DirID d) { return ((uint32_t)d & 0xFF000000u) == kSuitcaseDirTag; }
static FileID FW_SuitcaseFileOf(DirID d) { return (FileID)((uint32_t)d & 0x00FFFFFFu); }

static SuitcaseDest FW_DestOfFile(VRefNum v, FileID f) {
    CatEntry e;
    return VFS_GetByID(v, f, &e) ? Suitcase_DestOfFileType(e.type) : kDestNone;
}

/* The resources selected in a suitcase window (the dragged one too), as resource references. */
static int FW_SuitcaseSelection(const FolderWindowState* st, short dragged, SuitcaseItem* out, int max) {
    static SuitcaseItem all[96];
    FileID f = FW_SuitcaseFileOf(st->currentDir);
    int n = Suitcase_List(st->vref, f, FW_DestOfFile(st->vref, f), all, 96), k = 0;
    for (short i = 0; i < st->itemCount && k < max; i++) {
        if (!st->items[i].selected && i != dragged) continue;
        int idx = (int)(st->items[i].fileID - kSuitcaseDirTag) - 1;
        if (idx >= 0 && idx < n) out[k++] = all[idx];
    }
    return k;
}

/* Says what a suitcase operation did not do, if it did not. */
static void FW_SuitcaseReport(const SuitcaseReport* r) {
    if (r->refused && r->message) Finder_Alert(r->message);
    else if (r->refused) Finder_Alert("Some of those could not be moved.");
}

/* The suitcase a drop at this point lands on: a suitcase window, or a suitcase file's icon in an icon view. 0 if none. */
static FileID FW_SuitcaseUnder(WindowPtr hit, Point cur, VRefNum* vref) {
    FolderWindowState* ts = hit ? GetFolderState(hit) : NULL;
    if (!ts) return 0;
    *vref = ts->vref;
    if (FW_IsSuitcaseDir(ts->currentDir)) return FW_SuitcaseFileOf(ts->currentDir);
    if (ts->items && ts->viewMode <= kViewByIcon) {
        Point lp = cur; GlobalToLocalWindow(hit, &lp);
        short over = FW_IconAtPoint(hit, lp);
        if (over >= 0 && !ts->items[over].isFolder && !ts->items[over].selected && Suitcase_DestOfFileType(ts->items[over].type) != kDestNone)
            return ts->items[over].fileID;
    }
    return 0;
}

/* A drag out of a suitcase window ended at cur. */
static void FW_SuitcaseDragEnd(WindowPtr w, FolderWindowState* state, short itemIndex, Point cur) {
    static SuitcaseItem sel[96];
    int n = FW_SuitcaseSelection(state, itemIndex, sel, 96);
    FileID src = FW_SuitcaseFileOf(state->currentDir);
    SuitcaseDest sd = FW_DestOfFile(state->vref, src);
    SuitcaseReport rep = {0};
    if (!n) return;
    if (Desktop_IsOverTrash(cur)) {
        int gone = Suitcase_Remove(state->vref, src, sd, sel, n);
        if (!gone) Finder_Alert("Those can only be taken out of the System file that is in use.");
        FW_ReloadAllWindows();
        return;
    }
    WindowPtr hit = NULL;
    if (FindWindow(cur, &hit) != inContent || !hit || !IsFolderWindow(hit) || hit == w) return;
    VRefNum dv = 0; FileID dst = FW_SuitcaseUnder(hit, cur, &dv);
    if (dst) {
        Suitcase_Transfer(state->vref, src, sd, sel, n, dv, dst, FW_DestOfFile(dv, dst), true, &rep);
    } else {
        FolderWindowState* ts = GetFolderState(hit);
        if (!ts || !FW_IsRealDir(hit, ts)) return;
        DirID into = ts->currentDir;
        Point lp = cur; GlobalToLocalWindow(hit, &lp);
        short over = ts->items && ts->viewMode <= kViewByIcon ? FW_IconAtPoint(hit, lp) : -1;
        if (over >= 0 && ts->items[over].isFolder) into = (DirID)ts->items[over].fileID;
        Suitcase_ExtractTo(state->vref, src, sd, sel, n, ts->vref, into, true, &rep);
    }
    FW_SuitcaseReport(&rep);
    FW_ReloadAllWindows();
}

/* Files dragged from an ordinary folder window onto a suitcase (its window or its icon): the resources of any suitcase among them go in. */
static Boolean FW_DropOnSuitcase(WindowPtr w, FolderWindowState* state, short itemIndex, Point cur, WindowPtr hit) {
    static SuitcaseItem have[96];
    VRefNum dv = 0; FileID dst = FW_SuitcaseUnder(hit, cur, &dv);
    if (!dst || FW_IsSuitcaseDir(state->currentDir)) return false;
    SuitcaseDest dd = FW_DestOfFile(dv, dst);
    SuitcaseReport all = {0};
    (void)w;
    for (short i = 0; i < state->itemCount; i++) {
        FolderItem* it = &state->items[i];
        if (!it->selected && i != itemIndex) continue;
        SuitcaseDest sd = Suitcase_DestOfFileType(it->type);
        if (sd == kDestNone || (state->vref == dv && it->fileID == dst)) continue;
        int n = Suitcase_List(state->vref, it->fileID, sd, have, 96);
        SuitcaseReport r = {0};
        Suitcase_Transfer(state->vref, it->fileID, sd, have, n, dv, dst, dd, false, &r);
        all.accepted += r.accepted; all.renumbered += r.renumbered; all.refused += r.refused;
        if (!all.message) all.message = r.message;
    }
    FW_SuitcaseReport(&all);
    FW_ReloadAllWindows();
    return true;
}



/*
 * FW_MoveSelectionTo - drag and drop between folders: move what was dragged (the whole selection when
 * the dragged icon is part of it) into targetDir. A name already there is made unique, as the Finder
 * does for a drop on the desktop; a folder is never moved into itself. Returns how many items moved.
 */
/* The System Folder's own directory? (the "System Folder" directly under the volume root) */
static Boolean FW_IsSystemFolderDir(VRefNum vref, DirID dir) {

    CatEntry e;
    return VFS_GetByID(vref, (FileID)dir, &e) && e.parent == 2 && strcmp(e.name, "System Folder") == 0;
}

static int FW_MoveSelectionTo(FolderWindowState* state, short draggedIndex, DirID targetDir) {



    if (!state || !state->items || targetDir == state->currentDir) return 0;
    Boolean dragSelected = state->items[draggedIndex].selected;
    int moved = 0;

    /* Things with a proper home dropped on the System Folder: control panels belong in Control Panels,
     * fonts and font suitcases in Fonts. Ask, once per kind for the whole drop, whether to put them
     * there for the user. Cancel leaves them where they were. */
    typedef struct { uint32_t types[4]; const char* folder; const char* what; } Placement;
    static const Placement kPlacements[] = {
        { { FOURCC('c','d','e','v'), FOURCC('A','P','P','C'), 0, 0 },  "Control Panels", "a control panel, and control panels" },
        { { FOURCC('F','F','I','L'), 0, 0, 0 },       "Fonts",          "a font suitcase, and font suitcases" },
        { { FOURCC('L','W','F','N'), FOURCC('t','f','i','l'), 0, 0 },  "Fonts",          "a font, and fonts" },
        { { FOURCC('s','d','e','v'), 0, 0, 0 },       "Control Strip Modules", "a Control Strip module, and Control Strip modules" },
    };
    enum { kNumPlacements = sizeof kPlacements / sizeof kPlacements[0] };
    DirID placeDir[kNumPlacements] = {0}; Boolean asked[kNumPlacements] = {false}, accepted[kNumPlacements] = {false};
    Boolean toSystemFolder = FW_IsSystemFolderDir(state->vref, targetDir);
    if (toSystemFolder) {
        for (int k = 0; k < kNumPlacements; k++) {
            CatEntry f;
            if (VFS_Lookup(state->vref, targetDir, kPlacements[k].folder, &f) && f.kind == kNodeDir) placeDir[k] = (DirID)f.id;
        }
    }

    for (short i = 0; i < state->itemCount; i++) {
        FolderItem* it = &state->items[i];
        if (!(i == draggedIndex || (dragSelected && it->selected))) continue;
        DirID dest = targetDir;
        if (toSystemFolder) {
            for (int k = 0; k < kNumPlacements; k++) {
                Boolean mine = false;
                for (int t = 0; t < 4 && kPlacements[k].types[t]; t++) if (it->type == kPlacements[k].types[t]) mine = true;
                if (!mine || !placeDir[k]) continue;
                if (!asked[k]) {
                    asked[k] = true;
                    char msg[240];
                    snprintf(msg, sizeof msg, "\"%s\" is %s belong in the %s folder. Would you like me to put it there for you?",
                             it->name, kPlacements[k].what, kPlacements[k].folder);
                    accepted[k] = Finder_Confirm(msg, "OK", "Cancel");
                }
                if (accepted[k]) dest = placeDir[k]; else dest = 0;   /* Cancel: leave it where it was */
                break;
            }
            if (!dest) continue;
        }
        char unique[64]; const char* newName = NULL;
        CatEntry clash;
        if (VFS_Lookup(state->vref, dest, it->name, &clash)) {
            if (!VFS_GenerateUniqueName(state->vref, dest, it->name, unique)) continue;
            newName = unique;
        }
        if (VFS_Move(state->vref, state->currentDir, it->fileID, dest, newName)) {
            moved++;
            if (it->type == FOURCC('s','d','e','v')) {  ControlStrip_ModuleDropped(newName ? newName : it->name); }   /* load it now */
        }
    }
    return moved;
}

static Boolean TrackFolderItemDrag(WindowPtr w, FolderWindowState* state, short itemIndex, Point startGlobal) {
    if (!w || !state || itemIndex < 0 || itemIndex >= state->itemCount) {
        return false;
    }

    FINDER_LOG_DEBUG("FW: TrackFolderItemDrag: item %d '%s' from global (%d,%d)\n",
                 itemIndex, state->items[itemIndex].name, startGlobal.h, startGlobal.v);

    /* Ensure window port is set for GetMouse calls */
    GrafPtr savePort;
    GetPort(&savePort);
    SetPort((GrafPtr)w);

    /* Wait for drag threshold or button release */
    Point cur;


    while ((gCurrentButtons & 1) != 0) {
        ProcessModernInput();  /* Update gCurrentButtons */
        GetMouse(&cur);  /* Returns global coordinates */
        FINDER_LOG_DEBUG("FW: Threshold check - GetMouse returned cur=(%d,%d) (global)\n", cur.h, cur.v);

        /* Check if we've exceeded drag threshold */
        int dx = cur.h - startGlobal.h;
        int dy = cur.v - startGlobal.v;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;

        if (dx >= kDragThreshold || dy >= kDragThreshold) {
            /* Threshold exceeded - start drag */
            FINDER_LOG_DEBUG("FW: Drag threshold exceeded: delta=(%d,%d)\n",
                         cur.h - startGlobal.h, cur.v - startGlobal.v);

            state->isDragging = true;
            state->draggingIndex = itemIndex;
            state->dragStartGlobal = startGlobal;

            FINDER_LOG_DEBUG("FW: DRAG STARTED: item='%s' fileID=%d vref=%d dir=%d\n",
                         state->items[itemIndex].name,
                         state->items[itemIndex].fileID,
                         state->vref,
                         state->currentDir);

            /* Calculate ghost rect from item position (32x32 icon) */
            FolderItem* item = &state->items[itemIndex];

            FINDER_LOG_DEBUG("FW: Item '%s' position (local) = (%d,%d)\n",
                         item->name, item->position.h, item->position.v);
            FINDER_LOG_DEBUG("FW: Window bounds (global) = (%d,%d,%d,%d)\n",
                         w->port.portBits.bounds.left, w->port.portBits.bounds.top,
                         w->port.portBits.bounds.right, w->port.portBits.bounds.bottom);

            Rect ghost;
            ghost.left = item->position.h;
            ghost.top = item->position.v;
            ghost.right = ghost.left + 32;
            ghost.bottom = ghost.top + 32;

            FINDER_LOG_DEBUG("FW: Ghost rect BEFORE LocalToGlobal (local) = (%d,%d,%d,%d)\n",
                         ghost.left, ghost.top, ghost.right, ghost.bottom);

            /* Convert to global coordinates */
            Point topLeft, botRight;
            topLeft.h = ghost.left;
            topLeft.v = ghost.top;
            botRight.h = ghost.right;
            botRight.v = ghost.bottom;

            FINDER_LOG_DEBUG("FW: topLeft BEFORE L2G: h=%d v=%d\n", topLeft.h, topLeft.v);
            FINDER_LOG_DEBUG("FW: portBits.bounds: left=%d top=%d\n",
                         w->port.portBits.bounds.left, w->port.portBits.bounds.top);

            LocalToGlobal(&topLeft);
            LocalToGlobal(&botRight);

            FINDER_LOG_DEBUG("FW: topLeft AFTER L2G: h=%d v=%d\n", topLeft.h, topLeft.v);

            ghost.left = topLeft.h;
            ghost.top = topLeft.v;
            ghost.right = botRight.h;
            ghost.bottom = botRight.v;

            FINDER_LOG_DEBUG("FW: Ghost rect AFTER LocalToGlobal (global) X=%d-%d Y=%d-%d\n",
                         ghost.left, ghost.right, ghost.top, ghost.bottom);

            /* Add padding like desktop (left -20, right +20, bottom +16) */
            ghost.left -= 20;
            ghost.right += 20;
            ghost.bottom += 16;

            FINDER_LOG_DEBUG("FW: Ghost rect with padding (global) X=%d-%d Y=%d-%d\n",
                         ghost.left, ghost.right, ghost.top, ghost.bottom);

            /* Switch to screen port for XOR ghost drawing - we need GetMouse to return global coords */
            GrafPort screenDragPort;
            OpenPort(&screenDragPort);
            screenDragPort.portBits = qd.screenBits;
            screenDragPort.portRect = qd.screenBits.bounds;
            SetPort(&screenDragPort);
            ClipRect(&qd.screenBits.bounds);

            /* Show initial ghost */

            Desktop_GhostShowAt(&ghost);
            FINDER_LOG_DEBUG("FW: Ghost visible, entering drag loop\n");

            /* Track drag with visual feedback */
            Point lastPos = cur;  /* cur is already in global coords from threshold check */
            FINDER_LOG_DEBUG("FW: Starting drag loop, lastPos=(%d,%d) in GLOBAL coords\n", lastPos.h, lastPos.v);
            while ((gCurrentButtons & 1) != 0) {
                ProcessModernInput();  /* Update gCurrentButtons */
                /* GetMouse reports global screen coordinates - the same as
                 * the threshold loop above assumes. This converted the result
                 * local-to-global a second time, adding the window's origin to
                 * a figure that already included it, so every drop landed
                 * about (11,101) down and right of where it was made. Drops
                 * near the bottom or right of a window fell outside it and
                 * were taken for drops on the desktop, which quietly created
                 * an alias there instead of moving the icon. */
                GetMouse(&cur);
                FINDER_LOG_DEBUG("FW: GetMouse returned global cur=(%d,%d)\n", cur.h, cur.v);

                /* Update ghost position if mouse moved */
                if (cur.h != lastPos.h || cur.v != lastPos.v) {

                    FINDER_LOG_DEBUG("FW: Mouse moved, offsetting ghost by (%d,%d)\n",
                                 cur.h - lastPos.h, cur.v - lastPos.v);
                    OffsetRect(&ghost, cur.h - lastPos.h, cur.v - lastPos.v);
                    Desktop_GhostShowAt(&ghost);
                    lastPos = cur;
                }
            }

            /* Erase ghost before processing drop */

            Desktop_GhostEraseIf();

            /* Restore port */
            SetPort((GrafPtr)w);

            FINDER_LOG_DEBUG("FW: Drag ended at global (%d,%d)\n", cur.h, cur.v);

            /* Phase 4: Check for drop-to-trash first */
            if (FW_IsSuitcaseDir(state->currentDir)) {
                FW_SuitcaseDragEnd(w, state, itemIndex, cur);       /* the items are resources, not files: nothing below applies */
            } else if (Desktop_IsOverTrash(cur)) {
                FINDER_LOG_DEBUG("FW: DROP TO TRASH detected - moving '%s' to Trash\n",
                             item->name);

                /* Move to Trash (not permanent delete) — matches System 7 behavior */

                bool moved = Trash_MoveNode(state->vref, state->currentDir, item->fileID);

                if (moved) {
                    FINDER_LOG_DEBUG("FW: Moved to Trash successfully\n");

                    /* Record for Undo */

                    Finder_RecordTrashUndo(state->vref, state->currentDir, item->fileID);

                    /* Say the folder changed and let the one refresh handle
                     * it - this was a fourth place patching items[] by hand. */
                    FolderWindow_ContentsChanged(w);

                    Desktop_RefreshTrashIcon();
                } else {
                    FINDER_LOG_DEBUG("FW: ERROR: Trash_MoveNode failed\n");
                }
            } else {
                /* Phase 3: Check for drop-to-desktop and create alias */
                WindowPtr hitWindow = NULL;
                short partCode = FindWindow(cur, &hitWindow);

                if (partCode == inContent && hitWindow && IsFolderWindow(hitWindow) && FW_DropOnSuitcase(w, state, itemIndex, cur, hitWindow)) {
                    /* dropped on a suitcase: its resources went in (or were refused, with the reason) */
                } else if (partCode == inDesk) {
                    /* Dropped on desktop - create alias */
                    Boolean isFolder = item->isFolder;

                    FINDER_LOG_DEBUG("FW: DROP TO DESKTOP detected - moving '%s' to the Desktop Folder\n", item->name);

                    /* The desktop is the volume's Desktop Folder: the item moves
                     * there (it used to leave the original and put an alias on
                     * the desktop, which is what the Option key is for). */

                    OSErr err = Desktop_AcceptDroppedItem(state->vref, state->currentDir, item->fileID,
                                                          item->name, cur, isFolder,
                                                          item->type, item->creator);

                    if (err == noErr) {
                        FolderWindow_ContentsChanged(w);   /* the item is gone from this folder */
                    } else {
                        FINDER_LOG_DEBUG("FW: ERROR: moving to the desktop failed with error %d\n", err);
                    }
                } else if (partCode == inContent && hitWindow && IsFolderWindow(hitWindow) &&
                           (hitWindow != w || (state->viewMode <= kViewByIcon &&
                                               ({ Point lp = cur;  GlobalToLocalWindow(w, &lp);
                                                  short h = FW_IconAtPoint(w, lp); h >= 0 && h != itemIndex && state->items[h].isFolder; })))) {
                    /* Dropped on another folder window (into that folder), or on a folder icon: move the items there */
                    FolderWindowState* ts = GetFolderState(hitWindow);
                    DirID targetDir = 0;

                    Point lp = cur; GlobalToLocalWindow(hitWindow, &lp);
                    short over = (ts && ts->items && ts->viewMode <= kViewByIcon) ? FW_IconAtPoint(hitWindow, lp) : -1;
                    if (over >= 0 && ts->items[over].isFolder && !(hitWindow == w && ts->items[over].selected))
                        targetDir = (DirID)ts->items[over].fileID;                 /* onto a folder icon */
                    else if (hitWindow != w && FW_IsRealDir(hitWindow, ts))
                        targetDir = ts->currentDir;                                /* into the folder that window shows */
                    if (targetDir && ts->vref == state->vref && targetDir != state->currentDir) {
                        int n = FW_MoveSelectionTo(state, itemIndex, targetDir);
                        FINDER_LOG_DEBUG("FW: DROP INTO folder %d: moved %d item(s)\n", (int)targetDir, n);
                        if (n) FW_ReloadAllWindows();             /* every window showing a folder that changed */
                    }
                } else if (hitWindow == w && state->viewMode <= kViewByIcon) {
                    /* Dropped within the same folder window in icon view: spatial placement. The icons keep the offset they were
                     * dragged by - every selected icon moves by the same amount, wherever it is dropped, no grid - and each new
                     * place is written to its catalog record (fdLocation), so the folder is as it was left next time. */
                    short dh = (short)(cur.h - state->dragStartGlobal.h), dv = (short)(cur.v - state->dragStartGlobal.v);
                    short maxH = (short)(w->port.portRect.right - w->port.portRect.left - 40);
                    short minV = (short)(kFWInfoH + 2);
                    for (short k = 0; k < state->itemCount; k++) {
                        FolderItem* it = &state->items[k];
                        if (!it->selected && k != itemIndex) continue;
                        short nh = (short)(it->position.h + dh), nv = (short)(it->position.v + dv);
                        if (nh < 0) nh = 0;
                        if (nh > maxH) nh = maxH;
                        if (nv < minV) nv = minV;
                        it->position.h = nh; it->position.v = nv;
                    }
                    FW_SaveAllPositions(w, state);
                    FINDER_LOG_DEBUG("FW: icons placed by (%d,%d) and saved\n", dh, dv);
                    {   /* clear the icon area first, or the old places keep their labels' remnants */
                        Rect area = w->port.portRect; area.top += kFWInfoH;
                        if (FW_HasBars(state)) { area.right -= kFWBarW; area.bottom -= kFWBarW; }
                        EraseRect(&area);
                    }
                    FW_RedrawNow(w);
                } else {
                    FINDER_LOG_DEBUG("FW: Dropped over other window (partCode=%d) - no action\n", partCode);
                }
            }

            /* Clear drag state */
            state->isDragging = false;
            state->draggingIndex = -1;

            SetPort(savePort);
            return true;  /* Drag occurred */
        }
    }

    /* Button released before threshold - treat as click */
    FINDER_LOG_DEBUG("FW: Button released before threshold - treating as click\n");
    SetPort(savePort);
    return false;
}

/* Handle click in folder window - called from EventDispatcher
 * Point is in GLOBAL coordinates, isDoubleClick from event system
 */

/* ============================================================================
 * Scroll bars (icon view)
 *
 * The zinc scroll bars (ScrollbarControls.c) are drawn and hit-tested without
 * control records: the window owns the scroll position. Scrolling moves every
 * item's stored position, which is why nothing else here needed to learn about it.
 * A bar with nothing to scroll is drawn disabled.
 * ============================================================================ */


static Boolean FW_HasBars(const FolderWindowState* s) { return s && s->viewMode <= kViewByIcon; }

/* "123K", "4.5 MB", or for small selections "512 bytes". */
static void FW_FormatSize(char* out, size_t n, uint64_t bytes, Boolean allowBytes) {
    if (allowBytes && bytes < 1024) {
        snprintf(out, n, "%u bytes", (unsigned)bytes);
    } else if (bytes < 1048576) {
        snprintf(out, n, "%uK", (unsigned)(bytes / 1024));
    } else {
        unsigned mb10 = (unsigned)((bytes * 10 + 524288) / 1048576);
        snprintf(out, n, "%u.%u MB", mb10 / 10, mb10 % 10);
    }
}

typedef struct {
    Rect vbar, hbar;
    long viewW, viewH;          /* the visible icon area: from the window origin to the bars/status */
    long contentW, contentH;    /* the whole icon area, from the same origin */
    long maxX, maxY;            /* how far each way it can scroll */
} FWScrollInfo;

static void FW_ScrollInfo(WindowPtr w, const FolderWindowState* s, FWScrollInfo* in) {
    short W = w->port.portRect.right, H = w->port.portRect.bottom;
    /* The resize box is the art's corner: 21 columns by 19 rows of the content's bottom-right. The bars stop short of it. */
    SetRect(&in->vbar, (short)(W - kFWBarW), kFWInfoH, W, (short)(H - 19));
    SetRect(&in->hbar, 0, (short)(H - kFWBarW), (short)(W - 21), H);
    in->viewW = W - kFWBarW;
    in->viewH = H - kFWBarW;

    long mw = 0, mh = 0;
    for (short i = 0; i < s->itemCount; i++) {
        long r = (long)s->items[i].position.h + s->scrollX + kFWIconWidth;
        long b = (long)s->items[i].position.v + s->scrollY + kFWIconHeight;
        if (r > mw) mw = r;
        if (b > mh) mh = b;
    }
    in->contentW = s->itemCount ? mw + kFWSpacingH : 0;
    in->contentH = s->itemCount ? mh + kFWSpacingV : 0;
    in->maxX = in->contentW > in->viewW ? in->contentW - in->viewW : 0;
    in->maxY = in->contentH > in->viewH ? in->contentH - in->viewH : 0;
}

static void FW_RedrawNow(WindowPtr w) {

    FolderWindow_Draw(w);
}

/* Scroll to (x, y), clamped to the range, by shifting the items. */
static void FW_ScrollTo(WindowPtr w, FolderWindowState* s, long x, long y) {
    FWScrollInfo in;
    FW_ScrollInfo(w, s, &in);
    if (x < 0) x = 0;
    if (x > in.maxX) x = in.maxX;
    if (y < 0) y = 0;
    if (y > in.maxY) y = in.maxY;
    long dx = x - s->scrollX, dy = y - s->scrollY;
    if (!dx && !dy) return;
    for (short i = 0; i < s->itemCount; i++) {
        s->items[i].position.h = (short)(s->items[i].position.h - dx);
        s->items[i].position.v = (short)(s->items[i].position.v - dy);
    }
    s->scrollX = (short)x;
    s->scrollY = (short)y;
    FW_RedrawNow(w);
}

static void FW_DrawBars(WindowPtr w, FolderWindowState* s) {
    FWScrollInfo in;
    FW_ScrollInfo(w, s, &in);
    short pv = s->barPressed == 1 ? s->barPart : 0, ph = s->barPressed == 2 ? s->barPart : 0;
    ZincScrollBar_Draw((GrafPtr)w, &in.vbar, true,  s->scrollY, in.maxY, in.viewH, in.contentH, pv);
    ZincScrollBar_Draw((GrafPtr)w, &in.hbar, false, s->scrollX, in.maxX, in.viewW, in.contentW, ph);
}

/* A click in a scroll bar: arrows step, the track pages, the thumb drags; the
 * action repeats while the button stays down. Returns true if the click was in a bar. */
static Boolean FW_HandleBarClick(WindowPtr w, FolderWindowState* s, Point pt) {
    if (!FW_HasBars(s)) return false;

    FWScrollInfo in;
    FW_ScrollInfo(w, s, &in);
    Boolean vertical;
    if (PtInRect(pt, &in.vbar)) vertical = true;
    else if (PtInRect(pt, &in.hbar)) vertical = false;
    else return false;

    const Rect* bar = vertical ? &in.vbar : &in.hbar;
    long maxScroll = vertical ? in.maxY : in.maxX;
    long view = vertical ? in.viewH : in.viewW;
    long content = vertical ? in.contentH : in.contentW;
    long scroll = vertical ? s->scrollY : s->scrollX;

    short part = ZincScrollBar_HitTest(bar, vertical, scroll, maxScroll, view, content, pt);
    if (part == 0) return true;                       /* nothing to scroll: the click is still the bar's */


    long startScroll = scroll;
    long ratio = ZincScrollBar_DragRatio(bar, vertical, maxScroll, view, content);
    Point startPt = pt;
    UInt32 nextAction = 0;
    Boolean first = true;

    s->barPressed = vertical ? 1 : 2;
    s->barPart = part;

    while ((gCurrentButtons & 1) != 0) {
        ProcessModernInput();
        Point cur;
        GetMouse(&cur);

        GlobalToLocalWindow(w, &cur);

        FW_ScrollInfo(w, s, &in);
        maxScroll = vertical ? in.maxY : in.maxX;
        scroll = vertical ? s->scrollY : s->scrollX;
        long target = scroll;

        if (part == 5) {                               /* dragging the thumb */
            long travel = vertical ? (cur.v - startPt.v) : (cur.h - startPt.h);
            target = startScroll + travel * ratio / 1024;
        } else {
            UInt32 now = TickCount();
            short under = ZincScrollBar_HitTest(bar, vertical, scroll, maxScroll, view, content, cur);
            s->barPart = (under == part) ? part : 0;
            if (under == part && (first || now >= nextAction)) {
                long step = (part == 1 || part == 2) ? 16 : (view > 32 ? view - 16 : view);
                target = scroll + ((part == 1 || part == 3) ? -step : step);
                nextAction = now + (first ? 15 : 3);   /* a pause, then a steady repeat */
                first = false;
            }
        }
        if (target != scroll) {
            if (vertical) FW_ScrollTo(w, s, s->scrollX, target); else FW_ScrollTo(w, s, target, s->scrollY);
        } else if (part != 5) {
            FW_DrawBars(w, s);
        }
    }

    s->barPressed = 0;
    s->barPart = 0;
    FW_RedrawNow(w);
    return true;
}

Boolean HandleFolderWindowClick(WindowPtr w, EventRecord *ev, Boolean isDoubleClick) {
    if (!w || !ev) return false;

    FolderWindowState* state = GetFolderState(w);
    if (!state) return false;

    /* Convert global mouse to local window coordinates
     *
     * CRITICAL: With Direct Framebuffer approach, GlobalToLocal is a no-op.
     * Use GlobalToLocalWindow which uses contRgn for actual conversion.
     */
    Point localPt = ev->where;  /* Start with global coords */

    GlobalToLocalWindow(w, &localPt);

    GrafPtr savePort;
    GetPort(&savePort);
    SetPort((GrafPtr)w);

    FINDER_LOG_DEBUG("FW: down at (global %d,%d) local (%d,%d) dbl=%d\n",
                 ev->where.h, ev->where.v, localPt.h, localPt.v, isDoubleClick);

    /* The scroll bars come first */
    if (FW_HandleBarClick(w, state, localPt)) {
        SetPort(savePort);
        return true;
    }

    /* The info header across the top does nothing when clicked */
    if (localPt.v < w->port.portRect.top + kFWInfoH) {
        SetPort(savePort);
        return true;
    }

    /* Hit test against icons */
    short hitIndex = FW_IconAtPoint(w, localPt);

    if (hitIndex == -1) {
        /* Clicked empty space - deselect all */
        if (FW_AnchorIndex(state) >= 0) {
            FINDER_LOG_DEBUG("FW: deselect (empty click)\n");
            FW_DeselectAll(state);
            PostEvent(updateEvt, (unsigned long)(uintptr_t)w);
        }
        FINDER_LOG_DEBUG("FW: empty click - clearing lastClickIndex (was %d)\n", state->lastClickIndex);
        state->lastClickIndex = -1;
        SetPort(savePort);
        return true;
    }

    /* Check for Shift key modifier for multi-select */
    Boolean shiftHeld = (ev->modifiers & 0x0200) != 0;  /* shiftKey */

    /* Clicked an icon */
    UInt32 currentTime = TickCount();
    UInt32 timeSinceLast = currentTime - state->lastClickTime;
    Boolean isSameIcon = (hitIndex == state->lastClickIndex);
    Boolean withinDblTime = (timeSinceLast <= GetDblTime());

    /* Check if this could potentially be a double-click based on timing and position
     * Note: We check this BEFORE isDoubleClick flag because we need to handle
     * the second click of a double-click specially */
    Boolean couldBeDoubleClick = isSameIcon && withinDblTime;
    /* Timing and icon decide it. Also requiring the event system's click-count flag meant a
     * double-click only opened an item if that flag happened to be set - and it is not set
     * reliably (the desktop already ignores it for the same reason), so the second click was
     * treated as "waiting for confirmation" that never came. */
    Boolean isRealDoubleClick = couldBeDoubleClick || (isSameIcon && isDoubleClick);

    FINDER_LOG_DEBUG("FW: hit index %d, same=%d, dt=%d, threshold=%d, couldBeDbl=%d, realDbl=%d\n",
                 hitIndex, isSameIcon, (int)timeSinceLast, (int)GetDblTime(), couldBeDoubleClick, isRealDoubleClick);

    if (isRealDoubleClick) {
        /* DOUBLE-CLICK on same icon: open it */
        FINDER_LOG_DEBUG("FW: OPEN_FOLDER \"%s\"\n", state->items[hitIndex].name);

        FolderWindow_OpenItem(w, state, state->items[hitIndex].name,
                              state->items[hitIndex].type,
                              state->items[hitIndex].fileID,
                              state->items[hitIndex].isFolder);

        /* Clear double-click tracking */
        state->lastClickIndex = -1;
        state->lastClickTime = 0;
    } else if (couldBeDoubleClick && !isDoubleClick) {
        /* This is potentially the second click of a double-click but the event
         * system hasn't flagged it as a double-click yet. Just select and track timing. */
        FINDER_LOG_DEBUG("FW: potential double-click (waiting for confirmation), selecting icon %d shift=%d\n", hitIndex, shiftHeld);

        short oldSel = FW_AnchorIndex(state);
        FW_SetAnchor(state, hitIndex);
        state->lastClickIndex = hitIndex;
        state->lastClickTime = currentTime;

        /* Update multi-selection array */
        {
            if (shiftHeld) {
                /* Shift-click: toggle this item's selection */
                state->items[hitIndex].selected = !state->items[hitIndex].selected;
            } else {
                /* Normal click: select only this item */
                for (short i = 0; i < state->itemCount; i++)
                    state->items[i].selected = (i == hitIndex);
            }
        }

        if (oldSel != hitIndex) {
            PostEvent(updateEvt, (unsigned long)(uintptr_t)w);
        }
    } else {
        /* SINGLE-CLICK: Track for potential drag, or select if just a click */
        FINDER_LOG_DEBUG("FW: single-click on icon %d, tracking for drag...\n", hitIndex);

        /* Call drag tracking - this will wait for threshold or button release */
        Boolean wasDrag = TrackFolderItemDrag(w, state, hitIndex, ev->where);

        if (!wasDrag) {
            /* No drag occurred - treat as normal click/selection */
            short oldSel = FW_AnchorIndex(state);
            FW_SetAnchor(state, hitIndex);
            state->lastClickIndex = hitIndex;
            state->lastClickTime = currentTime;

            /* Update multi-selection array */
            {
                if (shiftHeld) {
                    /* Shift-click: toggle this item, keep others */
                    state->items[hitIndex].selected = !state->items[hitIndex].selected;
                } else {
                    /* Normal click: select only this item */
                    for (short i = 0; i < state->itemCount; i++)
                        state->items[i].selected = (i == hitIndex);
                }
            }

            FINDER_LOG_DEBUG("FW: select %d -> %d, shift=%d, SET lastClickIndex=%d, lastClickTime=%lu\n",
                         oldSel, hitIndex, shiftHeld, hitIndex, (unsigned long)currentTime);

            /* A slow re-click on an already-selected item begins a rename -
             * but only when the click is on the name. System 7 renames from
             * the name, not the icon, and without that distinction any second
             * click anywhere on a selected item started a rename, which is
             * not what clicking an icon you have already selected should do. */
            Rect nameRect;
            FW_LabelRect(state, hitIndex, &nameRect);
            Boolean onName = (localPt.h >= nameRect.left && localPt.h < nameRect.right &&
                              localPt.v >= nameRect.top  && localPt.v < nameRect.bottom);

            if (oldSel == hitIndex && !shiftHeld && onName) {

                FolderWindow_RenameItem(w, hitIndex);
            } else {
                PostEvent(updateEvt, (unsigned long)(uintptr_t)w);
            }
        } else {
            /* Drag occurred - selection/timing was handled by drag tracking */
            FINDER_LOG_DEBUG("FW: drag completed, NOT setting lastClick values\n");
        }
    }

    SetPort(savePort);
    return true;
}

/* Safe folder window drawing with ghost integration
 * Called from EventDispatcher HandleUpdate when window is a folder window
 */
static bool FolderWindow_EnsureIconSystemInitialized(void) {
    static bool sIconInitAttempted = false;
    static bool sIconInitResult = false;

    if (!sIconInitAttempted) {
        sIconInitResult = Icon_Init();
        sIconInitAttempted = true;
    }
    return sIconInitResult;
}

/*
 * Format a file size in bytes into a human-readable string (K or MB).
 * System 7 Finder shows: folders as "--", small files as "xK", large as "x.x MB"
 */
static void FormatFileSize(uint32_t size, char* buf, [[maybe_unused]] int bufLen) {
    if (size == 0) {
        /* Folders or empty files */
        buf[0] = '-'; buf[1] = '-'; buf[2] = '\0';
        return;
    }

    if (size < 1024) {
        /* Show as 1K minimum (Finder convention) */
        buf[0] = '1'; buf[1] = 'K'; buf[2] = '\0';
    } else if (size < 1048576) {
        /* Show as xK */
        uint32_t kb = (size + 1023) / 1024;  /* Round up */
        int pos = 0;
        if (kb >= 100) { buf[pos++] = '0' + (kb / 100) % 10; }
        if (kb >= 10) { buf[pos++] = '0' + (kb / 10) % 10; }
        buf[pos++] = '0' + kb % 10;
        buf[pos++] = 'K';
        buf[pos] = '\0';
    } else {
        /* Show as x.x MB */
        uint32_t mb10 = (uint32_t)(((uint64_t)size * 10 + 524288) / 1048576);
        uint32_t whole = mb10 / 10;
        uint32_t frac = mb10 % 10;
        int pos = 0;
        if (whole >= 100) { buf[pos++] = '0' + (whole / 100) % 10; }
        if (whole >= 10) { buf[pos++] = '0' + (whole / 10) % 10; }
        buf[pos++] = '0' + whole % 10;
        buf[pos++] = '.';
        buf[pos++] = '0' + frac;
        buf[pos++] = ' ';
        buf[pos++] = 'M';
        buf[pos++] = 'B';
        buf[pos] = '\0';
    }
}

/*
 * GetLabelName - Return the System 7 Finder label name for a label index (0-7).
 * These match the default labels in the Labels control panel.
 */
static const char* GetLabelName(short label) {
    return FinderLabel_Name(label);   /* the Labels control panel can rename them */
}

/*
 * FormatMacDateShort - Format a Mac OS date (seconds since Jan 1, 1904)
 * as a compact string for list view: "Mon/DD/YYYY" or "M/D/YY".
 * Uses Finder-style short date format.
 */
static void FormatMacDateShort(uint32_t macTime, char* out, int outSize) {
    if (macTime == 0) {
        out[0] = '-'; out[1] = '\0';
        return;
    }

    uint32_t totalDays = macTime / 86400;

    /* Calculate year from days since 1904-01-01 */
    short year = 1904;
    while (1) {
        short diy = 365;
        if ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0) diy = 366;
        if (totalDays < (uint32_t)diy) break;
        totalDays -= diy;
        year++;
    }

    static const short dim[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    short month = 0;
    for (month = 0; month < 12; month++) {
        short d = dim[month];
        if (month == 1 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0))
            d = 29;
        if (totalDays < (uint32_t)d) break;
        totalDays -= d;
    }
    short day = (short)totalDays + 1;

    snprintf(out, outSize, "%d/%d/%02d", month + 1, day, year % 100);
}

/*
 * Get a human-readable "Kind" string from file type/creator/folder flag.
 * Matches classic System 7 Finder kind strings.
 */
static const char* GetFileKindString(const FolderItem* item) {
    if (item->isFolder) return "folder";

    static char clipKind[32];                                        /* a clipping's kind comes from the System file's tables */
    if (Clipping_KindName(item->type, clipKind, sizeof clipKind)) return clipKind;

    /* Match by type code — common Mac OS file types */
    switch (item->type) {
        case 0x4150504C: return "application";      /* 'APPL' */
        case 0x54455854: return "text document";     /* 'TEXT' */
        case 0x50494354: return "picture";           /* 'PICT' */
        case 0x73637462: return "color table";       /* 'sctb' */
        case 0x73746E72: return "stationery pad";    /* 'stnr' */
        case 0x616C6973: return "alias";             /* 'alis' */
        case 0x41494646: return "AIFF sound";        /* 'AIFF' */
        case 0x4D6F6F56: return "QuickTime movie";  /* 'MooV' */
        case 0x47494666: return "GIF image";         /* 'GIFf' */
        case 0x4A504547: return "JPEG image";        /* 'JPEG' */
        case 0x50445620: return "Preferences";       /* 'PDV ' */
        case 0x63646576: return "control panel";     /* 'cdev' */
        case 0x46445256: return "desk accessory";    /* 'FDRV' */
        case 0x44525652: return "driver";            /* 'DRVR' */
        case 0x494E4954: return "extension";         /* 'INIT' */
        case 0x7A737973: case 0x5A535953: return "system file";       /* 'zsys', 'ZSYS' */
        case 0x74686E67: return "clipping";          /* 'thng' */
        case 0x736E6420: return "sound";             /* 'snd ' */
        case 0x464F4E54: return "font";              /* 'FONT' */
        case 0x73756974: return "suitcase";          /* 'suit' */
        default: break;
    }

    /* Match by creator for specific apps */
    if (item->creator == 0x74747874) return "SimpleText doc";  /* 'ttxt' */
    if (item->creator == 0x4D414353) return "system document";  /* 'MACS' */

    return "document";  /* Default kind for unknown types */
}

/*
 * Draw the column header bar for list view.
 * Renders column headers with the active sort column in bold.
 */
/* Left edge of each list column, in the real Finder's order: 0 Name, 1 Date Modified, 2 Size, 3 Kind, 4 Label; 5 = the right edge. */
static short FW_ListColX(int col) {
    static const short w[5] = { kListNameColWidth, kListDateColWidth, kListSizeColWidth, kListKindColWidth, kListLabelColWidth };
    short x = 0;
    for (int i = 0; i < col && i < 5; i++) x = (short)(x + w[i]);
    return x;
}

static void FolderWindow_DrawListHeader(const Rect* portRect, short viewMode) {

    short y = portRect->top + kFWInfoH;
    short left = portRect->left;

    /* The column titles sit on the same white as the list body, separated by the rule below (a grey stipple made them illegible). */
    Rect headerRect;
    SetRect(&headerRect, left, y, portRect->right, y + kListHeaderHeight);
    EraseRect(&headerRect);

    short textY = y + 12;
    static const char* const title[5] = { "Name", "Date Modified", "Size", "Kind", "Label" };
    static const short len[5] = { 4, 13, 4, 4, 5 };
    static const short sortOf[5] = { kViewByName, kViewByDate, kViewBySize, kViewByKind, kViewByLabel };
    for (int c = 0; c < 5; c++) {
        short x = (short)(left + FW_ListColX(c));
        TextFace(viewMode == sortOf[c] ? 1 : 0);          /* the sort column is bold */
        MoveTo(x + (c == 0 ? kListLeftMargin + kListTriW + kListIconSize + 2 : 4), textY);
        DrawText(title[c], 0, len[c]);
        TextFace(0);
        if (c > 0) { MoveTo(x, y); LineTo(x, y + kListHeaderHeight - 1); }
    }
    MoveTo(left, y + kListHeaderHeight - 1);
    LineTo(portRect->right, y + kListHeaderHeight - 1);
}

/*
 * Draw the list view for a folder window.
 * Renders items as text rows with small icons, columns for Name/Size/Kind/Date.
 */
/*
 * Draw a vertical scrollbar for list view.
 * Renders a classic System 7 style scrollbar with up/down arrows and
 * a proportional thumb indicating scroll position.
 */
static void FolderWindow_DrawListScrollbar(WindowPtr w, FolderWindowState* state,
                                            short visibleRows) {
    /* The same zinc scroll bar every other scroll bar in the system is: ZincScrollBar_Draw. It scrolls by rows. */
    Rect bar;
    SetRect(&bar, (short)(w->port.portRect.right - kListScrollBarWidth), (short)(w->port.portRect.top + kFWInfoH + kListHeaderHeight),
            w->port.portRect.right, (short)(w->port.portRect.bottom - kListBarCorner));
    short pressed = state->barPressed == 3 ? state->barPart : 0;
    long maxScroll = state->itemCount > visibleRows ? state->itemCount - visibleRows : 0;
    ZincScrollBar_Draw((GrafPtr)w, &bar, true, state->scrollOffset, maxScroll, visibleRows, state->itemCount, pressed);
}


/* A disclosure triangle in its kTriW box at (x, rowY): pointing right when closed, down when open. */
static void FW_DrawTriangle(short x, short rowY, Boolean open) {
    short cy = (short)(rowY + 8);
    if (!open) {                                   /* right-pointing: 4 wide, 7 tall */
        for (short k = 0; k < 4; k++) { MoveTo((short)(x + 3 + k), (short)(cy - 3 + k)); LineTo((short)(x + 3 + k), (short)(cy + 3 - k)); }
    } else {                                       /* down-pointing: 7 wide, 4 tall */
        for (short k = 0; k < 4; k++) { MoveTo((short)(x + 1 + k), (short)(cy - 2 + k)); LineTo((short)(x + 7 - k), (short)(cy - 2 + k)); }
    }
}

/* Copies text into out, cut with an ellipsis (Mac Roman 0xC9) so it fits avail pixels. Returns the length. */
static int FW_FitText(const char* text, short avail, char* out, int outsz) {

    int n = (int)strlen(text); if (n > outsz - 2) n = outsz - 2;
    short used = 0; int fit = 0;
    while (fit < n) { short cw = CharWidth((unsigned char)text[fit]); if (used + cw > avail) break; used += cw; fit++; }
    if (fit < n) {
        short ew = CharWidth(0xC9);
        while (fit > 0 && used + ew > avail) { used = (short)(used - CharWidth((unsigned char)text[fit - 1])); fit--; }
        for (int c = 0; c < fit; c++) out[c] = text[c];
        out[fit] = (char)0xC9; out[fit + 1] = 0;
        return fit + 1;
    }
    for (int c = 0; c < fit; c++) out[c] = text[c];
    out[fit] = 0;
    return fit;
}

static void FolderWindow_DrawListView(WindowPtr w, FolderWindowState* state) {
    short top = w->port.portRect.top + kFWInfoH;
    short left = w->port.portRect.left;
    short contentRight = w->port.portRect.right - kListScrollBarWidth;
    short contentHeight = w->port.portRect.bottom - top - kListHeaderHeight;

    /* Calculate visible rows */
    short visibleRows = contentHeight / kListRowHeight;
    if (visibleRows < 1) visibleRows = 1;

    /* Clamp scroll offset */
    short maxScroll = state->itemCount - visibleRows;
    if (maxScroll < 0) maxScroll = 0;
    if (state->scrollOffset > maxScroll) state->scrollOffset = maxScroll;
    if (state->scrollOffset < 0) state->scrollOffset = 0;

    /* Draw column headers (adjusted for scrollbar) */
    Rect headerPortRect = w->port.portRect;
    headerPortRect.right = contentRight;
    FolderWindow_DrawListHeader(&headerPortRect, state->viewMode);

    /* Draw visible items starting from scrollOffset */
    short rowY = top + kListHeaderHeight;
    short firstVisible = state->scrollOffset;
    short lastVisible = firstVisible + visibleRows;
    if (lastVisible > state->itemCount) lastVisible = state->itemCount;

    for (short i = firstVisible; i < lastVisible; i++) {
        Boolean selected = state->items[i].selected;

        Rect rowRect;
        SetRect(&rowRect, left, rowY, contentRight, rowY + kListRowHeight);

        /* Outline level, disclosure triangle, small icon, name */
        short indent = (short)(state->items[i].depth * kListIndent);
        short triX = (short)(left + kListLeftMargin + indent);
        short iconX = (short)(triX + kListTriW);
        short iconY = rowY + 1;
        if (state->items[i].isFolder) FW_DrawTriangle(triX, rowY, state->items[i].expanded);

        Rect miniIconRect;
        SetRect(&miniIconRect, iconX, iconY, iconX + 12, iconY + 12);
        if (state->items[i].isFolder) {
            Rect tabRect;
            SetRect(&tabRect, iconX, iconY, iconX + 5, iconY + 3);
            FrameRect(&tabRect);
            miniIconRect.top = iconY + 2;
            FrameRect(&miniIconRect);
        } else {
            FrameRect(&miniIconRect);
            MoveTo(iconX + 8, iconY);
            LineTo(iconX + 12, iconY + 4);
        }

        short textY = rowY + 12;
        short nameX = (short)(iconX + kListIconSize + 2);
        char fit[260];
        int nl = FW_FitText(state->items[i].name, (short)(left + FW_ListColX(1) - nameX - 4), fit, sizeof fit);
        MoveTo(nameX, textY);
        DrawText(fit, 0, nl);

        /* Date Modified */
        short dateX = (short)(left + FW_ListColX(1));
        if (state->items[i].modTime != 0) {
            char dateBuf[16];
            FormatMacDateShort(state->items[i].modTime, dateBuf, sizeof(dateBuf));
            MoveTo(dateX + 4, textY);
            DrawText(dateBuf, 0, (short)strlen(dateBuf));
        }

        /* Size, right-aligned; folders show a dash */
        short sizeX = (short)(left + FW_ListColX(2));
        {
            char sizeBuf[16];
            if (state->items[i].isFolder) { sizeBuf[0] = '-'; sizeBuf[1] = '-'; sizeBuf[2] = 0; }
            else FormatFileSize(state->items[i].size, sizeBuf, sizeof(sizeBuf));
            short wpx = TextWidth(sizeBuf, 0, (short)strlen(sizeBuf));
            short tx = (short)(sizeX + kListSizeColWidth - 6 - wpx);
            if (tx < sizeX + 4) tx = sizeX + 4;
            MoveTo(tx, textY);
            DrawText(sizeBuf, 0, (short)strlen(sizeBuf));
        }

        /* Kind */
        short kindX = (short)(left + FW_ListColX(3));
        nl = FW_FitText(GetFileKindString(&state->items[i]), (short)(kListKindColWidth - 8), fit, sizeof fit);
        MoveTo(kindX + 4, textY);
        DrawText(fit, 0, nl);

        /* Label */
        short labelX = (short)(left + FW_ListColX(4));
        if (state->items[i].label > 0) {
            nl = FW_FitText(GetLabelName(state->items[i].label), (short)(kListLabelColWidth - 8), fit, sizeof fit);
            MoveTo(labelX + 4, textY);
            DrawText(fit, 0, nl);
        }

        /* Column separators */
        MoveTo(dateX, rowY);  LineTo(dateX, rowY + kListRowHeight - 1);
        MoveTo(sizeX, rowY);  LineTo(sizeX, rowY + kListRowHeight - 1);
        MoveTo(kindX, rowY);  LineTo(kindX, rowY + kListRowHeight - 1);
        MoveTo(labelX, rowY); LineTo(labelX, rowY + kListRowHeight - 1);

        /* A selected row is the row inverted, which is how the Finder does it
         * and how the close box highlight does it - the text comes along with
         * the background and needs no separate colouring. */
        if (selected) {
            InvertRect(&rowRect);
        }

        /* Row separator */
        MoveTo(left, rowY + kListRowHeight - 1);
        LineTo(contentRight, rowY + kListRowHeight - 1);

        rowY += kListRowHeight;
    }

    /* Draw vertical scrollbar if content exceeds visible area */
    if (state->itemCount > visibleRows) {
        FolderWindow_DrawListScrollbar(w, state, visibleRows);
    }
}

/* The text of the info header, shared with the ring-3 Finder (through the Toolbox bridge): item count at the left, disk use in
 * the middle, space available at the right; a selection replaces them with its own count and size. */
void FolderWindow_DrawInfoText(const Rect* pr, VRefNum vref, short itemCount, short selectedCount, uint64_t selectedSize) {
    short left = pr->left, right = pr->right, top = pr->top;
        /* The info header across the top, as the classic Finder has it: item count
         * at the left, disk use in the middle, space available at the right, a rule
         * beneath. Painted after the icons so anything scrolled under it is hidden. */
        /* Zinc: the header is a table header button: its grey cell and the line beneath it. */
        {
            Rect band;
            SetRect(&band, left, top, right, (short)(top + kFWInfoH));
            CTL_DrawWindowHeader(&band);   /* looks like a table header button */
        }

        uint64_t diskUsed = 0, diskFree = 0;
        {

            VolumeControlBlock vcb;
            memset(&vcb, 0, sizeof(vcb));
            if (VFS_GetVolumeInfo(vref, &vcb)) {
                diskUsed = vcb.totalBytes - vcb.freeBytes;
                diskFree = vcb.freeBytes;
            }
        }
        char textL[48], textM[48], textR[48], size[24];
        textR[0] = '\0';
        if (selectedCount > 0) {
            snprintf(textL, sizeof textL, "%d of %d selected", selectedCount, itemCount);
            FW_FormatSize(size, sizeof size, selectedSize, true);
            snprintf(textM, sizeof textM, "%s", size);
        } else {
            snprintf(textL, sizeof textL, itemCount == 1 ? "%d item" : "%d items", itemCount);
            FW_FormatSize(size, sizeof size, diskUsed, false);
            snprintf(textM, sizeof textM, "%s in disk", size);
            FW_FormatSize(size, sizeof size, diskFree, false);
            snprintf(textR, sizeof textR, "%s available", size);
        }


        short baseline = (short)(top + 12);
        short lenL = (short)strlen(textL), lenM = (short)strlen(textM), lenR = (short)strlen(textR);
        /* In a narrow window the texts would run into each other: the middle one gives way first, then the right one. */
        short endL = (short)(left + 8 + TextWidth(textL, 0, lenL)), widM = TextWidth(textM, 0, lenM), widR = lenR ? TextWidth(textR, 0, lenR) : 0;
        short startM = (short)((left + right - widM) / 2), startR = (short)(right - 8 - widR);
        Boolean showR = lenR && startR > endL + 8;
        Boolean showM = startM > endL + 8 && (!showR || (short)(startM + widM) < startR - 8);
        MoveTo((short)(left + 8), baseline);
        DrawText(textL, 0, lenL);
        if (showM) { MoveTo(startM, baseline); DrawText(textM, 0, lenM); }
        if (showR) { MoveTo(startR, baseline); DrawText(textR, 0, lenR); }
}

void FolderWindow_Draw(WindowPtr w) {
    static Boolean gInFolderPaint = false;

    if (!w) {
        return;
    }

    /* Re-entrancy guard */
    if (gInFolderPaint) {
        return;
    }
    gInFolderPaint = true;

    /* Erase any ghost outline before drawing */
    GhostEraseIf();

    FolderWindowState* state = GetFolderState(w);
    Boolean isTrash = (w->refCon == FOURCC('T','R','S','H'));

    GrafPtr savePort;
    GetPort(&savePort);
    SetPort((GrafPtr)w);


    /* Debug: log portBits bounds at draw time */
    if (w->refCon == 0x4449534b) {


        char dbgbuf[256];
        snprintf(dbgbuf, sizeof(dbgbuf), "[FLDRAW] portBits.bounds at draw time: (%d,%d,%d,%d) portRect: (%d,%d,%d,%d)\n",
                w->port.portBits.bounds.left, w->port.portBits.bounds.top,
                w->port.portBits.bounds.right, w->port.portBits.bounds.bottom,
                w->port.portRect.left, w->port.portRect.top,
                w->port.portRect.right, w->port.portRect.bottom);
        serial_puts(dbgbuf);
    }

    /* Fill with white background - pattern is 1-bit bitmap where 0=white, 1=black */
    {

        Boolean listView = state && state->items && state->viewMode >= kViewByName;
        if (listView || !(state && !isTrash && FW_IsRealDir(w, state) && Wallpaper_FillRect(&w->port.portRect, state->vref, state->currentDir))) {   /* File > Finder Wallpaper: this folder's, in icon view only */
            Pattern whitePat;
            for (int i = 0; i < 8; i++) whitePat.pat[i] = 0x00; /* solid white */
            FillRect(&w->port.portRect, &whitePat);
        }
    }

    /* If trash is empty, draw empty message */
    if (isTrash && state && state->itemCount == 0) {
        MoveTo(10, 30);
        DrawText("Trash is empty", 0, 14);
        MoveTo(10, 50);
        DrawText("Drag items here to delete them", 0, 30);
    }
    /* If we have state and in list view mode, draw list view */
    else if (state && state->items && state->viewMode >= kViewByName) {
        FolderWindow_DrawListView(w, state);
    }
    /* If we have state, draw icons with selection highlighting (icon view) */
    else if (state && state->items) {
        bool iconSystemReady = FolderWindow_EnsureIconSystemInitialized();

        for (short i = 0; i < state->itemCount; i++) {
            Boolean selected = state->items[i].selected;
            IconHandle iconHandle = {0};
            bool resolved = false;

            if (iconSystemReady) {
                FileKind fk = {0};
                fk.type = state->items[i].type;
                fk.creator = state->items[i].creator;
                fk.isFolder = state->items[i].isFolder;
                /* its special icon (System Folder, Extensions, Fonts...) is its Folder Manager type, resolved from vref and fileID below */
                fk.isVolume = false;
                fk.isTrash = false;
                fk.isTrashFull = false;
                fk.hasCustomIcon = false;
                fk.path = NULL;
                fk.vref = (int16_t)VFS_GetBootVRef(); fk.fileID = (state->items[i].fileID > 0) ? (uint32_t)state->items[i].fileID : 0;

                resolved = Icon_ResolveForNode(&fk, &iconHandle);
            }

            if (!resolved || !iconHandle.fam) {
                if (state->items[i].isFolder) {
                    iconHandle.fam = IconSys_DefaultFolder();
                } else {
                    iconHandle.fam = IconSys_DefaultDoc();
                }
            }

            iconHandle.selected = selected;
            iconHandle.italicLabel = state->items[i].isAlias;
            iconHandle.label = (uint8_t)state->items[i].label;   /* tint the icon with its label colour */

            int localX = state->items[i].position.h;
            int localY = state->items[i].position.v;

            /* Draw icon with label using window-local coordinates */
            Icon_SetOpenLook(state->items[i].isFolder && FolderWindow_IsOpen(state->vref, (DirID)state->items[i].fileID));   /* an open folder is a silhouette of grey checks */
            Icon_DrawWithLabel(&iconHandle, state->items[i].name,
                              localX + 16,   /* center X (local) */
                              localY,        /* top Y (local) */
                              selected);
            Icon_SetOpenLook(false);
        }
    }

    /* Draw status bar at bottom of window with item count and disk space.
     *
     * Gated on `state` alone, not `state->items`: an empty folder has no item
     * array, and requiring one meant an empty window drew no status line at all
     * - not even the separator. System 7 always shows the bar, reading
     * "0 items" for an empty folder. The size loop below runs itemCount times,
     * so it is naturally a no-op when there is nothing to total. */
    if (state) {
        Boolean bars = FW_HasBars(state);
        {
            short selectedCount = 0; uint64_t selectedSize = 0;
            for (short i = 0; i < state->itemCount; i++)
                if (state->items[i].selected) { selectedCount++; selectedSize += state->items[i].size; }
            FolderWindow_DrawInfoText(&w->port.portRect, state->vref, state->itemCount, selectedCount, selectedSize);
        }

        if (bars) {
            FW_DrawBars(w, state);

            DrawGrowIcon(w);
        }
    }

    SetPort(savePort);
    gInFolderPaint = false;
}

/* Check if window is a folder window (by refCon) */
Boolean IsFolderWindow(WindowPtr w) {
    if (!w) return false;
    /* Use lowercase hex to match runtime exactly */
    return (w->refCon == 0x4449534b || w->refCon == 0x54525348);  /* 'DISK' or 'TRSH' */
}

/* Select all items in a folder window */
void FolderWindow_SelectAll(WindowPtr w) {
    if (!w || !IsFolderWindow(w)) return;

    FolderWindowState* state = GetFolderState(w);
    if (!state || !state->items) return;

    /* Select all items */
    for (short i = 0; i < state->itemCount; i++) {
        state->items[i].selected = true;
    }

    /* Update primary selection to first item for keyboard navigation */
    if (state->itemCount > 0) {
        FW_SetAnchor(state, 0);
    }

    /* Trigger redraw */
    PostEvent(updateEvt, (unsigned long)(uintptr_t)w);
}

/*
 * FolderWindow_GetSelectedLabel - Get the label of the first selected item.
 * Returns -1 if nothing selected or label is "None" (0).
 */
short FolderWindow_GetSelectedLabel(WindowPtr w) {
    if (!w || !IsFolderWindow(w)) return -1;
    FolderWindowState* state = GetFolderState(w);
    if (!state || !state->items) return -1;

    short anchor = FW_AnchorIndex(state);
    if (anchor >= 0) {
        return state->items[anchor].label;
    }
    return -1;
}

/*
 * FolderWindow_FindItemByName - Find item index by name, or -1 if not found.
 */
short FolderWindow_FindItemByName(WindowPtr w, const char* name) {
    if (!w || !IsFolderWindow(w) || !name) return -1;
    FolderWindowState* state = GetFolderState(w);
    if (!state || !state->items) return -1;
    for (short i = 0; i < state->itemCount; i++) {
        if (strcmp(state->items[i].name, name) == 0) return i;
    }
    return -1;
}

/*
 * FolderWindow_SelectByName - Select an item by name.
 */
void FolderWindow_SelectByName(WindowPtr w, const char* name) {
    short idx = FolderWindow_FindItemByName(w, name);
    if (idx < 0) return;
    FolderWindowState* state = GetFolderState(w);
    if (!state) return;
    FW_DeselectAll(state);
    state->items[idx].selected = true;
    FW_SetAnchor(state, idx);
}

/*
 * FolderWindow_ClearSelection - Deselect everything.
 */
void FolderWindow_ClearSelection(WindowPtr w) {
    if (!w || !IsFolderWindow(w)) return;
    FolderWindowState* state = GetFolderState(w);
    if (!state) return;
    FW_DeselectAll(state);
}

/*
 * FolderWindow_AddToSelectionByName - Add one item to the selection.
 *
 * Unlike FolderWindow_SelectByName this keeps whatever is already selected,
 * so a caller that has just created several files can select all of them.
 */
void FolderWindow_AddToSelectionByName(WindowPtr w, const char* name) {
    short idx = FolderWindow_FindItemByName(w, name);
    if (idx < 0) return;
    FolderWindowState* state = GetFolderState(w);
    if (!state) return;
    {
        state->items[idx].selected = true;
    }
    if (FW_AnchorIndex(state) < 0) {
        FW_SetAnchor(state, idx);
    }
}

/*
 * FolderWindow_HasSelection - Check if any items are selected.
 */
Boolean FolderWindow_HasSelection(WindowPtr w) {
    if (!w || !IsFolderWindow(w)) return false;
    FolderWindowState* state = GetFolderState(w);
    if (!state) return false;
    if (FW_AnchorIndex(state) >= 0) return true;
    {
        for (short i = 0; i < state->itemCount; i++) {
            if (state->items[i].selected) return true;
        }
    }
    return false;
}

/*
 * FolderWindow_GetViewMode - Return the current view mode for a folder window.
 * Returns 0 if window is not a folder window.
 */
short FolderWindow_GetViewMode(WindowPtr w) {
    if (!w || !IsFolderWindow(w)) return 0;
    FolderWindowState* state = GetFolderState(w);
    if (!state) return 0;
    return state->viewMode;
}

/*
 * FolderWindow_ArrowKey - Handle up/down arrow key for selection navigation.
 * Moves selection and auto-scrolls list view to keep selection visible.
 */
void FolderWindow_ArrowKey(WindowPtr w, Boolean isDown, Boolean extendSel) {
    if (!w || !IsFolderWindow(w)) return;

    FolderWindowState* state = GetFolderState(w);
    if (!state || !state->items || state->itemCount == 0) return;

    short newIndex = FW_AnchorIndex(state);
    if (newIndex < 0) newIndex = 0;

    if (state->viewMode >= kViewByName) {
        if (isDown) {
            if (newIndex < state->itemCount - 1) newIndex++;
        } else {
            if (newIndex > 0) newIndex--;
        }
    } else {
        short windowWidth = w->port.portRect.right - w->port.portRect.left;
        short maxCols = (windowWidth - 20) / (80 + 10);
        if (maxCols < 1) maxCols = 1;

        if (isDown) {
            if (newIndex + maxCols < state->itemCount) newIndex += maxCols;
        } else {
            if (newIndex - maxCols >= 0) newIndex -= maxCols;
        }
    }

    if (newIndex == FW_AnchorIndex(state)) return;

    {
        if (extendSel) {
            /* Shift+arrow: extend selection to include all items between
             * old anchor and new index (contiguous range) */
            short cur = FW_AnchorIndex(state);
            short from = (cur < newIndex) ? cur : newIndex;
            short to = (cur > newIndex) ? cur : newIndex;
            for (short i = from; i <= to; i++)
                state->items[i].selected = true;
        } else {
            /* Normal arrow: single selection */
            for (short i = 0; i < state->itemCount; i++)
                state->items[i].selected = false;
            state->items[newIndex].selected = true;
        }
    }
    FW_SetAnchor(state, newIndex);

    /* Auto-scroll in list view to keep selection visible */
    if (state->viewMode >= kViewByName) {
        short contentHeight = w->port.portRect.bottom - w->port.portRect.top - kFWInfoH - kListHeaderHeight;
        short visibleRows = contentHeight / kListRowHeight;
        if (visibleRows < 1) visibleRows = 1;

        if (newIndex < state->scrollOffset) {
            state->scrollOffset = newIndex;
        } else if (newIndex >= state->scrollOffset + visibleRows) {
            state->scrollOffset = newIndex - visibleRows + 1;
        }
    }

    PostEvent(updateEvt, (unsigned long)(uintptr_t)w);
}

/*
 * FolderWindow_ArrowKeyLR - Handle left/right arrow keys in icon view.
 * Navigates the icon grid horizontally. In list view, does nothing
 * since list layout is single-column.
 */
void FolderWindow_ArrowKeyLR(WindowPtr w, Boolean isRight) {
    if (!w || !IsFolderWindow(w)) return;

    FolderWindowState* state = GetFolderState(w);
    if (!state || !state->items || state->itemCount == 0) return;

    /* In list view, left/right arrows do nothing */
    if (state->viewMode >= kViewByName) return;

    /* Icon view: navigate by the same grid the icons were placed on */
    short maxCols = FW_GridColumns(w);

    short newIndex = FW_AnchorIndex(state);
    if (newIndex < 0) newIndex = 0;

    if (isRight) {
        short currentCol = newIndex % maxCols;
        if (currentCol < maxCols - 1 && newIndex + 1 < state->itemCount) {
            newIndex++;
        }
    } else {
        short currentCol = newIndex % maxCols;
        if (currentCol > 0 && newIndex > 0) {
            newIndex--;
        }
    }

    if (newIndex == FW_AnchorIndex(state)) return;

    {
        for (short i = 0; i < state->itemCount; i++)
            state->items[i].selected = false;
        state->items[newIndex].selected = true;
    }
    FW_SetAnchor(state, newIndex);

    PostEvent(updateEvt, (unsigned long)(uintptr_t)w);
}

/*
 * FolderWindow_TabKey - Cycle selection to next/previous item.
 * Tab selects the next item, Shift+Tab selects the previous.
 * Wraps around at the ends. Auto-scrolls in list view.
 */
void FolderWindow_TabKey(WindowPtr w, Boolean reverse) {
    if (!w || !IsFolderWindow(w)) return;

    FolderWindowState* state = GetFolderState(w);
    if (!state || !state->items || state->itemCount == 0) return;

    short newIndex;
    if (reverse) {
        short cur0 = FW_AnchorIndex(state);
        newIndex = (cur0 <= 0)
                   ? state->itemCount - 1
                   : cur0 - 1;
    } else {
        short cur1 = FW_AnchorIndex(state);
        newIndex = (cur1 >= state->itemCount - 1)
                   ? 0
                   : cur1 + 1;
    }

    /* Update selection */
    {
        for (short i = 0; i < state->itemCount; i++)
            state->items[i].selected = false;
        state->items[newIndex].selected = true;
    }
    FW_SetAnchor(state, newIndex);

    /* Auto-scroll in list view */
    if (state->viewMode >= kViewByName) {
        short contentHeight = w->port.portRect.bottom - w->port.portRect.top - kFWInfoH - kListHeaderHeight;
        short visibleRows = contentHeight / kListRowHeight;
        if (visibleRows < 1) visibleRows = 1;
        if (newIndex < state->scrollOffset) {
            state->scrollOffset = newIndex;
        } else if (newIndex >= state->scrollOffset + visibleRows) {
            state->scrollOffset = newIndex - visibleRows + 1;
        }
    }

    PostEvent(updateEvt, (unsigned long)(uintptr_t)w);
}

/*
 * Typing letters jumps to the first item whose name starts with the typed
 * prefix. If more than 30 ticks (~0.5s) pass between keystrokes, the
 * buffer resets and a new prefix search begins.
 */
void FolderWindow_TypeAhead(WindowPtr w, char ch) {
    if (!w || !IsFolderWindow(w)) return;

    FolderWindowState* state = GetFolderState(w);
    if (!state || !state->items || state->itemCount == 0) return;

    /* Only handle printable ASCII */
    if (ch < 0x20 || ch > 0x7E) return;

    UInt32 now = TickCount();

    /* Reset buffer if too much time has passed (30 ticks = 0.5s) */
    if (now - state->typeAheadTime > 30 || state->typeAheadLen >= 15) {
        state->typeAheadLen = 0;
    }

    /* Append character to buffer (case-insensitive: store as lowercase) */
    char lower = ch;
    if (lower >= 'A' && lower <= 'Z') lower += 32;
    state->typeAheadBuf[state->typeAheadLen++] = lower;
    state->typeAheadBuf[state->typeAheadLen] = '\0';
    state->typeAheadTime = now;

    /* Search for first item matching the prefix */
    for (short i = 0; i < state->itemCount; i++) {
        /* Case-insensitive prefix match */
        Boolean match = true;
        for (short j = 0; j < state->typeAheadLen; j++) {
            char c = state->items[i].name[j];
            if (c >= 'A' && c <= 'Z') c += 32;
            if (c != state->typeAheadBuf[j]) {
                match = false;
                break;
            }
        }

        if (match) {
            /* Select this item */
            {
                for (short k = 0; k < state->itemCount; k++)
                    state->items[k].selected = false;
                state->items[i].selected = true;
            }
            FW_SetAnchor(state, i);

            /* Auto-scroll in list view */
            if (state->viewMode >= kViewByName) {
                short contentHeight = w->port.portRect.bottom - w->port.portRect.top - kFWInfoH - kListHeaderHeight;
                short visibleRows = contentHeight / kListRowHeight;
                if (visibleRows < 1) visibleRows = 1;
                if (i < state->scrollOffset) {
                    state->scrollOffset = i;
                } else if (i >= state->scrollOffset + visibleRows) {
                    state->scrollOffset = i - visibleRows + 1;
                }
            }

            PostEvent(updateEvt, (unsigned long)(uintptr_t)w);
            return;
        }
    }

    /* No match found - beep */
    SysBeep(1);
}

/*
 * FolderWindow_ScrollWheel - Handle mouse scroll wheel input.
 * Called from the PS/2 driver when scroll wheel delta is detected.
 * Positive delta = scroll up, negative = scroll down (PS/2 convention).
 */
void FolderWindow_ScrollWheel(int8_t delta) {

    WindowPtr front = FrontWindow();
    if (!front || !IsFolderWindow(front)) return;

    FolderWindowState* state = GetFolderState(front);
    if (!state || !state->items || state->viewMode < kViewByName) return;

    /* Each scroll notch moves 3 rows */
    short scrollAmount = (delta > 0) ? -3 : 3;
    state->scrollOffset += scrollAmount;

    /* Clamp */
    short contentHeight = front->port.portRect.bottom - front->port.portRect.top - kFWInfoH - kListHeaderHeight;
    short visibleRows = contentHeight / kListRowHeight;
    if (visibleRows < 1) visibleRows = 1;
    short maxScroll = state->itemCount - visibleRows;
    if (maxScroll < 0) maxScroll = 0;
    if (state->scrollOffset > maxScroll) state->scrollOffset = maxScroll;
    if (state->scrollOffset < 0) state->scrollOffset = 0;

    PostEvent(updateEvt, (unsigned long)(uintptr_t)front);
}

/* Get selected item info from folder window */
Boolean FolderWindow_GetSelectedItem(WindowPtr w, VRefNum* outVref, FileID* outFileID) {
    if (!w || !IsFolderWindow(w) || !outVref || !outFileID) return false;

    FolderWindowState* state = GetFolderState(w);
    short anchorIdx = state ? FW_AnchorIndex(state) : -1;
    if (!state || anchorIdx < 0) {
        return false;
    }

    /* Get the selected item */
    FolderItem* item = &state->items[anchorIdx];

    *outVref = state->vref;
    *outFileID = item->fileID;

    FINDER_LOG_DEBUG("FolderWindow_GetSelectedItem: vref=%d fileID=%d name=%s\n",
                     (int)*outVref, (int)*outFileID, item->name);

    return true;
}

/* Delete selected items from folder window */
/*
 * FolderWindow_RenameItem - Show a rename dialog for the specified item.
 * In real System 7, this would be inline text editing on the icon label.
 * We use a modal dialog as a simpler implementation.
 */
void FolderWindow_RenameItem(WindowPtr w, short itemIndex) {
    if (!w || !IsFolderWindow(w)) return;
    FolderWindowState* state = GetFolderState(w);
    if (!state || !state->items || itemIndex < 0 || itemIndex >= state->itemCount) return;






    /* Build DITL: prompt(1), Rename(2), Cancel(3), edit text(4) */
    DITLBuilder ditlb;
    if (!DITL_Begin(&ditlb, 512)) return;
    DITL_AddText(&ditlb, 10, 10, 26, 276, "Enter new name:");
    DITL_AddButton(&ditlb, 70, 200, 90, 276, "Rename");
    DITL_AddButton(&ditlb, 70, 100, 90, 190, "Cancel");
    DITL_AddEditText(&ditlb, 34, 10, 54, 276, state->items[itemIndex].name);

    Handle ditl = DITL_Finish(&ditlb);
    if (!ditl) return;

    Rect bounds = {130, 110, 240, 400};
    static unsigned char title[] = {0};
    DialogPtr dlg = NewDialog(NULL, &bounds, title, true, 1,
                              (WindowPtr)-1, false, 0, ditl);
    if (!dlg) { DisposeHandle(ditl); return; }

    ShowWindow((WindowPtr)dlg);

    short itemHit = RunModalDialogBox(dlg, 2 /* Rename */, 3 /* Cancel */);

    if (itemHit == 2) {
        /* Get new name from edit field */
        SInt16 iType; Handle iH; Rect iBox;
        GetDialogItem(dlg, 4, &iType, &iH, &iBox);
        if (iH) {
            unsigned char pstr[256];
            GetDialogItemText(iH, pstr);
            int newLen = pstr[0];
            if (newLen > 0 && newLen < 256) {
                char newName[256];
                memcpy(newName, &pstr[1], newLen);
                newName[newLen] = '\0';

                /* Only rename if name actually changed */
                if (strcmp(newName, state->items[itemIndex].name) != 0) {

                    if (VFS_Rename(state->vref,
                                   state->items[itemIndex].fileID, newName)) {
                        strncpy(state->items[itemIndex].name, newName, 255);
                        state->items[itemIndex].name[255] = '\0';
                        PostEvent(updateEvt, (unsigned long)(uintptr_t)w);
                    }
                }
            }
        }
    }

    DisposeDialog(dlg);
}

void FolderWindow_DeleteSelected(WindowPtr w) {



    if (!w || !IsFolderWindow(w)) return;

    /* Show watch cursor during file operations */
    SetWatchCursor();

    FolderWindowState* state = GetFolderState(w);
    if (!state || !state->items) return;




    /* Check if this window IS the trash - if so, permanently delete */
    Boolean isTrashWindow = (w->refCon == FOURCC('T','R','S','H'));

    FINDER_LOG_DEBUG("FolderWindow_DeleteSelected: itemCount=%d isTrash=%d\n",
                     state->itemCount, isTrashWindow);

    /* Process items in reverse order to avoid index shifting issues */
    for (short i = state->itemCount - 1; i >= 0; i--) {
        Boolean shouldDelete = false;

        shouldDelete = state->items[i].selected;

        if (shouldDelete) {
            FolderItem* item = &state->items[i];
            bool success;

            if (isTrashWindow) {
                /* Already in Trash - permanently delete */
                FINDER_LOG_DEBUG("FolderWindow_DeleteSelected: Permanently deleting '%s'\n",
                               item->name);
                success = VFS_Delete(state->vref, item->fileID);
            } else {
                /* Move to Trash (System 7 behavior) */
                FINDER_LOG_DEBUG("FolderWindow_DeleteSelected: Moving '%s' to Trash\n",
                               item->name);
                success = Trash_MoveNode(state->vref, state->currentDir, item->fileID);
                if (success) {
                    /* Record for Undo */

                    Finder_RecordTrashUndo(state->vref, state->currentDir, item->fileID);
                }
            }

            if (success) {
                FINDER_LOG_DEBUG("FolderWindow_DeleteSelected: Success for '%s'\n", item->name);

                /* items[] is refreshed once below, after the whole batch. */
            } else {
                FINDER_LOG_DEBUG("FolderWindow_DeleteSelected: Failed for '%s'\n", item->name);
            }
        }
    }

    /* Restore arrow cursor */
    InitCursor();

    FolderWindow_ContentsChanged(w);
    {

        Desktop_RefreshTrashIcon();
    }
}

/*
 * FolderWindow_OpenSelected - Open the currently selected item
 * Extracted from double-click handler for use with Return/Enter keys and File > Open
 */
/*
 * Open one document or application by name and type.
 *
 * Shared by double-click, File > Open and alias resolution. The first two
 * carried their own copy of this - the same text-file sniffing, the same
 * ladder of control panel names, the same LaunchApplication fallback - and
 * an alias needed a third, which is what made extracting it worth doing:
 * an alias opens its target's name and type, not its own.
 */
static void FolderWindow_OpenFileNamedInner(FolderWindowState* state, const char* itemName, uint32_t itemType);

/* Opening a file: an application (APPL) or an application control panel (APPC) is spawned as a process, with
 * the launch animation; a cdev is not a process and just opens. The Finder's built-in panels that are listed
 * as APPL with the 'cdev' creator are control panels too. */
static void FolderWindow_OpenFileNamed(FolderWindowState* state, const char* itemName, uint32_t itemType)
{
    static const char* kPanelNames[] = { "Date & Time", "Mouse", "Keyboard" };
    Boolean process = (itemType == FOURCC('A','P','P','C') || itemType == FOURCC('A','P','P','L'));
    { /* Extensions Off (Shift at startup): control panels do not open */
      Boolean panel = (itemType == FOURCC('A','P','P','C') || itemType == FOURCC('c','d','e','v'));
      if (itemType == FOURCC('A','P','P','L')) for (unsigned i = 0; i < sizeof kPanelNames / sizeof kPanelNames[0]; i++) if (strcmp(itemName, kPanelNames[i]) == 0) panel = true;
      if (panel && BootKeys_ExtensionsOff()) return; }
    if (itemType == FOURCC('A','P','P','L')) for (unsigned i = 0; i < sizeof kPanelNames / sizeof kPanelNames[0]; i++) if (strcmp(itemName, kPanelNames[i]) == 0) process = false;
    if (process) LaunchAnim_Begin(LaunchAnim_LastIconRect(), itemName);
    FolderWindow_OpenFileNamedInner(state, itemName, itemType);
    if (process) LaunchAnim_End();
}

static void FolderWindow_OpenFileNamedInner(FolderWindowState* state,
                                       const char* itemName, uint32_t itemType)
{
    /* Document/app: check if it's a text file */
    Boolean isTextFile = false;
    const char* name = itemName;

    /* An appe that is a fragment runs through the same loader path as an application. */
    if (itemType == FOURCC('a','p','p','e')) {

        if (Finder_LaunchFragment(state->vref, state->currentDir, name)) return;
    }
    /* Files the system itself uses are not for opening. */
    if (itemType == FOURCC('I','N','I','T') || itemType == FOURCC('a','p','p','e') || itemType == FOURCC('G','B','L','Y')) {
        Finder_Alert("This file is used by System Software and cannot be opened.");
        return;
    }
    /* A System file, or a catch-all or desk accessory suitcase, opens as a window of the resources that are safe to take out and put in. Any version's will do
     * (an older System's sounds can be ported from its window). It opens while applications run: nothing here is system class. */
    if (itemType == FOURCC('z','s','y','s') || itemType == FOURCC('Z','S','Y','S') || itemType == FOURCC('s','u','i','t') || itemType == FOURCC('d','f','i','l') || itemType == FOURCC('D','F','I','L')) {
        CatEntry ce;
        if (VFS_Lookup(state->vref, state->currentDir, name, &ce)) {
            Str255 pTitle;
            size_t len = strlen(name); if (len > 255) len = 255;
            pTitle[0] = (unsigned char)len; memcpy(&pTitle[1], name, len);
            WindowPtr sw = FolderWindow_OpenFolder(state->vref, (DirID)(kSuitcaseDirTag | (ce.id & 0x00FFFFFFu)), pTitle);
            if (sw) PostEvent(updateEvt, (unsigned long)(uintptr_t)sw);
        }
        return;
    }

    /* A clipping shows what it holds, in a window of its own */
    if (itemType == FOURCC('c','l','p','t') || itemType == FOURCC('c','l','p','p') || itemType == FOURCC('c','l','p','s') || itemType == FOURCC('c','l','p','u')) {
        if (!ClippingWindow_Open(state->vref, state->currentDir, name)) Finder_Alert("This clipping holds nothing that can be shown.");
        return;
    }

    /* A paint document goes to MacPaint when that is an application on disk. */
    if (itemType == FOURCC('P','N','T','G')) {

        if (Finder_OpenDocInFragment(FOURCC('M','P','N','T'), state->vref, state->currentDir, name)) return;
    }

    /* Check file type */
    if (itemType == FOURCC('T','E','X','T')) {
        isTextFile = true;
    }

    /* Check filename patterns for text files */
    if (!isTextFile) {
        int len = strlen(name);
        /* Check for .txt extension */
        if (len >= 4) {
            const char* ext = name + len - 4;
            if (ext[0] == '.' &&
                (ext[1] == 't' || ext[1] == 'T') &&
                (ext[2] == 'x' || ext[2] == 'X') &&
                (ext[3] == 't' || ext[3] == 'T')) {
                isTextFile = true;
            }
        }
        /* Check for "readme" or "README" prefix */
        if (!isTextFile && len >= 6) {
            const char* prefix = name;
            if ((prefix[0] == 'r' || prefix[0] == 'R') &&
                (prefix[1] == 'e' || prefix[1] == 'E') &&
                (prefix[2] == 'a' || prefix[2] == 'A') &&
                (prefix[3] == 'd' || prefix[3] == 'D') &&
                (prefix[4] == 'm' || prefix[4] == 'M') &&
                (prefix[5] == 'e' || prefix[5] == 'E')) {
                isTextFile = true;
            }
        }
    }

    if (isTextFile && ({ Finder_OpenDocInFragment(FOURCC('t','t','x','t'), state->vref, state->currentDir, name); })) {
        FINDER_LOG_DEBUG("FW: Opened text file \"%s\" in the SimpleText application\n", name);
    } else if (isTextFile) {
        FINDER_LOG_DEBUG("FW: Opening text file \"%s\" with SimpleText\n", name);


        /* Not SimpleText_Launch first: launching with no document open makes
         * an empty Untitled one, and then opening the file makes a second.
         * Two windows, and the empty one is the document keystrokes went to -
         * so typing into a document that had just been opened replaced it
         * with whatever was typed. Opening a document starts the application
         * if it is not running, which is what System 7 does when the Finder
         * hands an application a document to open. */

        /* Build full path to the file */
        char fullPath[512];
        snprintf(fullPath, sizeof(fullPath), "/%s", name);  /* Simple path for now */

        /* Load file content into SimpleText window */
        SimpleText_OpenFile(fullPath);
        FINDER_LOG_DEBUG("FW: Opened file '%s' in SimpleText\n", name);
    } else if (itemType == FOURCC('F','F','I','L')) {
        /* Font suitcase: a container. It opens as a window of the fonts inside. */


        short fontID;
        if (!FontSuitcase_FontID(name, &fontID)) {          /* a suitcase of the user's own (a copy of the template): no family of the ROM's, so an empty window */
            unsigned h = 0; for (const char* c = name; *c; c++) h = h * 31u + (unsigned char)*c;
            fontID = (short)(0x7000 + h % 0xFFF);
        }
        {
            Str255 pTitle;
            size_t len = strlen(name); if (len > 255) len = 255;
            pTitle[0] = (unsigned char)len; memcpy(&pTitle[1], name, len);
            WindowPtr sw = FolderWindow_OpenFolder(state->vref, (DirID)(0x40000000u + (uint16_t)fontID), pTitle);
            if (sw) PostEvent(updateEvt, (unsigned long)(uintptr_t)sw);
        }
    } else if (itemType == FOURCC('t','f','i','l')) {
        /* One font inside a suitcase: show it */

        FontSuitcase_Open(name);
    } else if ((itemType == FOURCC('A','P','P','C') || itemType == FOURCC('a','p','p','e')) && ({ Finder_LaunchFragment(state->vref, state->currentDir, name); })) {
        /* APPC that is a fragment on the volume: the same loader path as an application (ring-3 process) */
        FINDER_LOG_DEBUG("FW: Launched control panel '%s' as a ring-3 process\n", name);
    } else if (Cdev_IsPanelType(itemType) && Cdev_Open(name)) {
        /* APPC / cdev: a control panel, opened as one rather than launched */
        FINDER_LOG_DEBUG("FW: Opened control panel '%s'\n", name);
    } else if (itemType == FOURCC('A','P','P','L')) {
        /* Application file: a fragment on the volume runs as a ring-3 process; the rest are still built into the kernel */

        if (Finder_LaunchFragment(state->vref, state->currentDir, name)) {
            FINDER_LOG_DEBUG("FW: Launched %s as a ring-3 process\n", name);
        } else if (strcmp(name, "SimpleText") == 0) {
            FINDER_LOG_DEBUG("FW: Launching SimpleText application\n");

            SimpleText_Launch();
        } else if (strcmp(name, "MacPaint") == 0) {
            FINDER_LOG_DEBUG("FW: Launching MacPaint application\n");

            MacPaint_Launch();
        } else if (strcmp(name, "Appearance") == 0) {
            FINDER_LOG_DEBUG("FW: Opening Desktop Patterns control panel\n");

            OpenDesktopCdev();
        } else if (strcmp(name, "Date & Time") == 0) {
            FINDER_LOG_DEBUG("FW: Opening Date & Time control panel\n");

            Cdev_Open("Date & Time");
        } else if (strcmp(name, "Mouse") == 0) {
            FINDER_LOG_DEBUG("FW: Opening Mouse control panel\n");

            Cdev_Open("Mouse");
        } else if (strcmp(name, "Keyboard") == 0) {
            FINDER_LOG_DEBUG("FW: Opening Keyboard control panel\n");

            Cdev_Open("Keyboard");
        } else if (strcmp(name, "Control Strip") == 0) {
            FINDER_LOG_DEBUG("FW: Toggling Control Strip palette\n");

            ControlStrip_Toggle();
        } else {
            /* Generic app launch via LaunchApplication */
            FINDER_LOG_DEBUG("FW: Launching app \"%s\" via LaunchApplication\n", name);
            FSSpec appSpec;
            LaunchParamBlockRec launchParams;
            OSErr err;

            appSpec.vRefNum = state->vref;
            appSpec.parID = state->currentDir;
            UInt8 nameLen = strlen(name);
            if (nameLen > 63) nameLen = 63;
            appSpec.name[0] = nameLen;
            memcpy(&appSpec.name[1], name, nameLen);

            memset(&launchParams, 0, sizeof(launchParams));
            launchParams.launchAppSpec = &appSpec;
            launchParams.launchPreferredSize = 512 * 1024;
            launchParams.launchControlFlags = 0;

            err = LaunchApplication(&launchParams);
            if (err != noErr) {
                FINDER_LOG_DEBUG("FW: Failed to launch \"%s\" (err=%d)\n", name, err);
            }
        }
    } else {
        /* A document: its creator's application opens it. With no such application, a translator could stand in
         * (Easy Open); there are none yet, so the document cannot be opened at all. */
        {
            CatEntry de; int16_t av; uint32_t af;
            if (VFS_Lookup(state->vref, state->currentDir, name, &de) && !DT_FindApplication(de.creator, &av, &af)) {
                char msg[200];
                snprintf(msg, sizeof msg, "The file, %s cannot be opened because the creator cannot be found and a proper translator cant be found either.", name);
                Finder_Alert(msg);
                return;
            }
        }
        /* The creator's application is a fragment on disk (Scrapbook, MacPaint...): it opens the document. */
        {
            CatEntry de;
            if (VFS_Lookup(state->vref, state->currentDir, name, &de) && Finder_OpenDocInFragment(de.creator, state->vref, state->currentDir, name)) return;
        }
        /* Unknown document type - try to open with SimpleText as fallback */
        FINDER_LOG_DEBUG("FW: Opening document \"%s\" with SimpleText (fallback)\n", name);




        if (!SimpleText_IsRunning()) {
            SimpleText_Launch();
        }

        char fullPath[512];
        snprintf(fullPath, sizeof(fullPath), "/%s", name);
        SimpleText_OpenFile(fullPath);
    }
}

/*
 * Open one item: a folder, an alias, or a document/application.
 *
 * Everything that opens something goes through here - double-click, File >
 * Open, and an alias resolving to its target. Double-click and File > Open
 * each had their own copy of the folder branch and the file branch, so an
 * alias opened correctly from one and opened the alias file itself from the
 * other; SimpleText obligingly displayed the 84 bytes of the alias record.
 * One entry point is the only way three callers stay in agreement.
 */
static void FolderWindow_OpenItem(WindowPtr w, FolderWindowState* state,
                                  const char* itemName, uint32_t itemType,
                                  FileID itemID, Boolean isFolder)
{
    if (!state || !itemName) return;

    /* A file in the Trash cannot be opened or run: the Trash holds what is thrown away. Folders still open, so it can be looked through. */
    if (!isFolder && Trash_IsInside(state->vref, itemID)) {
        char msg[160]; snprintf(msg, sizeof msg, "If you wish to open %s, then you must first remove it from the trash", itemName);
        Finder_Alert(msg);
        return;
    }

    /* An alias stands in for its target: resolve, then open that instead.
     * Resolution happens once - an alias to an alias is not followed, which
     * is also what stops a cycle of them from hanging the Finder. */
    if (itemType == FOURCC('a','l','i','s')) {
        CatEntry target;
        if (!Finder_ResolveAlias(state->vref, itemID, &target)) {
            FINDER_LOG_DEBUG("FW: alias '%s' could not be resolved\n", itemName);
            return;
        }
        FINDER_LOG_DEBUG("FW: alias '%s' resolves to '%s'\n", itemName, target.name);

        if (target.kind == kNodeDir) {
            FolderWindow_OpenItem(w, state, target.name, target.type,
                                  (FileID)target.id, true);
        } else {
            FolderWindow_OpenFileNamed(state, target.name, target.type);
        }
        return;
    }

    if (isFolder) {
        Str255 pTitle;
        size_t len = strlen(itemName);
        if (len > 255) len = 255;
        pTitle[0] = (unsigned char)len;
        memcpy(&pTitle[1], itemName, len);

        WindowPtr newWin = FolderWindow_OpenFolder(state->vref, (DirID)itemID, pTitle);
        if (newWin) {
            FINDER_LOG_DEBUG("FW: opened subfolder window (dirID=%d)\n", (int)itemID);
            PostEvent(updateEvt, (unsigned long)(uintptr_t)newWin);
            PostEvent(updateEvt, (unsigned long)(uintptr_t)w);
        }
        return;
    }

    /* where the animation starts: this icon's rectangle on the screen */
    for (short i = 0; i < state->itemCount; i++) {
        if (state->items[i].fileID == itemID) {
            Rect r; short l = (short)(state->items[i].position.h + w->port.portBits.bounds.left - w->port.portRect.left);
            short t = (short)(state->items[i].position.v + w->port.portBits.bounds.top - w->port.portRect.top);
            SetRect(&r, l, t, (short)(l + 32), (short)(t + 32));
            LaunchAnim_NoteIconRect(&r);
            break;
        }
    }
    FolderWindow_OpenFileNamed(state, itemName, itemType);
}

void FolderWindow_OpenSelected(WindowPtr w) {
    if (!w || !IsFolderWindow(w)) return;

    FolderWindowState* state = GetFolderState(w);
    if (!state || !state->items) return;

    /* Check if there's a valid selection */
    short openIdx = FW_AnchorIndex(state);
    if (openIdx < 0) {
        FINDER_LOG_DEBUG("FolderWindow_OpenSelected: No valid selection\n");
        return;
    }

    short itemIndex = openIdx;

    /* An alias stands in for what it points at, so opening one opens the
     * target. Resolve first and carry on with the target's identity; a
     * broken alias reports and stops rather than opening the alias file
     * itself, which would show an empty document. */
    FolderWindow_OpenItem(w, state, state->items[itemIndex].name,
                          state->items[itemIndex].type,
                          state->items[itemIndex].fileID,
                          state->items[itemIndex].isFolder);

    FINDER_LOG_DEBUG("FolderWindow_OpenSelected: Opened item '%s'\n", state->items[itemIndex].name);
}

/*
 * FolderWindow_DuplicateSelected - Duplicate selected items in current folder
 */
void FolderWindow_DuplicateSelected(WindowPtr w) {



    if (!w || !IsFolderWindow(w)) return;

    FolderWindowState* state = GetFolderState(w);
    if (!state || !state->items) return;

    /* Show watch cursor during duplication */
    SetWatchCursor();





    FINDER_LOG_DEBUG("FolderWindow_DuplicateSelected: itemCount=%d\n", state->itemCount);

    /* What we create, so the selection can land on it after the refresh. */
    #define kMaxDuplicated 32
    FileID newIDs[kMaxDuplicated];
    short newCount = 0;

    /* Duplicate each selected item */
    short originalCount = state->itemCount;
    for (short i = 0; i < originalCount; i++) {
        Boolean shouldDuplicate = false;

        /* Check if this item is selected */
        shouldDuplicate = state->items[i].selected;

        if (shouldDuplicate) {
            FolderItem* item = &state->items[i];
            FINDER_LOG_DEBUG("FolderWindow_DuplicateSelected: Duplicating '%s' (fileID=%d)\n",
                           item->name, item->fileID);

            /* Generate unique name for the copy */
            char copyName[256];
            char baseName[256];
            snprintf(baseName, sizeof(baseName), "%s copy", item->name);

            if (!VFS_GenerateUniqueName(state->vref, state->currentDir, baseName, copyName)) {
                FINDER_LOG_DEBUG("FolderWindow_DuplicateSelected: Failed to generate unique name\n");
                continue;
            }

            FINDER_LOG_DEBUG("FolderWindow_DuplicateSelected: Generated name '%s'\n", copyName);

            /* Copy the file/folder */
            FileID newID = 0;
            bool copied = VFS_Copy(state->vref, state->currentDir, item->fileID,
                                  state->currentDir, copyName, &newID);

            if (copied && newID != 0) {
                FINDER_LOG_DEBUG("FolderWindow_DuplicateSelected: VFS_Copy succeeded, newID=%d\n", newID);

                /* items[] is refreshed once below; the new file only needs
                 * to be remembered so it can be selected afterwards. */
                if (newCount < kMaxDuplicated) {
                    newIDs[newCount++] = newID;
                }
            } else {
                FINDER_LOG_DEBUG("FolderWindow_DuplicateSelected: VFS_Copy failed\n");
            }
        }
    }

    InitCursor();

    FolderWindow_ContentsChanged(w);

    /* Select what was duplicated, as System 7 does. */
    if (newCount > 0) {
        FW_DeselectAll(state);
        for (short i = 0; i < state->itemCount; i++) {
            for (short k = 0; k < newCount; k++) {
                if (state->items[i].fileID != newIDs[k]) continue;
                state->items[i].selected = true;
                if (state->anchorID == 0) state->anchorID = state->items[i].fileID;
                break;
            }
        }
        PostEvent(updateEvt, (unsigned long)(uintptr_t)w);
    }
    #undef kMaxDuplicated
}

/*
 * FolderWindow_GetSelectedAsSpecs - Get selected items as FSSpec array
 * Returns count of selected items, fills specs array (caller must free)
 */
short FolderWindow_GetSelectedAsSpecs(WindowPtr w, FSSpec** outSpecs) {
    if (!w || !IsFolderWindow(w) || !outSpecs) return 0;

    FolderWindowState* state = GetFolderState(w);
    if (!state || !state->items) return 0;

    /* Count selected items */
    short selectedCount = 0;
    for (short i = 0; i < state->itemCount; i++) {
        Boolean isSelected = false;
        isSelected = state->items[i].selected;
        if (isSelected) {
            selectedCount++;
        }
    }

    if (selectedCount == 0) {
        *outSpecs = NULL;
        return 0;
    }

    /* Allocate FSSpec array */
    FSSpec* specs = NewPtr(sizeof(FSSpec) * selectedCount);
    if (!specs) {
        FINDER_LOG_DEBUG("FolderWindow_GetSelectedAsSpecs: malloc failed\n");
        *outSpecs = NULL;
        return 0;
    }

    /* Fill FSSpec array */
    short specIndex = 0;
    for (short i = 0; i < state->itemCount; i++) {
        Boolean isSelected = false;
        isSelected = state->items[i].selected;

        if (isSelected) {
            FolderItem* item = &state->items[i];

            /* Build FSSpec */
            specs[specIndex].vRefNum = state->vref;
            specs[specIndex].parID = state->currentDir;

            /* Convert name to Pascal string */
            size_t len = strlen(item->name);
            if (len > 255) len = 255;
            specs[specIndex].name[0] = (unsigned char)len;
            memcpy(&specs[specIndex].name[1], item->name, len);

            FINDER_LOG_DEBUG("FolderWindow_GetSelectedAsSpecs: [%d] name='%s' vref=%d parID=%d\n",
                           specIndex, item->name, state->vref, state->currentDir);

            specIndex++;
        }
    }

    *outSpecs = specs;
    return selectedCount;
}

/*
 * FolderWindow_GetSelectedFileIDs - Get FileIDs of selected items
 */
void FolderWindow_GetSelectedFileIDs(WindowPtr w, FileID* ids, short* count) {
    if (!w || !IsFolderWindow(w) || !ids || !count) { if (count) *count = 0; return; }

    FolderWindowState* state = GetFolderState(w);
    if (!state || !state->items) { *count = 0; return; }

    short n = 0;
    short max = *count > 0 ? *count : 32;
    for (short i = 0; i < state->itemCount && n < max; i++) {
        Boolean isSel = state->items[i].selected;
        if (isSel) {
            ids[n++] = state->items[i].fileID;
        }
    }
    *count = n;
}

/*
 * FolderWindow_GetVRef - Get volume reference for folder window
 */
VRefNum FolderWindow_GetVRef(WindowPtr w) {
    if (!w || !IsFolderWindow(w)) return 0;

    FolderWindowState* state = GetFolderState(w);
    if (!state) return 0;

    return state->vref;
}

/*
 * FolderWindow_GetCurrentDir - Get current directory ID for folder window
 */
DirID FolderWindow_GetCurrentDir(WindowPtr w) {
    if (!w || !IsFolderWindow(w)) return 0;

    FolderWindowState* state = GetFolderState(w);
    if (!state) return 0;

    return state->currentDir;
}

/*
 * Sort items by name (folders first, then alphabetically)
 */
static void SortFolderItemsByName(FolderItem* items, short count) {
    /* Straight alphabetical, folders interleaved with files.
     *
     * This used to hoist every folder above every file. That is the file
     * manager convention from elsewhere; the System 7 Finder's "by Name" is
     * one alphabetical run - "About This Mac" sorts above "Applications"
     * whether or not either is a folder. The comparison is case-insensitive
     * for the same reason: the Finder sorts through the international string
     * routines, which fold case. */
    for (short i = 0; i < count - 1; i++) {
        for (short j = 0; j < count - i - 1; j++) {
            if (strcasecmp(items[j].name, items[j+1].name) > 0) {
                FolderItem temp = items[j];
                items[j] = items[j+1];
                items[j+1] = temp;
            }
        }
    }
}

/*
 * Sort items by kind, then by name within each kind.
 *
 * The comparison is on the kind string the Kind column actually shows, not on
 * the raw OSType. Sorting by the type code grouped things the user sees as one
 * kind into separate runs whenever the codes differed - and folders, whose
 * type field is not a file type at all, came out in whatever order their
 * codes happened to fall in rather than alphabetically.
 */
static void SortFolderItemsByKind(FolderItem* items, short count) {
    /* Simple bubble sort */
    for (short i = 0; i < count - 1; i++) {
        for (short j = 0; j < count - i - 1; j++) {
            Boolean shouldSwap = false;

            int kindOrder = strcasecmp(GetFileKindString(&items[j]),
                                       GetFileKindString(&items[j+1]));
            if (kindOrder > 0) {
                shouldSwap = true;
            } else if (kindOrder == 0 &&
                       strcasecmp(items[j].name, items[j+1].name) > 0) {
                shouldSwap = true;
            }

            if (shouldSwap) {
                FolderItem temp = items[j];
                items[j] = items[j+1];
                items[j+1] = temp;
            }
        }
    }
}

/*
 * Sort items by size (folders first, then by size descending, then by name)
 */
static void SortFolderItemsBySize(FolderItem* items, short count) {
    /* Simple bubble sort */
    for (short i = 0; i < count - 1; i++) {
        for (short j = 0; j < count - i - 1; j++) {
            /* Largest first, ties broken by name. No folders-first rule:
             * System 7 sorts on the column, and a folder with no size simply
             * has none - which puts folders at the end here, where the
             * column shows them as "--". */
            Boolean shouldSwap = false;
            if (items[j].size < items[j+1].size) {
                shouldSwap = true;
            } else if (items[j].size == items[j+1].size &&
                       strcasecmp(items[j].name, items[j+1].name) > 0) {
                shouldSwap = true;
            }

            if (shouldSwap) {
                FolderItem temp = items[j];
                items[j] = items[j+1];
                items[j+1] = temp;
            }
        }
    }
}

/*
 * Sort items by date (folders first, then by modification date descending, then by name)
 */
static void SortFolderItemsByDate(FolderItem* items, short count) {
    /* Simple bubble sort */
    for (short i = 0; i < count - 1; i++) {
        for (short j = 0; j < count - i - 1; j++) {
            /* Most recently modified first, ties broken by name. */
            Boolean shouldSwap = false;
            if (items[j].modTime < items[j+1].modTime) {
                shouldSwap = true;
            } else if (items[j].modTime == items[j+1].modTime &&
                       strcasecmp(items[j].name, items[j+1].name) > 0) {
                shouldSwap = true;
            }

            if (shouldSwap) {
                FolderItem temp = items[j];
                items[j] = items[j+1];
                items[j+1] = temp;
            }
        }
    }
}

/*
 * Sort items by label (folders first, then by label index, then by name)
 */
static void SortFolderItemsByLabel(FolderItem* items, short count) {
    /* Simple bubble sort */
    for (short i = 0; i < count - 1; i++) {
        for (short j = 0; j < count - i - 1; j++) {
            Boolean shouldSwap = false;

            /* Grouped by label, ties broken by name. Unlabelled items are
             * label 0 and so gather at the end. */
            if (items[j].label < items[j+1].label) {
                shouldSwap = true;
            } else if (items[j].label == items[j+1].label &&
                       strcasecmp(items[j].name, items[j+1].name) > 0) {
                shouldSwap = true;
            }

            if (shouldSwap) {
                FolderItem temp = items[j];
                items[j] = items[j+1];
                items[j+1] = temp;
            }
        }
    }
}

static void FW_SortByMode(FolderItem* items, short n, short mode) {
    switch (mode) {
        case kViewBySize:  SortFolderItemsBySize(items, n); break;
        case kViewByKind:  SortFolderItemsByKind(items, n); break;
        case kViewByLabel: SortFolderItemsByLabel(items, n); break;
        case kViewByDate:  SortFolderItemsByDate(items, n); break;
        default:           SortFolderItemsByName(items, n); break;
    }
}

/*
 * FolderWindow_SortAndArrange - Sort items and arrange in grid
 * sortType: 0=none, 1=by Icon, 2=by Name, 3=by Size, 4=by Kind, 5=by Label, 6=by Date
 */
void FolderWindow_SortAndArrange(WindowPtr w, short sortType) {
    if (!w || !IsFolderWindow(w)) return;

    FolderWindowState* state = GetFolderState(w);
    if (!state || !state->items || state->itemCount == 0) return;

    FINDER_LOG_DEBUG("FolderWindow_SortAndArrange: sortType=%d, itemCount=%d\n",
                     sortType, state->itemCount);

    /* Folded-out folders fold back: the sort and the icon grid work on one level */
    FW_CollapseAll(state);

    /* Store the view mode and reset scroll */
    state->viewMode = sortType;
    state->scrollOffset = 0;

    /* The selection needs no saving across the sort: the flag rides in
     * FolderItem and the anchor is a FileID, so both move with the files. */

    /* Sort the items array */
    switch (sortType) {
        case kViewByName:
            SortFolderItemsByName(state->items, state->itemCount);
            FINDER_LOG_DEBUG("FolderWindow_SortAndArrange: Sorted by name\n");
            break;

        case kViewBySize:
            SortFolderItemsBySize(state->items, state->itemCount);
            FINDER_LOG_DEBUG("FolderWindow_SortAndArrange: Sorted by size\n");
            break;

        case kViewByKind:
            SortFolderItemsByKind(state->items, state->itemCount);
            FINDER_LOG_DEBUG("FolderWindow_SortAndArrange: Sorted by kind\n");
            break;

        case kViewByLabel:
            SortFolderItemsByLabel(state->items, state->itemCount);
            FINDER_LOG_DEBUG("FolderWindow_SortAndArrange: Sorted by label\n");
            break;

        case kViewByDate:
            SortFolderItemsByDate(state->items, state->itemCount);
            FINDER_LOG_DEBUG("FolderWindow_SortAndArrange: Sorted by date\n");
            break;

        case kViewByIcon:
        default:
            FINDER_LOG_DEBUG("FolderWindow_SortAndArrange: No sorting, just arranging\n");
            break;
    }

    /* For icon view, arrange in grid; for list view, just redraw */
    if (sortType <= kViewByIcon) {
        FolderWindow_CleanUp(w, false);  /* false = arrange all items */
    } else {
        /* List view: just trigger a redraw, no icon grid needed */
        if (state->viewMode <= kViewByIcon) FW_SaveAllPositions(w, state);   /* Clean Up changes the places, so they are kept */
    PostEvent(updateEvt, (unsigned long)(uintptr_t)w);
    }
}

/* Redraws every folder window (a label's name or colour changed). */
void FolderWindow_RefreshAll(void) {
    for (int i = 0; i < MAX_FOLDER_WINDOWS; i++)
        if (gFolderWindows[i].window) PostEvent(updateEvt, (unsigned long)(uintptr_t)gFolderWindows[i].window);
}

/*
 * FolderWindow_SetLabelOnSelected - Apply label to selected items
 */
void FolderWindow_SetLabelOnSelected(WindowPtr w, short labelIndex) {
    if (!w || !IsFolderWindow(w)) return;

    FolderWindowState* state = GetFolderState(w);
    if (!state || !state->items) return;

    FINDER_LOG_DEBUG("FolderWindow_SetLabelOnSelected: labelIndex=%d, itemCount=%d\n",
                     labelIndex, state->itemCount);

    /* Apply label to all selected items */
    int labeledCount = 0;
    for (short i = 0; i < state->itemCount; i++) {
        Boolean isSelected = state->items[i].selected;

        if (isSelected) {
            state->items[i].label = labelIndex;
            labeledCount++;

            /* Persist label to VFS overlay via Finder flags bits 1-3 */
            {

                CatEntry ce;
                if (VFS_GetByID(state->vref, state->items[i].fileID, &ce)) {
                    uint16_t newFlags = (ce.flags & ~0x000E) | ((FinderLabel_ToFlagsBits(labelIndex) & 0x07) << 1);
                    VFS_SetCatEntryInfo(state->vref, state->items[i].fileID,
                                        ce.type, ce.creator, newFlags);
                }
            }

            FINDER_LOG_DEBUG("FolderWindow_SetLabelOnSelected: Set label %d on item %d '%s'\n",
                           labelIndex, i, state->items[i].name);
        }
    }

    FINDER_LOG_DEBUG("FolderWindow_SetLabelOnSelected: Labeled %d items\n", labeledCount);

    /* Trigger redraw */
    PostEvent(updateEvt, (unsigned long)(uintptr_t)w);
}

/*
 * FolderWindow_CleanUp - Arrange icons in a grid pattern
 */
void FolderWindow_CleanUp(WindowPtr w, Boolean selectedOnly) {
    if (!w || !IsFolderWindow(w)) return;

    FolderWindowState* state = GetFolderState(w);
    if (!state || !state->items) return;

    /* Grid parameters - matching classic Mac OS */
    FINDER_LOG_DEBUG("FolderWindow_CleanUp: Arranging %d items, selectedOnly=%d\n",
                     state->itemCount, selectedOnly);

    /* Fill the grid, skipping slots that items we are leaving put already sit
     * on. Cleaning up a selection used to pack the selected icons from slot 0
     * regardless of what was there, so tidying one icon dropped it on top of
     * whatever occupied the first position. Only the icons being arranged
     * move; they take the free slots in order. */
    short slot = 0;
    for (short i = 0; i < state->itemCount; i++) {
        if (selectedOnly && !state->items[i].selected) continue;

        if (selectedOnly) {
            /* Advance past any slot an unmoved icon is already sitting on. */
            Boolean taken;
            do {
                Point candidate = FW_GridPosition(w, slot);
                taken = false;
                for (short k = 0; k < state->itemCount; k++) {
                    if (state->items[k].selected) continue;
                    if (state->items[k].position.h == candidate.h &&
                        state->items[k].position.v == candidate.v) {
                        taken = true;
                        break;
                    }
                }
                if (taken) slot++;
            } while (taken && slot < state->itemCount * 2);
        }

        { Point p_ = FW_GridPosition(w, slot);
          state->items[i].position.h = p_.h;
          state->items[i].position.v = p_.v; }
        slot++;

        FINDER_LOG_DEBUG("FolderWindow_CleanUp: Item %d '%s' -> (%d, %d)\n",
                       i, state->items[i].name,
                       state->items[i].position.h, state->items[i].position.v);
    }

    /* Trigger redraw */
    PostEvent(updateEvt, (unsigned long)(uintptr_t)w);

    FINDER_LOG_DEBUG("FolderWindow_CleanUp: Complete\n");
}

/* Update window proc for folder windows */
void FolderWindowProc(WindowPtr window, short message, long param)
{
    switch (message) {
        case 0:  /* wDraw = 0, draw content only */
            /* Draw window contents - NO CHROME! */
            FINDER_LOG_DEBUG("Finder: FolderWindowProc drawing content\n");
            FolderWindow_Draw(window);
            break;

        case 1:  /* wHit = 1, handle click in content */
            /* Handle click in content */
            FINDER_LOG_DEBUG("Click in folder window at (%d,%d)\n",
                         (short)(param >> 16), (short)(param & 0xFFFF));
            break;

        default:
            break;
    }
}

/*
 * GhostEraseIf stub - desktop_manager.c has the real implementation
 * This is needed because FolderWindow_Draw calls it to be safe
 */
static void GhostEraseIf(void) {
    /* Call the real ghost eraser from desktop_manager.c */

    Desktop_GhostEraseIf();
}

/*
 * CleanupFolderWindow - Clean up state when a folder window is closed.
 * Frees items/selection arrays and clears the window slot for reuse.
 */
void CleanupFolderWindow(WindowPtr w) {
    if (!w) return;
    FolderWindow_SaveBounds(w);          /* the folder keeps where its window was left */

    for (int i = 0; i < MAX_FOLDER_WINDOWS; i++) {
        if (gFolderWindows[i].window == w) {
            /* Free allocated arrays (with corruption guard) */
            if (gFolderWindows[i].state.itemCount <= 1000 &&
                gFolderWindows[i].state.items) {
                DisposePtr((Ptr)gFolderWindows[i].state.items);
            }

            /* Reset slot for reuse */
            gFolderWindows[i].window = NULL;
            gFolderWindows[i].state.items = NULL;
            gFolderWindows[i].state.itemCount = 0;
            gFolderWindows[i].state.anchorID = 0;
            gFolderWindows[i].state.viewMode = kViewByIcon;
            gFolderWindows[i].state.scrollOffset = 0;
            gFolderWindows[i].state.typeAheadLen = 0;
            return;
        }
    }
}

/* Open one file named by a ring-3 Finder, which has no FolderWindowState of its own: the same rules apply - the Trash,
 * the files the system uses, the System suitcase, a missing creator - because they live in the opening path itself. */
void FolderWindow_OpenFileAt(VRefNum vref, DirID dir, const char* name, uint32_t type, FileID id) {
    FolderWindowState st;
    memset(&st, 0, sizeof st);
    st.vref = vref; st.currentDir = dir;
    if (Trash_IsInside(vref, id)) {
        char msg[160]; snprintf(msg, sizeof msg, "If you wish to open %s, then you must first remove it from the trash", name);
        Finder_Alert(msg);
        return;
    }
    FolderWindow_OpenFileNamed(&st, name, type);
}
