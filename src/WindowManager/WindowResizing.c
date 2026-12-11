#include "MemoryMgr/MemoryManager.h"
#include "PS2Controller.h"
#include "rom/rom_main.h"
/* #include "SystemTypes.h" */
#include <stdlib.h>
#include <string.h>
/*
 * WindowResizing.c - Window Resizing and Zooming Implementation
 *
 * This file implements window resizing, zooming, and size management functions.
 * These functions handle user interaction for changing window sizes, including
 * grow box tracking, zoom box handling, and constraint enforcement.
 *
 * Key functions implemented:
 * - Window resizing (SizeWindow, GrowWindow)
 * - Window zooming (ZoomWindow)
 * - Size constraint enforcement
 * - Grow box tracking and feedback
 * - Window state management for zooming
 * - Aspect ratio and size limit handling
 *
 * Copyright (c) 2025 - System 7.1 Portable Project
 * Derived from System 7 ROM analysis (Ghidra) Window Manager
 */

// #include "CompatibilityFix.h" // Removed
#include "SystemTypes.h"
#include "System71StdLib.h"

#include "WindowManager/WindowManagerInternal.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDraw/ColorQuickDraw.h"
#include <math.h>

/* [WM-017] Forward declarations for file-local helpers */
/* Provenance: Standard C practice for static functions called before definition */
typedef struct WindowStateData WindowStateData;
typedef struct ResizeState ResizeState;
static void Local_InitializeResizeState(WindowPtr window, Point startPt, const Rect* bBox);
static void Local_CleanupResizeState(void);
static void Local_InitializeSnapSizes(WindowPtr window);
static void Local_AddSnapSize(short width, short height);
/* Future use - resize feedback functions currently unused */
/* static long Local_CalculateNewSize(Point currentPt); */
/* static Point Local_ApplySnapToSize(short width, short height); */
static void Local_StartResizeFeedback(void);
/* static void Local_UpdateResizeFeedback(long newSize); */
static void Local_EndResizeFeedback(void);
WindowStateData* WM_GetWindowStateData(WindowPtr window);
static void WM_UpdateWindowUserState(WindowPtr window);
static void Local_UpdateStateChecksum(WindowStateData* stateData);
static long Local_CalculateStateChecksum(WindowStateData* stateData);
static void Local_AnimateZoom(WindowPtr window, const Rect* fromBounds, const Rect* toBounds);
static void Local_InterpolateRect(const Rect* fromRect, const Rect* toRect, int step, int steps, Rect* result);
static void Local_GenerateResizeUpdateEvents(WindowPtr window, short oldWidth, short oldHeight, short newWidth, short newHeight);

/* ============================================================================
 * Resizing Constants and Configuration
 * ============================================================================ */

/* Size constraint constants */
#define MIN_RESIZE_WIDTH           80     /* Minimum window width */
#define MIN_RESIZE_HEIGHT          60     /* Minimum window height */
#define MAX_RESIZE_WIDTH           2048   /* Maximum window width */
#define MAX_RESIZE_HEIGHT          2048   /* Maximum window height */
#define RESIZE_SNAP_DISTANCE       8     /* Snap-to-size distance */
#define GROW_FEEDBACK_DELAY        50    /* Delay for grow feedback (ms) */

/* Zoom state constants */
#define ZOOM_ANIMATION_STEPS       8     /* Steps in zoom animation */
#define ZOOM_ANIMATION_DELAY       16    /* Delay between steps (ms) */

/* Window state data for zooming.
 *
 * All rectangles are GLOBAL FRAME rects (the structure region, title bar
 * included) - the same space MoveWindow positions in. They used to be saved
 * from port.portRect, which is local (0,0,w,h), so zooming back "restored" the
 * window to the top-left corner of the screen. */
typedef struct WindowStateData {
    Rect userState;             /* User-defined size and position */
    Rect stdState;              /* Standard (zoomed) size and position */
    Boolean isZoomed;           /* Current zoom state */
    Boolean hasUserState;       /* True if user state is valid */
    Boolean hasStdState;        /* True if standard state is valid */
    long stateChecksum;         /* Checksum for state validation */
    WindowStdStateProc stdProc; /* Optional: computes the window's standard state */
} WindowStateData;

/* Resize tracking state */
typedef struct ResizeState {
    WindowPtr window;           /* Window being resized */
    Point startPoint;           /* Initial mouse position */
    Point currentPoint;         /* Current mouse position */
    Rect originalBounds;        /* Original window bounds */
    Rect currentBounds;         /* Current bounds during resize */
    Rect constraintRect;        /* Size constraints */
    Rect snapSizes[8];          /* Predefined snap sizes */
    short snapCount;            /* Number of snap sizes */
    Boolean active;             /* True if resize is active */
    Boolean hasMoved;           /* True if size has changed */
    Boolean showFeedback;       /* True to show resize feedback */
    unsigned long lastUpdate;   /* Last feedback update time */
} ResizeState;

/* Global resize state */
static ResizeState g_resizeState = {
    NULL, {0, 0}, {0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0},
    {{0}}, 0, false, false, false, 0
};

/* ============================================================================
 * Window Sizing Functions
 * ============================================================================ */

static Boolean sShadeSizing;                        /* SizeWindow is collapsing a window: no minimum height */

/* ---- window shade: a window collapsed to its title bar ------------------------------------------ */
#define MAX_SHADED 16
static struct { WindowPtr window; short savedHeight; } sShaded[MAX_SHADED];

Boolean WindowShade_IsShaded(WindowPtr window) {
    for (int i = 0; i < MAX_SHADED; i++) if (sShaded[i].window == window) return true;
    return false;
}

void WindowShade_Toggle(WindowPtr window) {
    extern Boolean WM_WindowHasShadeBox(WindowPtr);
    if (!window || !WM_WindowHasShadeBox(window)) return;   /* a modal window cannot be shaded */
    short w = window->port.portRect.right - window->port.portRect.left;
    short h = window->port.portRect.bottom - window->port.portRect.top;
    for (int i = 0; i < MAX_SHADED; i++) {
        if (sShaded[i].window == window) {                  /* open it again at the height it had */
            short back = sShaded[i].savedHeight;
            sShaded[i].window = NULL;
            SizeWindow(window, w, back, true);
            return;
        }
    }
    for (int i = 0; i < MAX_SHADED; i++) {
        if (!sShaded[i].window) {
            sShaded[i].window = window; sShaded[i].savedHeight = h;
            sShadeSizing = true;
            SizeWindow(window, w, 0, true);                 /* the content goes; the frame shrinks to the title bar */
            sShadeSizing = false;
            return;
        }
    }
}

