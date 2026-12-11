#include "FS/hfs_endian.h"
#include "MemoryMgr/MemoryManager.h"
#include "main.h"
#include "Platform/x86_64/toolbox_bridge.h"
#include "Finder/desktop_manager.h"
#include "Finder/folder_window.h"
/* #include "SystemTypes.h" */
/*
 * RE-AGENT-BANNER
 * Desktop Manager Implementation
 *
 * Reverse-engineered from System 7 Finder.rsrc
 * Source:  3_resources/Finder.rsrc
 *
 * Evidence sources:
 * - String analysis: "Clean Up Desktop", "Rebuilding the desktop file"
 * - String analysis: "was found on the desktop", "on the desktop"
 * - Desktop database management functionality
 *
 * This module handles desktop icon positioning and desktop database management.
 */

// #include "CompatibilityFix.h" // Removed
#include "SystemTypes.h"
#include <string.h>
#include <stdlib.h>  /* For abs() */

#include "Finder/finder.h"
#include "Finder/finder_types.h"
#include "FileMgr/file_manager.h"
/* Use local headers instead of system headers */
#include "MemoryMgr/memory_manager_types.h"
#include "ResourceManager.h"
#include "PatternMgr/pattern_manager.h"
#include "FS/vfs.h"
#include "FS/vfs_ops.h"
#include "Finder/Icon/icon_types.h"
#include "Finder/Icon/icon_label.h"
#include "Finder/Icon/icon_system.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDraw/DisplayBezel.h"
#include "QuickDrawConstants.h"
#include "System71StdLib.h"
#include "Finder/FinderLogging.h"
#include "EventManager/EventManager.h"
#include "WindowManager/WindowManager.h"

/* HD Icon data - still needed by icon_system.c */
extern const uint8_t g_HDIcon[128];
extern const uint8_t g_HDIconMask[128];

/* DVI_DEBUG: Set to 1 to enable verbose DrawVolumeIcon debugging
 * WARNING: Enabling causes performance impact on ARM64 */
#define DVI_DEBUG 0

/* Forward declarations */
void RefreshDesktopRect(const Rect* rectToRefresh);

#if DVI_DEBUG
#define DVI_LOG(msg) do { extern void serial_puts(const char*); serial_puts(msg); uart_flush(); } while(0)
#else
#define DVI_LOG(msg) ((void)0)
#endif

/* Debug output */
extern void serial_puts(const char* str);

/* External function declarations */
extern int snprintf(char* str, size_t size, const char* format, ...);
extern bool Trash_IsEmptyAll(void);
/* NewPtr now provided by MemoryManager.h */
extern void InvalRect(const Rect* badRect);
extern void SetDeskHook(void (*hookProc)(RgnHandle));

extern GrafPtr g_currentPort;


/* Desktop Database Constants */
#define kDesktopDatabaseName    PSTR("Desktop DB")
#define kDesktopIconSpacing     80          /* Pixel spacing between icons */
#define kDesktopMargin          20          /* Margin from screen edge */
#define kMaxDesktopIcons        256         /* Maximum icons on desktop */

/* Grid and icon sizing (System 7-ish) */
enum { kGridW = 8, kGridH = 12, kIconW = 32, kIconH = 32 };

/* Drag threshold for distinguishing clicks from drags */
#define kDragThreshold 4

/* External globals */
extern QDGlobals qd;
extern void QD_SetScreenPort(void);  /* QuickDraw globals from main.c */
extern void* framebuffer;
extern uint32_t fb_width, fb_height;
extern uint32_t desk_width, desk_height;
extern uint32_t fb_pitch;


/* Global tracking guard for modal drag loops */
volatile Boolean gInMouseTracking = false;

/* Index of icon being dragged (-1 if none) */
static short gDraggingIconIndex = -1;

/* Global Desktop State */
static Boolean g_deskOwned;                 /* the Finder draws the icons (see below) */
static DesktopItem *gDesktopIcons = nil;   /* Array of desktop items (universal system) */
static short gDesktopIconCount = 0;         /* Number of icons on desktop */
static Boolean gDesktopNeedsCleanup = false; /* Desktop needs reorganization */
static VRefNum gBootVolumeRef = 0;          /* Boot volume reference */
static Boolean gVolumeIconVisible = false;   /* Is volume icon shown on desktop */
static DesktopItem gDesktopIconStatic[kMaxDesktopIcons]; /* Static fallback storage */
static Boolean gDesktopIconStaticInUse = false;

/* Icon selection and dragging state */
static short gSelectedIcon = -1;             /* Index of selected icon (-1 = none) */
/* Unused - reserved for future drag/click tracking:
static Point gOriginalPos = {0, 0};
static UInt32 gLastClickTime = 0;
static Point gLastClickPos = {0, 0};
*/

/* Same-icon double-click tracking (Classic Finder behavior) */
static short sLastClickIcon = -1;            /* Icon clicked last time */
static UInt32 sLastClickTicks = 0;           /* When it was clicked */

/* Forward Declarations */
static OSErr LoadDesktopDatabase(short vRefNum);
static OSErr SaveDesktopDatabase(short vRefNum);
static OSErr AllocateDesktopIcons(void);
/* Unused functions in #if 0 block:
static Point CalculateNextIconPosition(void);
static Boolean IsPositionOccupied(Point position);
*/
static OSErr ScanDirectoryForDesktopEntries(short vRefNum, long dirID, short databaseRefNum);
static Point SnapToGrid(Point p);
DirID Desktop_FolderDir(VRefNum vref);
static void UpdateIconRect(short iconIndex, Rect *outRect);
static short IconAtPoint(Point where);
static void GhostXOR(const Rect* r);
static void GhostEraseIf(void);
static void GhostShowAt(const Rect* r);
static void DesktopYield(void);
static void TrackIconDragSync(short iconIndex, Point startPt);

/* Helper forward declarations */
static WindowPtr Finder_GetFrontVisibleWindow(void);
static Boolean Finder_GetWindowBounds(WindowPtr window, Rect* outBounds);
static void Finder_EraseRegionExcludingRect(RgnHandle baseRgn, const Rect* excludeRect);

static WindowPtr Finder_GetFrontVisibleWindow(void)
{
    WindowPtr front = FrontWindow();
    while (front && !front->visible) {
        front = front->nextWindow;
    }
    return front;
}

static Boolean Finder_GetWindowBounds(WindowPtr window, Rect* outBounds)
{
    if (!window || !outBounds) {
        return false;
    }

    /* Prefer strucRgn - the window's STRUCTURE, which includes the title bar
     * and frame. This used to prefer visRgn, the visible CONTENT region, which
     * stops below the title bar. Callers use this rect to decide which part of
     * the screen to keep clear when repainting the desktop, so taking the
     * content rect meant the desktop pattern was painted straight over the
     * title bar: content survived, chrome was wiped, and the window rendered as
     * a bare white box with no title bar or close box. */
    if (window->strucRgn && *window->strucRgn) {
        *outBounds = (*window->strucRgn)->rgnBBox;
    } else if (window->visRgn && *window->visRgn) {
        *outBounds = (*window->visRgn)->rgnBBox;
    } else {
        *outBounds = window->port.portBits.bounds;
    }

    return (outBounds->left < outBounds->right) && (outBounds->top < outBounds->bottom);
}

static void Finder_EraseRectSection(const Rect* rect)
{
    if (!rect || rect->left >= rect->right || rect->top >= rect->bottom) {
        return;
    }

    RgnHandle temp = NewRgn();
    if (temp) {
        RectRgn(temp, rect);
        EraseRgn(temp);
        DisposeRgn(temp);
    } else {
        EraseRect(rect);
    }
}

static void Finder_EraseRegionExcludingRect(RgnHandle baseRgn, const Rect* excludeRect)
{
    if (!baseRgn || !*baseRgn) {
        return;
    }

    if (!excludeRect) {
        EraseRgn(baseRgn);
        return;
    }

    Rect baseBounds = (*baseRgn)->rgnBBox;
    Rect overlap;
    if (!SectRect(&baseBounds, excludeRect, &overlap)) {
        EraseRgn(baseRgn);
        return;
    }

    /* Top strip */
    if (baseBounds.top < overlap.top) {
        Rect topRect = baseBounds;
        topRect.bottom = overlap.top;
        Finder_EraseRectSection(&topRect);
    }

    /* Bottom strip */
    if (overlap.bottom < baseBounds.bottom) {
        Rect bottomRect = baseBounds;
        bottomRect.top = overlap.bottom;
        Finder_EraseRectSection(&bottomRect);
    }

    /* Middle strips (left/right) */
    Rect middleRect = baseBounds;
    middleRect.top = (baseBounds.top > overlap.top) ? baseBounds.top : overlap.top;
    middleRect.bottom = (baseBounds.bottom < overlap.bottom) ? baseBounds.bottom : overlap.bottom;
    if (middleRect.top < middleRect.bottom) {
        if (baseBounds.left < overlap.left) {
            Rect leftRect = middleRect;
            leftRect.right = overlap.left;
            Finder_EraseRectSection(&leftRect);
        }
        if (overlap.right < baseBounds.right) {
            Rect rightRect = middleRect;
            rightRect.left = overlap.right;
            Finder_EraseRectSection(&rightRect);
        }
    }
}

/*
 * NOTE on why the desktop erase can only hold back one window.
 *
 * The obvious implementation is to copy the paint region and subtract each
 * visible window's structure region with DiffRgn, leaving the genuinely exposed
 * desktop. That does not work here: QuickDraw/Regions.c DiffRgn is a stub whose
 * final statement is CopyRgn(srcRgnA, dstRgn), so it returns the first operand
 * unchanged and subtracts nothing. Attempting it erases the whole desktop
 * including the windows, which then never get repainted.
 *
 * The underlying reason is that struct Region here carries only rgnSize and
 * rgnBBox - regions are effectively rectangles, and the difference of two
 * rectangles is not a rectangle, so it cannot be represented. Fixing this needs
 * a real region representation (scanline or rectangle-list) plus matching
 * rendering, not a patch to DiffRgn.
 *
 * Consequences worth knowing about:
 *   - Only the frontmost window can be protected from the desktop erase, so a
 *     second overlapping window can still be painted over.
 *   - DragWindow computes its uncovered-desktop region with
 *     DiffRgn(oldRgn, newRgn, uncoveredRgn), which therefore yields the entire
 *     old window rectangle rather than just the newly exposed part. That is a
 *     strong candidate for the desktop artifacts seen after dragging a window.
 */

static bool EnsureIconSystemInitialized(void)
{
    static bool sIconInitAttempted = false;
    static bool sIconInitResult = false;

    if (!sIconInitAttempted) {
        sIconInitResult = Icon_Init();
        sIconInitAttempted = true;
    }
    return sIconInitResult;
}

static void Desktop_BuildFileKind(const DesktopItem* item, FileKind* outKind)
{
    if (!item || !outKind) {
        return;
    }

    /* CRITICAL FIX: Use memset instead of aggregate init to avoid ARM64 hang */
    memset(outKind, 0, sizeof(FileKind));
    outKind->path = NULL;
    outKind->hasCustomIcon = false;

    /* CRITICAL FIX: Use safe byte-by-byte read for item->type */
    const UInt8* typePtr = (const UInt8*)&item->type;
    DesktopItemType itemType = (DesktopItemType)(
        ((UInt32)typePtr[0]) |
        ((UInt32)typePtr[1] << 8) |
        ((UInt32)typePtr[2] << 16) |
        ((UInt32)typePtr[3] << 24)
    );

    switch (itemType) {
        case kDesktopItemTrash:
            outKind->isTrash = true;
            outKind->isTrashFull = !Trash_IsEmptyAll();
            outKind->isFolder = true;
            break;
        case kDesktopItemVolume:
            outKind->isVolume = true;
            break;
        case kDesktopItemFolder:
            outKind->isFolder = true;
            break;
        case kDesktopItemApplication:
            /* CRITICAL FIX: Safe read for fileType/creator */
            {
                const UInt8* ftPtr = (const UInt8*)&item->data.file.fileType;
                OSType ft = ((UInt32)ftPtr[0]) | ((UInt32)ftPtr[1] << 8) |
                           ((UInt32)ftPtr[2] << 16) | ((UInt32)ftPtr[3] << 24);
                const UInt8* crPtr = (const UInt8*)&item->data.file.creator;
                OSType cr = ((UInt32)crPtr[0]) | ((UInt32)crPtr[1] << 8) |
                           ((UInt32)crPtr[2] << 16) | ((UInt32)crPtr[3] << 24);
                outKind->type = ft ? ft : FOURCC('A','P','P','L');
                outKind->creator = cr;
            }
            break;
        case kDesktopItemFile:
            {
                const UInt8* ftPtr = (const UInt8*)&item->data.file.fileType;
                OSType ft = ((UInt32)ftPtr[0]) | ((UInt32)ftPtr[1] << 8) |
                           ((UInt32)ftPtr[2] << 16) | ((UInt32)ftPtr[3] << 24);
                const UInt8* crPtr = (const UInt8*)&item->data.file.creator;
                OSType cr = ((UInt32)crPtr[0]) | ((UInt32)crPtr[1] << 8) |
                           ((UInt32)crPtr[2] << 16) | ((UInt32)crPtr[3] << 24);
                outKind->type = ft;
                outKind->creator = cr;
            }
            break;
        case kDesktopItemAlias:
            outKind->type = FOURCC('a','l','i','s');
            break;
        default:
            break;
    }
}

static int Desktop_LabelOffsetForItem(const DesktopItem* item)
{
    if (!item) {
        return kIconH;
    }

    /* CRITICAL FIX: Use byte-by-byte read to avoid ARM64 misaligned access hang */
    const UInt8* typePtr = (const UInt8*)&item->type;
    DesktopItemType itemType = (DesktopItemType)(
        ((UInt32)typePtr[0]) |
        ((UInt32)typePtr[1] << 8) |
        ((UInt32)typePtr[2] << 16) |
        ((UInt32)typePtr[3] << 24)
    );

    switch (itemType) {
        case kDesktopItemTrash:
            return 48;
        case kDesktopItemVolume:
            return 48;   /* the drive enclosure is a full-height icon, like the Trash */
        default:
            return kIconH;
    }
}

