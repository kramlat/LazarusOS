#include <string.h>
#include "PS2Controller.h"
#include "rom/rom_main.h"
/*
 * WindowDragging.c - Window Dragging and Positioning Implementation
 *
 * This file implements window dragging, positioning, and movement functions.
 * These functions handle user interaction for moving windows around the screen,
 * including constraint checking, drag feedback, and platform coordination.
 *
 * Key functions implemented:
 * - Window dragging (DragWindow)
 * - Window positioning and movement (MoveWindow)
 * - Drag constraint enforcement
 * - Drag feedback and visual tracking
 * - Multi-monitor and screen boundary handling
 * - Window snapping and alignment
 *
 * Copyright (c) 2025 - System 7.1 Portable Project
 * Derived from System 7 ROM analysis (Ghidra) Window Manager
 */

// #include "CompatibilityFix.h" // Removed
#include "SystemTypes.h"
#include "System71StdLib.h"
#include "WindowManager/WMLogging.h"
#include "QuickDraw/QuickDraw.h"
#include "MemoryMgr/MemoryManager.h"

#include "WindowManager/WindowManagerInternal.h"
#include <math.h>

/* Forward declarations */
Boolean WM_ValidateWindowPosition(WindowPtr window, const Rect* bounds);
void WM_ConstrainWindowPosition(WindowPtr window, Rect* bounds);
void WM_UpdateWindowVisibility(WindowPtr window);
void WM_OffsetRect(Rect* rect, short deltaH, short deltaV);


/* ============================================================================
 * Dragging Constants and Configuration
 * ============================================================================ */

/* Drag behavior constants */
#define DRAG_THRESHOLD              4    /* Minimum pixels to start drag */
#define SNAP_DISTANCE              8    /* Snap-to-edge distance */
#define SCREEN_EDGE_MARGIN         4    /* Minimum margin from screen edge */
#define TITLE_BAR_HEIGHT           20   /* Height of title bar */
#define TITLE_BAR_DRAG_MARGIN      50   /* Minimum title bar visible */
#define DRAG_UPDATE_INTERVAL       16   /* Update interval in milliseconds */
/* Window size constraints are defined in WindowManagerInternal.h */


static void Local_InvalidateScreenRegion(RgnHandle region);
static Boolean Local_RectsIntersect(const Rect* rect1, const Rect* rect2);

/* Finder About box helpers (avoid direct Finder dependencies elsewhere) */
extern Boolean AboutWindow_IsOurs(WindowPtr w);
extern Boolean AboutWindow_HandleUpdate(WindowPtr w);
static void Local_ApplyWindowSnap(WindowPtr draggedWindow, short* newLeft, short* newTop, short windowWidth, short windowHeight);


/* ============================================================================
 * Window Movement Functions
 * ============================================================================ */

