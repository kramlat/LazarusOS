/*
 * WindowEvents.c - Window Event Handling and Hit Testing
 *
 * This file implements window event handling, hit testing, and user interaction
 * functions. These functions determine how the user interacts with windows through
 * mouse clicks, drags, and other events.
 *
 * Key functions implemented:
 * - Window hit testing (FindWindow)
 * - Mouse tracking in window parts (TrackBox, TrackGoAway)
 * - Update event handling (CheckUpdate, BeginUpdate, EndUpdate)
 * - Window region validation and invalidation
 * - Event coordination and targeting
 *
 * Copyright (c) 2025 - System 7.1 Portable Project
 * Derived from System 7 ROM analysis (Ghidra) Window Manager
 */

#include "SystemTypes.h"
#include "rom/rom_main.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDraw/ColorQuickDraw.h"
#include "QuickDrawConstants.h"
#include "WindowManager/WindowManager.h"
#include "WindowManager/WindowManagerInternal.h"
#include "WindowManager/WMLogging.h"
#include "EventManager/EventManager.h"
#include "MemoryMgr/MemoryManager.h"
#include "WindowManager/WindowEvents.h"
#include "QuickDraw/QuickDrawCore.h"
#include "main.h"
#include "EventManager/ModernInput.h"
#include "TimeManager/TimeBase.h"
#include "stdio.h"
#include "QuickDraw/Regions.h"
#include "QuickDraw/QDVulkan.h"
#include "EventManager/MouseEvents.h"
#include "ProcessMgr/ProcessMgr.h"
#include "SystemInternal.h"
#include "src/Finder/Icon/icon_port.h"

/* Forward declarations for internal helpers */
static Boolean WM_IsMouseDown(void);
static GrafPtr WM_GetCurrentPort(void);
/* static GrafPtr WM_GetUpdatePort(WindowPtr window); */
static Boolean WM_EmptyRgn(RgnHandle rgn);

/* ============================================================================
 * Public Functions
 * ============================================================================ */

short FindWindow(Point thePoint, WindowPtr* theWindow) {
    if (theWindow == NULL) return inDesk;

    *theWindow = NULL;

    WM_DEBUG("FindWindow: Testing point (%d, %d)", thePoint.h, thePoint.v);

    WindowManagerState* wmState = GetWindowManagerState();

    /* Check menu bar first */
    if (wmState->wMgrPort && thePoint.v < 20) {  /* Menu bar height = 20 pixels */
        WM_DEBUG("FindWindow: Hit in menu bar");
        return inMenuBar;
    }

    /* Check windows from front to back */
    WindowPtr current = wmState->windowList;
    while (current) {
        if (current->visible && current->strucRgn) {
            /* Check if point is in window's structure region */
            if (Platform_PtInRgn(thePoint, current->strucRgn)) {
                *theWindow = current;

                /* Determine which part of the window was hit */
                short hitResult = Platform_WindowHitTest(current, thePoint);
                if (hitResult != wNoHit) {
                    /* Convert platform hit test to FindWindow result */
                    switch (hitResult) {
                        case wInGoAway:
                            WM_DEBUG("FindWindow: Hit close box");
                            return inGoAway;
                        case wInShade:
                            WM_DEBUG("FindWindow: Hit shade box");
                            return inShade;
                        case wInZoomIn:
                            WM_DEBUG("FindWindow: Hit zoom box (zoom in)");
                            return inZoomIn;
                        case wInZoomOut:
                            WM_DEBUG("FindWindow: Hit zoom box (zoom out)");
                            return inZoomOut;
                        case wInGrow:
                            WM_DEBUG("FindWindow: Hit grow box");
                            return inGrow;
                        case wInDrag:
                            WM_DEBUG("FindWindow: Hit title bar/drag area");
                            return inDrag;
                        case wInContent:
                            WM_DEBUG("FindWindow: Hit content area");
                            return inContent;
                        default:
                            WM_DEBUG("FindWindow: Hit window frame");
                            return inDrag; /* Default to drag for unknown parts */
                    }
                }

                /* Point is in structure but not in any specific part */
                WM_DEBUG("FindWindow: Hit window frame (general)");
                return inDrag;
            }
        }
        current = current->nextWindow;
    }

    /* Check if it's a system window */
    /* TODO: Implement system window checking when needed */

    /* Not in any window - hit desktop */
    WM_DEBUG("FindWindow: Hit desktop");
    return inDesk;
}