static void Desktop_DrawIconsCommon(RgnHandle clip)
{
    if (g_deskOwned) return;                 /* the Finder draws them */
    if (!EnsureIconSystemInitialized()) {
        return;
    }

    /*
     * Desktop icon positions are global screen coordinates, so this has to draw
     * in the screen port. One caller reaches here with a window's port current
     * - ShowWindow redraws the desktop icons before painting the window - and
     * the icons were then mapped through that window's origin and landed
     * somewhere else entirely, wiping the correctly drawn ones.
     *
     * It only showed up on a boot with no input: that path runs an extra
     * desktop redraw the tablet boot never reaches, which is why the volume and
     * Trash icons were missing there and present with a tablet attached.
     */
    extern GrafPtr QD_GetScreenPort(void);
    GrafPtr screenPort = QD_GetScreenPort();
    GrafPtr iconSavePort;
    RgnHandle iconSaveClip = NULL;

    GetPort(&iconSavePort);
    if (screenPort && iconSavePort != screenPort) {
        SetPort(screenPort);
    }
    /* And the clip: arriving from a window repaint leaves it narrowed to that
     * window, which would discard icons that sit outside it. */
    if (screenPort && screenPort->clipRgn && *(screenPort->clipRgn)) {
        iconSaveClip = NewRgn();
        if (iconSaveClip) {
            CopyRgn(screenPort->clipRgn, iconSaveClip);
        }
    }
    {
        Rect deskClip;
        deskClip.left   = qd.screenBits.bounds.left;
        deskClip.top    = 20;    /* keep the menu bar clear */
        deskClip.right  = (SInt16)desk_width;
        deskClip.bottom = (SInt16)desk_height;
        ClipRect(&deskClip);
    }

    (void)clip;  /* Clipping handled by QuickDraw port */

    /* Desktop labels sit on pastel purple (folder windows keep white). */
    IconLabel_SetBackground(0xFFE1D8F8u);

    for (int i = 0; i < gDesktopIconCount; i++) {
        if (i == gDraggingIconIndex) {
            continue;
        }

        /* CRITICAL FIX: Use byte-by-byte read to avoid ARM64 misaligned access */
        UInt8* typePtr = (UInt8*)&gDesktopIcons[i].type;
        DesktopItemType itemType = (DesktopItemType)(
            ((UInt32)typePtr[0]) |
            ((UInt32)typePtr[1] << 8) |
            ((UInt32)typePtr[2] << 16) |
            ((UInt32)typePtr[3] << 24)
        );
        if (itemType == kDesktopItemVolume && !gVolumeIconVisible) {
            continue;
        }

        /* CRITICAL FIX: Use memset instead of aggregate init to avoid ARM64 hang */
        FileKind fk;
        memset(&fk, 0, sizeof(FileKind));
        Desktop_BuildFileKind(&gDesktopIcons[i], &fk);

        /* CRITICAL FIX: Use memset instead of aggregate init to avoid ARM64 hang */
        IconHandle handle;
        memset(&handle, 0, sizeof(IconHandle));
        bool resolved = Icon_ResolveForNode(&fk, &handle);

        const IconFamily* famPtr = handle.fam;
        bool needDefault = (!resolved || !famPtr);
        if (needDefault) {
            /* Reuse itemType from earlier read instead of accessing gDesktopIcons[i].type again */
            switch (itemType) {
                case kDesktopItemFolder:
                    handle.fam = IconSys_DefaultFolder();
                    break;
                case kDesktopItemVolume:
                    handle.fam = IconSys_DefaultVolume();
                    break;
                case kDesktopItemTrash:
                    handle.fam = fk.isTrashFull ? IconSys_TrashFull() : IconSys_TrashEmpty();
                    break;
                default:
                    handle.fam = IconSys_DefaultDoc();
                    break;
            }
        }

        bool selected = (gSelectedIcon == i);
        handle.selected = selected;

        /* Desktop icons use global screen coordinates - no conversion needed
         * gDesktopIcons[i].position is already in global screen coordinates */
        /* CRITICAL FIX: Explicit field copy instead of struct assignment */
        Point screenPos;
        screenPos.h = gDesktopIcons[i].position.h;
        screenPos.v = gDesktopIcons[i].position.v;

        int centerX = screenPos.h + (kIconW / 2);
        int topY = screenPos.v;
        int labelOffset = Desktop_LabelOffsetForItem(&gDesktopIcons[i]);

        {   /* an icon whose window is open is a silhouette of grey checks until that window is closed */
            
            
            Boolean open = false;
            if (gDesktopIcons[i].type == kDesktopItemVolume)      open = FolderWindow_IsOpen(gBootVolumeRef, 2);
            else if (gDesktopIcons[i].type == kDesktopItemTrash)  open = FolderWindow_IsTrashOpen();
            else if (gDesktopIcons[i].type == kDesktopItemFolder) open = FolderWindow_IsOpen(gBootVolumeRef, (DirID)gDesktopIcons[i].data.folder.dirID);
            Icon_SetOpenLook(open);
        }
        Icon_DrawWithLabelOffset(&handle,
                                 gDesktopIcons[i].name,
                                 centerX,
                                 topY,
                                 labelOffset,
                                 selected);
        Icon_SetOpenLook(false);

#ifdef DESKTOP_DEBUG_OUTLINES
        Rect outline = {
            .top = screenPos.v,
            .left = screenPos.h,
            .bottom = screenPos.v + kIconH,
            .right = screenPos.h + kIconW
        };
        FrameRect(&outline);
#endif
    }

    IconLabel_SetBackground(0xFFFFFFFFu);

    if (iconSaveClip) {
        SetClip(iconSaveClip);
        DisposeRgn(iconSaveClip);
    }
    if (iconSavePort) {
        SetPort(iconSavePort);
    }
}

/* Public function to draw the desktop */
void DrawDesktop(void);
void DrawVolumeIcon(void);

/*
 * CleanUpDesktop - Arranges all desktop icons in a grid pattern

 */
OSErr CleanUpDesktop(void)
{
    OSErr err = noErr;
    Point currentPos;
    short iconIndex;
    short iconsPerRow;
    short currentRow = 0;
    short currentCol = 0;

    /* Calculate icons per row based on screen width */
    iconsPerRow = (qd.screenBits.bounds.right - (kDesktopMargin * 2)) / kDesktopIconSpacing;

    /* Starting position */
    currentPos.h = kDesktopMargin;
    currentPos.v = kDesktopMargin + 40; /* Leave space for menu bar */

    /* Arrange all desktop icons in grid */
    for (iconIndex = 0; iconIndex < gDesktopIconCount; iconIndex++) {
        /* Calculate grid position */
        currentPos.h = kDesktopMargin + (currentCol * kDesktopIconSpacing);
        currentPos.v = kDesktopMargin + 40 + (currentRow * kDesktopIconSpacing);

        /* Update icon position */
        gDesktopIcons[iconIndex].position = currentPos;

        /* Move to next grid position */
        currentCol++;
        if (currentCol >= iconsPerRow) {
            currentCol = 0;
            currentRow++;
        }
    }

    /* Save updated positions to desktop database */
    err = SaveDesktopDatabase(0); /* System volume */
    if (err != noErr) {
        return err;
    }

    /* Redraw desktop */
    InvalRect(&qd.screenBits.bounds);
    DrawDesktop();  /* Draw the desktop pattern */
    gDesktopNeedsCleanup = false;

    return noErr;
}


/* ============================================================================
 * The Finder owns the desktop's icons.
 *
 * The system paints the backdrop (pattern, wallpaper); the Finder - a ring-3 process - draws the icons on it, takes the
 * clicks and the drags, and keeps the model. Whenever the desk hook repaints part of the backdrop it records the rectangle
 * here and posts the Finder an event; the Finder asks for the pieces of it that no window covers (Desktop_RingBegin) and
 * draws its icons into them.
 * ============================================================================ */
static void Finder_DeskHook(RgnHandle invalidRgn);
/* g_deskOwned is sticky: once the Finder has taken the icons, a dead Finder leaves a bare desktop */
static Rect g_dirty[16]; static int g_dirtyN;
static Boolean g_dupdPending;
static Rect g_clipSave; static Boolean g_ringHidden;

Boolean Desktop_FinderOwns(void) { return g_deskOwned; }

static void Desk_AddDirty(const Rect* r) {
    
    Rect n = *r;
    if (n.top < 20) n.top = 20;
    if (n.left >= n.right || n.top >= n.bottom) return;
    for (int i = 0; i < g_dirtyN; i++) {                       /* touching or overlapping: one rectangle */
        Rect* d = &g_dirty[i];
        if (n.left <= d->right && n.right >= d->left && n.top <= d->bottom && n.bottom >= d->top) {
            if (n.left < d->left) d->left = n.left;
            if (n.top < d->top) d->top = n.top;
            if (n.right > d->right) d->right = n.right;
            if (n.bottom > d->bottom) d->bottom = n.bottom;
            goto posted;
        }
    }
    if (g_dirtyN < 16) g_dirty[g_dirtyN++] = n;
    else { Rect* d = &g_dirty[15]; if (n.left < d->left) d->left = n.left; if (n.top < d->top) d->top = n.top; if (n.right > d->right) d->right = n.right; if (n.bottom > d->bottom) d->bottom = n.bottom; }
posted:
    if (!g_dupdPending && UserToolbox_PostToFinder(0x64757064u /* dupd */)) g_dupdPending = true;
}

/* The Finder takes the icons: the backdrop is painted afresh over the kernel's own icons, and it is told to draw its own. */
void Desktop_FinderTakes(void) {
    
    extern uint32_t fb_width, fb_height;
    g_deskOwned = true; g_dirtyN = 0; g_dupdPending = false;
    Rect all; SetRect(&all, 0, 20, (short)fb_width, (short)fb_height);
    RgnHandle rg = NewRgn();
    if (rg) { CursorLift(); RectRgn(rg, &all); Finder_DeskHook(rg); DisposeRgn(rg); CursorDrop(); }
}

/* Subtract b from a: up to four pieces. */
static int Desk_Minus(const Rect* a, const Rect* b, Rect* out) {
    if (b->left >= a->right || b->right <= a->left || b->top >= a->bottom || b->bottom <= a->top) { out[0] = *a; return 1; }
    int n = 0;
    if (b->top > a->top)       { out[n] = *a; out[n].bottom = b->top; n++; }
    if (b->bottom < a->bottom) { out[n] = *a; out[n].top = b->bottom; n++; }
    short t = b->top > a->top ? b->top : a->top, bt = b->bottom < a->bottom ? b->bottom : a->bottom;
    if (b->left > a->left)     { out[n] = *a; out[n].top = t; out[n].bottom = bt; out[n].right = b->left; n++; }
    if (b->right < a->right)   { out[n] = *a; out[n].top = t; out[n].bottom = bt; out[n].left = b->right; n++; }
    return n;
}

/* What the Finder is to draw its icons on: the repainted part of the backdrop, less every window over it, as rectangles.
 * Hides the cursor so its saved pixels do not come back over the icons; Desktop_RingEnd shows it again. */
int Desktop_RingBegin(Rect* out, int max, const Rect* only, int noWindows) {
    
    extern GrafPtr QD_GetScreenPort(void);
    Rect pieces[64]; int n = 0;
    if (only) { pieces[n] = *only; if (pieces[n].top < 20) pieces[n].top = 20; if (pieces[n].left < pieces[n].right && pieces[n].top < pieces[n].bottom) n++; }   /* just this rectangle, no backdrop repainted */
    else { for (int i = 0; i < g_dirtyN && n < 60; i++) pieces[n++] = g_dirty[i];
    g_dirtyN = 0; g_dupdPending = false; }
    for (WindowPtr w = noWindows ? NULL : FrontWindow(); w; w = w->nextWindow) {
        Rect wb;
        if (!w->visible || !Finder_GetWindowBounds(w, &wb)) continue;
        Rect next[64]; int m = 0;
        for (int i = 0; i < n; i++) {
            Rect part[4]; int k = Desk_Minus(&pieces[i], &wb, part);
            for (int j = 0; j < k && m < 64; j++) next[m++] = part[j];
        }
        memcpy(pieces, next, sizeof(Rect) * m); n = m;
    }
    int c = 0;
    for (int i = 0; i < n && c < max; i++) if (pieces[i].left < pieces[i].right && pieces[i].top < pieces[i].bottom) out[c++] = pieces[i];
    GrafPtr sp = QD_GetScreenPort();
    if (sp) { SetPort(sp); g_clipSave = sp->portRect; }
    if (c && !g_ringHidden) { CursorLift(); g_ringHidden = true; }
    return c;
}

void Desktop_RingClip(const Rect* r) { ClipRect(r); }

/* The Finder moved or removed an icon: the backdrop is painted afresh where it was, and the Finder is asked to draw what is there. */
void Desktop_RingInval(const Rect* r) {
    
    RgnHandle rg = NewRgn();
    if (rg) { CursorLift(); RectRgn(rg, r); Finder_DeskHook(rg); DisposeRgn(rg); CursorDrop(); }
}
void Desktop_RingEnd(void) {
    
    extern uint32_t fb_width, fb_height;
    Rect all; SetRect(&all, 0, 0, (short)fb_width, (short)fb_height); ClipRect(&all);
    ShowCursor();
}

/* One icon the Finder asked for: kind 0 a disk, 1 the Trash (the kernel knows whether it holds anything). */
void Desktop_PlotSpecial(int kind, int cx, int top, int flags, const char* name) {
    if (!EnsureIconSystemInitialized()) return;
    DesktopItem it; memset(&it, 0, sizeof it);
    it.type = kind == 1 ? kDesktopItemTrash : kDesktopItemVolume;
    strncpy(it.name, name, sizeof it.name - 1);
    FileKind fk; memset(&fk, 0, sizeof fk);
    Desktop_BuildFileKind(&it, &fk);
    IconHandle h; memset(&h, 0, sizeof h);
    if (!Icon_ResolveForNode(&fk, &h) || !h.fam) h.fam = kind == 1 ? (fk.isTrashFull ? IconSys_TrashFull() : IconSys_TrashEmpty()) : IconSys_DefaultVolume();
    h.selected = (flags & 1) != 0;
    IconLabel_SetBackground(0xFFE1D8F8u);
    Icon_SetOpenLook((flags & 4) != 0);
    Icon_DrawWithLabelOffset(&h, it.name, cx, top, Desktop_LabelOffsetForItem(&it), h.selected);
    Icon_SetOpenLook(false);
    IconLabel_SetBackground(0xFFFFFFFFu);
}

/* The Finder says which desktop icon is selected, so the kernel's menus (Put Away, Eject, Make Alias) enable for it. kind: 0 none,
 * 1 disk, 2 Trash, 3 an item in the Desktop Folder. */
static struct { int kind; VRefNum vref; long id; } g_deskSel;
void Desktop_FinderSelects(int kind, VRefNum vref, long id) { g_deskSel.kind = kind; g_deskSel.vref = vref; g_deskSel.id = id; }

/*
 * Finder_DeskHook - Called by Window Manager to let Finder draw desktop
 * This is called during PaintBehind when the desktop needs updating
 */
static void Finder_DeskHook(RgnHandle invalidRgn)
{
    GrafPtr savePort;
    GetPort(&savePort);
    QD_SetScreenPort();  /* the desktop is drawn in global coordinates */

    /* Clip to the invalid region */
    RgnHandle desktopClip = NewRgn();
    if (desktopClip) {
        /* CRITICAL FIX: Explicit field copy instead of struct assignment for ARM64 */
        Rect desktopRect;
        desktopRect.top = qd.screenBits.bounds.top;
        desktopRect.left = qd.screenBits.bounds.left;
        desktopRect.bottom = (SInt16)desk_height;
        desktopRect.right = (SInt16)desk_width;
        desktopRect.top = 20;  /* Exclude menu bar */
        RectRgn(desktopClip, &desktopRect);
        if (invalidRgn) {
            SectRgn(invalidRgn, desktopClip, desktopClip);
        }
        SetClip(desktopClip);
    } else if (invalidRgn) {
        SetClip(invalidRgn);
    }

    /* Set the desktop background pattern from Pattern Manager before erasing.
     * PM_SetBackPat intentionally keeps port bkPat as white (for windows),
     * but the desktop needs the actual gray/custom pattern. */
    extern void PM_GetBackPat(Pattern *pat);
    extern void BackPat(const Pattern *pat);
    Pattern desktopPat;
    PM_GetBackPat(&desktopPat);
    BackPat(&desktopPat);

    /* Draw desktop pattern using the desktop background pattern */
    /* Build a paint region that excludes the frontmost window so we don't wipe its content */
    RgnHandle paintRgn = NewRgn();
    if (paintRgn) {
        if (invalidRgn) {
            CopyRgn(invalidRgn, paintRgn);
        } else if (desktopClip) {
            CopyRgn(desktopClip, paintRgn);
        } else {
            /* CRITICAL FIX: Explicit field copy instead of struct assignment for ARM64 */
            Rect screenRect;
            screenRect.top = qd.screenBits.bounds.top;
            screenRect.left = qd.screenBits.bounds.left;
            screenRect.bottom = (SInt16)desk_height;
            screenRect.right = (SInt16)desk_width;
            RectRgn(paintRgn, &screenRect);
        }

        if (!EmptyRgn(paintRgn)) {
            /* Only the frontmost window is held back, because rectangle
             * arithmetic is all that is available here - see the note on
             * DiffRgn in Finder_EraseDesktopExcludingWindows. A second visible
             * window overlapping the erase region will still be painted over. */
            Rect excludeBounds;
            WindowPtr front = Finder_GetFrontVisibleWindow();
            if (Finder_GetWindowBounds(front, &excludeBounds)) {
                Finder_EraseRegionExcludingRect(paintRgn, &excludeBounds);
            } else {
                EraseRgn(paintRgn);
            }
        }
        DisposeRgn(paintRgn);
    } else if (invalidRgn) {
        EraseRgn(invalidRgn);
    } else if (desktopClip) {
        EraseRgn(desktopClip);
    }

    /* Restore white background pattern so windows erase white, not gray */
    Pattern whitePat;
    memset(&whitePat, 0x00, sizeof(Pattern));
    BackPat(&whitePat);

    QD_DrawCRTBezel();

    /* Draw desktop icons in invalid region */
    RgnHandle paintClip = invalidRgn ? invalidRgn : desktopClip;

    if (g_deskOwned) {
        /* The icons are the Finder's: the backdrop is repainted here, and the Finder is told which part to draw them on again. */
        Rect b; if (paintClip && *paintClip) b = (*paintClip)->rgnBBox; else SetRect(&b, 0, 20, (short)desk_width, (short)desk_height);
        Desk_AddDirty(&b);
    } else {
    FINDER_LOG_DEBUG("DeskHook: drawing %d desktop icons\n", gDesktopIconCount);
    Desktop_DrawIconsCommon(paintClip);
    }

    SetPort(savePort);
    if (desktopClip) {
        DisposeRgn(desktopClip);
    }
}