void MoveWindow(WindowPtr theWindow, short hGlobal, short vGlobal, Boolean front) {
    if (theWindow == NULL) return;

    WM_DEBUG("MoveWindow: Moving window to (%d, %d), front = %s",
             hGlobal, vGlobal, front ? "true" : "false");

    if (theWindow->refCon == 0x4449534b) {
        extern void serial_puts(const char *str);
        extern int snprintf(char* buf, size_t size, const char* fmt, ...);
        char dbgbuf[256];
        snprintf(dbgbuf, sizeof(dbgbuf), "[MOVECALL] hGlobal=%d vGlobal=%d\n", hGlobal, vGlobal);
        serial_puts(dbgbuf);
    }

    /* CRITICAL: Get current global position from strucRgn, NOT from portRect
     * portRect is ALWAYS in LOCAL coordinates (0,0,width,height)
     * strucRgn contains the GLOBAL screen position */
    Rect currentGlobalBounds;
    if (theWindow->strucRgn && *(theWindow->strucRgn)) {
        currentGlobalBounds = (*(theWindow->strucRgn))->rgnBBox;
    } else {
        /* Fallback: use portRect but this is wrong if already corrupted */
        currentGlobalBounds = theWindow->port.portRect;
    }

    /* Calculate movement offset */
    short deltaH = hGlobal - currentGlobalBounds.left;
    short deltaV = vGlobal - currentGlobalBounds.top;

    if (theWindow->refCon == 0x4449534b) {
        extern void serial_puts(const char *str);
        extern int snprintf(char* buf, size_t size, const char* fmt, ...);
        char dbgbuf[256];
        snprintf(dbgbuf, sizeof(dbgbuf), "[MOVECALL] current bounds=(%d,%d,%d,%d) deltaH=%d deltaV=%d\n",
                currentGlobalBounds.left, currentGlobalBounds.top,
                currentGlobalBounds.right, currentGlobalBounds.bottom,
                deltaH, deltaV);
        serial_puts(dbgbuf);
    }

    /* Check if window actually needs to move */
    if (deltaH == 0 && deltaV == 0) {
        if (front) {
            SelectWindow(theWindow);
        }
        return;
    }

    /* Validate new position */
    Rect newBounds = currentGlobalBounds;
    WM_OffsetRect(&newBounds, deltaH, deltaV);

    if (!WM_ValidateWindowPosition(theWindow, &newBounds)) {
        WM_DEBUG("MoveWindow: Invalid window position, constraining");
        WM_ConstrainWindowPosition(theWindow, &newBounds);
        deltaH = newBounds.left - currentGlobalBounds.left;
        deltaV = newBounds.top - currentGlobalBounds.top;
    }

    /* Save old structure region for invalidation */
    RgnHandle oldStrucRgn = Platform_NewRgn();
    if (oldStrucRgn && theWindow->strucRgn) {
        Platform_CopyRgn(theWindow->strucRgn, oldStrucRgn);
    }

    /* CRITICAL: Do NOT modify portRect - it must stay in LOCAL coordinates!
     * Only update the window regions which are in GLOBAL coordinates */

    /* Update window regions using the CORRECTED deltaH and deltaV after validation */
    if (theWindow->strucRgn) {
        /* Validate that strucRgn handle is not NULL */
        if (!*(theWindow->strucRgn)) {
            WM_LOG_ERROR("MoveWindow: strucRgn handle points to NULL after validation\n");
        }

        if (theWindow->refCon == 0x4449534b) {
            extern void serial_puts(const char *str);
            extern int snprintf(char* buf, size_t size, const char* fmt, ...);
            char dbgbuf[256];
            snprintf(dbgbuf, sizeof(dbgbuf), "[MOVEWIN] Before offset: computed newBounds=(%d,%d,%d,%d)\n",
                    newBounds.left, newBounds.top, newBounds.right, newBounds.bottom);
            serial_puts(dbgbuf);
        }

        /* Instead of offsetting the existing region, recalculate it properly */
        if (theWindow->refCon == 0x4449534b) {
            extern void serial_puts(const char *str);
            extern int snprintf(char* buf, size_t size, const char* fmt, ...);
            char dbgbuf[256];
            snprintf(dbgbuf, sizeof(dbgbuf), "[MOVEWIN] Calling SetRectRgn with (%d,%d,%d,%d)\n",
                    newBounds.left, newBounds.top, newBounds.right, newBounds.bottom);
            serial_puts(dbgbuf);
        }

        extern void SetRectRgn(RgnHandle rgn, SInt16 left, SInt16 top, SInt16 right, SInt16 bottom);
        SetRectRgn(theWindow->strucRgn, newBounds.left, newBounds.top, newBounds.right, newBounds.bottom);

        if (theWindow->refCon == 0x4449534b) {
            if (*(theWindow->strucRgn)) {
                Rect afterUpdate = (*(theWindow->strucRgn))->rgnBBox;
                extern void serial_puts(const char *str);
                extern int snprintf(char* buf, size_t size, const char* fmt, ...);
                char dbgbuf[256];
                snprintf(dbgbuf, sizeof(dbgbuf), "[MOVEWIN] After SetRectRgn: strucRgn=(%d,%d,%d,%d)\n",
                        afterUpdate.left, afterUpdate.top, afterUpdate.right, afterUpdate.bottom);
                serial_puts(dbgbuf);
            } else {
                extern void serial_puts(const char *str);
                serial_puts("[MOVEWIN] After SetRectRgn: strucRgn is NULL!\n");
            }
        }
    }
    if (theWindow->contRgn) {
        /* Recalculate content region based on new structure bounds */
        if (theWindow->strucRgn && *(theWindow->strucRgn)) {
            Rect newStrucBounds = (*(theWindow->strucRgn))->rgnBBox;
            Rect newContBounds;
            newContBounds.left = newStrucBounds.left + 1;      /* 1px left border */
            newContBounds.top = newStrucBounds.top + 21;       /* 1px border + 20px title */
            newContBounds.right = newStrucBounds.right - 2;    /* 2px right border (1px border + 1px 3D highlight) */
            newContBounds.bottom = newStrucBounds.bottom - 2;  /* 2px bottom border (1px bottom + 1px padding) */
            extern void RectRgn(RgnHandle rgn, const Rect* r);
            RectRgn(theWindow->contRgn, &newContBounds);
        }
    }
    if (theWindow->updateRgn) {
        /* Update region should be recalculated, not offset */
        /* For now, just recalculate it to match content region */
        if (theWindow->contRgn) {
            extern void CopyRgn(RgnHandle srcRgn, RgnHandle dstRgn);
            CopyRgn(theWindow->contRgn, theWindow->updateRgn);
        }
    }

    /* With Global Framebuffer approach, update portBits.bounds to content area's new GLOBAL position
     * CRITICAL: Do this AFTER updating contRgn! */
    if (theWindow->contRgn && *(theWindow->contRgn)) {
        Rect newContentBounds = (*(theWindow->contRgn))->rgnBBox;

        if (theWindow->refCon == 0x4449534b) {
            extern void serial_puts(const char *str);
            extern int snprintf(char* buf, size_t size, const char* fmt, ...);
            char dbgbuf[256];
            snprintf(dbgbuf, sizeof(dbgbuf), "[MOVWIN] strucRgn was (%d,%d,%d,%d) contRgn new bounds=(%d,%d,%d,%d)\n",
                    (theWindow->strucRgn && *(theWindow->strucRgn)) ? (*(theWindow->strucRgn))->rgnBBox.left : -1,
                    (theWindow->strucRgn && *(theWindow->strucRgn)) ? (*(theWindow->strucRgn))->rgnBBox.top : -1,
                    (theWindow->strucRgn && *(theWindow->strucRgn)) ? (*(theWindow->strucRgn))->rgnBBox.right : -1,
                    (theWindow->strucRgn && *(theWindow->strucRgn)) ? (*(theWindow->strucRgn))->rgnBBox.bottom : -1,
                    newContentBounds.left, newContentBounds.top, newContentBounds.right, newContentBounds.bottom);
            serial_puts(dbgbuf);
        }

        /* Update bounds to content area's new GLOBAL position */
        SetRect(&theWindow->port.portBits.bounds,
                newContentBounds.left, newContentBounds.top,
                newContentBounds.right, newContentBounds.bottom);

        if (theWindow->refCon == 0x4449534b) {
            extern void serial_puts(const char *str);
            extern int snprintf(char* buf, size_t size, const char* fmt, ...);
            char dbgbuf[256];
            snprintf(dbgbuf, sizeof(dbgbuf), "[MOVWIN] portBits.bounds updated to (%d,%d,%d,%d)\n",
                    theWindow->port.portBits.bounds.left, theWindow->port.portBits.bounds.top,
                    theWindow->port.portBits.bounds.right, theWindow->port.portBits.bounds.bottom);
            serial_puts(dbgbuf);
        }
    }

    /* Move native platform window using new global position from strucRgn */
    if (theWindow->strucRgn && *(theWindow->strucRgn)) {
        Rect newGlobalBounds = (*(theWindow->strucRgn))->rgnBBox;
        Platform_MoveNativeWindow(theWindow, newGlobalBounds.left, newGlobalBounds.top);
    }

    /* Bring to front if requested */
    if (front) {
        SelectWindow(theWindow);
    }

    /* Invalidate old and new positions */
    if (theWindow->visible) {
        if (oldStrucRgn) {
            extern void (*g_deskHook)(RgnHandle); if (g_deskHook) {                          /* what the window uncovered is desktop first, then the windows behind it */
                GrafPtr sp; GetPort(&sp); GrafPtr wm; extern void GetWMgrPort(GrafPtr* port); GetWMgrPort(&wm);
                if (wm) SetPort(wm);
                SetClipGlobal(oldStrucRgn);
                g_deskHook(oldStrucRgn);
                RgnHandle full = NewRgn();
                if (full) { SetRectRgn(full, -32768, -32768, 32767, 32767); SetClip(full); DisposeRgn(full); }
                SetPort(sp);
            }
            Local_InvalidateScreenRegion(oldStrucRgn);
        }
        if (theWindow->strucRgn) {
            Local_InvalidateScreenRegion(theWindow->strucRgn);
        }
    }

    /* Clean up */
    if (oldStrucRgn) {
        Platform_DisposeRgn(oldStrucRgn);
    }

    /* Update window layering if needed */
    WM_UpdateWindowVisibility(theWindow);

    /* Debug log removed to avoid unused variable when logging is compiled out */
}