/* ============================================================================
 * Mouse Tracking in Window Parts
 * ============================================================================ */

Boolean TrackBox(WindowPtr theWindow, Point thePt, short partCode) {
    if (theWindow == NULL) return false;

    WM_DEBUG("TrackBox: Tracking mouse in window part %d", partCode);

    /* Get the rectangle for the specified part */
    Rect partRect;
    Boolean validPart = false;

    switch (partCode) {
        case inGoAway:
            if (theWindow->goAwayFlag) {
                Platform_GetWindowCloseBoxRect(theWindow, &partRect);
                validPart = true;
            }
            break;
        case inShade:
            Platform_GetWindowShadeBoxRect(theWindow, &partRect);
            validPart = true;
            break;
        case inZoomIn:
        case inZoomOut:
            /* Check if window has zoom box */

            if (WM_WindowHasZoomBox(theWindow)) {
                Platform_GetWindowZoomBoxRect(theWindow, &partRect);
                validPart = true;
            }
            break;
        case inGrow:
            /* Check if window has grow box (resize capability) */

            if (WM_WindowHasGrowBox(theWindow)) {
                Platform_GetWindowGrowBoxRect(theWindow, &partRect);
                validPart = true;
            }
            break;
        default:
            WM_DEBUG("TrackBox: Invalid part code %d", partCode);
            return false;
    }

    if (!validPart) {
        WM_DEBUG("TrackBox: Part not available for this window");
        return false;
    }

    /* Check if initial point is in the part */
    if (!WM_PtInRect(thePt, &partRect)) {
        WM_DEBUG("TrackBox: Initial point not in part");
        return false;
    }

    /* Hide cursor before tracking to prevent cursor save-under from capturing
     * ghost pixels from InvertRect highlighting. We'll show it again after
     * tracking completes and the window/title bar has been redrawn. */




    HideCursor();

    /* Force immediate cursor erase - HideCursor only sets a flag, we need
     * to actually remove the cursor pixels before InvertRect draws */
    UpdateCursorDisplay();

    /* Track mouse while button is down.
     *
     * lastInPart starts false, not true: the press is inside the part by
     * definition, so the first pass through the loop must find a change and
     * draw the highlight. Starting it true meant the press feedback System 7
     * gives you - the close box filling in while you hold it - was never
     * drawn at all unless you first dragged out of the box and back in. */
    Boolean buttonDown = true;
    Boolean inPart = true;
    Boolean lastInPart = false;
    Point currentPt = thePt;

    /* Bound the track by elapsed time, not by iteration count. Nothing paces
     * this loop at a known rate, so a count of iterations says nothing about
     * how long the user is given to make up their mind - the same mistake the
     * drag loop in WindowDragging.c was carrying. This is a safety stop for a
     * button release we never observe, not a limit anyone should reach. */

    const UInt32 kMaxTrackTicks = 60 * 30;   /* 30 seconds */
    const UInt32 trackStartTick = TickCount();

    /* Process input ONCE before checking button state to ensure gCurrentButtons
     * is up-to-date with the latest PS/2 events */

    ProcessModernInput();

    while (buttonDown && (TickCount() - trackStartTick) < kMaxTrackTicks) {
        /* Get current mouse position and button state */
        buttonDown = WM_IsMouseDown();

        if (buttonDown) {
            Platform_GetMousePosition(&currentPt);
        }

        /* Check if mouse is still in the part */
        inPart = WM_PtInRect(currentPt, &partRect);

        /* Update visual feedback if state changed */
        if (inPart != lastInPart) {
            /* Highlight or unhighlight the part */
            Platform_HighlightWindowPart(theWindow, partCode, inPart);
            lastInPart = inPart;
        }

        /* Brief delay to avoid consuming too much CPU */
        Platform_WaitTicks(1);
    }

    if (buttonDown) {
        WM_DEBUG("TrackBox: tracking timed out with the button still down");
    }

    /* Undo the highlight the same way it was applied: InvertRect is its own
     * inverse, so one more call restores whatever was underneath. This replaces
     * a full window-and-desktop repaint followed by a hand-drawn substitute
     * close box, which did not match the chrome the frame painter draws and
     * left a visibly wrong box behind every cancelled close. */
    if (lastInPart) {
        Platform_HighlightWindowPart(theWindow, partCode, false);
    }

    /* The pointer has usually moved while hidden, so the background saved at
     * the press point is stale and must not be written back over the new
     * location. */

    InvalidateCursor();
    ShowCursor();
    UpdateCursorDisplay();

    /* Return true if mouse was released inside the part */
    /* Only a release inside the part counts. Timing out with the button still
     * held must not be read as a click, or the safety stop becomes a way to
     * close a window by leaning on the mouse. */
    Boolean result = inPart && !buttonDown;
    WM_DEBUG("TrackBox: Tracking complete, result = %s", result ? "true" : "false");
    return result;
}