/* The main screen changed size: icons keep their distance from the edge they were nearer to
 * (the volume and Trash sit at the right, the Trash at the bottom). */
void Desktop_ScreenResized(int oldW, int oldH, int newW, int newH)
{
    for (int i = 0; i < gDesktopIconCount; i++) {
        int h = gDesktopIcons[i].position.h, v = gDesktopIcons[i].position.v;
        if (h > oldW / 2) h += newW - oldW;
        if (v > oldH / 2) v += newH - oldH;
        if (h > newW - 32) h = newW - 32;
        if (v > newH - 32) v = newH - 32;
        if (h < 0) h = 0;
        if (v < 21) v = 21;
        gDesktopIcons[i].position.h = (short)h; gDesktopIcons[i].position.v = (short)v;
    }
}


/* Repaint a patch of the desktop (its pattern and the icons in it). A posted desktop updateEvt is dropped by the dispatcher, so
 * icon changes paint through the desk hook directly; the cursor is hidden so its saved-under pixels do not come back. */
static void Desktop_RepaintRect(const Rect* r) {
    extern void HideCursor(void); extern void ShowCursor(void);
    RgnHandle rg = NewRgn();
    if (!rg) return;
    HideCursor(); RectRgn(rg, r); Finder_DeskHook(rg); DisposeRgn(rg); ShowCursor();
}

/* ArrangeDesktopIcons - Arrange desktop icons in a vertical column from top-right */
void ArrangeDesktopIcons(void)
{
    const int gridSpacing = 80;
    int startX = fb_width - 100;  /* 100px from right edge, adapts to screen width */
    const int startY = 50;        /* Start below menu bar */
    int currentX = startX;
    int currentY = startY;

    /* Arrange icons in a vertical column from top-right */
    for (int i = 0; i < gDesktopIconCount; i++) {
        gDesktopIcons[i].position.h = currentX;
        gDesktopIcons[i].position.v = currentY;

        currentY += gridSpacing;

        /* Wrap to next column if too low */
        if (currentY > (int)fb_height - 80) {
            currentY = startY;
            currentX -= gridSpacing;
        }
    }

    /* Redraw desktop to show new arrangement */
    DrawDesktop();
}

/*
 * DrawDesktop - Initial desktop drawing (called once at startup)
 * Also used to redraw desktop after menus or dialogs
 */
void DrawDesktop(void)
{
    static Boolean gInDesktopPaint = false;
    RgnHandle desktopRgn;

    /* Erase any active ghost outline before desktop redraw */
    GhostEraseIf();

    /* Re-entrancy guard: prevent recursive painting */
    if (gInDesktopPaint) {
        FINDER_LOG_DEBUG("DrawDesktop: re-entry detected, skipping to avoid freeze\n");
        return;
    }
    gInDesktopPaint = true;

    /* Register our DeskHook with Window Manager */
    SetDeskHook(Finder_DeskHook);

    /* Create a region for the desktop (excluding menu bar) */
    desktopRgn = NewRgn();
    if (!desktopRgn) {
        FINDER_LOG_DEBUG("DrawDesktop: NewRgn failed (out of memory)\n");
        gInDesktopPaint = false;
        return;
    }
    /* CRITICAL FIX: Explicit field copy instead of struct assignment for ARM64 */
    Rect desktopRect;
    desktopRect.top = qd.screenBits.bounds.top;
    desktopRect.left = qd.screenBits.bounds.left;
    desktopRect.bottom = (SInt16)desk_height;
    desktopRect.right = (SInt16)desk_width;
    desktopRect.top = 20;  /* Start below menu bar */
    RectRgn(desktopRgn, &desktopRect);

    WindowPtr frontWindow = FrontWindow();
    if (frontWindow && frontWindow->visRgn) {
        RgnHandle frontVisible = NewRgn();
        if (frontVisible) {
            CopyRgn(frontWindow->visRgn, frontVisible);
            DiffRgn(desktopRgn, frontVisible, desktopRgn);
            DisposeRgn(frontVisible);
        }
    }

    /* Directly call our DeskHook to paint the desktop with the proper pattern */
    Finder_DeskHook(desktopRgn);  /* Pass the desktop region to paint */

    FINDER_LOG_DEBUG("DrawDesktop: frontWindow=%p next=%p\n",
                     frontWindow,
                     frontWindow ? frontWindow->nextWindow : NULL);
    /* Immediately repaint background windows so the pattern stays behind them. */
    if (frontWindow && frontWindow->nextWindow) {
        PaintBehind(frontWindow->nextWindow, desktopRgn);
    }

    /* NOTE: Do NOT call InvalRect here - that would cause infinite recursion!
     * The caller (PostEvent(updateEvt, 0) sites) already requested the update. */

    DisposeRgn(desktopRgn);
    gInDesktopPaint = false;
}

/*
 * RebuildDesktopFile - Rebuilds the desktop database for a volume

 */
OSErr RebuildDesktopFile(short vRefNum)
{
    OSErr err = noErr;
    short databaseRefNum;
    FSSpec databaseSpec;
    HParamBlockRec pb;

    /* Create FSSpec for desktop database */
    err = FSMakeFSSpec(vRefNum, fsRtDirID, kDesktopDatabaseName, &databaseSpec);
    if (err == fnfErr) {
        /* Database doesn't exist, create it */
        err = FSpCreate(&databaseSpec, FOURCC('D','M','G','R'), FOURCC('D','T','B','S'), smSystemScript);
        if (err != noErr && err != dupFNErr) {
            return err;
        }
    } else if (err != noErr) {
        return err;
    }

    /* Open desktop database file */
    err = FSpOpenDF(&databaseSpec, fsWrPerm, &databaseRefNum);
    if (err != noErr) {
        return err;
    }

    /* Clear existing database content */
    err = SetEOF(databaseRefNum, 0);
    if (err != noErr) {
        FSClose(databaseRefNum);
        return err;
    }

    /* Scan volume and rebuild desktop entries */
    pb.ioCompletion = nil;
    pb.ioNamePtr = nil;
    pb.ioVRefNum = vRefNum;
    pb.u.volumeParam.ioVolIndex = 0;

    err = PBHGetVInfoSync(&pb);
    if (err == noErr) {
        /* Recursively scan directories and build database */
        err = ScanDirectoryForDesktopEntries(vRefNum, fsRtDirID, databaseRefNum);
    }

    FSClose(databaseRefNum);
    return err;
}

/*
 * GetDesktopIconPosition - Gets the position of an icon on the desktop

 */
OSErr GetDesktopIconPosition(FSSpec *item, Point *position)
{
    short iconIndex;
    UInt32 itemID;

    if (item == nil || position == nil) {
        return paramErr;
    }

    /* Generate unique ID for item */
    itemID = (UInt32)item->parID ^ (UInt32)item->name[0];

    /* Search for icon in desktop array */
    for (iconIndex = 0; iconIndex < gDesktopIconCount; iconIndex++) {
        if (gDesktopIcons[iconIndex].iconID == itemID) {
            *position = gDesktopIcons[iconIndex].position;
            return noErr;
        }
    }

    /* Icon not found on desktop */
    return fnfErr;
}

/*
 * SetDesktopIconPosition - Sets the position of an icon on the desktop

 */
OSErr SetDesktopIconPosition(FSSpec *item, Point position)
{
    OSErr err;
    short iconIndex;
    UInt32 itemID;
    Boolean found = false;

    if (item == nil) {
        return paramErr;
    }

    /* Ensure desktop icons array is allocated */
    if (gDesktopIcons == nil) {
        err = AllocateDesktopIcons();
        if (err != noErr) return err;
    }

    /* Generate unique ID for item */
    itemID = (UInt32)item->parID ^ (UInt32)item->name[0];

    /* Search for existing icon */
    for (iconIndex = 0; iconIndex < gDesktopIconCount; iconIndex++) {
        if (gDesktopIcons[iconIndex].iconID == itemID) {
            gDesktopIcons[iconIndex].position = position;
            found = true;
            break;
        }
    }

    /* Add new icon if not found */
    if (!found) {
        if (gDesktopIconCount >= kMaxDesktopIcons) {
            return memFullErr;
        }

        gDesktopIcons[gDesktopIconCount].iconID = itemID;
        gDesktopIcons[gDesktopIconCount].position = position;
        gDesktopIconCount++;
    }

    /* Save updated positions */
    err = SaveDesktopDatabase(0);
    return err;
}

/*
 * InitializeDesktopDB - Initialize desktop database system

 */
OSErr InitializeDesktopDB(void)
{
    OSErr err;

    extern void serial_puts(const char* str);
    serial_puts("Desktop: InitializeDesktopDB called\n");

    /* Initialize Pattern Manager first */
    PM_Init();

    /* Try different ppat IDs to see which ones work */
    DesktopPref pref;
    serial_puts("Desktop: Testing different ppat patterns\n");

    /* Try custom PPAT8 patterns that we know have color data */
    int16_t ppat_ids[] = {16}; /* ppat 16 (the default desktop pattern ID; 128 is the same tile): the selected background, a 64x64 marbled tile at its actual size */
    int num_ppats = sizeof(ppat_ids) / sizeof(ppat_ids[0]);

    bool found_working = false;
    for (int i = 0; i < num_ppats; i++) {
        char msg[80];
        snprintf(msg, sizeof(msg), "Desktop: Trying ppat ID %d\n", ppat_ids[i]);
        serial_puts(msg);

        pref.usePixPat = true;
        pref.patID = 16;      /* Fallback PAT if ppat fails */
        pref.ppatID = ppat_ids[i];
        pref.backColor.red = 0xC000;
        pref.backColor.green = 0xC000;
        pref.backColor.blue = 0xC000;

        if (PM_ApplyDesktopPref(&pref)) {
            snprintf(msg, sizeof(msg), "Desktop: SUCCESS - ppat ID %d loaded!\n", ppat_ids[i]);
            serial_puts(msg);
            found_working = true;
            break;  /* Use the first one that works */
        } else {
            snprintf(msg, sizeof(msg), "Desktop: Failed ppat ID %d\n", ppat_ids[i]);
            serial_puts(msg);
        }
    }

    if (!found_working) {
        serial_puts("Desktop: No ppat patterns loaded successfully, using fallback\n");
        pref.usePixPat = false;
        pref.patID = 16;  /* Use dots pattern as fallback */
        PM_ApplyDesktopPref(&pref);
    }

    /* Allocate desktop icons array */
    err = AllocateDesktopIcons();
    if (err != noErr) return err;

    /* Load existing desktop database */
    err = LoadDesktopDatabase(0); /* System volume */
    if (err != noErr) {
        /* If load fails, keep trash as the only item (gDesktopIconCount = 1) */
        /* Don't reset to 0 - trash is already initialized at index 0 */
    }

    /* Register our DeskHook with Window Manager */
    SetDeskHook(Finder_DeskHook);

    /* Show what is in the Desktop Folder */
    {
        
        Desktop_SyncFromDesktopFolder();
    }

    return noErr;
}

/* Static helper functions */

/*
 * AllocateDesktopIcons - Allocate memory for desktop icons array
 */
static OSErr AllocateDesktopIcons(void)
{
    if (gDesktopIcons != NULL) {
        serial_puts("Desktop: AllocateDesktopIcons skipped (already allocated)\n");
        return noErr; /* Already allocated */
    }

    /* DEFENSIVE: Use static storage to avoid heap corruption issue
     * TODO: Fix root cause of heap being overwritten with x86 code (8B 87 5D 88) */
    serial_puts("Desktop: AllocateDesktopIcons using static storage (heap corruption workaround)\n");
    gDesktopIcons = gDesktopIconStatic;
    memset(gDesktopIcons, 0, sizeof(gDesktopIconStatic));
    gDesktopIconStaticInUse = true;

    /* Initialize trash as the first desktop item */
    gDesktopIcons[0].type = kDesktopItemTrash;
    gDesktopIcons[0].iconID = 0xFFFFFFFF;
    gDesktopIcons[0].position.h = fb_width - 100;
    gDesktopIcons[0].position.v = fb_height - 80;
    /* Use safe string copy with bounds checking */
    strncpy(gDesktopIcons[0].name, "Trash", sizeof(gDesktopIcons[0].name) - 1);
    gDesktopIcons[0].name[sizeof(gDesktopIcons[0].name) - 1] = '\0';  /* Ensure null termination */
    gDesktopIcons[0].movable = false;  /* Trash stays in place */
    gDesktopIconCount = 1;  /* Start with trash */
    gVolumeIconVisible = true;  /* Ensure trash renders even if volume add fails */

    {
        extern void serial_puts(const char* str);
        static char dbg[256];
        snprintf(dbg, sizeof(dbg), "[DESKTOP_INIT] gDesktopIcons allocated at 0x%08X\n", (unsigned int)(uintptr_t)gDesktopIcons);
        serial_puts(dbg);
        snprintf(dbg, sizeof(dbg), "[DESKTOP_INIT] Created Trash icon: name='%s' pos=(%d,%d)\n",
               gDesktopIcons[0].name, gDesktopIcons[0].position.h, gDesktopIcons[0].position.v);
        serial_puts(dbg);

        /* Memory dump of icon 0 to verify data */
        serial_puts("[DESKTOP_INIT] Icon 0 memory dump (first 96 bytes):\n");
        unsigned char* ptr = (unsigned char*)&gDesktopIcons[0];
        for (int i = 0; i < 96; i++) {
            snprintf(dbg, sizeof(dbg), "%02X ", ptr[i]);
            serial_puts(dbg);
            if ((i + 1) % 16 == 0) serial_puts("\n");
        }
        serial_puts("\n");
    }

    {
        char msg[96];
        snprintf(msg, sizeof(msg), "Desktop: AllocateDesktopIcons success, count=%d\n", gDesktopIconCount);
        serial_puts(msg);
    }

    return noErr;
}

#if 0  /* Unused helper functions - reserved for future icon positioning features */
/*
 * CalculateNextIconPosition - Calculate next available icon position
 */
static Point CalculateNextIconPosition(void)
{
    Point pos;
    pos.h = kDesktopMargin;
    pos.v = kDesktopMargin + 40;

    /* Simple increment for now */
    if (gDesktopIconCount > 0) {
        pos.h += (gDesktopIconCount % 10) * kDesktopIconSpacing;
        pos.v += (gDesktopIconCount / 10) * kDesktopIconSpacing;
    }

    return pos;
}