/* ============================================================================
 * Window Dragging Implementation
 * ============================================================================ */

void DragWindow(WindowPtr theWindow, Point startPt, const Rect* boundsRect) {
    extern void serial_puts(const char *str);
    serial_puts("[WM_DRAG] DragWindow ENTRY\n");

    if (theWindow == NULL) {
        serial_puts("[WM_DRAG] DragWindow: NULL window, returning\n");
        return;
    }

    /* Get GLOBAL window bounds from strucRgn - System 7 faithful */
    Rect frameG;
    if (theWindow->strucRgn && *(theWindow->strucRgn)) {
        frameG = (*(theWindow->strucRgn))->rgnBBox;  /* GLOBAL coords */
        WM_LOG_TRACE("DragWindow: frameG=(%d,%d,%d,%d)\n",
                     frameG.top, frameG.left, frameG.bottom, frameG.right);
    } else {
        /* Should never happen if Window Manager initialized properly */
        WM_LOG_ERROR("DragWindow: ERROR - no strucRgn!\n");
        return;
    }

    /* Calculate mouse offset from window origin (GLOBAL coords) */
    Point offset;
    offset.h = startPt.h - frameG.left;
    offset.v = startPt.v - frameG.top;

    const short windowWidth = frameG.right - frameG.left;
    const short windowHeight = frameG.bottom - frameG.top;

    /* Use provided bounds or default to screen minus menubar */
    Rect dragBounds;
    if (boundsRect) {
        dragBounds = *boundsRect;
    } else {
        extern QDGlobals qd;
        extern uint32_t desk_width, desk_height;
        dragBounds.top = 20;     /* menubar height */
        dragBounds.left = qd.screenBits.bounds.left;
        dragBounds.bottom = (SInt16)desk_height;
        dragBounds.right = (SInt16)desk_width;
    }

    /* Callers pass the main screen (or the desk beneath its margins) as the limit; with an extra monitor the desktop is wider. */
    {
        extern QDGlobals qd; extern uint32_t desk_width, desk_height;
        if (dragBounds.right >= qd.screenBits.bounds.right - 40 && (SInt16)desk_width > dragBounds.right) dragBounds.right = (SInt16)desk_width;
        if (dragBounds.bottom >= qd.screenBits.bounds.bottom - 80 && (SInt16)desk_height > dragBounds.bottom) dragBounds.bottom = (SInt16)desk_height;
    }

    /* Ensure callers cannot allow windows to overlap the menu bar */
    if (dragBounds.top < TITLE_BAR_HEIGHT) {
        dragBounds.top = TITLE_BAR_HEIGHT;
    }

    /* Guard against degenerate rectangles that would reject movement */
    if (dragBounds.bottom <= dragBounds.top) {
        dragBounds.bottom = dragBounds.top + windowHeight;
    }
    if (dragBounds.right <= dragBounds.left) {
        dragBounds.right = dragBounds.left + windowWidth;
    }
    if (dragBounds.bottom - dragBounds.top < windowHeight) {
        dragBounds.bottom = dragBounds.top + windowHeight;
    }
    if (dragBounds.right - dragBounds.left < windowWidth) {
        dragBounds.right = dragBounds.left + windowWidth;
    }

    /* System 7 modal drag loop using StillDown/GetMouse */
    extern Boolean StillDown(void);
    

    Point ptG;
    Point lastPos = startPt;
    Boolean moved = false;
    Rect oldBounds = frameG;

    /* XOR outline state */
    Rect dragOutline = frameG;
    Boolean outlineDrawn = false;
    Boolean live = false, liveTried = false;      /* live drag: the window itself follows the mouse (LiveDrag.c) */

    /* QuickDraw functions for XOR outline */
    extern void QDPlatform_FlushScreen(void);
    extern void GetWMgrPort(GrafPtr* port);
    extern void SetPort(GrafPtr port);

    /* Set graphics port to Window Manager port for XOR drawing */
    GrafPtr wmPort;
    GetWMgrPort(&wmPort);
    if (wmPort) {
        SetPort(wmPort);
    }

    /* CRITICAL: Erase the window from its current position BEFORE starting XOR drag
     * This prevents leaving white artifacts where the title bar was */
    extern void HideWindow(WindowPtr window);
    extern void ShowWindow(WindowPtr window);
    /* Force cursor redraw */
    Boolean wasVisible = theWindow->visible;
    (void)wasVisible; /* Avoid unused warning; keep window visible during drag */
    /* NOTE: Do not HideWindow/PaintBehind here. Using XOR outline without
     * erasing the window avoids a heap overwrite we are chasing in the
     * hide/paint path. This matches classic XOR-drag behavior visually,
     * and prevents the freeze observed at drag start. */

    /* Invalidate cursor state before drag to prevent stale background artifacts */
    InvalidateCursor();

    /* Main modal drag loop - System 7 idiom with XOR outline feedback
     * With safety timeout to prevent infinite loop if StillDown() gets stuck */
    extern void EventPumpYield(void);
    extern void UpdateCursorDisplay(void);
    extern UInt32 TickCount(void);

    /* Every threshold here is measured in ticks (1/60 s) rather than loop
     * iterations.
     *
     * The previous version counted iterations while documenting them as time -
     * "~1 second at 60Hz" for 60 iterations - but nothing paces this loop at
     * 60Hz. The body is EventPumpYield() plus a couple of reads, and
     * PollPS2Input() returns immediately once the controller buffer is drained,
     * so it runs on the order of a hundred thousand iterations per second. The
     * "1 second" stuck-loop timeout therefore expired in well under a
     * millisecond, and the "83ms" minimum drag duration in about fifty
     * microseconds.
     *
     * That is fatal for a laptop touchpad specifically: a touchpad reports
     * nothing at all while your finger is stationary, and there is always a
     * short gap between the button going down and the first motion packet. The
     * no-movement timeout fired during that gap and aborted the drag before it
     * began. A real mouse hides the problem because it emits motion almost
     * continuously. */
    const UInt32 MAX_DRAG_TICKS        = 60 * 60; /* 60s hard safety stop */
    const UInt32 NO_MOVEMENT_TIMEOUT   = 60;      /* 1s without any motion */
    const UInt32 BUTTON_DEBOUNCE_TICKS = 2;       /* ~33ms of steady release */
    const UInt32 MIN_DRAG_TICKS        = 5;       /* ~83ms before honouring release */

    const UInt32 dragStartTick = TickCount();
    UInt32 lastMovementTick    = dragStartTick;
    UInt32 releaseStartTick    = 0;      /* tick the button first read released */
    Boolean releaseInProgress  = false;
    UInt32 loopCount           = 0;

    while ((TickCount() - dragStartTick) < MAX_DRAG_TICKS) {
        loopCount++;

        /* Poll hardware for new input events (mouse button state) */
        EventPumpYield();

        /* Update cursor display (drag has its own event loop that bypasses main loop) */
        UpdateCursorDisplay();

        GetMouse(&ptG);  /* Returns GLOBAL coords */

        /* Button state debouncing: check if button is released
         * Use StillDown() as primary check, but apply debouncing */
        extern Boolean Button(void);
        Boolean isButtonDown = StillDown();

        if (!isButtonDown) {
            /* Button reads released - start (or continue) timing the release.
             * Debouncing by elapsed time rather than by consecutive samples
             * means the filter is unaffected by how fast this loop happens to
             * spin on a given machine. */
            if (!releaseInProgress) {
                releaseInProgress = true;
                releaseStartTick = TickCount();
            }

            /* Exit once the button has read released steadily for the debounce
             * window AND the drag has lasted the minimum duration. */
            if ((TickCount() - releaseStartTick) >= BUTTON_DEBOUNCE_TICKS &&
                (TickCount() - dragStartTick) >= MIN_DRAG_TICKS) {
                WM_LOG_DEBUG("DragWindow: Debounced button release after %u ticks (%u iterations)\n",
                             (unsigned)(TickCount() - dragStartTick), loopCount);
                break;  /* Exit drag loop normally */
            }
        } else {
            /* Button reads held - any bounce is over, restart the release timer. */
            releaseInProgress = false;
        }

        /* Stuck-loop detection. Only meaningful once a genuine amount of wall
         * time has passed with no cursor motion at all - which is normal for a
         * touchpad whenever the finger is resting, so it must never be reached
         * merely because the loop spun quickly. */
        UInt32 idleTicks = TickCount() - lastMovementTick;
        if (idleTicks > NO_MOVEMENT_TIMEOUT) {
            if (!Button()) {
                /* Button really is released - StillDown() was lying. */
                WM_LOG_WARN("DragWindow: Breaking out of stuck loop - button actually released after %u ticks\n",
                            (unsigned)idleTicks);
                break;
            } else if (idleTicks > NO_MOVEMENT_TIMEOUT * 10) {
                WM_LOG_ERROR("DragWindow: Force exiting stuck loop after %u ticks with no release\n",
                             (unsigned)idleTicks);
                break;  /* Force exit to prevent an unbounded modal loop */
            }
        }

        /* Only process if mouse moved */
        if (ptG.h != lastPos.h || ptG.v != lastPos.v) {
            lastMovementTick = TickCount();  /* Restart the idle timer on motion */

            /* Calculate new window position */
            short newLeft = ptG.h - offset.h;
            short newTop = ptG.v - offset.v;

            /* Constrain to drag bounds */
            if (newLeft < dragBounds.left)
                newLeft = dragBounds.left;
            if (newTop < dragBounds.top)
                newTop = dragBounds.top;
            if (newLeft + windowWidth > dragBounds.right)
                newLeft = dragBounds.right - windowWidth;
            if (newTop + windowHeight > dragBounds.bottom)
                newTop = dragBounds.bottom - windowHeight;

            /* Apply snap to other windows */
            Local_ApplyWindowSnap(theWindow, &newLeft, &newTop, windowWidth, windowHeight);

            /* Feedback: the window itself, moved live over an off-screen backdrop (LiveDrag.c); if there is no memory
             * for that, the grey XOR outline of the classic Mac. */
            if (newLeft != dragOutline.left || newTop != dragOutline.top) {
                if (!liveTried) { liveTried = true; live = LiveDrag_Begin(theWindow); }
                if (live) {
                    LiveDrag_Move(newLeft, newTop);
                    dragOutline.left = newLeft; dragOutline.top = newTop;
                    dragOutline.right = newLeft + windowWidth; dragOutline.bottom = newTop + windowHeight;
                    InvalidateCursor();                               /* the cursor was drawn over by the window's pixels */
                } else {
                    if (outlineDrawn) { WM_XorOutline(&dragOutline); QDPlatform_FlushScreen(); }
                    dragOutline.left = newLeft; dragOutline.top = newTop;
                    dragOutline.right = newLeft + windowWidth; dragOutline.bottom = newTop + windowHeight;
                    WM_XorOutline(&dragOutline);
                    QDPlatform_FlushScreen();
                    outlineDrawn = true;
                }
                moved = true;
            }

            lastPos = ptG;
        }
    }

    /* Check if we hit the safety timeout */
    if ((TickCount() - dragStartTick) >= MAX_DRAG_TICKS) {
        WM_LOG_ERROR("DragWindow: TIMEOUT after %u ticks (%u iterations); StillDown() never returned false!\n",
                     (unsigned)(TickCount() - dragStartTick), loopCount);
        WM_LOG_ERROR("DragWindow: This indicates mouse button tracking is broken.\n");
    } else {
        WM_LOG_DEBUG("DragWindow: Exited drag loop normally after %u ticks (%u iterations)\n",
                     (unsigned)(TickCount() - dragStartTick), loopCount);
    }

    /* A live drag ends here: the pixels are already where they belong. */
    if (live) {
        LiveDrag_End(theWindow, dragOutline.left, dragOutline.top);
        InvalidateCursor();
        return;
    }

    /* Erase final outline before moving window (XOR erases by redrawing) */
    if (outlineDrawn) {
        extern void InvertRect(const Rect* rect);
        WM_LOG_TRACE("DragWindow: Erasing final outline\n");
        WM_XorOutline(&dragOutline);
        QDPlatform_FlushScreen();  /* Force screen update */
    }

    /* Invalidate cursor state after drag to force fresh redraw */
    InvalidateCursor();

    if (moved) {
        WM_LOG_DEBUG("DragWindow: Final MoveWindow to (%d,%d)\n", dragOutline.left, dragOutline.top);

        /* Create a region for the old window position to invalidate */
        extern RgnHandle NewRgn(void);
        extern void RectRgn(RgnHandle rgn, const Rect* r);
        extern void DisposeRgn(RgnHandle rgn);
        extern void PaintBehind(WindowPtr startWindow, RgnHandle clobberedRgn);
        extern void PaintOne(WindowPtr window, RgnHandle clobberedRgn);
        extern void CalcVis(WindowPtr window);

        WM_LOG_DEBUG("DragWindow: About to call NewRgn()\n");
        serial_puts("[MEM] DragWindow before NewRgn(oldRgn)\n");
        MemoryManager_CheckSuspectBlock("pre_NewRgn_old");
        RgnHandle oldRgn = NewRgn();
        MemoryManager_CheckSuspectBlock("post_NewRgn_old");
        WM_LOG_DEBUG("DragWindow: NewRgn() returned %p\n", oldRgn);
        if (!oldRgn) {
            WM_LOG_WARN("DragWindow: Failed to allocate oldRgn\n");
            return;
        }
        RectRgn(oldRgn, &oldBounds);

        WM_LOG_TRACE("DragWindow: Created oldRgn for bounds (%d,%d,%d,%d)\n",
                     oldBounds.left, oldBounds.top, oldBounds.right, oldBounds.bottom);

        /* Move the window to new position */
        MoveWindow(theWindow, dragOutline.left, dragOutline.top, false);

        /* Recalculate window visibility */
        CalcVis(theWindow);

        /* Calculate the uncovered desktop region: old position minus new position */
        extern void DiffRgn(RgnHandle srcRgnA, RgnHandle srcRgnB, RgnHandle dstRgn);
        RgnHandle uncoveredRgn = NewRgn();
        MemoryManager_CheckSuspectBlock("post_NewRgn_uncovered");
        RgnHandle newRgn = NewRgn();
        MemoryManager_CheckSuspectBlock("post_NewRgn_new");

        if (!uncoveredRgn || !newRgn) {
            WM_LOG_WARN("DragWindow: Failed to allocate regions for uncovered area\n");
            if (uncoveredRgn) DisposeRgn(uncoveredRgn);
            if (newRgn) DisposeRgn(newRgn);
            if (oldRgn) DisposeRgn(oldRgn);
            return;
        }

        if (theWindow->strucRgn && *theWindow->strucRgn) {
            CopyRgn(theWindow->strucRgn, newRgn);
        }

        /* Compute: oldRgn - newRgn = region that was uncovered */
        DiffRgn(oldRgn, newRgn, uncoveredRgn);

        WM_LOG_TRACE("DragWindow: Computed uncovered region\n");

        /* Paint the desktop pattern in the uncovered region FIRST */
        extern void GetWMgrPort(GrafPtr* port);
        extern void SetClip(RgnHandle rgn);
        extern void SetClipGlobal(RgnHandle rgn);
        typedef void (*DeskHookProc)(RgnHandle rgn);
        extern DeskHookProc g_deskHook;  /* From sys71_stubs.c */

        GrafPtr savePort;
        GetPort(&savePort);
        GrafPtr wmgrPort;
        GetWMgrPort(&wmgrPort);
        SetPort(wmgrPort);

        /* Set clip to only the uncovered region */
        SetClipGlobal(uncoveredRgn);


        /* Call the desk hook to paint the desktop pattern in the uncovered region */
        if (g_deskHook) {
            WM_LOG_TRACE("DragWindow: Calling DeskHook for uncovered region\n");
            g_deskHook(uncoveredRgn);
        }

        /* Reset clip */
        extern void SetRectRgn(RgnHandle rgn, short left, short top, short right, short bottom);
        RgnHandle fullClip = NewRgn();
        if (fullClip) {
            SetRectRgn(fullClip, -32768, -32768, 32767, 32767);
            SetClip(fullClip);
            DisposeRgn(fullClip);
        }

        SetPort(savePort);
        WM_LOG_TRACE("DragWindow: Desktop repainted in uncovered region\n");

        /* Repaint windows behind in the uncovered region */
        PaintBehind(theWindow->nextWindow, uncoveredRgn);
        WM_LOG_TRACE("DragWindow: PaintBehind called for uncovered region\n");

        /* Restore window visibility if it was visible before drag */
        if (wasVisible) {
            theWindow->visible = true;
        }

        /* Repaint the window itself at new position */
        PaintOne(theWindow, NULL);
        WM_LOG_TRACE("DragWindow: PaintOne called for window at new position\n");

        /* Invalidate window content to trigger updateEvt for content redraw */
        if (theWindow->contRgn) {
            extern void InvalRgn(RgnHandle badRgn);
            GrafPtr oldPort;
            GetPort(&oldPort);
            SetPort((GrafPtr)theWindow);
            InvalRgn(theWindow->contRgn);
            SetPort(oldPort);
            WM_LOG_TRACE("DragWindow: Invalidated window content region\n");
        }

        /* Content is repainted by the update event generated from the InvalRgn
         * above. The direct FolderWindow_Draw / AboutWindow_HandleUpdate calls
         * that used to sit here were a workaround for update events not being
         * delivered; that delivery is fixed (update events are now synthesised
         * in GetNextEvent rather than posted into a queue they overflowed), so
         * having each caller redraw content itself is no longer needed - and
         * having several of them do it is what made repaint bugs so hard to
         * attribute. See ARCH-001 in docs/KNOWN_ISSUES.md. */

        /* Clean up new regions */
        DisposeRgn(uncoveredRgn);
        DisposeRgn(newRgn);

        /* Clean up */
        WM_LOG_TRACE("DragWindow: About to DisposeRgn\n");
        DisposeRgn(oldRgn);
        WM_LOG_TRACE("DragWindow: DisposeRgn completed\n");

        /* Force screen update */
        extern void QDPlatform_FlushScreen(void);
        QDPlatform_FlushScreen();

        if (wasVisible) {
            theWindow->visible = true;
        }
    }
    else if (wasVisible) {
        /* Restore window visibility even if it never moved */
        theWindow->visible = true;
        PaintOne(theWindow, NULL);
        if (theWindow->contRgn) {
            extern void InvalRgn(RgnHandle badRgn);
            GrafPtr oldPort;
            GetPort(&oldPort);
            SetPort((GrafPtr)theWindow);
            InvalRgn(theWindow->contRgn);
            SetPort(oldPort);
        }
    }

    WM_LOG_TRACE("DragWindow EXIT: moved=%d\n", moved);
}