void SizeWindow(WindowPtr theWindow, short w, short h, Boolean fUpdate) {
    if (theWindow == NULL) return;

    WM_DEBUG("SizeWindow: Resizing window to %dx%d, update = %s",
             w, h, fUpdate ? "true" : "false");

    /* Validate new size */
    if (w < MIN_RESIZE_WIDTH) w = MIN_RESIZE_WIDTH;
    if (h < MIN_RESIZE_HEIGHT && !sShadeSizing) h = MIN_RESIZE_HEIGHT;      /* a shaded window has no content at all */
    if (w > MAX_RESIZE_WIDTH) w = MAX_RESIZE_WIDTH;
    if (h > MAX_RESIZE_HEIGHT) h = MAX_RESIZE_HEIGHT;

    /* Check if size actually needs to change */
    /* [WM-009] IM:Windows p.2-13: WindowRecord first field is GrafPort */
    Rect currentBounds = theWindow->port.portRect;
    short currentWidth = currentBounds.right - currentBounds.left;
    short currentHeight = currentBounds.bottom - currentBounds.top;

    /* Log detailed info for debugging caller */
    extern void serial_puts(const char *str);
    extern int snprintf(char* buf, size_t size, const char* fmt, ...);
    char dbgbuf[256];
    unsigned long refCon = (unsigned long)theWindow->refCon;
    /* Format refCon as printable ASCII or hex to avoid null byte truncation */
    char refconStr[16];
    unsigned char b0 = (refCon >> 24) & 0xFF;
    unsigned char b1 = (refCon >> 16) & 0xFF;
    unsigned char b2 = (refCon >> 8) & 0xFF;
    unsigned char b3 = refCon & 0xFF;
    /* Check if all bytes are printable ASCII */
    if (b0 >= 32 && b0 < 127 && b1 >= 32 && b1 < 127 &&
        b2 >= 32 && b2 < 127 && b3 >= 32 && b3 < 127) {
        refconStr[0] = b0; refconStr[1] = b1;
        refconStr[2] = b2; refconStr[3] = b3;
        refconStr[4] = 0;
    } else {
        snprintf(refconStr, sizeof(refconStr), "%02X%02X%02X%02X", b0, b1, b2, b3);
    }
    snprintf(dbgbuf, sizeof(dbgbuf), "[SIZEWND] refCon=0x%08x (%s) current=%dx%d new=%dx%d\n",
            (unsigned int)refCon, refconStr, currentWidth, currentHeight, w, h);
    serial_puts(dbgbuf);

    if (currentWidth == w && currentHeight == h) {
        WM_DEBUG("SizeWindow: No size change needed");
        return;
    }

    /* Save old structure region for invalidation */
    RgnHandle oldStrucRgn = Platform_NewRgn();
    if (oldStrucRgn && theWindow->strucRgn) {
        Platform_CopyRgn(theWindow->strucRgn, oldStrucRgn);
    }

    /* Update window's port rectangle */
    (theWindow)->port.portRect.right = (theWindow)->port.portRect.left + w;
    (theWindow)->port.portRect.bottom = (theWindow)->port.portRect.top + h;

    /* NOTE: Do NOT update portBits.bounds here!
     * portBits.bounds is updated later (line 212) after contRgn is recalculated.
     * We use Global Framebuffer approach where portBits.bounds = content's GLOBAL position.
     * Overwriting it here with (0,0,w,h) would break the coordinate system. */

    /* CRITICAL: Directly update window regions for resize
     *
     * Problem: Platform_CalculateWindowRegions has circular dependency - it uses
     * Platform_GetWindowFrameRect which returns the OLD strucRgn.
     *
     * Solution: During resize, window position doesn't change (grow box is bottom-right),
     * so we can directly calculate new regions from old position + new dimensions.
     */
    if (oldStrucRgn && *(oldStrucRgn)) {
        Rect oldStrucRect = (**oldStrucRgn).rgnBBox;

        /* The frame's insets, from the art */
        short fl, ft, fr, fb;
        WM_FrameInsets(theWindow->windowProcID, &fl, &ft, &fr, &fb);

        SInt16 contentLeft = oldStrucRect.left + fl;
        SInt16 contentTop = oldStrucRect.top + ft;

        /* Calculate new structure rect (frame) with new dimensions */
        Rect newStrucRect;
        newStrucRect.left = oldStrucRect.left;
        newStrucRect.top = oldStrucRect.top;
        newStrucRect.right = contentLeft + w + fr;
        newStrucRect.bottom = contentTop + h + fb;

        /* Calculate new content rect */
        Rect newContRect;
        newContRect.left = contentLeft;
        newContRect.top = contentTop;
        newContRect.right = contentLeft + w;
        newContRect.bottom = contentTop + h;

        /* Update regions */
        extern void Platform_SetRectRgn(RgnHandle rgn, const Rect* rect);
        Platform_SetRectRgn(theWindow->strucRgn, &newStrucRect);
        Platform_SetRectRgn(theWindow->contRgn, &newContRect);
    }

    /* Resize native platform window */
    Platform_SizeNativeWindow(theWindow, w, h);

    /* Reallocate the offscreen buffer for the new size.
     *
     * NewGWorld was only ever called when the window was created, and
     * DisposeGWorld only when it was closed - nothing resized the buffer. After
     * a window grew, drawing continued into a GWorld still dimensioned for the
     * ORIGINAL content size, so every update wrote past the end of that
     * allocation and corrupted whatever followed it on the heap.
     *
     * Growing 477x317 to 534x382 overruns by (534*382 - 477*317) pixels, about
     * 211 KB at 32bpp. The damage showed up as the window's own GrafPort coming
     * back full of allocator poison - portRect reading (-12851,-12851,...),
     * i.e. 0xCDCD padding fill and the 0xABAB canary - which then placed icons
     * outside the window, pushed labels off-port, blanked the content and
     * eventually hung. */
    if (theWindow->offscreenGWorld) {
        DisposeGWorld(theWindow->offscreenGWorld);
        theWindow->offscreenGWorld = NULL;

        Rect gwRect;
        gwRect.top = 0;
        gwRect.left = 0;
        gwRect.right = w;
        gwRect.bottom = h;

        if (w > 0 && h > 0) {
            GWorldPtr newWorld = NULL;
            if (NewGWorld(&newWorld, 32, &gwRect, NULL, NULL, 0) == noErr) {
                theWindow->offscreenGWorld = newWorld;
            } else {
                /* Leave it NULL rather than keeping an undersized buffer -
                 * drawing falls back to the screen port, which is correct if
                 * less smooth. */
                serial_puts("[SIZEWND] GWorld realloc failed; double-buffering disabled\n");
            }
        }
    }

    /* With Global Framebuffer approach, update portBits.bounds to content area's new GLOBAL position */
    if (theWindow->contRgn && *(theWindow->contRgn)) {
        Rect newContentBounds = (*(theWindow->contRgn))->rgnBBox;

        /* Update bounds to content area's new GLOBAL position */
        SetRect(&theWindow->port.portBits.bounds,
                newContentBounds.left, newContentBounds.top,
                newContentBounds.right, newContentBounds.bottom);

        if (theWindow->refCon == 0x4449534b) {
            snprintf(dbgbuf, sizeof(dbgbuf), "[SIZEWND] Updated bounds: contentRect=(%d,%d,%d,%d)\n",
                    newContentBounds.left, newContentBounds.top, newContentBounds.right, newContentBounds.bottom);
            serial_puts(dbgbuf);
        }
    }

    /* Generate update events for newly exposed areas if requested */
    if (fUpdate && theWindow->visible) {
        Local_GenerateResizeUpdateEvents(theWindow, currentWidth, currentHeight, w, h);
    }

    /* Invalidate old and new window areas, and explicitly erase exposed desktop */
    if (theWindow->visible) {
        /* If window shrank, we need to erase and repaint the newly exposed desktop area */
        /* This is the area that was covered by the window before but isn't covered now */
        if (oldStrucRgn && theWindow->strucRgn) {
            /* Create a region for areas that were covered before but aren't now */
            RgnHandle exposedDesktop = Platform_NewRgn();
            if (exposedDesktop) {
                /* Exposed area = old region minus new region */
                DiffRgn(oldStrucRgn, theWindow->strucRgn, exposedDesktop);

                /* CRITICAL: Erase the exposed desktop area with desktop pattern BEFORE repainting */
                /* This is the same approach used in HideWindow */
                extern void EraseRgn(RgnHandle rgn);
                extern void GetWMgrPort(GrafPtr* port);
                extern void SetPort(GrafPtr port);
                extern void GetPort(GrafPtr* port);

                GrafPtr savePort, wmPort;
                GetPort(&savePort);
                GetWMgrPort(&wmPort);
                SetPort(wmPort);

                EraseRgn(exposedDesktop);

                SetPort(savePort);

                WM_DEBUG("SizeWindow: Erased exposed desktop area");

                Platform_DisposeRgn(exposedDesktop);
            }
        }

        if (oldStrucRgn) {
            WM_InvalidateScreenRegion(oldStrucRgn);
        }
        if (theWindow->strucRgn) {
            WM_InvalidateScreenRegion(theWindow->strucRgn);
        }

        /*
         * Redraw the frame at its new size.
         *
         * WM_InvalidateScreenRegion above adds to each window's updateRgn,
         * which is what update events redraw - and an update event redraws
         * content. The frame is the Window Manager's to draw, so nothing
         * above puts it back: a resized window kept its old content and lost
         * its title bar, its border and its grow box, with whatever had been
         * behind it still showing through where the frame used to be.
         *
         * PaintOne draws the frame and erases the content area under it; the
         * update events just queued then fill the content back in.
         */
        extern void PaintOne(WindowPtr window, RgnHandle clobberedRgn);
        PaintOne(theWindow, theWindow->strucRgn);
    }

    /* Update window visibility */
    WM_UpdateWindowVisibility(theWindow);

    /* Update window state if this was user-initiated */
    WM_UpdateWindowUserState(theWindow);

    /* Clean up */
    if (oldStrucRgn) {
        Platform_DisposeRgn(oldStrucRgn);
    }

    WM_DEBUG("SizeWindow: Window resized successfully to %dx%d", w, h);
}