/*
 * IsPositionOccupied - Check if a position is already occupied
 */
static Boolean IsPositionOccupied(Point position)
{
    short i;
    for (i = 0; i < gDesktopIconCount; i++) {
        if (gDesktopIcons[i].position.h == position.h &&
            gDesktopIcons[i].position.v == position.v) {
            return true;
        }
    }
    return false;
}
#endif  /* Unused helper functions */

/*
 * SnapToGrid - Snap position to grid (System 7 style)
 */
static Point SnapToGrid(Point p)
{
    extern QDGlobals qd;

    /* Round to nearest grid */
    p.h = ((p.h + kGridW / 2) / kGridW) * kGridW;
    p.v = ((p.v + kGridH / 2) / kGridH) * kGridH;

    /* Clamp to screen bounds (leave room for 32x32 icon) */
    if (p.h < 0) p.h = 0;
    if (p.v < 20) p.v = 20;  /* Below menu bar */
    if (p.h > qd.screenBits.bounds.right - 32) p.h = qd.screenBits.bounds.right - 32;
    if (p.v > qd.screenBits.bounds.bottom - 32) p.v = qd.screenBits.bounds.bottom - 32;

    return p;
}

/*
 * UpdateIconRect - Update icon rect from position
 */
static void UpdateIconRect(short iconIndex, Rect *outRect)
{
    if (iconIndex < 0 || iconIndex >= gDesktopIconCount) return;

    outRect->left   = gDesktopIcons[iconIndex].position.h;
    outRect->top    = gDesktopIcons[iconIndex].position.v;
    outRect->right  = gDesktopIcons[iconIndex].position.h + kIconW;
    outRect->bottom = gDesktopIcons[iconIndex].position.v + kIconH;
}

/*
 * IconAtPoint - Find icon at point (returns index, -1 if none)
 */
static short IconAtPoint(Point where)
{
    Rect iconRect, labelRect;

    /* Defensive bounds check to prevent buffer overrun from corrupted count */
    if (gDesktopIconCount > kMaxDesktopIcons) {
        gDesktopIconCount = kMaxDesktopIcons;
    }

    FINDER_LOG_DEBUG("IconAtPoint: checking (%d,%d), gDesktopIconCount=%d\n",
                 where.h, where.v, gDesktopIconCount);

    /* Check all desktop items */
    for (int i = 0; i < gDesktopIconCount; i++) {
        FINDER_LOG_DEBUG("IconAtPoint: Checking item %d (type=%d) at (%d,%d)\n",
                     i, gDesktopIcons[i].type,
                     gDesktopIcons[i].position.h, gDesktopIcons[i].position.v);

        SetRect(&iconRect,
                gDesktopIcons[i].position.h,
                gDesktopIcons[i].position.v,
                gDesktopIcons[i].position.h + kIconW,
                gDesktopIcons[i].position.v + kIconH);

        /* Calculate label rect based on item type */
        int labelOffset = (gDesktopIcons[i].type == kDesktopItemTrash) ? 48 : kIconH;
        SetRect(&labelRect,
                gDesktopIcons[i].position.h - 20,
                gDesktopIcons[i].position.v + labelOffset,
                gDesktopIcons[i].position.h + kIconW + 20,
                gDesktopIcons[i].position.v + labelOffset + 16);

        FINDER_LOG_DEBUG("IconAtPoint: Item %d rects: icon=(%d,%d,%d,%d), label=(%d,%d,%d,%d)\n",
                     i, iconRect.left, iconRect.top, iconRect.right, iconRect.bottom,
                     labelRect.left, labelRect.top, labelRect.right, labelRect.bottom);

        if (PtInRect(where, &iconRect) || PtInRect(where, &labelRect)) {
            FINDER_LOG_DEBUG("IconAtPoint: HIT item %d!\n", i);
            return i;
        }
    }

    FINDER_LOG_DEBUG("IconAtPoint: No icon hit, returning -1\n");
    return -1;
}

/*
 * Ghost outline state for drag tracking
 */
static Boolean sGhostActive = false;
static Rect    sGhostRect   = {0,0,0,0};

/*
 * GhostXOR - Low-level XOR rect drawing using screen port directly
 */
static void GhostXOR(const Rect* r)
{
    /* Direct XOR rectangle drawing to framebuffer for immediate visibility */
    extern void* framebuffer;
    extern uint32_t fb_width, fb_height, fb_pitch;

    if (!framebuffer || !r) return;

    FINDER_LOG_DEBUG("GhostXOR: received Rect top=%d left=%d bottom=%d right=%d\n",
                 r->top, r->left, r->bottom, r->right);

    uint32_t* fb = (uint32_t*)framebuffer;
    int pitch = fb_pitch / 4;

    /* Clip to screen bounds, clamping fb dimensions to SInt16 range */
    short safe_width = (fb_width <= 32767) ? (short)fb_width : 32767;
    short safe_height = (fb_height <= 32767) ? (short)fb_height : 32767;
    short left = (r->left >= 0) ? r->left : 0;
    short top = (r->top >= 0) ? r->top : 0;
    short right = (r->right <= safe_width) ? r->right : safe_width;
    short bottom = (r->bottom <= safe_height) ? r->bottom : safe_height;

    FINDER_LOG_DEBUG("GhostXOR: drawing at X=%d-%d Y=%d-%d\n", left, right, top, bottom);

    if (left >= right || top >= bottom) return;

    /* XOR color: white (inverts on blue desktop) */
    uint32_t xor_color = 0xFFFFFFFF;

    /* Draw thick (3px) XOR rectangle frame for better visibility */
    /* Top edge (3 pixels thick) */
    for (int y = top; y < top + 3 && y < bottom; y++) {
        for (int x = left; x < right; x++) {
            fb[y * pitch + x] ^= xor_color;
        }
    }

    /* Bottom edge (3 pixels thick) */
    for (int y = bottom - 3; y < bottom && y >= top; y++) {
        for (int x = left; x < right; x++) {
            fb[y * pitch + x] ^= xor_color;
        }
    }

    /* Left edge (3 pixels thick, avoiding corners already drawn) */
    for (int y = top + 3; y < bottom - 3; y++) {
        for (int x = left; x < left + 3 && x < right; x++) {
            fb[y * pitch + x] ^= xor_color;
        }
    }

    /* Right edge (3 pixels thick, avoiding corners already drawn) */
    for (int y = top + 3; y < bottom - 3; y++) {
        for (int x = right - 3; x < right && x >= left; x++) {
            fb[y * pitch + x] ^= xor_color;
        }
    }

    /* Force immediate display update */
    extern void QDPlatform_UpdateScreen(SInt32 left, SInt32 top, SInt32 right, SInt32 bottom);
    QDPlatform_UpdateScreen(left, top, right, bottom);

    FINDER_LOG_DEBUG("GhostXOR: Drew XOR rect (%d,%d,%d,%d)\n", left, top, right, bottom);
}

/*
 * GhostEraseIf - Erase ghost if active
 */
static inline void GhostEraseIf(void)
{
    if (sGhostActive) {
        GhostXOR(&sGhostRect);  /* XOR twice = erase */
        sGhostActive = false;
    }
}

/* The Finder's drag outline: the same XOR frame, drawn straight to the framebuffer and shown at once; the same call takes it away. */
void Desktop_GhostToggle(const Rect* r) {
    
    CursorLift(); GhostXOR(r); CursorDrop();       /* the pointer off the screen while the outline is drawn: its saved pixels must not come back over (or take away) the outline */
}

/*
 * Desktop_GhostEraseIf - Public wrapper for folder windows to erase ghost safely
 */
void Desktop_GhostEraseIf(void)
{
    GhostEraseIf();
}

/*
 * Desktop_GhostShowAt - Public wrapper for folder windows to show ghost at rect
 */
void Desktop_GhostShowAt(const Rect* r)
{
    GhostShowAt(r);
}

/*
 * GhostShowAt - Show ghost at new position
 */
static inline void GhostShowAt(const Rect* r)
{
    GhostEraseIf();  /* Erase old first */
    sGhostRect = *r;
    GhostXOR(&sGhostRect);
    sGhostActive = true;
}

/*
 * DesktopYield - Keep system ticking during modal loops
 */
static void DesktopYield(void)
{
    extern void SystemTask(void);
    extern void ProcessModernInput(void);
    (void)0;  /* Yield debug removed - was causing x86 build failure */

    /* Don't call EventPumpYield() here - it can cause re-entrancy issues during drag.
     * ProcessModernInput() polls PS/2 input AND updates gCurrentButtons */
    ProcessModernInput();  /* Update mouse/keyboard state including gCurrentButtons */
    SystemTask();    /* Handle time manager tasks */
}


/* A disk dropped into a window, onto another disk or onto a folder: a new folder named for the disk, holding everything on it.
 * Returns true when the drop landed on such a target (and so the icon stays where it is). */
static Boolean Desktop_DropVolumeCopy(const DesktopItem* vol, Point dropPoint) {
    extern void SysBeep(short duration);
    extern short FindWindow(Point thePoint, WindowPtr* theWindow);
    VRefNum dv = VFS_GetBootVRef(); DirID dd = 0;
    short other = IconAtPoint(dropPoint);
    if (other >= 0 && other < gDesktopIconCount && &gDesktopIcons[other] != vol) {
        DesktopItem* t = &gDesktopIcons[other];
        if (t->type == kDesktopItemVolume) { dv = t->data.volume.vRefNum; dd = 2; }
        else if (t->type == kDesktopItemFolder) dd = (DirID)t->data.folder.dirID;
    }
    if (!dd) {
        WindowPtr hw = NULL;
        if (FindWindow(dropPoint, &hw) == inContent && hw && UserToolbox_FolderOfWindow(hw, &dv, &dd)) { }
        else dd = 0;
    }
    if (!dd) return false;
    VRefNum sv = vol->data.volume.vRefNum;
    char base[32], unique[32];
    strncpy(base, vol->name, 31); base[31] = 0;
    if (!VFS_GenerateUniqueName(dv, dd, base, unique)) return true;
    FileID nid = 0;
    { extern void serial_puts(const char*); serial_puts("Finder: copying a disk into a new folder\n"); }
    if (!VFS_CopyAcross(sv, 2, dv, dd, unique, &nid)) { SysBeep(1); { extern void serial_puts(const char*); serial_puts("Finder: disk copy FAILED\n"); } }
    else { extern void serial_puts(const char*); serial_puts("Finder: disk copy ok\n"); }
    { UserToolbox_PostToFinder(0x72667368u /* rfsh */); }   /* open windows show the new folder */
    return true;
}

/* The Finder dropped a disk into a folder (or onto another disk): the same new folder, holding everything on it. */
OSErr Desktop_CopyDiskInto(VRefNum sv, const char* diskName, VRefNum dv, DirID dd) {
    extern void SysBeep(short duration);
    char base[32], unique[32];
    strncpy(base, diskName, 31); base[31] = 0;
    if (!VFS_GenerateUniqueName(dv, dd, base, unique)) return dupFNErr;
    FileID nid = 0;
    if (!VFS_CopyAcross(sv, 2, dv, dd, unique, &nid)) { SysBeep(1); return ioErr; }
    { UserToolbox_PostToFinder(0x72667368u /* rfsh */); }
    return noErr;
}

/*
 * TrackIconDragSync - System 7 style synchronous modal drag with XOR ghost
 * This runs immediately when mouseDown is received, polls StillDown() directly
 */