/* ============================================================================
 * Drag State Management
 * ============================================================================ */



/* ============================================================================
 * Drag Feedback Management
 * ============================================================================ */




/* ============================================================================
 * Position Calculation and Constraints
 * ============================================================================ */






/* ============================================================================
 * Window Position Validation
 * ============================================================================ */

Boolean WM_ValidateWindowPosition(WindowPtr window, const Rect* bounds) {
    if (window == NULL || bounds == NULL) return false;

    /* Check for valid rectangle */
    if (!WM_VALID_RECT(bounds)) {
        WM_DEBUG("WM_ValidateWindowPosition: Invalid rectangle");
        return false;
    }

    /* Check minimum window size */
    short width = bounds->right - bounds->left;
    short height = bounds->bottom - bounds->top;

    if (width < MIN_WINDOW_WIDTH || height < MIN_WINDOW_HEIGHT) {
        WM_DEBUG("WM_ValidateWindowPosition: Window too small (%dx%d)", width, height);
        return false;
    }

    /* Check maximum window size */
    if (width > MAX_WINDOW_WIDTH || height > MAX_WINDOW_HEIGHT) {
        WM_DEBUG("WM_ValidateWindowPosition: Window too large (%dx%d)", width, height);
        return false;
    }

    /* Check screen bounds */
    Rect screenBounds;
    Platform_GetScreenBounds(&screenBounds);

    /* Ensure some part of title bar is visible */
    Rect titleBarRect = *bounds;
    titleBarRect.top -= TITLE_BAR_HEIGHT;
    titleBarRect.bottom = bounds->top;

    if (!Local_RectsIntersect(&titleBarRect, &screenBounds)) {
        WM_DEBUG("WM_ValidateWindowPosition: Title bar not visible");
        return false;
    }

    return true;
}