Boolean TrackGoAway(WindowPtr theWindow, Point thePt) {
    if (theWindow == NULL || !theWindow->goAwayFlag) return false;

    WM_DEBUG("TrackGoAway: Tracking close box");
    return TrackBox(theWindow, thePt, inGoAway);
}

/* ============================================================================
 * Update Region Management
 * ============================================================================ */

/*
 * InvalWindowRect - invalidate a rectangle in a named window
 *
 * InvalRect takes no window: it invalidates whichever port happens to be
 * current. That is fine inside a window's own drawing, and wrong everywhere
 * else - a menu command, a resize, anything running from the Window Manager's
 * port. The rectangle lands in some other window's update region and the one
 * that changed is never repainted, so the feature looks like it does nothing.
 * SimpleText's Style and Size menus failed exactly that way, and dialog edit
 * fields and the desktop drag have each produced their own version of it.
 *
 * Mac OS added InvalWindowRect for this reason. Callers that know which
 * window they mean should say so.
 */
void InvalWindowRect(WindowPtr window, const Rect* badRect)
{
    GrafPtr savePort;

    if (!window || !badRect) return;

    GetPort(&savePort);
    SetPort((GrafPtr)window);
    InvalRect(badRect);
    SetPort(savePort);
}

void InvalRect(const Rect* badRect) {
    if (badRect == NULL) return;

    WM_DEBUG("InvalRect: Invalidating rect (%d, %d, %d, %d)",
             badRect->left, badRect->top, badRect->right, badRect->bottom);

    /* Get current graphics port */
    GrafPtr currentPort = WM_GetCurrentPort();
    if (currentPort == NULL) return;

    /* Assume current port is a window */
    WindowPtr window = (WindowPtr)currentPort;

    /* Add rectangle to window's update region */
    if (!window->updateRgn) {
        /* Create update region if it doesn't exist */
        window->updateRgn = Platform_NewRgn();
        if (!window->updateRgn) return; /* Out of memory */
    }

    RgnHandle tempRgn = Platform_NewRgn();
    if (tempRgn) {
        Platform_SetRectRgn(tempRgn, badRect);
        Platform_UnionRgn(window->updateRgn, tempRgn, window->updateRgn);
        Platform_DisposeRgn(tempRgn);

        /* Schedule platform update */
        Platform_InvalidateWindowRect(window, badRect);
    }

    WM_DEBUG("InvalRect: Rectangle invalidated");
}

/* Temporarily disable ALL WM logging to prevent heap corruption from variadic serial_logf */