OSErr Desktop_EjectVolume(VRefNum vref);
Boolean Desktop_SelectedEjectableVolume(VRefNum* vref);
static void TrackIconDragSync(short iconIndex, Point startPt)
{
    Rect ghost;
    Boolean didDrag = false;  /* Track if icon actually moved during drag */
    GrafPtr savePort;

    extern Boolean StillDown(void);
    

    if (iconIndex < 0 || iconIndex >= gDesktopIconCount) return;

    FINDER_LOG_DEBUG("TrackIconDragSync ENTRY: starting modal drag for icon %d\n", iconIndex);

    /* Set tracking guard to suppress queued mouse events */
    gInMouseTracking = true;

    /* Mark this icon as being dragged */
    gDraggingIconIndex = iconIndex;

    /* Prepare ghost rect */
    UpdateIconRect(iconIndex, &ghost);
    ghost.left -= 20;
    ghost.right += 20;
    ghost.bottom += 16;

    /* Safety timeout to prevent infinite loops */
    UInt32 loopCount = 0;
    /* A stuck button is caught by the clock, not by counting passes: the loop spins far faster than 60 Hz. */
    const UInt32 MAX_DRAG_ITERATIONS = 0xFFFFFFF0u;
    extern UInt32 TickCount(void);
    UInt32 dragStart = TickCount();

    /* Threshold using current button state (PS/2/USB safe) */
    Point last = startPt, cur;
    extern volatile UInt8 gCurrentButtons;

    while ((gCurrentButtons & 1) != 0 && loopCount < MAX_DRAG_ITERATIONS) {
        loopCount++;
        if (TickCount() - dragStart > 7200) loopCount = MAX_DRAG_ITERATIONS;      /* two minutes with the button held */
        GetMouse(&cur);
        if (abs(cur.h - startPt.h) >= kDragThreshold || abs(cur.v - startPt.v) >= kDragThreshold) {
            last = cur;
            FINDER_LOG_DEBUG("TrackIconDragSync: threshold exceeded, starting drag\n");
            break;  /* start drag */
        }
        DesktopYield();
    }

    /* Check if we hit timeout in threshold wait loop */
    if (loopCount >= MAX_DRAG_ITERATIONS) {
        FINDER_LOG_ERROR("TrackIconDragSync: TIMEOUT in threshold wait! Looped %u times, button never released!\n", loopCount);
        FINDER_LOG_ERROR("TrackIconDragSync: This indicates mouse button tracking is broken.\n");
        gDraggingIconIndex = -1;
        gInMouseTracking = false;
        return;
    }

    if ((gCurrentButtons & 1) == 0) {  /* released before threshold */
        FINDER_LOG_DEBUG("TrackIconDragSync: button released before threshold (after %u iterations)\n", loopCount);
        gDraggingIconIndex = -1;
        gInMouseTracking = false;
        return;
    }

    /* Enter drag: draw XOR ghost outline following cursor */
    GetPort(&savePort);
    QD_SetScreenPort();
    ClipRect(&qd.screenBits.bounds);
    GhostShowAt(&ghost);  /* visible immediately */
    FINDER_LOG_DEBUG("TrackIconDragSync: ghost visible, entering drag loop\n");

    /* Reset loop counter for drag loop */
    loopCount = 0;

    while ((gCurrentButtons & 1) != 0 && loopCount < MAX_DRAG_ITERATIONS) {
        loopCount++;
        if (TickCount() - dragStart > 7200) loopCount = MAX_DRAG_ITERATIONS;
        DesktopYield();  /* keeps input flowing but we don't paint desktop */
        GetMouse(&cur);

        if (cur.h | cur.v) {  /* cheap branch predictor nudge */
            if (cur.h != last.h || cur.v != last.v) {
                /* Move by per-frame delta (cur - last, not cur - start) */
                OffsetRect(&ghost, cur.h - last.h, cur.v - last.v);
                didDrag = true;  /* Icon actually moved */

                /* Constrain to desktop bounds */
                Rect desk = qd.screenBits.bounds;
                desk.top = 20;  /* Below menu bar */

                if (ghost.left < desk.left)     OffsetRect(&ghost, desk.left - ghost.left, 0);
                if (ghost.top < desk.top)       OffsetRect(&ghost, 0, desk.top - ghost.top);
                if (ghost.right > desk.right)   OffsetRect(&ghost, desk.right - ghost.right, 0);
                if (ghost.bottom > desk.bottom) OffsetRect(&ghost, 0, desk.bottom - ghost.bottom);

                GhostShowAt(&ghost);  /* erase old, draw new */
                last = cur;
            }
        }
    }

    /* Check if we hit timeout in drag loop */
    if (loopCount >= MAX_DRAG_ITERATIONS) {
        FINDER_LOG_ERROR("TrackIconDragSync: TIMEOUT in drag loop! Looped %u times, button never released!\n", loopCount);
        FINDER_LOG_ERROR("TrackIconDragSync: This indicates mouse button tracking is broken.\n");
        GhostEraseIf();
        SetPort(savePort);
        gDraggingIconIndex = -1;
        gInMouseTracking = false;
        return;
    }

    /* Button released: erase ghost, restore port */
    GhostEraseIf();
    SetPort(savePort);
    FINDER_LOG_DEBUG("TrackIconDragSync: drag complete after %u iterations, ghost erased\n", loopCount);

    /* Determine drop target and action */
    Point dropPoint = (Point){ .h = ghost.left + 20 + 16, .v = ghost.top + 16 };  /* Icon center */
    DesktopItem* item = &gDesktopIcons[iconIndex];
    Boolean invalidDrop = false;

    /* Get modifier keys to determine action (option = alias, cmd = copy) */
    extern void GetKeys(KeyMap theKeys);
    KeyMap keys;
    GetKeys(keys);
    /* Check for option key (0x3A = option key scancode, byte 7, bit 2) */
    Boolean optionKeyDown = (keys[7] & 0x04) != 0;
    Boolean cmdKeyDown = (keys[7] & 0x80) != 0;  /* Cmd key */

    FINDER_LOG_DEBUG("TrackIconDragSync: Modifiers - option=%d cmd=%d\n", optionKeyDown, cmdKeyDown);

    /* Check drop targets in priority order */
    Boolean droppedOnTrash = Desktop_IsOverTrash(dropPoint);

    if (!droppedOnTrash && item->type == kDesktopItemVolume && Desktop_DropVolumeCopy(item, dropPoint)) {
        /* a disk dropped into a window or onto a disk or folder is copied there: nothing else to do */
        gDraggingIconIndex = -1; gInMouseTracking = false;
    } else if (droppedOnTrash && item->type == kDesktopItemVolume && item->data.volume.vRefNum != VFS_GetBootVRef()) {
        /* a disk dropped on the Trash is ejected, as in the Finder it always was */
        gDraggingIconIndex = -1; gInMouseTracking = false;      /* the icon is no longer the one in the hand */
        Desktop_EjectVolume(item->data.volume.vRefNum);
    } else if (droppedOnTrash && iconIndex != 0 && item->type != kDesktopItemVolume) {
        /* DROP TARGET: Trash - always move to trash folder with name conflict resolution */
        FINDER_LOG_DEBUG("TrackIconDragSync: Dropped on trash! Moving to trash folder\n");

        extern bool Trash_MoveNode(VRefNum vref, DirID parent, FileID id);
        extern VRefNum VFS_GetBootVRef(void);

        if (item->iconID != 0xFFFFFFFF) {
            VRefNum vref = VFS_GetBootVRef();
            DirID itemParent = HFS_ROOT_DIR_ID;
            VFS_GetParentDir(vref, item->iconID, &itemParent);   /* the Desktop Folder */
            if (Trash_MoveNode(vref, itemParent, item->iconID)) {
                FINDER_LOG_DEBUG("TrackIconDragSync: Successfully moved to trash\n");

                /* Remove from desktop array */
                for (short i = iconIndex; i < gDesktopIconCount - 1; i++) {
                    gDesktopIcons[i] = gDesktopIcons[i + 1];
                }
                gDesktopIconCount--;
                gSelectedIcon = -1;

                /* Refresh trash icon to show full state */
                Desktop_RefreshTrashIcon();
            } else {
                FINDER_LOG_DEBUG("TrackIconDragSync: Trash operation failed\n");
            }
        }
    } else if (droppedOnTrash && (iconIndex == 0 || item->type == kDesktopItemVolume)) {
        /* Cannot trash the trash itself or volume icons */
        FINDER_LOG_DEBUG("TrackIconDragSync: Cannot trash this item\n");
        invalidDrop = true;
    } else {
        /* DROP TARGET: Desktop or folder window */
        extern short FindWindow(Point thePoint, WindowPtr* theWindow);
        extern VRefNum VFS_GetVRefByID(FileID id);
        extern VRefNum VFS_GetBootVRef(void);
        extern bool VFS_GetParentDir(VRefNum vref, FileID id, DirID* parentDir);
        extern bool VFS_Copy(VRefNum vref, DirID fromDir, FileID id, DirID toDir, const char* newName, FileID* newID);
        extern OSErr CreateAlias(FSSpec* target, FSSpec* aliasFile);

        WindowPtr hitWindow = NULL;
        short partCode = FindWindow(dropPoint, &hitWindow);

        /* Check if dropped on a folder window */
        Boolean droppedOnFolder = (hitWindow != NULL && partCode == inContent && IsFolderWindow(hitWindow));
        VRefNum vref = VFS_GetBootVRef();
        DirID targetDir = Desktop_FolderDir(vref);  /* default: the desktop */

        if (droppedOnFolder) {
            /* Get actual folder window's DirID using public API */
            targetDir = FolderWindow_GetCurrentDir(hitWindow);
            vref = FolderWindow_GetVRef(hitWindow);
            if (targetDir != 0) {
                FINDER_LOG_DEBUG("TrackIconDragSync: Dropped on folder window, targetDir=%d vref=%d\n",
                             (int)targetDir, (int)vref);
            } else {
                FINDER_LOG_DEBUG("TrackIconDragSync: Could not get folder directory, treating as desktop drop\n");
                droppedOnFolder = false;
                vref = VFS_GetBootVRef();
                targetDir = Desktop_FolderDir(vref);
            }
        }

        /* Get source volume and directory */
        VRefNum sourceVRef = VFS_GetVRefByID(item->iconID);
        DirID sourceDir = HFS_ROOT_DIR_ID;
        VFS_GetParentDir(sourceVRef, item->iconID, &sourceDir);

        /* Determine if cross-volume */
        Boolean crossVolume = (sourceVRef != vref);

        if (optionKeyDown) {
            /* Option key: create alias */
            FINDER_LOG_DEBUG("TrackIconDragSync: Creating alias\n");

            FSSpec target, aliasFile;
            target.vRefNum = sourceVRef;
            target.parID = sourceDir;
            /* Copy name from item as Pascal string */
            int nameLen = strlen(item->name);
            if (nameLen > 31) nameLen = 31;
            target.name[0] = (unsigned char)nameLen;
            memcpy(&target.name[1], item->name, nameLen);

            /* Create alias on desktop with " alias" suffix */
            aliasFile.vRefNum = vref;
            aliasFile.parID = targetDir;
            char aliasName[64];
            snprintf(aliasName, sizeof(aliasName), "%s alias", item->name);
            int aliasLen = strlen(aliasName);
            if (aliasLen > 31) aliasLen = 31;
            aliasFile.name[0] = (unsigned char)aliasLen;
            memcpy(&aliasFile.name[1], aliasName, aliasLen);

            if (CreateAlias(&target, &aliasFile) == noErr) {
                FINDER_LOG_DEBUG("TrackIconDragSync: Alias created successfully\n");
            } else {
                FINDER_LOG_DEBUG("TrackIconDragSync: Alias creation failed\n");
                invalidDrop = true;
            }
        } else if (cmdKeyDown || crossVolume) {
            /* Cmd key or cross-volume: force copy */
            FINDER_LOG_DEBUG("TrackIconDragSync: Copying file (cmd=%d, crossVol=%d)\n", cmdKeyDown, crossVolume);

            char copyName[32];
            extern bool VFS_GenerateUniqueName(VRefNum vref, DirID dir, const char* base, char* out);
            VFS_GenerateUniqueName(vref, targetDir, item->name, copyName);

            FileID newID = 0;
            if (VFS_Copy(vref, sourceDir, item->iconID, targetDir, copyName, &newID)) {
                FINDER_LOG_DEBUG("TrackIconDragSync: Copy succeeded, newID=%u\n", newID);
            } else {
                FINDER_LOG_DEBUG("TrackIconDragSync: Copy operation failed\n");
                invalidDrop = true;
            }
        } else {
            /* No modifiers: default behavior (move on same volume or reposition desktop icon) */
            if (droppedOnFolder) {
                /* Move to folder */
                extern bool VFS_Move(VRefNum vref, DirID fromDir, FileID id, DirID toDir, const char* newName);
                if (VFS_Move(vref, sourceDir, item->iconID, targetDir, NULL)) {
                    FINDER_LOG_DEBUG("TrackIconDragSync: Moved to folder\n");
                    /* Remove from desktop */
                    for (short i = iconIndex; i < gDesktopIconCount - 1; i++) {
                        gDesktopIcons[i] = gDesktopIcons[i + 1];
                    }
                    gDesktopIconCount--;
                    gSelectedIcon = -1;
                }
            } else if (gDesktopIcons[iconIndex].movable) {
                /* Reposition on desktop */
                Point snapped = (Point){ .h = ghost.left + 20, .v = ghost.top };
                snapped = SnapToGrid(snapped);
                gDesktopIcons[iconIndex].position = snapped;
                {   /* a file or folder keeps its place in the Desktop Folder's catalog */
                    DesktopItem* mi = &gDesktopIcons[iconIndex];
                    if (mi->type == kDesktopItemVolume) VFS_SetItemLocation(mi->data.volume.vRefNum, 2, snapped.h, snapped.v);
                    else if (mi->type != kDesktopItemTrash && mi->iconID != 0xFFFFFFFF)
                        VFS_SetItemLocation(VFS_GetBootVRef(), (FileID)mi->iconID, snapped.h, snapped.v);
                }
                FINDER_LOG_DEBUG("TrackIconDragSync: Repositioned to (%d,%d)\n", snapped.h, snapped.v);
            }
        }
    }

    /* Handle operation result */
    if (invalidDrop) {
        /* Invalid drop: beep and restore to original position */
        FINDER_LOG_DEBUG("TrackIconDragSync: Invalid drop - would beep here\n");
        extern void SysBeep(short duration);
        SysBeep(1);  /* System beep */
        /* Icon position already unchanged for invalid drops */
    }

    /* Post updateEvt to defer desktop redraw (no reentrancy) */
    PostEvent(updateEvt, 0);  /* desktop repaint */
    FINDER_LOG_DEBUG("TrackIconDragSync: posted updateEvt\n");

    /* If we actually dragged, clear same-icon tracking to prevent accidental open */
    if (didDrag) {
        FINDER_LOG_DEBUG("TrackIconDragSync: didDrag=true, clearing sLastClickIcon\n");
        sLastClickIcon = -1;
    }

    /* Clear tracking guard and drag flag */
    FINDER_LOG_DEBUG("TrackIconDragSync: clearing tracking flags\n");
    gDraggingIconIndex = -1;
    gInMouseTracking = false;

    /* Drain any queued mouseUp that may have been posted anyway */
    FINDER_LOG_DEBUG("TrackIconDragSync: checking for queued mouseUp\n");
    EventRecord e;
    if (EventAvail(mUpMask, &e)) {
        FINDER_LOG_DEBUG("TrackIconDragSync: draining mouseUp event\n");
        EventRecord dump;
        GetNextEvent(mUpMask, &dump);
    }
    FINDER_LOG_DEBUG("TrackIconDragSync: EXIT\n");
}

/* ---- Desktop database on-disk format (all big-endian, fixed size) ----
 *   count(2) then count records of 86 bytes:
 *   type(4) iconID(4) v(2) h(2) name(64) movable(1) pad(1) word0(4) word1(4)
 * word0/word1 hold the union: volume vRefNum | file type,creator | folder dirID | alias targetID.
 * Never dump the in-memory structs: they hold 64-bit longs and padding. */
#define kDesktopDiskRecordSize 86

static void DesktopItem_Pack(const DesktopItem* it, uint8_t out[kDesktopDiskRecordSize])
{
    memset(out, 0, kDesktopDiskRecordSize);
    be32_write(&out[0], (uint32_t)it->type);
    be32_write(&out[4], it->iconID);
    be16_write(&out[8], (uint16_t)it->position.v);
    be16_write(&out[10], (uint16_t)it->position.h);
    memcpy(&out[12], it->name, 64);
    out[76] = it->movable ? 1 : 0;
    uint32_t w0 = 0, w1 = 0;
    switch (it->type) {
        case kDesktopItemVolume: w0 = (uint32_t)(int32_t)it->data.volume.vRefNum; break;
        case kDesktopItemFile:   w0 = it->data.file.fileType; w1 = it->data.file.creator; break;
        case kDesktopItemFolder: w0 = (uint32_t)(int32_t)it->data.folder.dirID; break;
        case kDesktopItemAlias:  w0 = (uint32_t)(int32_t)it->data.alias.targetID; break;
        default: break;
    }
    be32_write(&out[78], w0);
    be32_write(&out[82], w1);
}

static void DesktopItem_Unpack(DesktopItem* it, const uint8_t in[kDesktopDiskRecordSize])
{
    memset(it, 0, sizeof(*it));
    it->type = (DesktopItemType)be32_read(&in[0]);
    it->iconID = be32_read(&in[4]);
    it->position.v = (short)be16_read(&in[8]);
    it->position.h = (short)be16_read(&in[10]);
    memcpy(it->name, &in[12], 64);
    it->name[63] = '\0';
    it->movable = in[76] ? true : false;
    uint32_t w0 = be32_read(&in[78]), w1 = be32_read(&in[82]);
    switch (it->type) {
        case kDesktopItemVolume: it->data.volume.vRefNum = (VRefNum)(int32_t)w0; break;
        case kDesktopItemFile:   it->data.file.fileType = w0; it->data.file.creator = w1; break;
        case kDesktopItemFolder: it->data.folder.dirID = (int32_t)w0; break;
        case kDesktopItemAlias:  it->data.alias.targetID = (int32_t)w0; break;
        default: break;
    }
}

/*
 * LoadDesktopDatabase - Load desktop positions from database file

 */
static OSErr LoadDesktopDatabase(short vRefNum)
{
    OSErr err;
    FSSpec databaseSpec;
    short databaseRefNum;
    long dataSize;

    /* Create FSSpec for desktop database */
    err = FSMakeFSSpec(vRefNum, fsRtDirID, kDesktopDatabaseName, &databaseSpec);
    if (err != noErr) {
        return err; /* Database doesn't exist */
    }

    /* Open database file */
    err = FSpOpenDF(&databaseSpec, fsRdPerm, &databaseRefNum);
    if (err != noErr) {
        return err;
    }

    /* Read icon count */
    uint8_t countBytes[2];
    dataSize = sizeof(countBytes);
    err = FSRead(databaseRefNum, &dataSize, countBytes);
    gDesktopIconCount = (short)be16_read(countBytes);
    if (err == noErr && dataSize != (long)sizeof(countBytes)) err = ioErr;
    if (err != noErr) {
        FSClose(databaseRefNum);
        return err;
    }

    /* Validate icon count */
    if (gDesktopIconCount < 0 || gDesktopIconCount > kMaxDesktopIcons) {
        gDesktopIconCount = kMaxDesktopIcons;
    }

    /* Read desktop items */
    if (gDesktopIconCount > 0) {
        uint8_t rec[kDesktopDiskRecordSize];
        for (short n = 0; n < gDesktopIconCount; n++) {
            dataSize = kDesktopDiskRecordSize;
            err = FSRead(databaseRefNum, &dataSize, rec);
            /* If read failed or didn't read all data, reset to defaults */
            if (err != noErr || dataSize != kDesktopDiskRecordSize) {
                gDesktopIconCount = 0;  /* Force fallback to create trash icon */
                err = noErr;  /* Handled gracefully by fallback */
                break;
            }
            DesktopItem_Unpack(&gDesktopIcons[n], rec);
        }
    }

    /* Ensure at least the trash icon exists so the desktop is never empty */
    if (gDesktopIconCount <= 0 || gDesktopIcons[0].type != kDesktopItemTrash) {
        gDesktopIconCount = 1;
        gDesktopIcons[0].type = kDesktopItemTrash;
        gDesktopIcons[0].iconID = 0xFFFFFFFF;
        gDesktopIcons[0].position.h = fb_width - 100;
        gDesktopIcons[0].position.v = fb_height - 80;
        strncpy(gDesktopIcons[0].name, "Trash", sizeof(gDesktopIcons[0].name) - 1);
        gDesktopIcons[0].name[sizeof(gDesktopIcons[0].name) - 1] = '\0';
        gDesktopIcons[0].movable = false;
    }

    gVolumeIconVisible = true;  /* Allow DrawVolumeIcon to render icons */

    FSClose(databaseRefNum);
    return err;
}