/* The feedback outline of a window being moved or resized: a one-pixel grey frame drawn by XOR, so drawing it a second time
 * erases it. Drawn on the screen through the Window Manager port, in global coordinates. (This used to InvertRect the whole
 * rectangle - a filled inversion of the window and everything under it, not an outline.) */
void WM_XorOutline(const Rect* global) {
    extern void* framebuffer;
    extern uint32_t desk_width, desk_height, fb_pitch;
    if (!framebuffer || !global) return;
    uint32_t* fb = (uint32_t*)framebuffer;
    int stride = (int)(fb_pitch / 4);
    /* Two pixels thick, on every other pixel (a grey look on any background); XOR with white flips each pixel, so a second
     * call with the same rectangle puts every one back. */
    for (int t = 0; t < 2; t++) {
        for (int x = global->left; x < global->right; x++) {
            int ys[2] = { global->top + t, global->bottom - 1 - t };
            for (int k = 0; k < 2; k++) {
                int y = ys[k];
                if (((x + y) & 1) == 0 && x >= 0 && y >= 0 && x < (int)desk_width && y < (int)desk_height) fb[y * stride + x] ^= 0x00FFFFFFu;
            }
        }
        for (int y = global->top + 2; y < global->bottom - 2; y++) {
            int xs[2] = { global->left + t, global->right - 1 - t };
            for (int k = 0; k < 2; k++) {
                int x = xs[k];
                if (((x + y) & 1) == 0 && x >= 0 && y >= 0 && x < (int)desk_width && y < (int)desk_height) fb[y * stride + x] ^= 0x00FFFFFFu;
            }
        }
    }
}

/* ============================================================================
 * Grow Box Tracking
 * ============================================================================ */