void InvalRgn(RgnHandle badRgn) {

    if (badRgn == NULL) {
        WM_LOG_WARN("WindowManager: InvalRgn called with NULL region\n");
        return;
    }

    /* Get current graphics port */
    GrafPtr currentPort = WM_GetCurrentPort();
    if (currentPort == NULL) {
        WM_LOG_WARN("WindowManager: InvalRgn - no current port\n");
        return;
    }

    /* Assume current port is a window */
    WindowPtr window = (WindowPtr)currentPort;

    /* Add region to window's update region */
    if (!window->updateRgn) {
        window->updateRgn = Platform_NewRgn();
        if (!window->updateRgn) {
            WM_LOG_WARN("WindowManager: InvalRgn - failed to create updateRgn (out of memory)!\n");
            return;
        }
    }

    Platform_UnionRgn(window->updateRgn, badRgn, window->updateRgn);

    /* Schedule platform update - convert region to rectangle for platform invalidation */
    Rect regionBounds;
    Platform_GetRegionBounds(badRgn, &regionBounds);
    Platform_InvalidateWindowRect(window, &regionBounds);

    /* Post update event to Event Manager so application can redraw */
    /* PostEvent declared in EventManager.h */
    PostEvent(6 /* updateEvt */, (unsigned long)(uintptr_t)window);
    WM_LOG_DEBUG("WindowManager: InvalRgn - Posted updateEvt for window=%p\n", (void*)window);
}

void ValidRect(const Rect* goodRect) {
    if (goodRect == NULL) return;

    WM_DEBUG("ValidRect: Validating rect (%d, %d, %d, %d)",
             goodRect->left, goodRect->top, goodRect->right, goodRect->bottom);

    /* Get current graphics port */
    GrafPtr currentPort = WM_GetCurrentPort();
    if (currentPort == NULL) return;

    /* Assume current port is a window */
    WindowPtr window = (WindowPtr)currentPort;

    /* Remove rectangle from window's update region */
    if (window->updateRgn) {
        RgnHandle tempRgn = Platform_NewRgn();
        if (tempRgn) {
            Platform_SetRectRgn(tempRgn, goodRect);
            Platform_DiffRgn(window->updateRgn, tempRgn, window->updateRgn);
            Platform_DisposeRgn(tempRgn);
        }
    }

    WM_DEBUG("ValidRect: Rectangle validated");
}

void ValidRgn(RgnHandle goodRgn) {
    if (goodRgn == NULL) return;

    WM_DEBUG("ValidRgn: Validating region");

    /* Get current graphics port */
    GrafPtr currentPort = WM_GetCurrentPort();
    if (currentPort == NULL) return;

    /* Assume current port is a window */
    WindowPtr window = (WindowPtr)currentPort;

    /* Remove region from window's update region */
    if (window->updateRgn) {
        Platform_DiffRgn(window->updateRgn, goodRgn, window->updateRgn);
    }

    WM_DEBUG("ValidRgn: Region validated");
}

/* ============================================================================
 * Update Event Handling
 * ============================================================================ */