/*
 * SaveDesktopDatabase - Save desktop positions to database file

 */
static OSErr SaveDesktopDatabase(short vRefNum)
{
    OSErr err;
    FSSpec databaseSpec;
    short databaseRefNum;
    long dataSize;

    /* Create FSSpec for desktop database */
    err = FSMakeFSSpec(vRefNum, fsRtDirID, kDesktopDatabaseName, &databaseSpec);
    if (err == fnfErr) {
        /* Create database file */
        err = FSpCreate(&databaseSpec, FOURCC('D','M','G','R'), FOURCC('D','T','B','S'), smSystemScript);
        if (err != noErr && err != dupFNErr) {
            return err;
        }
    } else if (err != noErr) {
        return err;
    }

    /* Open database file */
    err = FSpOpenDF(&databaseSpec, fsWrPerm, &databaseRefNum);
    if (err != noErr) {
        return err;
    }

    /* Write icon count */
    uint8_t countBytes[2];
    be16_write(countBytes, (uint16_t)gDesktopIconCount);
    dataSize = sizeof(countBytes);
    err = FSWrite(databaseRefNum, &dataSize, countBytes);
    if (err != noErr) {
        FSClose(databaseRefNum);
        return err;
    }

    /* Write desktop items */
    if (gDesktopIconCount > 0) {
        uint8_t rec[kDesktopDiskRecordSize];
        for (short n = 0; n < gDesktopIconCount && err == noErr; n++) {
            DesktopItem_Pack(&gDesktopIcons[n], rec);
            dataSize = kDesktopDiskRecordSize;
            err = FSWrite(databaseRefNum, &dataSize, rec);
        }
    }

    FSClose(databaseRefNum);
    return err;
}

/*
 * ScanDirectoryForDesktopEntries - Recursively scan directory for desktop database

 */
static OSErr ScanDirectoryForDesktopEntries(short vRefNum, long dirID, short databaseRefNum)
{
    OSErr err = noErr;
    CInfoPBRec pb;
    Str255 itemName;
    short itemIndex = 1;
    DesktopRecord record;
    long dataSize;

    /* Scan all items in directory */
    do {
        pb.ioCompletion = nil;
        pb.ioNamePtr = itemName;
        pb.ioVRefNum = vRefNum;
        pb.u.hFileInfo.ioDirID = dirID;
        pb.u.hFileInfo.ioFDirIndex = itemIndex;

        err = PBGetCatInfoSync(&pb);
        if (err == noErr) {
            /* Create desktop record for this item */
            record.recordType = (pb.u.hFileInfo.ioFlAttrib & ioDirMask) ? 1 : 0; /* Folder or file */
            record.fileType = pb.u.hFileInfo.ioFlFndrInfo.fdType;
            record.creator = pb.u.hFileInfo.ioFlFndrInfo.fdCreator;
            record.iconLocalID = 0; /* Will be assigned later */
            record.iconType = 0;

            /* Write record to database */
            uint8_t rb[14];   /* recordType(2) fileType(4) creator(4) iconLocalID(2) iconType(2), big-endian */
            be16_write(&rb[0], (uint16_t)record.recordType);
            be32_write(&rb[2], record.fileType);
            be32_write(&rb[6], record.creator);
            be16_write(&rb[10], (uint16_t)record.iconLocalID);
            be16_write(&rb[12], (uint16_t)record.iconType);
            dataSize = sizeof(rb);
            err = FSWrite(databaseRefNum, &dataSize, rb);
            if (err != noErr) {
                break;
            }

            /* If it's a folder, recurse into it */
            if (pb.u.hFileInfo.ioFlAttrib & ioDirMask) {
                ScanDirectoryForDesktopEntries(vRefNum, pb.u.dirInfo.ioDrDirID, databaseRefNum);
            }

            itemIndex++;
        }
    } while (err == noErr);

    /* fnfErr is expected when we've processed all items */
    return (err == fnfErr) ? noErr : err;
}

/*
 * InitializeVolumeIcon - Initialize boot volume icon on desktop
 * Integrates with VFS to show LazarusOS Root
 */
OSErr InitializeVolumeIcon(void)
{
    OSErr err = noErr;
    VolumeControlBlock vcb;

    gBootVolumeRef = VFS_GetBootVRef();

    if (!VFS_GetVolumeInfo(gBootVolumeRef, &vcb)) {
        return ioErr;
    }

    /* Ensure desktop icons array is allocated */
    if (gDesktopIcons == nil) {
        err = AllocateDesktopIcons();
        if (err != noErr) return err;
    }

    /* Add volume icon to desktop (trash is already at index 0) */
    if (gDesktopIconCount < kMaxDesktopIcons && gDesktopIcons != nil) {
        DesktopItem* item = &gDesktopIcons[gDesktopIconCount];
        memset(item, 0, sizeof(DesktopItem));

        /* ARM64-safe byte-level field writes to avoid alignment issues */
        {
            DesktopItemType t = kDesktopItemVolume;
            UInt8* dst = (UInt8*)&item->type;
            UInt8* src = (UInt8*)&t;
            dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; dst[3] = src[3];
        }
        {
            UInt32 id = 0xFFFFFFFF;
            UInt8* dst = (UInt8*)&item->iconID;
            dst[0] = (UInt8)(id); dst[1] = (UInt8)(id >> 8);
            dst[2] = (UInt8)(id >> 16); dst[3] = (UInt8)(id >> 24);
        }
        {
            int16_t lh = 0, lv = 0;     /* the root folder remembers where its icon sits; the default is the upper right */
            if (VFS_GetItemLocation(gBootVolumeRef, 2, &lh, &lv) && (lh || lv)) { item->position.h = lh; item->position.v = lv; }
        }
        if (item->position.h == 0 && item->position.v == 0) {
            SInt16 h = fb_width - 100;
            UInt8* dst = (UInt8*)&item->position.h;
            dst[0] = (UInt8)(h); dst[1] = (UInt8)(h >> 8);
        }
        if (item->position.v == 0) {
            SInt16 v = 60;
            UInt8* dst = (UInt8*)&item->position.v;
            dst[0] = (UInt8)(v); dst[1] = (UInt8)(v >> 8);
        }

        /* Use actual volume name from VFS */
        {
            VolumeControlBlock vcb2;
            memset(&vcb2, 0, sizeof(vcb2));
            if (VFS_GetVolumeInfo(gBootVolumeRef, &vcb2) && vcb2.name[0]) {
                strncpy(item->name, vcb2.name, sizeof(item->name) - 1);
                item->name[sizeof(item->name) - 1] = '\0';
            } else {
                strncpy(item->name, "LazarusOS Root", sizeof(item->name) - 1);
                item->name[sizeof(item->name) - 1] = '\0';
            }
        }

        item->movable = true;
        {
            VRefNum vref = gBootVolumeRef;
            UInt8* dst = (UInt8*)&item->data.volume.vRefNum;
            dst[0] = (UInt8)(vref); dst[1] = (UInt8)(vref >> 8);
        }

        FINDER_LOG_DEBUG("InitializeVolumeIcon: Added volume icon at (%d,%d)\n",
                      fb_width - 100, 60);

        gDesktopIconCount++;
        gVolumeIconVisible = true;
    }

    return noErr;
}

/*
 * Desktop_AddVolumeIcon - Add a volume icon to the desktop
 * Called when a new volume is mounted
 *
 * Parameters:
 *   name - Volume name to display
 *   vref - Volume reference number
 *
 * Returns: OSErr (noErr on success)
 */
OSErr Desktop_AddVolumeIcon(const char* name, VRefNum vref) {
    extern uint32_t fb_width, fb_height;
    if (g_deskOwned) { UserToolbox_PostToFinder(0x646D6F64u /* dmod */); }

    if (!name || gDesktopIconCount >= kMaxDesktopIcons) {
        return paramErr;
    }

    /* Ensure desktop icons array is allocated */
    if (gDesktopIcons == nil) {
        OSErr err = AllocateDesktopIcons();
        if (err != noErr) return err;
    }

    /* Calculate position (stack volumes on right side) */
    /* Count existing volume icons to calculate Y position */
    int volumeCount = 0;
    for (int i = 0; i < gDesktopIconCount; i++) {
        if (gDesktopIcons[i].type == kDesktopItemVolume) {
            volumeCount++;
        }
    }

    /* Add volume icon */
    DesktopItem* item = &gDesktopIcons[gDesktopIconCount];
    item->type = kDesktopItemVolume;
    item->iconID = 0xFFFFFFFF; /* Special ID for volume */
    item->position.h = fb_width - 100;
    item->position.v = 60 + (volumeCount * 80); /* Stack vertically */
    { int16_t lh = 0, lv = 0; if (VFS_GetItemLocation(vref, 2, &lh, &lv) && (lh || lv)) { item->position.h = lh; item->position.v = lv; } }
    strncpy(item->name, name, sizeof(item->name) - 1);
    item->name[sizeof(item->name) - 1] = '\0';
    item->movable = true;
    item->data.volume.vRefNum = vref;

    FINDER_LOG_DEBUG("Desktop_AddVolumeIcon: Added '%s' (vRef %d) at index %d, pos=(%d,%d)\n",
                  name, vref, gDesktopIconCount, item->position.h, item->position.v);

    {
        extern void serial_puts(const char* str);
        static char dbg[256];
        snprintf(dbg, sizeof(dbg), "[DESKTOP_INIT] Added volume icon: name='%s' pos=(%d,%d) index=%d\n",
               item->name, item->position.h, item->position.v, gDesktopIconCount);
        serial_puts(dbg);
    }

    gDesktopIconCount++;

    /* Desktop will be redrawn on next event loop iteration */

    return noErr;
}

/*
 * Desktop_RemoveVolumeIcon - Remove a volume icon from the desktop
 * Called when a volume is unmounted
 *
 * Parameters:
 *   vref - Volume reference number to remove
 *
 * Returns: OSErr (noErr on success)
 */
OSErr Desktop_RemoveVolumeIcon(VRefNum vref) {
    if (g_deskOwned) { UserToolbox_PostToFinder(0x646D6F64u /* dmod */); }
    if (!gDesktopIcons) {
        return paramErr;
    }

    /* Find the volume icon */
    for (int i = 0; i < gDesktopIconCount; i++) {
        if (gDesktopIcons[i].type == kDesktopItemVolume &&
            gDesktopIcons[i].data.volume.vRefNum == vref) {

            FINDER_LOG_DEBUG("Desktop_RemoveVolumeIcon: Removing volume icon for vRef %d at index %d\n", vref, i);

            /* Shift remaining icons down */
            for (int j = i; j < gDesktopIconCount - 1; j++) {
                gDesktopIcons[j] = gDesktopIcons[j + 1];
            }

            gDesktopIconCount--;

            /* Desktop will be redrawn on next event loop iteration */

            return noErr;
        }
    }

    FINDER_LOG_DEBUG("Desktop_RemoveVolumeIcon: Volume icon for vRef %d not found\n", vref);
    return fnfErr; /* Not found */
}

/* The selected desktop icon, when it is a disk other than the boot volume: what Put Away, Eject and a drop on the Trash act on. */
Boolean Desktop_SelectedEjectableVolume(VRefNum* vref) {
    if (g_deskOwned) {
        if (g_deskSel.kind != 1 || g_deskSel.vref == VFS_GetBootVRef()) return false;
        if (vref) *vref = g_deskSel.vref;
        return true;
    }
    if (!gDesktopIcons || gSelectedIcon < 0 || gSelectedIcon >= gDesktopIconCount) return false;
    DesktopItem* it = &gDesktopIcons[gSelectedIcon];
    if (it->type != kDesktopItemVolume || it->data.volume.vRefNum == VFS_GetBootVRef()) return false;
    if (vref) *vref = it->data.volume.vRefNum;
    return true;
}

/* Eject a disk (also: safely remove a USB drive): everything is on the medium once VFS_Unmount returns, then the icon goes.
 * The boot volume refuses. */
OSErr Desktop_EjectVolume(VRefNum vref) {
    extern bool VFS_Unmount(VRefNum vref);
    extern bool Trash_OnVolumeUnmount(VRefNum vref);
    if (vref == VFS_GetBootVRef()) return -47;   /* fBsyErr */
    Rect gone = {0, 0, 0, 0};
    for (int i = 0; i < gDesktopIconCount; i++)
        if (gDesktopIcons[i].type == kDesktopItemVolume && gDesktopIcons[i].data.volume.vRefNum == vref) {
            short ix = gDesktopIcons[i].position.h, iy = gDesktopIcons[i].position.v;
            SetRect(&gone, ix - 24, iy - 6, ix + 56, iy + 70);
        }
    if (g_deskOwned) { extern uint32_t fb_width, fb_height; SetRect(&gone, 0, 20, (short)fb_width, (short)fb_height); }   /* the Finder moved the icon: repaint it all */
    Trash_OnVolumeUnmount(vref);
    if (!VFS_Unmount(vref)) return -35;   /* nsvErr */
    Desktop_RemoveVolumeIcon(vref);
    gSelectedIcon = -1;
    extern void serial_puts(const char*);
    serial_puts("Finder: volume ejected, safe to remove\n");
    {   /* a posted desktop update is dropped by the dispatcher: the desk hook repaints what the icon covered (and the icons left) */
        RgnHandle r = NewRgn();
        extern void HideCursor(void); extern void ShowCursor(void);
        if (r) { HideCursor(); RectRgn(r, &gone); Finder_DeskHook(r); DisposeRgn(r); ShowCursor(); }
        else DrawDesktop();
    }
    return noErr;
}


static Point Desktop_NextFreePosition(void);
OSErr Desktop_AddFileIcon(const char* name, Point position, FileID fileID, Boolean isFolder, UInt32 fileType, UInt32 creator);

/* The selected desktop icon, when it can have an alias made of it: anything but the Trash. */
Boolean Desktop_SelectedAliasable(void) {
    if (g_deskOwned) return g_deskSel.kind == 1 || g_deskSel.kind == 3;
    if (!gDesktopIcons || gSelectedIcon < 0 || gSelectedIcon >= gDesktopIconCount) return false;
    DesktopItem* it = &gDesktopIcons[gSelectedIcon];
    return it->type != kDesktopItemTrash;
}

/* Make Alias on the selected desktop icon: a file, a folder, another alias or a disk. The alias is a file in the Desktop Folder
 * and gets an icon of its own on the desktop. */