long GrowWindow(WindowPtr theWindow, Point startPt, const Rect* bBox) {
    extern void serial_puts(const char* str);
    serial_puts("[GW] GrowWindow ENTRY\n");

    if (theWindow == NULL) {
        serial_puts("[GW] GrowWindow: NULL window\n");
        return 0;
    }

    serial_puts("[GW] GrowWindow: Starting grow tracking\n");
    WM_DEBUG("GrowWindow: Starting grow tracking from (%d, %d)", startPt.h, startPt.v);

    /* Check if window supports growing */
    serial_puts("[GW] Checking grow box\n");
    if (!WM_WindowHasGrowBox(theWindow)) {
        serial_puts("[GW] No grow box\n");
        WM_DEBUG("GrowWindow: Window does not have grow box");
        return 0;
    }

    /* Initialize resize state */
    serial_puts("[GW] Initializing resize state\n");
    Local_InitializeResizeState(theWindow, startPt, bBox);
    serial_puts("[GW] Resize state initialized\n");

    /* Check if mouse is still down */
    serial_puts("[GW] Checking mouse\n");
    if (!Platform_IsMouseDown()) {
        serial_puts("[GW] Mouse not down\n");
        WM_DEBUG("GrowWindow: Mouse not down, aborting grow");
        return 0;
    }

    /* Start resize feedback */
    serial_puts("[GW] Starting feedback\n");
    Local_StartResizeFeedback();
    serial_puts("[GW] Feedback started\n");

    /* Get original window bounds for tracking - use strucRgn for GLOBAL coordinates */
    Rect originalBounds;
    if (theWindow->strucRgn && *(theWindow->strucRgn)) {
        /* Use the actual GLOBAL window bounds from strucRgn */
        originalBounds = (*(theWindow->strucRgn))->rgnBBox;
    } else {
        /* Fallback to portRect but this may be wrong */
        originalBounds.left = 0;
        originalBounds.top = 0;
        originalBounds.right = theWindow->port.portRect.right - theWindow->port.portRect.left;
        originalBounds.bottom = theWindow->port.portRect.bottom - theWindow->port.portRect.top;
    }

    /* Main resize tracking loop */
    serial_puts("[GW] Entering main loop\n");
    Boolean resizeContinues = true;
    Point currentPt = startPt;

    /* Track outline for XOR visual feedback */
    Rect outlineRect = originalBounds;
    Boolean outlineDrawn = false;
    Boolean live = false, liveTried = false;          /* live resize: the window itself, composed at each size (LiveDrag.c) */

    int loopCount = 0;
    /* The tracking loop runs for as long as the button is held. It was capped at a million iterations - a second or so - after
     * which the resize was applied while the button was still down; a time limit (like DragWindow's) is the safety stop. */
    extern UInt32 TickCount(void);
    const UInt32 growStart = TickCount();
    const UInt32 MAX_GROW_TICKS = 60 * 60;

    while (resizeContinues && (TickCount() - growStart) < MAX_GROW_TICKS) {
        loopCount++;

        /* Poll hardware for new input events (like DragWindow) */
        extern void EventPumpYield(void);
        EventPumpYield();

        /* Get current mouse state using same method as DragWindow */
        
        extern Boolean StillDown(void);
        GetMouse(&currentPt);  /* Returns GLOBAL coords */
        resizeContinues = StillDown();

        /* Calculate delta from original grow box click */
        short deltaH = currentPt.h - startPt.h;
        short deltaV = currentPt.v - startPt.v;

        /* Log first few iterations to debug */
        if (loopCount <= 5) {
            serial_puts("[GW] Loop: delta=");
            // Can't easily print ints, so just indicate we're updating
            if (deltaH != 0 || deltaV != 0) {
                serial_puts("[GW] Delta detected\n");
            }
        }

        /* The new size. The limits (bBox) are on the window's CONTENT, as in the classic GrowWindow, and the frame - the
         * art's 6 + 6 across and 19 + 6 down - is added around it for the outline. This used to take the dragged-to size
         * from the frame's bounds and hand it to SizeWindow as a content size, so the window came out larger than its
         * outline by the whole frame every time it was resized. */
        short fl, ft, fr, fb;
        WM_FrameInsets(theWindow->windowProcID, &fl, &ft, &fr, &fb);
        short contentW = (short)(originalBounds.right - originalBounds.left - fl - fr + deltaH);
        short contentH = (short)(originalBounds.bottom - originalBounds.top - ft - fb + deltaV);
        short minW = bBox ? bBox->left : MIN_RESIZE_WIDTH,   minH = bBox ? bBox->top : MIN_RESIZE_HEIGHT;
        short maxW = bBox ? bBox->right : MAX_RESIZE_WIDTH,  maxH = bBox ? bBox->bottom : MAX_RESIZE_HEIGHT;
        if (contentW < minW) contentW = minW;
        if (contentH < minH) contentH = minH;
        if (contentW > maxW) contentW = maxW;
        if (contentH > maxH) contentH = maxH;
        short newWidth = (short)(contentW + fl + fr);
        short newHeight = (short)(contentH + ft + fb);

        /* Build new outline rect */
        Rect newOutline = originalBounds;
        newOutline.right = originalBounds.left + newWidth;
        newOutline.bottom = originalBounds.top + newHeight;

        /* Update visual feedback if size changed */
        if (newOutline.right != outlineRect.right || newOutline.bottom != outlineRect.bottom) {
            if (!liveTried) { liveTried = true; live = LiveDrag_Begin(theWindow); }
            if (live) {
                LiveDrag_Resize((short)newWidth, (short)newHeight);
                
                InvalidateCursor();                         /* the cursor was drawn over by the window's pixels */
            } else {
                extern void QDPlatform_FlushScreen(void);
                if (outlineDrawn) { WM_XorOutline(&outlineRect); QDPlatform_FlushScreen(); }
                WM_XorOutline(&newOutline);
                QDPlatform_FlushScreen();
                outlineDrawn = true;
            }
            outlineRect = newOutline;
            outlineDrawn = outlineDrawn || live;
            g_resizeState.hasMoved = true;
        }

        /* Note: Cannot use Platform_WaitTicks here - it would hang because TickCount()
           doesn't advance while we're blocking in event handling. Instead, let the loop
           iterate freely. The system responsiveness is maintained through the event loop. */
    }

    /* a live resize ends first: the window is real again, and the resize that follows repaints it at its final size */
    if (live) { LiveDrag_EndResize(theWindow); outlineDrawn = false; }

    /* Erase the outline by XOR-ing one more time */
    if (outlineDrawn) {
        extern void InvertRect(const Rect* rect);
        extern void QDPlatform_FlushScreen(void);
        WM_XorOutline(&outlineRect);
        QDPlatform_FlushScreen();
        serial_puts("[GW] Outline erased\n");
    }

    if ((TickCount() - growStart) >= MAX_GROW_TICKS) {
        serial_puts("[GW] Loop hit iteration limit\n");
    } else {
        serial_puts("[GW] Loop exited normally\n");
    }

    serial_puts("[GW] Exited main loop\n");

    /* End resize feedback */
    serial_puts("[GW] Ending feedback\n");
    Local_EndResizeFeedback();
    serial_puts("[GW] Feedback ended\n");

    /* Calculate and apply final size */
    serial_puts("[GW] Calculating final size\n");

    /* Calculate final width and height from outline */
    short fl2, ft2, fr2, fb2;
    WM_FrameInsets(theWindow->windowProcID, &fl2, &ft2, &fr2, &fb2);
    short finalWidth = (short)(outlineRect.right - outlineRect.left - fl2 - fr2);        /* the content's size, which is what SizeWindow takes */
    short finalHeight = (short)(outlineRect.bottom - outlineRect.top - ft2 - fb2);
    short originalWidth = (short)(originalBounds.right - originalBounds.left - fl2 - fr2);
    short originalHeight = (short)(originalBounds.bottom - originalBounds.top - ft2 - fb2);
    long finalSize = ((long)finalWidth << 16) | (finalHeight & 0xFFFF);

    serial_puts("[GW] Final size calculated\n");
    serial_puts("[GW] Checking if resize is needed\n");

    /* Get the ACTUAL current window dimensions from the portRect */
    short actualWidth = theWindow->port.portRect.right - theWindow->port.portRect.left;
    short actualHeight = theWindow->port.portRect.bottom - theWindow->port.portRect.top;

    /* Log the size comparison for debugging */
    extern void serial_puts(const char *str);
    extern int snprintf(char* buf, size_t size, const char* fmt, ...);
    char dbgbuf[256];
    snprintf(dbgbuf, sizeof(dbgbuf), "[GW] Size check: final=%dx%d actual=%dx%d original=%dx%d\n",
            finalWidth, finalHeight, actualWidth, actualHeight, originalWidth, originalHeight);
    serial_puts(dbgbuf);

    /* Apply resize ONLY if size actually changed from the ACTUAL dimensions */
    if (finalWidth != actualWidth || finalHeight != actualHeight) {
        snprintf(dbgbuf, sizeof(dbgbuf), "[GW] Size changed, applying resize\n");
        serial_puts(dbgbuf);
        WM_DEBUG("GrowWindow: Applying final resize from %dx%d to %dx%d (actual=%dx%d)",
                 actualWidth, actualHeight, finalWidth, finalHeight, actualWidth, actualHeight);

        /* Apply the resize */
        serial_puts("[GW] >>> Calling SizeWindow from GrowWindow\n");
        SizeWindow(theWindow, finalWidth, finalHeight, true);
        serial_puts("[GW] SizeWindow called\n");

        /* Force complete window redraw - MUST redraw frame/chrome AND content */
        /* PaintBehind is designed to repaint windows after structural changes */
        extern void PaintBehind(WindowPtr startWindow, RgnHandle clobberedRgn);
        extern void FolderWindow_Draw(WindowPtr w);
        extern void BeginUpdate(WindowPtr window);
        extern void EndUpdate(WindowPtr window);

        serial_puts("[GW] Starting window redraw\n");

        /* CRITICAL: Explicitly redraw window chrome (frame and title bar)
         * PaintBehind doesn't necessarily repaint the chrome of the resized window itself */
        extern void PaintOne(WindowPtr window, RgnHandle clobberedRgn);
        serial_puts("[GW] Calling PaintOne to redraw window chrome\n");
        PaintOne(theWindow, NULL);
        serial_puts("[GW] PaintOne completed - chrome redrawn\n");

        /* Use PaintBehind to repaint windows behind the resized window */
        /* This ensures desktop/windows behind are redrawn for exposed areas */
        serial_puts("[GW] Calling PaintBehind to repaint exposed areas behind window\n");
        PaintBehind(theWindow->nextWindow, NULL);  /* Start with window BEHIND this one */
        serial_puts("[GW] PaintBehind completed\n");

        /* Also redraw folder content if applicable */
        serial_puts("[GW] Checking for folder window content\n");
        Boolean isFolderWindow = (theWindow->refCon == 0x4449534b || theWindow->refCon == 0x54525348);  /* 'DISK' or 'TRSH' */

        if (isFolderWindow) {
            /* Rearrange icons to fit new window width (icon view only) */
            extern short FolderWindow_GetViewMode(WindowPtr w);
            extern void FolderWindow_CleanUp(WindowPtr w, Boolean selectedOnly);
            if (FolderWindow_GetViewMode(theWindow) <= 1) {
                FolderWindow_CleanUp(theWindow, false);
            }

            /* Content itself is repainted from the update event that
             * Local_GenerateResizeUpdateEvents() queued into updateRgn above.
             * Drawing it synchronously here as well consumed that region, so
             * the event-driven path could never run - one of the duplicate
             * repaint routes described in ARCH-001. */
        }

        /* Flush screen to ensure all updates are visible */
        extern void QDPlatform_FlushScreen(void);
        QDPlatform_FlushScreen();
        serial_puts("[GW] Screen flushed\n");

        serial_puts("[GW] Resize applied and redrawn\n");
    } else {
        snprintf(dbgbuf, sizeof(dbgbuf), "[GW] No size change: %dx%d == %dx%d, skipping SizeWindow\n",
                finalWidth, finalHeight, actualWidth, actualHeight);
        serial_puts(dbgbuf);
        serial_puts("[GW] No size change detected\n");
    }

    /* Clean up resize state */
    serial_puts("[GW] Cleaning up\n");
    Local_CleanupResizeState();
    serial_puts("[GW] Cleanup complete\n");

    WM_DEBUG("GrowWindow: Grow tracking completed, result = 0x%08lX", finalSize);
    serial_puts("[GW] GrowWindow EXIT\n");
    return finalSize;
}