void BeginUpdate(WindowPtr theWindow) {
    if (theWindow == NULL) return;

    WM_DEBUG("BeginUpdate: Beginning window update");
    serial_puts("[MEM] BeginUpdate before processing window\n");
    MemoryManager_CheckSuspectBlock("pre_BeginUpdate");

    /* Save current port */
    GrafPtr savePort = Platform_GetCurrentPort();
    Platform_SetUpdatePort(savePort);

    /* NOTE: portBits.bounds should already be set correctly to GLOBAL coordinates
     * by InitializeWindowRecord during window creation. DO NOT overwrite it here!
     * portBits.bounds maps local coords to global screen position. */

    /* DEBUG: Log portBits.bounds for control panel windows */


    static int beginupd_log = 0;
    if (beginupd_log < 20) {
        char dbgbuf[256];
        snprintf(dbgbuf, sizeof(dbgbuf), "[BEGINUPD] refCon=0x%08x portBits.bounds=(%d,%d,%d,%d) portRect=(%d,%d,%d,%d)\n",
                (unsigned int)theWindow->refCon,
                theWindow->port.portBits.bounds.left, theWindow->port.portBits.bounds.top,
                theWindow->port.portBits.bounds.right, theWindow->port.portBits.bounds.bottom,
                theWindow->port.portRect.left, theWindow->port.portRect.top,
                theWindow->port.portRect.right, theWindow->port.portRect.bottom);
        serial_puts(dbgbuf);
        beginupd_log++;
    }

    /* A window with an offscreen buffer draws into it all the time (WM_AttachBacking); one without draws on the screen. */
    Platform_SetCurrentPort(&theWindow->port);

    /* Begin platform drawing session */
    Platform_BeginWindowDraw(theWindow);

    /* CRITICAL: Set clip region to intersection of CONTENT and update regions
     * (not visRgn, which includes chrome and allows content to overdraw it!) */
    if (theWindow->contRgn && theWindow->updateRgn) {
        RgnHandle updateClip = Platform_NewRgn();
        if (updateClip) {
            Platform_IntersectRgn(theWindow->contRgn, theWindow->updateRgn, updateClip);
            if (theWindow->offscreenGWorld) {
                /* Check if current port's clipRgn is valid before calling SetClip */

                if (g_currentPort && g_currentPort->clipRgn) {
                    /* SetClip copies the region, so we can safely dispose after */
                    SetClipGlobal(updateClip);
                }
            } else {
                /* Platform_SetClipRgn copies the region data */
                Platform_SetClipRgn(&theWindow->port, updateClip);
            }
            /* FIXED: Properly dispose the temporary region after use
             * SetClip/Platform_SetClipRgn copy the region data, so updateClip is safe to dispose.
             * Only dispose if the region is not NULL and not being referenced. */
            if (updateClip) {
                /* Ensure region is not the same as any critical regions before disposing */
                if (updateClip != theWindow->contRgn &&
                    updateClip != theWindow->updateRgn &&
                    updateClip != theWindow->visRgn &&
                    updateClip != theWindow->strucRgn) {
                    Platform_DisposeRgn(updateClip);
                }
            }
        }
    } else if (theWindow->contRgn) {
        /* If no updateRgn, just use contRgn to prevent overdrawing chrome */
        if (theWindow->offscreenGWorld) {

            if (g_currentPort && g_currentPort->clipRgn) {
                SetClipGlobal(theWindow->contRgn);
            }
        } else {
            Platform_SetClipRgn(&theWindow->port, theWindow->contRgn);
        }
    }

    /* Erase what is about to be drawn - the content's update region - to white in the window's buffer. The rest of the buffer keeps
     * what the window drew before: it is the window's retained layer (WindowLayers.c), put back on the screen without a redraw. */
    if (theWindow->offscreenGWorld) {
        RgnHandle area = NULL;
        if (theWindow->contRgn && theWindow->updateRgn && *theWindow->updateRgn && !EmptyRgn(theWindow->updateRgn)) {
            area = NewRgn();
            if (area) SectRgn(theWindow->contRgn, theWindow->updateRgn, area);
        }
        WM_BackingBeginUpdate(theWindow, area);        /* NULL: no update region known - all of it */
        if (area) DisposeRgn(area);
    } else if (theWindow->refCon != kWindowRefConFrameless) {     /* a frameless window is drawn straight over the desktop: nothing to erase */

        /* CRITICAL FIX: Manually erase for direct framebuffer
         *
         * BUG: EraseRgn doesn't work correctly with Direct Framebuffer approach
         * because updateRgn is in GLOBAL coords but port is set up for LOCAL coords.
         *
         * FIX: Iterate updateRgn to find rectangles and erase only those regions.
         * updateRgn is in GLOBAL coordinates. Since baseAddr points to the start
         * of the entire framebuffer, we must use global coordinates when writing.
         */
        if (theWindow->port.portBits.baseAddr && theWindow->updateRgn) {



            uint32_t bytes_per_pixel = 4;

            /* Get window position and bounds */
            Rect globalBounds = theWindow->port.portBits.bounds;  /* GLOBAL coords */

            /* Erase rectangles from updateRgn */
            RgnHandle updateRgn = theWindow->updateRgn;

            /* For simple rectangular regions, we can access the bounding box */
            Rect updateBounds = (*updateRgn)->rgnBBox;

            /* Intersect with window's global bounds to stay within window area */
            if (updateBounds.left < globalBounds.left) updateBounds.left = globalBounds.left;
            if (updateBounds.top < globalBounds.top) updateBounds.top = globalBounds.top;
            if (updateBounds.right > globalBounds.right) updateBounds.right = globalBounds.right;
            if (updateBounds.bottom > globalBounds.bottom) updateBounds.bottom = globalBounds.bottom;

            /* Clamp to screen dimensions for safety */
            if (updateBounds.left < 0) updateBounds.left = 0;
            if (updateBounds.top < 0) updateBounds.top = 0;
            if (updateBounds.right > (SInt16)desk_width) updateBounds.right = (SInt16)desk_width;
            if (updateBounds.bottom > (SInt16)desk_height) updateBounds.bottom = (SInt16)desk_height;

            /* Fill only the update region with white using GLOBAL coordinates
             * since baseAddr points to start of entire framebuffer */
            UInt32* pixels = (UInt32*)theWindow->port.portBits.baseAddr;
            UInt32 pixelsPerRow = fb_pitch / bytes_per_pixel;

            for (SInt16 screenY = updateBounds.top; screenY < updateBounds.bottom; screenY++) {
                for (SInt16 screenX = updateBounds.left; screenX < updateBounds.right; screenX++) {
                    pixels[screenY * pixelsPerRow + screenX] = 0xFFFFFFFF;
                }
            }
        } else if (theWindow->port.portBits.baseAddr) {
            /* No updateRgn - erase entire window content area as fallback */



            uint32_t bytes_per_pixel = 4;

            /* Get window's global position */
            Rect globalBounds = theWindow->port.portBits.bounds;
            SInt16 windowLeft = globalBounds.left;
            SInt16 windowTop = globalBounds.top;
            SInt16 windowRight = globalBounds.right;
            SInt16 windowBottom = globalBounds.bottom;

            /* Clamp to screen dimensions */
            if (windowLeft < 0) windowLeft = 0;
            if (windowTop < 0) windowTop = 0;
            if (windowRight > (SInt16)desk_width) windowRight = (SInt16)desk_width;
            if (windowBottom > (SInt16)desk_height) windowBottom = (SInt16)desk_height;

            UInt32* pixels = (UInt32*)theWindow->port.portBits.baseAddr;
            UInt32 pixelsPerRow = fb_pitch / bytes_per_pixel;

            for (SInt16 screenY = windowTop; screenY < windowBottom; screenY++) {
                for (SInt16 screenX = windowLeft; screenX < windowRight; screenX++) {
                    pixels[screenY * pixelsPerRow + screenX] = 0xFFFFFFFF;
                }
            }
        }
    }

    WM_DEBUG("BeginUpdate: Update session started");
    serial_puts("[MEM] BeginUpdate after setup window\n");
    MemoryManager_CheckSuspectBlock("after_BeginUpdate");
}