OSErr Desktop_MakeAliasOfSelected(void) {
    extern Boolean Finder_CreateAliasFileTo(VRefNum, DirID, const char*, VRefNum, const CatEntry*, FileID*);
    if (!Desktop_SelectedAliasable()) return paramErr;
    VRefNum boot = VFS_GetBootVRef();
    DirID dir = Desktop_FolderDir(boot);
    if (dir == HFS_ROOT_DIR_ID) return fnfErr;

    CatEntry t; VRefNum tv = boot;
    Boolean isVol; FileID itemID; char volName[64];
    if (g_deskOwned) { isVol = g_deskSel.kind == 1; itemID = (FileID)g_deskSel.id; tv = g_deskSel.vref ? g_deskSel.vref : boot;
        VolumeControlBlock vcb; memset(&vcb, 0, sizeof vcb); VFS_GetVolumeInfo(tv, &vcb); strncpy(volName, vcb.name, 63); volName[63] = 0; }
    else { DesktopItem* it = &gDesktopIcons[gSelectedIcon]; isVol = it->type == kDesktopItemVolume; itemID = (FileID)it->iconID;
        if (isVol) tv = it->data.volume.vRefNum;
        strncpy(volName, it->name, 63);
        volName[63] = 0;
        if (!isVol && it->iconID == 0xFFFFFFFF) return fnfErr; }
    if (isVol) {
        memset(&t, 0, sizeof t);                       /* a volume's root has no catalog record of its own to read */
        t.kind = kNodeDir; t.id = 2; t.parent = 1;
        strncpy(t.name, volName, sizeof t.name - 1); t.name[sizeof t.name - 1] = 0;
    } else if (!VFS_GetByID(boot, itemID, &t)) return fnfErr;
    char base[32], unique[32];
    strncpy(base, t.name, 26); base[26] = 0; strcat(base, " alias");
    if (!VFS_GenerateUniqueName(boot, dir, base, unique)) return dupFNErr;
    FileID nid = 0;
    if (!Finder_CreateAliasFileTo(boot, dir, unique, tv, &t, &nid)) return ioErr;
    Point at = {0, 0};
    if (!g_deskOwned) { at = Desktop_NextFreePosition(); VFS_SetItemLocation(boot, nid, at.h, at.v); }   /* the Finder places its own */
    if (g_deskOwned) { UserToolbox_PostToFinder(0x646D6F64u /* dmod */); return noErr; }
    return Desktop_AddFileIcon(unique, at, nid, false, FOURCC('a','l','i','s'), FOURCC('M','A','C','S'));
}

/* ============================================================================
 * The Desktop Folder
 *
 * Whatever sits on the desktop is really a file in the hidden "Desktop Folder"
 * at the root of the volume - the desktop is that folder's window with no frame.
 * Dropping an item on the desktop moves it into the folder; dragging a desktop
 * icon into a window moves it out; the Trash empties the folder's items like
 * any other. The desktop icons are a view of the folder, rebuilt at startup.
 * ============================================================================ */

DirID Desktop_FolderDir(VRefNum vref) {
    DirID d = 0;
    if (VFS_EnsureDesktopFolder(vref, &d)) return d;
    return HFS_ROOT_DIR_ID;   /* no folder (volume not ready): behave as before */
}

static Boolean Desktop_IsFileBackedType(DesktopItemType t) {
    return t == kDesktopItemFile || t == kDesktopItemFolder ||
           t == kDesktopItemApplication || t == kDesktopItemAlias;
}

/* First free spot in the columns down the right-hand side, under the volume. */
static Point Desktop_NextFreePosition(void) {
    const short stepV = 80, stepH = 90, top = 140;
    short rows = (short)((fb_height - 160 - top) / stepV);
    if (rows < 1) rows = 1;
    for (short slot = 0; slot < 64; slot++) {
        Point p;
        p.h = (short)(fb_width - 100 - (slot / rows) * stepH);
        p.v = (short)(top + (slot % rows) * stepV);
        Boolean taken = false;
        for (short i = 0; i < gDesktopIconCount; i++) {
            if (gDesktopIcons[i].type == kDesktopItemTrash) continue;
            if (abs(gDesktopIcons[i].position.h - p.h) < stepH / 2 &&
                abs(gDesktopIcons[i].position.v - p.v) < stepV / 2) { taken = true; break; }
        }
        if (!taken) return p;
    }
    Point p;
    p.h = (short)(fb_width - 100);
    p.v = top;
    return p;
}

/* Put an icon on the desktop for a file that already lives in the Desktop Folder. */
OSErr Desktop_AddFileIcon(const char* name, Point position, FileID fileID,
                          Boolean isFolder, UInt32 fileType, UInt32 creator) {
    if (!name || gDesktopIconCount >= kMaxDesktopIcons) return paramErr;

    for (short i = 0; i < gDesktopIconCount; i++) {         /* already there */
        if (Desktop_IsFileBackedType(gDesktopIcons[i].type) && gDesktopIcons[i].iconID == fileID) {
            return noErr;
        }
    }

    DesktopItem* item = &gDesktopIcons[gDesktopIconCount];
    memset(item, 0, sizeof(*item));
    if (isFolder) {
        item->type = kDesktopItemFolder;
        item->data.folder.dirID = (long)fileID;
    } else {
        item->type = (fileType == FOURCC('A','P','P','L')) ? kDesktopItemApplication : kDesktopItemFile;
        item->data.file.fileType = fileType;
        item->data.file.creator = creator;
    }
    item->iconID = fileID;
    item->position = position;
    item->movable = true;
    size_t n = strlen(name);
    if (n >= sizeof(item->name)) n = sizeof(item->name) - 1;
    memcpy(item->name, name, n);
    item->name[n] = '\0';
    gDesktopIconCount++;
    { Rect pr; SetRect(&pr, position.h - 24, position.v - 6, position.h + 56, position.v + 70); Desktop_RepaintRect(&pr); }
    return noErr;
}

/* Rebuild the desktop's file icons from the Desktop Folder's contents. */
void Desktop_SyncFromDesktopFolder(void) {
    VRefNum vref = VFS_GetBootVRef();
    DirID dir = Desktop_FolderDir(vref);
    if (dir == HFS_ROOT_DIR_ID) return;

    CatEntry entries[128];
    int count = 0;
    if (!VFS_Enumerate(vref, dir, entries, 128, &count)) return;
    for (int i = 0; i < count; i++) {
        if (entries[i].flags & kFinderFlagHidden) continue;
        Point at;
        if (entries[i].locH || entries[i].locV) { at.h = entries[i].locH; at.v = entries[i].locV; }     /* it remembers where it sat */
        else { at = Desktop_NextFreePosition(); VFS_SetItemLocation(vref, (FileID)entries[i].id, at.h, at.v); }
        Desktop_AddFileIcon(entries[i].name, at, (FileID)entries[i].id,
                            entries[i].kind == kNodeDir, entries[i].type, entries[i].creator);
    }
}

/* An item dropped from a folder window onto the desktop: move it into the
 * Desktop Folder and show its icon where it was dropped. */
OSErr Desktop_AcceptDroppedItem(VRefNum vref, DirID fromDir, FileID id, const char* name,
                                Point where, Boolean isFolder, UInt32 fileType, UInt32 creator) {
    DirID dir = Desktop_FolderDir(vref);
    if (dir == HFS_ROOT_DIR_ID) return fnfErr;

    char finalName[64];
    strncpy(finalName, name, sizeof(finalName) - 1);
    finalName[sizeof(finalName) - 1] = '\0';

    CatEntry clash;
    const char* newName = NULL;
    if (VFS_Lookup(vref, dir, name, &clash)) {              /* same name already on the desktop */
        char unique[32];
        if (!VFS_GenerateUniqueName(vref, dir, name, unique)) return dupFNErr;
        strncpy(finalName, unique, sizeof(finalName) - 1);
        finalName[sizeof(finalName) - 1] = '\0';
        newName = finalName;
    }
    if (!VFS_Move(vref, fromDir, id, dir, newName)) return ioErr;

    Point p = where;
    p.h = (short)(p.h - 20);
    p.v = (short)(p.v - 16);
    p = SnapToGrid(p);
    VFS_SetItemLocation(vref, id, p.h, p.v);
    if (g_deskOwned) { UserToolbox_PostToFinder(0x646D6F64u /* dmod */); return noErr; }   /* the Finder shows it */
    return Desktop_AddFileIcon(finalName, p, id, isFolder, fileType, creator);
}

/*
 * Desktop_AddAliasIcon - Add an alias icon to the desktop (PUBLIC API)
 * Creates a desktop alias/shortcut pointing to a file or folder
 *
 * Parameters:
 *   name      - Display name for the alias
 *   position  - Position on desktop (global coordinates)
 *   targetID  - FileID of the target file/folder
 *   vref      - Volume reference containing the target
 *   isFolder  - true if target is a folder, false for file
 *
 * Returns: OSErr (noErr on success)
 */
OSErr Desktop_AddAliasIcon(const char* name, Point position, FileID targetID,
                           VRefNum vref, Boolean isFolder) {
    if (!name || gDesktopIconCount >= kMaxDesktopIcons) {
        return paramErr;
    }

    FINDER_LOG_DEBUG("Desktop_AddAliasIcon: Creating alias '%s' at (%d,%d), targetID=%d, vref=%d\n",
                 name, position.h, position.v, targetID, vref);

    /* Add to desktop icons array */
    DesktopItem* item = &gDesktopIcons[gDesktopIconCount];

    item->type = isFolder ? kDesktopItemFolder : kDesktopItemAlias;
    item->iconID = targetID;  /* Use FileID as iconID */
    item->position = position;
    item->movable = true;  /* Aliases are movable */

    /* Copy name (ensure null termination) */
    size_t nameLen = strlen(name);
    if (nameLen >= 64) nameLen = 63;
    memcpy(item->name, name, nameLen);
    item->name[nameLen] = '\0';

    /* Store alias-specific data */
    if (isFolder) {
        item->data.folder.dirID = (long)targetID;
    } else {
        item->data.alias.targetID = (long)targetID;
    }

    gDesktopIconCount++;

    FINDER_LOG_DEBUG("Desktop_AddAliasIcon: Added alias at index %d, total icons now = %d\n",
                 gDesktopIconCount - 1, gDesktopIconCount);

    /* Request desktop redraw */
    PostEvent(updateEvt, 0);

    return noErr;
}

/*
 * Desktop_IsOverTrash - Check if a point is over the trash icon (PUBLIC API)
 * Used for drag-and-drop trash detection
 *
 * Parameters:
 *   where - Point to test (in global coordinates)
 *
 * Returns: true if point is over trash icon or label, false otherwise
 */
Boolean Desktop_IsOverTrash(Point where) {
    /* Trash is always at index 0 */
    if (gDesktopIconCount == 0 || gDesktopIcons[0].type != kDesktopItemTrash) {
        return false;
    }

    Rect iconRect, labelRect;

    /* Calculate trash icon rect (32x32) */
    SetRect(&iconRect,
            gDesktopIcons[0].position.h,
            gDesktopIcons[0].position.v,
            gDesktopIcons[0].position.h + kIconW,
            gDesktopIcons[0].position.v + kIconH);

    /* Calculate trash label rect (trash has labelOffset=48) */
    SetRect(&labelRect,
            gDesktopIcons[0].position.h - 20,
            gDesktopIcons[0].position.v + 48,
            gDesktopIcons[0].position.h + kIconW + 20,
            gDesktopIcons[0].position.v + 48 + 16);

    return (PtInRect(where, &iconRect) || PtInRect(where, &labelRect));
}

/*
 * DrawVolumeIcon - Draw the boot volume icon on desktop using universal icon system
 */
void DrawVolumeIcon(void)
{
    extern void serial_puts(const char* str);
    
    static Boolean gInVolumeIconPaint = false;
    GrafPtr savePort;
    RgnHandle savedClip = NULL;
    Boolean clipSaved = false;

    DVI_LOG("[DVI] enter\n");

    FINDER_LOG_DEBUG("DrawVolumeIcon: ENTRY\n");

    /* Erase any active ghost outline before icon redraw */
    DVI_LOG("[DVI] GhostEraseIf\n");
    GhostEraseIf();
    DVI_LOG("[DVI] GhostEraseIf done\n");

    /* Re-entrancy guard: prevent recursive painting */
    if (gInVolumeIconPaint) {
        FINDER_LOG_DEBUG("DrawVolumeIcon: re-entry detected, skipping to avoid freeze\n");
        DVI_LOG("[DVI] reentry, return\n");
        return;
    }
    gInVolumeIconPaint = true;

    DVI_LOG("[DVI] GetPort\n");
    GetPort(&savePort);
    DVI_LOG("[DVI] SetPort\n");
    QD_SetScreenPort();
    DVI_LOG("[DVI] check clipRgn\n");

    if (qd.thePort->clipRgn && *qd.thePort->clipRgn) {
        DVI_LOG("[DVI] NewRgn\n");
        savedClip = NewRgn();
        if (savedClip) {
            DVI_LOG("[DVI] CopyRgn\n");
            CopyRgn(qd.thePort->clipRgn, savedClip);
            DVI_LOG("[DVI] CopyRgn done\n");
            clipSaved = true;
        }
    }

    DVI_LOG("[DVI] get desktopBounds\n");
    /* CRITICAL FIX: Use explicit field copy instead of struct assignment */
    Rect desktopBounds;
    desktopBounds.top = qd.screenBits.bounds.top;
    desktopBounds.left = qd.screenBits.bounds.left;
    desktopBounds.bottom = qd.screenBits.bounds.bottom;
    desktopBounds.right = qd.screenBits.bounds.right;
    DVI_LOG("[DVI] desktopBounds copied\n");
    desktopBounds.top = 20; /* Keep menu bar clear */
    DVI_LOG("[DVI] ClipRect\n");
    ClipRect(&desktopBounds);
    DVI_LOG("[DVI] ClipRect done\n");

    if (!gVolumeIconVisible) {
        FINDER_LOG_DEBUG("DrawVolumeIcon: not visible, returning\n");
        DVI_LOG("[DVI] not visible\n");
        gInVolumeIconPaint = false;
        if (clipSaved) {
            SetClip(savedClip);
            DisposeRgn(savedClip);
        }
        SetPort(savePort);
        return;
    }

    DVI_LOG("[DVI] DrawIconsCommon\n");
    FINDER_LOG_DEBUG("DrawVolumeIcon: Drawing desktop icon set\n");
    Desktop_DrawIconsCommon(NULL);
    DVI_LOG("[DVI] DrawIconsCommon done\n");
    FINDER_LOG_DEBUG("DrawVolumeIcon: about to return\n");
    gInVolumeIconPaint = false;

    DVI_LOG("[DVI] cleanup\n");
    if (clipSaved) {
        SetClip(savedClip);
        DisposeRgn(savedClip);
    } else {
        /* CRITICAL FIX: Use pointer to avoid struct copy */
        ClipRect(&qd.screenBits.bounds);
    }
    SetPort(savePort);
    DVI_LOG("[DVI] done\n");
    return;  /* Explicit return for debugging */
}
/* DrawVolumeIcon function ends here */

/*
 * HandleDesktopClick - Check if a click is on a desktop icon and handle it
 * Returns true if click was on an icon, false otherwise
 */