/* ============================================================================
 * Window Zooming
 * ============================================================================ */

/* Where a zoomed window may go: the screen under the menu bar, with a margin. */
static void Local_ZoomWorkArea(Rect* work) {
    /* The framebuffer is the screen. Platform_GetScreenBounds reports a fixed
     * 640x480 "logical" size, which on a 1024x768 display left zoomed windows
     * filling only the top-left corner. */
    extern uint32_t desk_width, desk_height;
    Rect screen;
    if (desk_width > 0 && desk_height > 0) {
        SetRect(&screen, 0, 0, (short)desk_width, (short)desk_height);
    } else {
        Platform_GetScreenBounds(&screen);
    }
    short menuBar = 20;
    WindowManagerState* wmState = GetWindowManagerState();
    if (wmState && wmState->menuBarHeight > 0) menuBar = wmState->menuBarHeight;
    const short margin = 3;
    work->left = screen.left + margin;
    work->top = screen.top + menuBar + margin;
    work->right = screen.right - margin;
    work->bottom = screen.bottom - margin;
}

/* Clamp a frame to the work area: shrink if it is too big, then slide it back on screen. */
static void Local_FitFrame(Rect* f, const Rect* work) {
    short w = f->right - f->left, h = f->bottom - f->top;
    short ww = work->right - work->left, wh = work->bottom - work->top;
    if (w > ww) w = ww;
    if (h > wh) h = wh;
    if (f->left + w > work->right) f->left = work->right - w;
    if (f->top + h > work->bottom) f->top = work->bottom - h;
    if (f->left < work->left) f->left = work->left;
    if (f->top < work->top) f->top = work->top;
    f->right = f->left + w;
    f->bottom = f->top + h;
}