void EndUpdate(WindowPtr theWindow) {
    serial_puts("[MEM] EndUpdate enter\n");
    MemoryManager_CheckSuspectBlock("enter_EndUpdate");
    if (theWindow == NULL) {
        return;
    }

    WM_DEBUG("EndUpdate: Ending window update");
    MemoryManager_CheckSuspectBlock("post_debug_EndUpdate");

    /* What was drawn - the content's update region, or all of it when none is known - goes on the screen where the window is visible
     * (its offscreen buffer is a compositor layer at the window's place: QDVK_Composite, only the damage), and the buffer now holds it. */
    if (theWindow->offscreenGWorld) {
        RgnHandle area = NULL;
        if (theWindow->contRgn && theWindow->updateRgn && *theWindow->updateRgn && !EmptyRgn(theWindow->updateRgn)) {
            area = NewRgn();
            if (area) SectRgn(theWindow->contRgn, theWindow->updateRgn, area);
        }
        WM_BackingEndUpdate(theWindow, area);
        if (area) DisposeRgn(area);
    }

    /* Clear the update region */
    if (theWindow->updateRgn) {
        Platform_SetEmptyRgn(theWindow->updateRgn);
        MemoryManager_CheckSuspectBlock("after_SetEmptyRgn");
    }

    /* End platform drawing session */
    Platform_EndWindowDraw(theWindow);
    MemoryManager_CheckSuspectBlock("after_EndWindowDraw");

    /* CRITICAL: Restore clipping to content region (not visRgn!)
     * to prevent content from overdrawing chrome */
    if (theWindow->contRgn) {
        Platform_SetClipRgn(&theWindow->port, theWindow->contRgn);
        MemoryManager_CheckSuspectBlock("after_SetClipRgn");
    }

    /* Restore previous port */
    GrafPtr savedPort = Platform_GetUpdatePort(theWindow);
    if (savedPort) {
        Platform_SetCurrentPort(savedPort);
        MemoryManager_CheckSuspectBlock("after_SetCurrentPort");
    }

    WM_DEBUG("EndUpdate: Update session ended");
    serial_puts("[MEM] EndUpdate exit\n");
    MemoryManager_CheckSuspectBlock("exit_EndUpdate");
}