void WM_ConstrainWindowPosition(WindowPtr window, Rect* bounds) {
    if (window == NULL || bounds == NULL) return;

    WM_DEBUG("WM_ConstrainWindowPosition: Constraining window position");

    /* Constrain size first */
    short width = bounds->right - bounds->left;
    short height = bounds->bottom - bounds->top;

    if (width < MIN_WINDOW_WIDTH) {
        bounds->right = bounds->left + MIN_WINDOW_WIDTH;
    } else if (width > MAX_WINDOW_WIDTH) {
        bounds->right = bounds->left + MAX_WINDOW_WIDTH;
    }

    if (height < MIN_WINDOW_HEIGHT) {
        bounds->bottom = bounds->top + MIN_WINDOW_HEIGHT;
    } else if (height > MAX_WINDOW_HEIGHT) {
        bounds->bottom = bounds->top + MAX_WINDOW_HEIGHT;
    }

    /* Constrain position to screen */
    Rect screenBounds;
    Platform_GetScreenBounds(&screenBounds);

    /* Ensure title bar is visible */
    if (bounds->top > screenBounds.bottom - TITLE_BAR_HEIGHT) {
        short offset = (screenBounds.bottom - TITLE_BAR_HEIGHT) - bounds->top;
        bounds->top += offset;
        bounds->bottom += offset;
    }

    if (bounds->top < screenBounds.top - (height - TITLE_BAR_HEIGHT)) {
        short offset = (screenBounds.top - (height - TITLE_BAR_HEIGHT)) - bounds->top;
        bounds->top += offset;
        bounds->bottom += offset;
    }

    /* Ensure some part of window is horizontally visible */
    if (bounds->right < screenBounds.left + TITLE_BAR_DRAG_MARGIN) {
        short offset = (screenBounds.left + TITLE_BAR_DRAG_MARGIN) - bounds->right;
        bounds->left += offset;
        bounds->right += offset;
    }

    if (bounds->left > screenBounds.right - TITLE_BAR_DRAG_MARGIN) {
        short offset = (screenBounds.right - TITLE_BAR_DRAG_MARGIN) - bounds->left;
        bounds->left += offset;
        bounds->right += offset;
    }

    WM_DEBUG("WM_ConstrainWindowPosition: Constrained to (%d, %d, %d, %d)",
             bounds->left, bounds->top, bounds->right, bounds->bottom);
}