static Boolean Local_SameRect(const Rect* a, const Rect* b) {
    return a->left == b->left && a->top == b->top && a->right == b->right && a->bottom == b->bottom;
}

void WM_SetWindowStdStateProc(WindowPtr window, WindowStdStateProc proc) {
    WindowStateData* sd = WM_GetWindowStateData(window);
    if (!sd) return;
    sd->stdProc = proc;
    Local_UpdateStateChecksum(sd);
}

/* How much of a window's frame is chrome: frame size minus content size. */
void WM_GetWindowChromeSize(WindowPtr window, short* dw, short* dh) {
    Rect frame, content;
    Platform_GetWindowFrameRect(window, &frame);
    Platform_GetWindowContentRect(window, &content);
    *dw = (short)((frame.right - frame.left) - (content.right - content.left));
    *dh = (short)((frame.bottom - frame.top) - (content.bottom - content.top));
}

/* Reflow folder contents after any size change (grow and zoom share this). */
static void Local_ReflowAfterResize(WindowPtr theWindow) {
    Boolean isFolderWindow = (theWindow->refCon == 0x4449534b || theWindow->refCon == 0x54525348);  /* 'DISK' or 'TRSH' */
    if (isFolderWindow) {
        extern short FolderWindow_GetViewMode(WindowPtr w);
        extern void FolderWindow_CleanUp(WindowPtr w, Boolean selectedOnly);
        if (FolderWindow_GetViewMode(theWindow) <= 1) {
            FolderWindow_CleanUp(theWindow, false);
        }
    }
}

/*
 * ZoomWindow - toggle between the user's size and the standard size.
 *
 * The direction comes from where the window is now, not from partCode: if the
 * frame is exactly the standard state we last applied, go back to the user
 * state; otherwise remember where we are as the user state and go to standard.
 * That also covers the window having been dragged or resized since - it is
 * then no longer "zoomed" and the next click zooms out again, as on a real Mac.
 *
 * The standard state is the largest reasonable size (the work area) unless the
 * window registered a stdProc - the Finder uses one to fit its icons.
 */
void ZoomWindow(WindowPtr theWindow, short partCode, Boolean front) {
    (void)partCode;
    if (theWindow == NULL) return;

    if (!WM_WindowHasZoomBox(theWindow)) {
        WM_DEBUG("ZoomWindow: Window does not support zooming");
        return;
    }

    WindowStateData* stateData = WM_GetWindowStateData(theWindow);
    if (stateData == NULL) {
        WM_DEBUG("ZoomWindow: Failed to get window state data");
        return;
    }

    Rect cur;
    Platform_GetWindowFrameRect(theWindow, &cur);

    Rect target;
    if (stateData->isZoomed && stateData->hasStdState && Local_SameRect(&cur, &stateData->stdState)) {
        target = stateData->userState;
        stateData->isZoomed = false;
    } else {
        stateData->userState = cur;
        stateData->hasUserState = true;

        Rect work;
        Local_ZoomWorkArea(&work);
        target = cur;
        if (!stateData->stdProc || !stateData->stdProc(theWindow, &work, &target)) {
            target = work;
        }
        Local_FitFrame(&target, &work);

        stateData->stdState = target;
        stateData->hasStdState = true;
        stateData->isZoomed = true;
    }

    if (Platform_IsZoomAnimationEnabled()) {
        Local_AnimateZoom(theWindow, &cur, &target);
    }

    /* MoveWindow positions the frame; SizeWindow takes the content size. */
    short chromeW, chromeH;
    WM_GetWindowChromeSize(theWindow, &chromeW, &chromeH);
    MoveWindow(theWindow, target.left, target.top, false);
    SizeWindow(theWindow, (short)((target.right - target.left) - chromeW),
               (short)((target.bottom - target.top) - chromeH), true);
    Local_ReflowAfterResize(theWindow);

    /* The frame we ended up with is the standard state, whatever rounding the move and size made of the one we asked for:
     * the next click recognises the window as zoomed by comparing against it. */
    if (stateData->isZoomed) Platform_GetWindowFrameRect(theWindow, &stateData->stdState);

    if (front) {
        SelectWindow(theWindow);
    }

    Local_UpdateStateChecksum(stateData);
}

/* ============================================================================
 * Resize State Management
 * ============================================================================ */

static void Local_InitializeResizeState(WindowPtr window, Point startPt, const Rect* bBox) {
    WM_DEBUG("Local_InitializeResizeState: Initializing resize state");

    /* Clear previous state */
    Local_CleanupResizeState();

    /* Initialize resize state */
    g_resizeState.window = window;
    g_resizeState.startPoint = startPt;
    g_resizeState.currentPoint = startPt;
    /* [WM-009] Provenance: IM:Windows p.2-13 */
    g_resizeState.originalBounds = window->port.portRect;
    g_resizeState.currentBounds = window->port.portRect;
    g_resizeState.active = true;
    g_resizeState.hasMoved = false;
    g_resizeState.showFeedback = Platform_IsResizeFeedbackEnabled();

    /* Set size constraints */
    if (bBox) {
        g_resizeState.constraintRect = *bBox;
    } else {
        /* Use default constraints */
        WM_SetRect(&g_resizeState.constraintRect,
                  MIN_RESIZE_WIDTH, MIN_RESIZE_HEIGHT,
                  MAX_RESIZE_WIDTH, MAX_RESIZE_HEIGHT);
    }

    /* Set up snap sizes */
    Local_InitializeSnapSizes(window);

    WM_DEBUG("Local_InitializeResizeState: Resize state initialized");
}