Boolean CheckUpdate(EventRecord* theEvent) {
    if (theEvent == NULL) return false;

    /* Check if this is an update event */
    if (theEvent->what != 6 /* updateEvt */) {
        return false;
    }

    WM_DEBUG("CheckUpdate: Validating update event");

    /* Extract window from event message */
    WindowPtr window = (WindowPtr)(uintptr_t)(theEvent->message);
    if (window == NULL || !WM_VALID_WINDOW(window)) {
        WM_DEBUG("CheckUpdate: Invalid window in update event");
        return false;
    }

    /* Verify window needs updating */
    if (window->updateRgn == NULL || WM_EmptyRgn(window->updateRgn)) {
        WM_DEBUG("CheckUpdate: Window has no update region");
        return false;
    }

    /* Valid update event - application should handle via BeginUpdate/EndUpdate */
    WM_DEBUG("CheckUpdate: Valid update event for window");
    return true;
}

/* ============================================================================
 * Utility Functions for Region Management
 * ============================================================================ */

long PinRect(const Rect* theRect, Point thePt) {
    if (theRect == NULL) {
        return (long)thePt.h << 16 | (thePt.v & 0xFFFF);
    }

    WM_DEBUG("PinRect: Constraining point (%d, %d) to rect (%d, %d, %d, %d)",
             thePt.h, thePt.v, theRect->left, theRect->top, theRect->right, theRect->bottom);

    Point constrainedPt = thePt;

    /* Constrain horizontal */
    if (constrainedPt.h < theRect->left) {
        constrainedPt.h = theRect->left;
    } else if (constrainedPt.h > theRect->right) {
        constrainedPt.h = theRect->right;
    }

    /* Constrain vertical */
    if (constrainedPt.v < theRect->top) {
        constrainedPt.v = theRect->top;
    } else if (constrainedPt.v > theRect->bottom) {
        constrainedPt.v = theRect->bottom;
    }

    WM_DEBUG("PinRect: Constrained to (%d, %d)", constrainedPt.h, constrainedPt.v);

    /* Return as long with h in high word, v in low word */
    return (long)constrainedPt.h << 16 | (constrainedPt.v & 0xFFFF);
}