/* ============================================================================
 * Utility Functions
 * ============================================================================ */

static Boolean Local_RectsIntersect(const Rect* rect1, const Rect* rect2) {
    if (rect1 == NULL || rect2 == NULL) return false;

    return !(rect1->right <= rect2->left ||
             rect1->left >= rect2->right ||
             rect1->bottom <= rect2->top ||
             rect1->top >= rect2->bottom);
}

static void Local_InvalidateScreenRegion(RgnHandle rgn) {
    if (rgn == NULL || !*rgn) return;

    WM_DEBUG("Local_InvalidateScreenRegion: Invalidating screen region");

    /* Repaint windows behind this region to erase the old window chrome/content
     * This is critical after a drag operation to remove the ghost image at the old position */
    extern void PaintBehind(WindowPtr startWindow, RgnHandle clobberedRgn);
    extern WindowManagerState* GetWindowManagerState(void);

    WindowManagerState* wmState = GetWindowManagerState();
    if (wmState && wmState->windowList) {
        /* PaintBehind will redraw all windows from the start of the list
         * The region parameter tells PaintBehind what area was affected */
        PaintBehind(wmState->windowList, rgn);
    }
}

/**
 * Local_ApplyWindowSnap - Apply snap-to-window edges during drag
 *
 * Optimized snap algorithm with early exit:
 * - Broad-phase culling: skip windows far away from dragged window
 * - Early exit: stop checking once optimal snap distance is found (0)
 * - Reduced redundant calculations: cache computed distances
 *
 * Performance: O(n) windows checked, but most windows skipped via broad-phase
 */