static void Local_CleanupResizeState(void) {
    if (!g_resizeState.active) return;

    WM_DEBUG("Local_CleanupResizeState: Cleaning up resize state");

    /* Clear state */
    memset(&g_resizeState, 0, sizeof(ResizeState));

    WM_DEBUG("Local_CleanupResizeState: Cleanup complete");
}

static void Local_InitializeSnapSizes([[maybe_unused]] WindowPtr window) {
    g_resizeState.snapCount = 0;

    /* Add common snap sizes */
    Local_AddSnapSize(320, 240);   /* Classic small */
    Local_AddSnapSize(640, 480);   /* Classic VGA */
    Local_AddSnapSize(800, 600);   /* Classic SVGA */
    Local_AddSnapSize(1024, 768);  /* Classic XGA */

    /* Add screen-based sizes */
    Rect screenBounds;
    Platform_GetScreenBounds(&screenBounds);
    short screenWidth = screenBounds.right - screenBounds.left;
    short screenHeight = screenBounds.bottom - screenBounds.top;

    Local_AddSnapSize(screenWidth / 2, screenHeight / 2);  /* Quarter screen */
    Local_AddSnapSize(screenWidth * 2 / 3, screenHeight * 2 / 3); /* Two-thirds */
    Local_AddSnapSize(screenWidth - 40, screenHeight - 80); /* Almost full screen */

    WM_DEBUG("Local_InitializeSnapSizes: Added %d snap sizes", g_resizeState.snapCount);
}

static void Local_AddSnapSize(short width, short height) {
    if (g_resizeState.snapCount >= 8) return;

    /* Validate size against constraints */
    if (width >= g_resizeState.constraintRect.left &&
        width <= g_resizeState.constraintRect.right &&
        height >= g_resizeState.constraintRect.top &&
        height <= g_resizeState.constraintRect.bottom) {

        Rect* snapRect = &g_resizeState.snapSizes[g_resizeState.snapCount];
        WM_SetRect(snapRect, 0, 0, width, height);
        g_resizeState.snapCount++;
    }
}

/* ============================================================================
 * Size Calculation and Constraints
 * ============================================================================ */

#if 0 /* Future use - resize feedback system currently unused */
static long Local_CalculateNewSize(Point currentPt) {
    /* Calculate size change from mouse movement */
    short deltaH = currentPt.h - g_resizeState.startPoint.h;
    short deltaV = currentPt.v - g_resizeState.startPoint.v;

    /* Calculate new window size */
    short newWidth = WM_RECT_WIDTH(&g_resizeState.originalBounds) + deltaH;
    short newHeight = WM_RECT_HEIGHT(&g_resizeState.originalBounds) + deltaV;

    /* Apply constraints */
    if (newWidth < g_resizeState.constraintRect.left) {
        newWidth = g_resizeState.constraintRect.left;
    }
    if (newWidth > g_resizeState.constraintRect.right) {
        newWidth = g_resizeState.constraintRect.right;
    }
    if (newHeight < g_resizeState.constraintRect.top) {
        newHeight = g_resizeState.constraintRect.top;
    }
    if (newHeight > g_resizeState.constraintRect.bottom) {
        newHeight = g_resizeState.constraintRect.bottom;
    }

    /* Apply snap sizes if enabled */
    if (Platform_IsSnapToSizeEnabled()) {
        Point snapSize = Local_ApplySnapToSize(newWidth, newHeight);
        newWidth = snapSize.h;
        newHeight = snapSize.v;
    }

    /* Return size as long (width in high word, height in low word) */
    return ((long)newWidth << 16) | (newHeight & 0xFFFF);
}
#endif

#if 0 /* Future use - only used by disabled Local_CalculateNewSize */
static Point Local_ApplySnapToSize(short width, short height) {
    Point result = {width, height};

    /* Check against predefined snap sizes */
    for (int i = 0; i < g_resizeState.snapCount; i++) {
        Rect* snapRect = &g_resizeState.snapSizes[i];
        short snapWidth = WM_RECT_WIDTH(snapRect);
        short snapHeight = WM_RECT_HEIGHT(snapRect);

        if (abs(width - snapWidth) <= RESIZE_SNAP_DISTANCE &&
            abs(height - snapHeight) <= RESIZE_SNAP_DISTANCE) {
            result.h = snapWidth;
            result.v = snapHeight;
            WM_DEBUG("WM_ApplySnapToSize: Snapped to %dx%d", snapWidth, snapHeight);
            break;
        }
    }

    return result;
}
#endif

/* ============================================================================
 * Resize Feedback
 * ============================================================================ */

static void Local_StartResizeFeedback(void) {
    if (!g_resizeState.showFeedback) return;

    WM_DEBUG("WM_StartResizeFeedback: Starting resize feedback");

    /* Show initial size feedback */
    Platform_ShowSizeFeedback(&g_resizeState.originalBounds);
    g_resizeState.currentBounds = g_resizeState.originalBounds;
}

#if 0 /* Future use - resize feedback system currently unused */
static void Local_UpdateResizeFeedback(long newSize) {
    if (!g_resizeState.showFeedback) return;

    short width = (short)(newSize >> 16);
    short height = (short)(newSize & 0xFFFF);

    /* Calculate new window bounds */
    Rect oldBounds = g_resizeState.currentBounds;
    Rect newBounds = g_resizeState.originalBounds;
    newBounds.right = newBounds.left + width;
    newBounds.bottom = newBounds.top + height;

    Platform_UpdateSizeFeedback(&oldBounds, &newBounds);
    g_resizeState.currentBounds = newBounds;
}
#endif

static void Local_EndResizeFeedback(void) {
    if (!g_resizeState.showFeedback) return;

    WM_DEBUG("WM_EndResizeFeedback: Ending resize feedback");
    Platform_HideSizeFeedback(&g_resizeState.currentBounds);
}

/* ============================================================================
 * Window State Management
 * ============================================================================ */

/*
 * Zoom state lives in a small table keyed by window. It used to hang off the
 * window's auxiliary record, but windows are not given one at creation, so the
 * lookup always failed and every call allocated a fresh record: the saved user
 * size and the standard-state hook were lost between clicks, and each call
 * leaked a block. Entries are released when the window goes away
 * (WM_ReleaseWindowStateData, called from CloseWindow/DisposeWindow).
 */