long DragGrayRgn(RgnHandle theRgn, Point startPt, const Rect* limitRect,
                 const Rect* slopRect, short axis, DragGrayRgnProcPtr actionProc) {
    if (theRgn == NULL) return 0;

    WM_DEBUG("DragGrayRgn: Starting gray region drag from (%d, %d)", startPt.h, startPt.v);

    Point currentPt = startPt;
    Point lastPt = startPt;
    Point offset = {0, 0};
    Boolean buttonDown = true;

    /* Get region bounds */
    Rect rgnBounds;
    Platform_GetRegionBounds(theRgn, &rgnBounds);

    /* Show initial gray outline at start position */
    Rect dragRect = rgnBounds;
    WM_OffsetRect(&dragRect, startPt.h - rgnBounds.left, startPt.v - rgnBounds.top);
    Platform_ShowDragOutline(&dragRect);

    while (buttonDown) {
        /* Get current mouse position and state */
        buttonDown = WM_IsMouseDown();
        if (buttonDown) {
            Platform_GetMousePosition(&currentPt);
        }

        /* Calculate offset from start point */
        offset.h = currentPt.h - startPt.h;
        offset.v = currentPt.v - startPt.v;

        /* Apply axis constraint if specified */
        if (axis == 1) { /* Horizontal only */
            offset.v = 0;
            currentPt.v = startPt.v;
        } else if (axis == 2) { /* Vertical only */
            offset.h = 0;
            currentPt.h = startPt.h;
        }

        /* Apply limit rectangle constraint */
        if (limitRect) {
            Point constrainedPt;
            long constrained = PinRect(limitRect, currentPt);
            constrainedPt.h = (short)(constrained >> 16);
            constrainedPt.v = (short)(constrained & 0xFFFF);

            offset.h = constrainedPt.h - startPt.h;
            offset.v = constrainedPt.v - startPt.v;
            currentPt = constrainedPt;
        }

        /* Check slop rectangle for snap-back */
        if (slopRect && !WM_PtInRect(currentPt, slopRect)) {
            /* Mouse is outside slop rect - snap back to start */
            offset.h = 0;
            offset.v = 0;
            currentPt = startPt;
        }

        /* Update drag outline if position changed */
        if (currentPt.h != lastPt.h || currentPt.v != lastPt.v) {
            Rect oldDragRect = rgnBounds;
            WM_OffsetRect(&oldDragRect, lastPt.h - rgnBounds.left, lastPt.v - rgnBounds.top);

            Rect newDragRect = rgnBounds;
            WM_OffsetRect(&newDragRect, currentPt.h - rgnBounds.left, currentPt.v - rgnBounds.top);

            Platform_UpdateDragOutline(&oldDragRect, &newDragRect);
            dragRect = newDragRect;
            lastPt = currentPt;

            /* Call action procedure if provided */
            if (actionProc) {
                actionProc();
            }
        }

        /* Brief delay */
        Platform_WaitTicks(1);
    }

    /* Hide drag outline */
    Platform_HideDragOutline(&dragRect);

    WM_DEBUG("DragGrayRgn: Drag complete, offset = (%d, %d)", offset.h, offset.v);

    /* Return final offset as long */
    return (long)offset.h << 16 | (offset.v & 0xFFFF);
}

/* ============================================================================
 * Internal Helper Functions
 * ============================================================================ */

/* [WM-051] WM_InvalidateWindowsBelow moved to WindowLayering.c - canonical Z-order invalidation */

Boolean WM_TrackWindowPart(WindowPtr window, Point startPt, short part) {
    if (window == NULL) return false;

    WM_DEBUG("WM_TrackWindowPart: Tracking window part %d", part);

    /* Delegate to appropriate tracking function */
    switch (part) {
        case inGoAway:
            return TrackGoAway(window, startPt);
        case inZoomIn:
        case inZoomOut:
            return TrackBox(window, startPt, part);
        case inGrow:
            /* Grow tracking - returns new size as long (width << 16 | height) */
            {

                /* Use default screen bounds for grow limits */
                long newSize = GrowWindow(window, startPt, NULL);
                /* Return true if window was actually resized */
                return (newSize != 0);
            }
        case inDrag:
            /* Drag tracking - moves window to new position */
            {

                /* Use default screen bounds for drag limits */
                DragWindow(window, startPt, NULL);
                /* DragWindow is void, but tracking completed successfully */
                return true;
            }
        default:
            WM_DEBUG("WM_TrackWindowPart: Unsupported part %d", part);
            return false;
    }
}

/* ============================================================================
 * Platform Abstraction Helpers
 * ============================================================================ */

/* These functions would be implemented by the platform layer */

static Boolean WM_IsMouseDown(void) {

    return Button();
}

/* [WM-050] Platform_* functions removed - implemented in WindowPlatform.c */

static GrafPtr WM_GetCurrentPort(void) {

    GrafPtr currentPort;
    GetPort(&currentPort);
    return currentPort;
}

/* [WM-050] Platform port functions removed - stubs only */

/* static GrafPtr WM_GetUpdatePort(WindowPtr window) {
    // TODO: Implement platform-specific update port retrieval
    return NULL;
} */

/* [WM-050] Platform_SetClipRgn removed - stub only */

static Boolean WM_EmptyRgn(RgnHandle rgn) {

    if (rgn == NULL) {
        return true;
    }
    return EmptyRgn(rgn);
}

/* [WM-050] Platform region/drag functions removed - implemented in WindowPlatform.c or stubs only */