Boolean HandleDesktopClick(Point clickPoint, Boolean doubleClick)
{
    short prevSelected = gSelectedIcon;
    short hitIcon;
    WindowPtr whichWindow;

    extern short FindWindow(Point thePoint, WindowPtr* theWindow);

    FINDER_LOG_DEBUG("HandleDesktopClick: click at (%d,%d), doubleClick=%d\n",
                  clickPoint.h, clickPoint.v, doubleClick);

    /* System 7 faithful: only handle if click is on desktop (not a window) */
    short part = FindWindow(clickPoint, &whichWindow);
    if (part != inDesk) {
        /* Click was on a window, not desktop - let Window Manager handle it */
        FINDER_LOG_DEBUG("HandleDesktopClick: part=%d (not inDesk), ignoring\n", part);
        return false;
    }

    /* Ensure we're in screen port for global coordinate hit testing */
    extern QDGlobals qd;
    GrafPtr savePort;
    GetPort(&savePort);
    QD_SetScreenPort();

    /* Find which icon was hit */
    hitIcon = IconAtPoint(clickPoint);

    if (hitIcon == -1) {
        /* No icon hit - deselect and clear same-icon tracking */
        if (prevSelected != -1) {
            gSelectedIcon = -1;
            /* Don't redraw here - let Window Manager handle it via DeskHook */
        }
        sLastClickIcon = -1;
        sLastClickTicks = 0;
        SetPort(savePort);
        return false;
    }

    /* Check for double-click ourselves using time threshold (ignore broken event flag) */
    extern UInt32 TickCount(void);
    extern UInt32 GetDblTime(void);
    UInt32 currentTicks = TickCount();
    UInt32 timeSinceLastClick = currentTicks - sLastClickTicks;
    Boolean isDoubleClick = (hitIcon == sLastClickIcon && timeSinceLastClick <= GetDblTime());

    FINDER_LOG_DEBUG("Hit icon index %d, same=%d, dt=%d, threshold=%d, dblClick=%d\n",
                 hitIcon, (hitIcon == sLastClickIcon), (int)timeSinceLastClick,
                 (int)GetDblTime(), (int)isDoubleClick);

    /* Double-click on SAME icon: open immediately, never drag */
    if (isDoubleClick && hitIcon >= 0 && hitIcon < gDesktopIconCount) {
        FINDER_LOG_DEBUG("[DBLCLK SAME ICON] Opening icon %d\n", hitIcon);
        extern WindowPtr Finder_OpenDesktopItem(Boolean isTrash, ConstStr255Param title);
        DesktopItem *it = &gDesktopIcons[hitIcon];

        /* Ensure any ghost from prior drag is erased */
        GhostEraseIf();

        if (it->type == kDesktopItemVolume) {
            /* Build Pascal string from the icon's actual name */
            static unsigned char hdTitle[256];
            int nlen = 0;
            while (it->name[nlen] && nlen < 255) nlen++;
            hdTitle[0] = (unsigned char)nlen;
            memcpy(&hdTitle[1], it->name, nlen);
            Finder_OpenDesktopItem(false, hdTitle);
        } else if (it->type == kDesktopItemTrash) {
            /* Build Pascal string for Trash title */
            static unsigned char trashTitle[256];
            memcpy(&trashTitle[1], "Trash", 5);
            trashTitle[0] = 5;
            Finder_OpenDesktopItem(true, trashTitle);
        }

        /* DO NOT post desktop updateEvt - the window will handle its own updates */
        /* Posting updateEvt(0) would trigger DrawDesktop which paints over windows! */
        sLastClickIcon = -1;  /* Consume double-click */
        SetPort(savePort);
        return true;
    }

    /* Single click or double-click on different icon: select and arm for drag */
    if (hitIcon >= 0 && hitIcon < gDesktopIconCount) {
        gSelectedIcon = hitIcon;

        /* Update same-icon tracking for next potential double-click */
        extern UInt32 TickCount(void);
        sLastClickIcon = hitIcon;
        sLastClickTicks = TickCount();

        PostEvent(updateEvt, 0);  /* selection redraw deferred */

        FINDER_LOG_DEBUG("Single-click: icon %d selected, sLastClickIcon=%d\n", hitIcon, sLastClickIcon);

        extern volatile UInt8 gCurrentButtons;
        if ((gCurrentButtons & 1) != 0) {  /* mouse still down? arm drag */
            FINDER_LOG_DEBUG("Single-click: button still down, starting drag tracking\n");
            SetPort(savePort);
            TrackIconDragSync(hitIcon, clickPoint);
        } else {
            FINDER_LOG_DEBUG("Single-click: button released, no drag\n");
            SetPort(savePort);
        }
        return true;
    }

    SetPort(savePort);

    return true;
}

/*
 * HandleVolumeDoubleClick - Open volume window on double-click
 */
OSErr HandleVolumeDoubleClick(Point clickPoint)
{
    Rect iconRect;
    VolumeControlBlock vcb;

    /* Check if click is on volume icon */
    for (int i = 0; i < gDesktopIconCount; i++) {
        if (gDesktopIcons[i].type == kDesktopItemVolume) {
            SetRect(&iconRect,
                    gDesktopIcons[i].position.h,
                    gDesktopIcons[i].position.v,
                    gDesktopIcons[i].position.h + 32,
                    gDesktopIcons[i].position.v + 32);

            if (PtInRect(clickPoint, &iconRect)) {
                /* Get volume info */
                if (!VFS_GetVolumeInfo(gBootVolumeRef, &vcb)) {
                    return ioErr;
                }

                /* Open root directory window */
                FINDER_LOG_DEBUG("Opening volume: %s (root ID=%d)\n", vcb.name, vcb.rootID);

                /* Convert C string to Pascal string for window title */
                Str255 windowTitle;
                int nameLen = strlen(vcb.name);
                if (nameLen > 255) nameLen = 255;
                windowTitle[0] = (unsigned char)nameLen;
                memcpy(&windowTitle[1], vcb.name, nameLen);

                /* Create folder window for root directory */
                WindowPtr folderWin = FolderWindow_OpenFolder(gBootVolumeRef, vcb.rootID, windowTitle);
                if (!folderWin) {
                    FINDER_LOG_DEBUG("Failed to create folder window for root directory\n");
                    return memFullErr;
                }

                return noErr;
            }
        }
    }

    return fnfErr;
}

/*
 * The desktop icon drag lived here twice.
 *
 * StartDragIcon, DragIcon, EndDragIcon and HandleDesktopDrag were a complete
 * second implementation of dragging that could never run: HandleDesktopDrag
 * only acts once gDraggingIcon is set, gDraggingIcon was only set by
 * StartDragIcon, and nothing anywhere called StartDragIcon. It was incomplete
 * as well - gDragOffset, the grab point inside the icon, was read but never
 * assigned, so a drag through that path would have snapped the icon's corner
 * to the pointer.
 *
 * The live drag is TrackIconDragSync, which runs synchronously off the
 * mouse-down in HandleDesktopClick and handles the ghost, the drop targets and
 * the repositioning. Having a plausible-looking dead copy alongside it is a
 * trap: it reads as the drag code, and editing it changes nothing.
 */

/*
 * SelectNextDesktopIcon - Cycle through desktop icons with Tab key
 */
void SelectNextDesktopIcon(void)
{
    if (g_deskOwned) { UserToolbox_PostToFinder(0x64746162u /* dtab */); return; }

    FINDER_LOG_DEBUG("SelectNextDesktopIcon: current=%d, count=%d\n",
                  gSelectedIcon, gDesktopIconCount);

    if (gDesktopIconCount == 0) {
        return;
    }

    /* Advance to next icon, wrapping around */
    short prevSelected = gSelectedIcon;
    gSelectedIcon = (gSelectedIcon + 1) % gDesktopIconCount;

    (void)prevSelected;  /* Used only in debug logging */
    FINDER_LOG_DEBUG("SelectNextDesktopIcon: selected %d → %d, posting updateEvt\n",
                 prevSelected, gSelectedIcon);

    /* Post updateEvt to defer redraw to event loop (avoids re-entrancy freeze) */
    PostEvent(updateEvt, 0);  /* NULL window = desktop/background */
}

/*
 * OpenSelectedDesktopIcon - Open window for currently selected desktop icon
 */
void OpenSelectedDesktopIcon(void)
{
    if (g_deskOwned) { UserToolbox_PostToFinder(0x646F706Eu /* dopn */); return; }

    FINDER_LOG_DEBUG("OpenSelectedDesktopIcon: selected=%d, count=%d\n",
                  gSelectedIcon, gDesktopIconCount);

    if (gSelectedIcon < 0 || gSelectedIcon >= gDesktopIconCount) {
        FINDER_LOG_DEBUG("OpenSelectedDesktopIcon: No icon selected\n");
        return;
    }

    /* Check if it's the volume icon */
    if (gDesktopIcons[gSelectedIcon].type == kDesktopItemVolume) {
        FINDER_LOG_DEBUG("OpenSelectedDesktopIcon: Opening volume window\n");

        /* The volume's window is its root folder's window: one per folder, so an open one is brought forward. */
        
        if (UserToolbox_PostToFinder(0x6F766F6Cu /* ovol */)) return;
        VolumeControlBlock vcbSel;
        memset(&vcbSel, 0, sizeof vcbSel);
        Str255 volTitle;
        const char* volName = (VFS_GetVolumeInfo(gBootVolumeRef, &vcbSel) && vcbSel.name[0]) ? vcbSel.name : "LazarusOS Root";
        size_t vl = strlen(volName); if (vl > 255) vl = 255;
        volTitle[0] = (unsigned char)vl; memcpy(&volTitle[1], volName, vl);
        FolderWindow_OpenFolder(gBootVolumeRef, 2, volTitle);
    } else if (gDesktopIcons[gSelectedIcon].type == kDesktopItemFolder) {
        /* A folder that lives in the Desktop Folder: open its window. */
        unsigned char pTitle[64];
        size_t len = strlen(gDesktopIcons[gSelectedIcon].name);
        if (len > 63) len = 63;
        pTitle[0] = (unsigned char)len;
        memcpy(&pTitle[1], gDesktopIcons[gSelectedIcon].name, len);
        FolderWindow_OpenFolder(VFS_GetBootVRef(), (DirID)gDesktopIcons[gSelectedIcon].data.folder.dirID, pTitle);
    } else if (gDesktopIcons[gSelectedIcon].type == kDesktopItemTrash) {
        FINDER_LOG_DEBUG("OpenSelectedDesktopIcon: Opening trash window\n");

        /* There is one Trash window: an open one is brought forward instead of a second being made. */
        
        if (UserToolbox_PostToFinder(0x6F747273u /* otrs */)) return;
        
        WindowPtr existingTrash = FolderWindow_FindTrash();
        if (existingTrash) { SelectWindow(existingTrash); return; }

        /* Create a trash window */
        Rect windowBounds;
        SetRect(&windowBounds, 200, 120, 600, 420);

        WindowPtr trashWindow = (WindowPtr)NewWindow(NULL, &windowBounds,
                                         PSTR("Trash"),
                                         true,  /* visible */
                                         zoomDocProc,
                                         (WindowPtr)-1L,  /* frontmost */
                                         true,  /* goAway box */
                                         FOURCC('T','R','S','H'));  /* refCon to identify as trash window */

        if (trashWindow) {
            ShowWindow(trashWindow);
            SelectWindow(trashWindow);

            /* Force update event */
            InvalRect(&trashWindow->port.portRect);

            FINDER_LOG_DEBUG("OpenSelectedDesktopIcon: Trash window created successfully\n");
        } else {
            FINDER_LOG_DEBUG("OpenSelectedDesktopIcon: Failed to create trash window\n");
        }
    }
}

/*
 * Desktop_RefreshTrashIcon - Refresh the trash icon to reflect full/empty state.
 * Called after items are moved to or removed from trash.
 */
void Desktop_RefreshTrashIcon(void) {
    if (g_deskOwned) { UserToolbox_PostToFinder(0x646D6F64u /* dmod */); return; }
    if (gDesktopIconCount == 0 || gDesktopIcons[0].type != kDesktopItemTrash) {
        return;
    }

    /* Invalidate the area around the trash icon to trigger redraw */
    Rect trashRect;
    short ix = gDesktopIcons[0].position.h;
    short iy = gDesktopIcons[0].position.v;
    SetRect(&trashRect, ix - 20, iy - 5, ix + 52, iy + 60);

    /* Post an update event to redraw the desktop (which includes icons) */
    Desktop_RepaintRect(&trashRect);

    FINDER_LOG_DEBUG("Desktop_RefreshTrashIcon: invalidated trash area, empty=%d\n",
                     Trash_IsEmptyAll());
}

/*
 * Desktop_HasSelectedIcon - Check if a desktop icon is selected.
 */
Boolean Desktop_HasSelectedIcon(void) {
    if (g_deskOwned) return g_deskSel.kind != 0;
    return (gSelectedIcon >= 0 && gSelectedIcon < gDesktopIconCount);
}

/*
 * Desktop_GetSelectedIconInfo - Get VRefNum and FileID for the selected desktop icon.
 * Returns false if no icon is selected.
 */
Boolean Desktop_GetSelectedIconInfo(VRefNum* outVref, FileID* outFileID) {
    if (g_deskOwned) {                                  /* only an item in the Desktop Folder has a file to inform about */
        if (g_deskSel.kind != 3 || !outVref || !outFileID) return false;
        *outVref = g_deskSel.vref; *outFileID = (FileID)g_deskSel.id; return true;
    }
    if (gSelectedIcon < 0 || gSelectedIcon >= gDesktopIconCount) return false;
    if (!outVref || !outFileID) return false;

    extern VRefNum VFS_GetBootVRef(void);
    *outVref = VFS_GetBootVRef();
    *outFileID = gDesktopIcons[gSelectedIcon].iconID;

    /* Trash icon doesn't have a real file ID */
    UInt8* typePtr = (UInt8*)&gDesktopIcons[gSelectedIcon].type;
    DesktopItemType itemType = (DesktopItemType)(
        ((UInt32)typePtr[0]) | ((UInt32)typePtr[1] << 8) |
        ((UInt32)typePtr[2] << 16) | ((UInt32)typePtr[3] << 24)
    );
    if (itemType == kDesktopItemTrash) return false;  /* Can't Get Info on Trash */

    return (*outFileID != 0 && *outFileID != 0xFFFFFFFF);
}

/*
 * Desktop_SelectAllIcons - Select all desktop icons.
 * Called by Cmd+A when the desktop is frontmost.
 */
void Desktop_SelectAllIcons(void) {
    if (g_deskOwned) { UserToolbox_PostToFinder(0x6473616Cu /* dsal */); return; }
    /* In System 7, there's only single-select for desktop icons.
     * Select the first icon (typically LazarusOS Root). */
    if (gDesktopIconCount > 0) {
        gSelectedIcon = 0;
        /* Trigger desktop redraw to show selection */
        DrawDesktop();
    }
}

/*
 * Desktop_OpenSelectedIcon - Open the currently selected desktop icon.
 * Called when Return/Enter is pressed with no folder window front.
 */
void Desktop_OpenSelectedIcon(void) {
    if (g_deskOwned) { UserToolbox_PostToFinder(0x646F706Eu /* dopn */); return; }
    if (gSelectedIcon < 0 || gSelectedIcon >= gDesktopIconCount) {
        return;
    }

    DesktopItem* icon = &gDesktopIcons[gSelectedIcon];

    /* Use byte-by-byte read for ARM64 safety */
    UInt8* typePtr = (UInt8*)&icon->type;
    DesktopItemType itemType = (DesktopItemType)(
        ((UInt32)typePtr[0]) | ((UInt32)typePtr[1] << 8) |
        ((UInt32)typePtr[2] << 16) | ((UInt32)typePtr[3] << 24)
    );

    switch (itemType) {
        case kDesktopItemVolume: {
            /* Open the volume (disk) window */
            extern WindowPtr Finder_OpenDesktopItem(Boolean isTrash, ConstStr255Param title);
            unsigned char pTitle[256];
            int len = 0;
            while (icon->name[len] && len < 255) len++;
            pTitle[0] = (unsigned char)len;
            memcpy(&pTitle[1], icon->name, len);
            Finder_OpenDesktopItem(false, pTitle);
            break;
        }
        case kDesktopItemTrash: {
            /* Open the Trash window */
            extern WindowPtr Finder_OpenDesktopItem(Boolean isTrash, ConstStr255Param title);
            static Str255 trashTitle;
            c2pstrcpy(trashTitle, "Trash");
            Finder_OpenDesktopItem(true, trashTitle);
            break;
        }
        default:
            break;
    }
}

/*
 * RefreshDesktopRect - Refresh a specific rectangular area of the desktop
 *
 * This function redraws a specific region of the desktop to clean up
 * artifacts like cursor ghosts or temporary drawing operations.
 */
void RefreshDesktopRect(const Rect* rectToRefresh)
{
    if (rectToRefresh == NULL) {
        return;
    }

    /* Stub implementation - full refresh implementation pending desktop drawing infrastructure */
    InvalRect(rectToRefresh);  /* Mark region as needing redraw */
}