#define MAX_ZOOM_STATES 64
static struct {
    WindowPtr window;
    WindowStateData data;
} g_zoomStates[MAX_ZOOM_STATES];

WindowStateData* WM_GetWindowStateData(WindowPtr window) {
    if (window == NULL) return NULL;

    for (int i = 0; i < MAX_ZOOM_STATES; i++) {
        if (g_zoomStates[i].window == window) return &g_zoomStates[i].data;
    }
    for (int i = 0; i < MAX_ZOOM_STATES; i++) {
        if (g_zoomStates[i].window == NULL) {
            g_zoomStates[i].window = window;
            WindowStateData* sd = &g_zoomStates[i].data;
            memset(sd, 0, sizeof(*sd));
            Platform_GetWindowFrameRect(window, &sd->userState);
            sd->hasUserState = true;
            Local_UpdateStateChecksum(sd);
            return sd;
        }
    }
    return NULL;   /* more than MAX_ZOOM_STATES windows: zoom is simply unavailable */
}

void WM_ReleaseWindowStateData(WindowPtr window) {
    if (window == NULL) return;
    for (int i = 0; i < MAX_ZOOM_STATES; i++) {
        if (g_zoomStates[i].window == window) {
            g_zoomStates[i].window = NULL;
            return;
        }
    }
}

static void WM_UpdateWindowUserState(WindowPtr window) {
    WindowStateData* stateData = WM_GetWindowStateData(window);
    if (stateData == NULL) return;

    /* Update user state only if window is not currently zoomed */
    if (!stateData->isZoomed) {
        /* [WM-009] Provenance: IM:Windows p.2-13 */
        Platform_GetWindowFrameRect(window, &stateData->userState);
        stateData->hasUserState = true;
        Local_UpdateStateChecksum(stateData);
        WM_DEBUG("WM_UpdateWindowUserState: Updated user state");
    }
}

static void Local_UpdateStateChecksum(WindowStateData* stateData) {
    if (stateData == NULL) return;

    stateData->stateChecksum = Local_CalculateStateChecksum(stateData);
}

static long Local_CalculateStateChecksum(WindowStateData* stateData) {
    if (stateData == NULL) return 0;

    /* Simple checksum based on state data */
    /* [WM-018] Window state validation */
    long checksum = 0x12345678; /* Magic number */
    checksum ^= stateData->userState.left;
    checksum ^= stateData->userState.top << 8;
    checksum ^= stateData->userState.right << 16;
    checksum ^= stateData->userState.bottom << 24;
    checksum ^= stateData->isZoomed ? 0xAAAAAAAA : 0x55555555;

    return checksum;
}

/* ============================================================================
 * Zoom Animation
 * ============================================================================ */

static void Local_AnimateZoom([[maybe_unused]] WindowPtr window, const Rect* fromBounds, const Rect* toBounds) {
    if (!Platform_IsZoomAnimationEnabled()) return;

    WM_DEBUG("WM_AnimateZoom: Animating zoom transition");

    /* Calculate animation steps */
    for (int step = 1; step <= ZOOM_ANIMATION_STEPS; step++) {
        Rect currentBounds;
        Local_InterpolateRect(fromBounds, toBounds, step, ZOOM_ANIMATION_STEPS, &currentBounds);

        /* Show animation frame */
        Platform_ShowZoomFrame(&currentBounds);

        /* Delay between frames */
        Platform_WaitTicks(ZOOM_ANIMATION_DELAY / 16);
    }

    /* Hide final animation frame */
    Platform_HideZoomFrame(toBounds);

    WM_DEBUG("WM_AnimateZoom: Zoom animation completed");
}

static void Local_InterpolateRect(const Rect* fromRect, const Rect* toRect,
                              int step, int totalSteps, Rect* result) {
    if (fromRect == NULL || toRect == NULL || result == NULL) return;

    /* Guard against divide-by-zero */
    if (totalSteps <= 0) {
        *result = *toRect;  /* Just use destination rect */
        return;
    }

    /* Linear interpolation between rectangles */
    float ratio = (float)step / (float)totalSteps;

    result->left = fromRect->left + (short)((toRect->left - fromRect->left) * ratio);
    result->top = fromRect->top + (short)((toRect->top - fromRect->top) * ratio);
    result->right = fromRect->right + (short)((toRect->right - fromRect->right) * ratio);
    result->bottom = fromRect->bottom + (short)((toRect->bottom - fromRect->bottom) * ratio);
}

/* ============================================================================
 * Update Event Generation
 * ============================================================================ */

static void Local_GenerateResizeUpdateEvents(WindowPtr window, short oldWidth, short oldHeight,
                                        short newWidth, short newHeight) {
    if (window == NULL || window->updateRgn == NULL) return;

    WM_DEBUG("Local_GenerateResizeUpdateEvents: Generating update events for resize");

    /* Calculate newly exposed areas */
    if (newWidth > oldWidth) {
        /* Right edge exposed */
        Rect rightRect;
        WM_SetRect(&rightRect,
                  (window)->port.portRect.left + oldWidth,
                  (window)->port.portRect.top,
                  (window)->port.portRect.right,
                  (window)->port.portRect.bottom);

        RgnHandle rightRgn = Platform_NewRgn();
        if (rightRgn) {
            Platform_SetRectRgn(rightRgn, &rightRect);
            Platform_UnionRgn(window->updateRgn, rightRgn, window->updateRgn);
            Platform_DisposeRgn(rightRgn);
        }
    }

    if (newHeight > oldHeight) {
        /* Bottom edge exposed */
        Rect bottomRect;
        WM_SetRect(&bottomRect,
                  (window)->port.portRect.left,
                  (window)->port.portRect.top + oldHeight,
                  (window)->port.portRect.left + oldWidth, /* Don't double-count corner */
                  (window)->port.portRect.bottom);

        RgnHandle bottomRgn = Platform_NewRgn();
        if (bottomRgn) {
            Platform_SetRectRgn(bottomRgn, &bottomRect);
            Platform_UnionRgn(window->updateRgn, bottomRgn, window->updateRgn);
            Platform_DisposeRgn(bottomRgn);
        }
    }

    WM_DEBUG("Local_GenerateResizeUpdateEvents: Update events generated");
}

/* Platform functions are in WindowPlatform.c */

/* Size feedback and zoom frame functions moved to WindowPlatform.c */