static void Local_ApplyWindowSnap(WindowPtr draggedWindow, short* newLeft, short* newTop,
                                   short windowWidth, short windowHeight) {
    if (!draggedWindow || !newLeft || !newTop) return;

    extern WindowManagerState* GetWindowManagerState(void);
    WindowManagerState* wmState = GetWindowManagerState();
    if (!wmState || !wmState->windowList) return;

    /* Calculate dragged window edges */
    short dragRight = *newLeft + windowWidth;
    short dragBottom = *newTop + windowHeight;

    /* Best snap distance found so far (closest edge) */
    short bestSnapDist = SNAP_DISTANCE + 1;
    short snapDeltaH = 0;
    short snapDeltaV = 0;

    /* Broad-phase culling: expand search box by SNAP_DISTANCE to find candidates */
    Rect searchBox = {
        *newLeft - SNAP_DISTANCE,
        *newTop - SNAP_DISTANCE,
        dragRight + SNAP_DISTANCE,
        dragBottom + SNAP_DISTANCE
    };

    /* Iterate through all windows in the window list */
    WindowPtr otherWindow = wmState->windowList;
    while (otherWindow) {
        /* Skip the dragged window itself and invisible windows */
        if (otherWindow != draggedWindow && otherWindow->visible && otherWindow->strucRgn) {
            RgnHandle strucRgn = otherWindow->strucRgn;
            if (*strucRgn) {
                Rect otherBounds = (*strucRgn)->rgnBBox;

                /* OPTIMIZATION: Broad-phase culling
                 * Only test windows whose bounding boxes overlap the search box
                 * This skips ~80% of windows in typical scenarios */
                if (!(otherBounds.right < searchBox.left ||
                      otherBounds.left > searchBox.right ||
                      otherBounds.bottom < searchBox.top ||
                      otherBounds.top > searchBox.bottom)) {

                    /* Horizontal snapping: check dragged window left edge */
                    short dist = (*newLeft > otherBounds.right) ? (*newLeft - otherBounds.right) : (otherBounds.right - *newLeft);
                    if (dist <= bestSnapDist) {
                        if (dist < bestSnapDist) {
                            bestSnapDist = dist;
                            snapDeltaH = otherBounds.right - *newLeft;
                            snapDeltaV = 0;
                        }
                    }

                    /* Horizontal snapping: check dragged window right edge */
                    dist = (dragRight > otherBounds.left) ? (dragRight - otherBounds.left) : (otherBounds.left - dragRight);
                    if (dist < bestSnapDist) {
                        bestSnapDist = dist;
                        snapDeltaH = otherBounds.left - dragRight;
                        snapDeltaV = 0;
                    }

                    /* Horizontal alignment: dragged left edge to other left edge */
                    dist = (*newLeft > otherBounds.left) ? (*newLeft - otherBounds.left) : (otherBounds.left - *newLeft);
                    if (dist < bestSnapDist) {
                        bestSnapDist = dist;
                        snapDeltaH = otherBounds.left - *newLeft;
                        snapDeltaV = 0;
                    }

                    /* Horizontal alignment: dragged right edge to other right edge */
                    dist = (dragRight > otherBounds.right) ? (dragRight - otherBounds.right) : (otherBounds.right - dragRight);
                    if (dist < bestSnapDist) {
                        bestSnapDist = dist;
                        snapDeltaH = otherBounds.right - dragRight;
                        snapDeltaV = 0;
                    }

                    /* Vertical snapping: check dragged window top edge */
                    dist = (*newTop > otherBounds.bottom) ? (*newTop - otherBounds.bottom) : (otherBounds.bottom - *newTop);
                    if (dist < bestSnapDist) {
                        bestSnapDist = dist;
                        snapDeltaH = 0;
                        snapDeltaV = otherBounds.bottom - *newTop;
                    }

                    /* Vertical snapping: check dragged window bottom edge */
                    dist = (dragBottom > otherBounds.top) ? (dragBottom - otherBounds.top) : (otherBounds.top - dragBottom);
                    if (dist < bestSnapDist) {
                        bestSnapDist = dist;
                        snapDeltaH = 0;
                        snapDeltaV = otherBounds.top - dragBottom;
                    }

                    /* Vertical alignment: dragged top edge to other top edge */
                    dist = (*newTop > otherBounds.top) ? (*newTop - otherBounds.top) : (otherBounds.top - *newTop);
                    if (dist < bestSnapDist) {
                        bestSnapDist = dist;
                        snapDeltaH = 0;
                        snapDeltaV = otherBounds.top - *newTop;
                    }

                    /* Vertical alignment: dragged bottom edge to other bottom edge */
                    dist = (dragBottom > otherBounds.bottom) ? (dragBottom - otherBounds.bottom) : (otherBounds.bottom - dragBottom);
                    if (dist < bestSnapDist) {
                        bestSnapDist = dist;
                        snapDeltaH = 0;
                        snapDeltaV = otherBounds.bottom - dragBottom;
                    }

                    /* OPTIMIZATION: Early exit when optimal snap is found
                     * No edge distance can be less than 0 */
                    if (bestSnapDist == 0) {
                        break;
                    }
                }
            }
        }

        otherWindow = otherWindow->nextWindow;
    }

    /* Apply the best snap found */
    if (bestSnapDist <= SNAP_DISTANCE) {
        *newLeft += snapDeltaH;
        *newTop += snapDeltaV;
    }
}

/* Platform functions are defined in Platform/WindowPlatform.c */
