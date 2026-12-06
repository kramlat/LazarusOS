#include <stdio.h>

#include "SystemTypes.h"
#include "WindowManager/WindowManager.h"
#include "WindowManager/WindowManagerInternal.h"
#include "WindowManager/WindowRegions.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDraw/ColorQuickDraw.h"
#include "Appearance/Appearance.h"
#include "ControlManager/ControlTypes.h"
#include "SystemTheme.h"
#include "WindowManager/WMLogging.h"
#include "EventManager/EventManager.h"
#include "MemoryMgr/MemoryManager.h"
#include "sys71_stubs.h"

/* Color constants */
#define blackColor 33

/* External functions */
extern void LineTo(short h, short v);
extern void MoveTo(short h, short v);
extern void FrameRect(const Rect* r);
extern void PaintRect(const Rect* r);

/* External globals */
extern QDGlobals qd;
extern void QD_SetScreenPort(void);
extern void EraseRect(const Rect* r);
extern void InsetRect(Rect* r, short dh, short dv);
extern void SetRect(Rect* r, short left, short top, short right, short bottom);
extern Boolean PtInRect(Point pt, const Rect* r);
extern Boolean EqualRect(const Rect* rect1, const Rect* rect2);
extern void UnionRect(const Rect* src1, const Rect* src2, Rect* dstRect);
extern Boolean EmptyRect(const Rect* r);
extern void CopyRgn(RgnHandle srcRgn, RgnHandle dstRgn);
extern void SetRectRgn(RgnHandle rgn, short left, short top, short right, short bottom);
extern void OffsetRgn(RgnHandle rgn, short dh, short dv);
extern void GetPort(GrafPtr* port);
extern void SetPort(GrafPtr port);
extern void ClipRect(const Rect* r);
extern void SetClip(RgnHandle rgn);
extern void GetClip(RgnHandle rgn);
extern RgnHandle NewRgn(void);
extern void DisposeRgn(RgnHandle rgn);
extern void SetOrigin(SInt16 h, SInt16 v);
extern void serial_puts(const char* str);

/* Forward declarations */
static void DumpWindowList(const char* context);
void CheckWindowsNeedingUpdate(void);

/*-----------------------------------------------------------------------*/
/* Window Display Functions                                             */
/*-----------------------------------------------------------------------*/

/* Check windows for update events (called by GetNextEvent) */
void CheckWindowsNeedingUpdate(void) {
    /* PostEvent declared in EventManager.h */
    extern WindowPtr FrontWindow(void);
    extern Boolean EmptyRgn(RgnHandle rgn);

    static int call_count = 0;
    call_count++;

    /* Walk all visible windows and post update events for windows with non-empty updateRgn */
    WindowPtr window = FrontWindow();

    if (call_count <= 10 || (call_count % 500) == 0) {
        WM_LOG_TRACE("CheckWindowsNeedingUpdate: #%d, frontWindow=0x%08x\n", call_count, (unsigned int)window);
    }

    int windowCount = 0;
    while (window) {
        windowCount++;
        Boolean hasUpdateRgn = (window->updateRgn != NULL);
        Boolean isEmpty = hasUpdateRgn ? EmptyRgn(window->updateRgn) : true;

        if (call_count <= 10 || (call_count % 500) == 0) {
            WM_LOG_TRACE("CheckWindowsNeedingUpdate:   Window %d: 0x%08x, visible=%d, updateRgn=0x%08x, empty=%d\n",
                         windowCount, (unsigned int)window, window->visible, (unsigned int)window->updateRgn, isEmpty);
            if (hasUpdateRgn) {
                Region* rgn = *(window->updateRgn);
                WM_LOG_TRACE("CheckWindowsNeedingUpdate:     updateRgn bbox=(%d,%d,%d,%d)\n",
                             rgn->rgnBBox.left, rgn->rgnBBox.top, rgn->rgnBBox.right, rgn->rgnBBox.bottom);
                (void)rgn; /* Used only in WM_LOG_TRACE (debug builds) */
            }
        }
        (void)isEmpty; /* Used only in WM_LOG_TRACE (debug builds) */

        if (window->visible && window->updateRgn && *window->updateRgn && !EmptyRgn(window->updateRgn)) {
            /* Deliberately does NOT post an event here - see
             * WM_FindWindowNeedingUpdate() below and its use in GetNextEvent. */
            WM_LOG_TRACE("CheckWindowsNeedingUpdate: window %p needs update\n", (void*)window);
        }
        window = window->nextWindow;
    }
}

/*
 * WM_FindWindowNeedingUpdate - front-most visible window with a dirty updateRgn.
 *
 * Update events are SYNTHESISED on demand, not queued.
 *
 * This routine used to PostEvent(updateEvt) for every dirty window on every
 * GetNextEvent call. GetNextEvent runs continuously from the main loop and
 * PostEvent does not deduplicate, so a window whose updateRgn stayed dirty
 * filled the 32-entry event queue within microseconds. Once full, PostEvent
 * rejects everything with queueFull - including mouse and keyboard events. The
 * symptom was "update events aren't flowing", which is what the direct
 * FolderWindow_Draw calls scattered around the Window Manager were added to work
 * around, but the damage was wider than that.
 *
 * Classic Mac OS never queues update events either: GetNextEvent reports one
 * when a window has a non-empty updateRgn, and BeginUpdate/EndUpdate clears it.
 * Generating them on demand cannot flood the queue and cannot go stale.
 */
static void WM_AccumulateUpdateRgn(WindowPtr window, RgnHandle rgn);

/*
 * A window used to be skipped for update while anything overlapped it, both
 * here and again in the event dispatcher - one policy written twice, and
 * neither copy could be more precise than a rectangle intersection, so a
 * single pixel of overlap left a window blank until the cover moved away.
 * It stood in for real regions (REGION-001). Regions are real now: EndUpdate
 * copies a window's offscreen buffer to the screen band by band through its
 * visible region, so repainting an overlapped window can only put back pixels
 * that window owns, and there is nothing left to defer.
 */
Boolean WM_IsLiveWindow(WindowPtr w) {
    extern WindowPtr FrontWindow(void);
    int guard = 0;
    for (WindowPtr p = FrontWindow(); p && guard++ < 256; p = p->nextWindow)
        if (p == w) return true;
    return false;
}

WindowPtr WM_FindWindowNeedingUpdate(void) {
    extern WindowPtr FrontWindow(void);
    extern Boolean EmptyRgn(RgnHandle rgn);

    WindowPtr window = FrontWindow();
    int guard = 0;
    while (window && guard++ < 64) {
        if (window->visible && window->updateRgn && *window->updateRgn && !EmptyRgn(window->updateRgn)) {
            return window;
        }
        window = window->nextWindow;
    }
    return NULL;
}

/*
 * WM_AccumulateUpdateRgn - add a region to a window's update region.
 *
 * Unlike InvalRgn/InvalRect this takes the window explicitly rather than
 * inferring it from the current port, because callers that erase a window
 * (PaintOne) do so from the Window Manager port, not the window's own.
 *
 * rgn is in global coordinates, matching contRgn and updateRgn.
 */
static void WM_AccumulateUpdateRgn(WindowPtr window, RgnHandle rgn) {
    extern void UnionRgn(RgnHandle srcRgnA, RgnHandle srcRgnB, RgnHandle dstRgn);

    if (!window || !rgn || !*rgn) return;

    if (!window->updateRgn) {
        window->updateRgn = NewRgn();
        if (!window->updateRgn) return;   /* out of memory - drop the update */
    }

    UnionRgn(window->updateRgn, rgn, window->updateRgn);
}


/* ============================================================================
 * Chrome painting
 *
 * A window's frame, title bar and controls are painted straight into the
 * framebuffer rather than through the window's offscreen buffer, so none of it
 * passed through the clipping that EndUpdate applies to window content. A
 * window repainting its chrome - which happens whenever it is activated or
 * deactivated - drew its frame and title bar over whatever was stacked on top
 * of it. Opening a dialog over a document window deactivated the document,
 * and the document's title bar came back over the dialog.
 *
 * Every chrome pixel now goes through one gate that knows which pixels this
 * window actually owns. The region is the window's structure region minus the
 * structure region of every window in front of it - the same relationship
 * CalcVis computes for content.
 * ============================================================================ */

static RgnHandle gChromeClipRgn = NULL;

/* Compute what is visible of a window's frame. The caller owns the region. */
static void WM_BeginChromeClip(WindowPtr window, AutoRgnHandle* holder) {
    *holder = WM_NewAutoRgn();
    if (!holder->rgn || !window->strucRgn) {
        gChromeClipRgn = NULL;
        return;
    }

    CopyRgn(window->strucRgn, holder->rgn);

    WindowManagerState* wmState = GetWindowManagerState();
    WindowPtr front = wmState ? wmState->windowList : NULL;
    int guard = 0;
    while (front && front != window && guard++ < 64) {
        if (front->visible && front->strucRgn && *(front->strucRgn)) {
            DiffRgn(holder->rgn, front->strucRgn, holder->rgn);
        }
        front = front->nextWindow;
    }

    gChromeClipRgn = holder->rgn;
}

static void WM_EndChromeClip(AutoRgnHandle* holder) {
    gChromeClipRgn = NULL;
    WM_DisposeAutoRgn(holder);
}

/* Paint one pixel of window chrome, if this window owns it. */
static uint32_t* gChromeBuf;                 /* when set, chrome pixels go to this off-screen image instead of the screen */
static int gChromeBufW, gChromeBufH;

static void WM_ChromePixel(int x, int y, uint32_t colour) {
    if (Appearance_IsMonochrome()) colour = Appearance_MonoPixel(colour, x, y);
    if (gChromeBuf) {                        /* off-screen: x, y are relative to the image, and nothing is in front of it */
        if (x >= 0 && y >= 0 && x < gChromeBufW && y < gChromeBufH) gChromeBuf[y * gChromeBufW + x] = colour;
        return;
    }
    extern void* framebuffer;
    extern uint32_t desk_width, desk_height, fb_pitch;

    if (!framebuffer) return;
    if (x < 0 || y < 0 || x >= (int)desk_width || y >= (int)desk_height) return;

    if (gChromeClipRgn) {
        Point pt;
        pt.h = (short)x;
        pt.v = (short)y;
        if (!PtInRgn(pt, gChromeClipRgn)) return;
    }

    ((uint32_t*)framebuffer)[y * (int)(fb_pitch / 4) + x] = colour;
}


/* Internal helper to draw window frame */
/* Zinc window frame palette (sampled from the supplied frame art). The geometry is
 * still the System 7 window's; the zinc look is its colours and bevel for now. */
#define ZINC_OUTLINE    0xFF6D6D6Du   /* frame outline, box borders, grow lines */
#define ZINC_BODY       0xFFD9D9D9u   /* title bar body, box faces */
#define ZINC_BAR        0xFF828282u   /* the bars either side of the title */
#define ZINC_BAR_TOP    0xFF9A9A9Au   /* lighter edge above the bar */
#define ZINC_BAR_BOTTOM 0xFFA4A4A4u   /* lighter edge below the bar */
#define ZINC_EDGE       0xFF7A7A7Au   /* inner bevel line */
#define ZINC_ACCENT       0xFF7E43FFu /* the accent (purple; Platinum's is red): a modal dialog's title bar */
#define ZINC_ACCENT_LIGHT 0xFFA582FFu
#define ZINC_ACCENT_DARK  0xFF4B22B8u
#define ZINC_ACCENT_EDGE  0xFF5B2DCCu

#define ZF_ARRAYS 1
#include "WindowManager/zinc_frame.h"

/* ============================================================================
 * The Zinc window frame, drawn from the supplied art (see scripts/gen_zinc_frame.pl)
 *
 * Any window size is built from the art's pieces: the top-left corner (with the close box), the stripe column
 * repeated across the title bar, the top-right corner (shade and zoom boxes), the left and right border columns
 * repeated down the sides, the bottom edge repeated along the bottom, and the bottom-right corner with the resize
 * box. A window that is not in front has no title-bar buttons and a flat title bar, and its resize box is drawn in
 * black and white without its grooves.
 * ========================================================================== */
static uint32_t ZF_Grey(uint8_t g) { return 0xFF000000u | ((uint32_t)g << 16) | ((uint32_t)g << 8) | g; }

/* does this kind of window have the zinc frame? (modal dialog boxes are plain boxes) */
static Boolean ZF_HasFrame(WindowPtr window) {
    return !(window->windowProcID == dBoxProc || window->windowProcID == plainDBox || window->windowProcID == altDBoxProc);
}

/* One pixel of the resize-box corner. An unfocused window's is black and white and has no grooves: the box's border in
 * black, everything inside it white. */
static uint8_t ZF_CornerGrey(Boolean active, int x, int y) {
    uint8_t g = ZF_BR[y][x];
    if (active) return g;
    Boolean inside = (x >= 3 && x <= ZF_BR_W - 3 && y >= 2 && y <= ZF_BR_H - 4);
    return inside ? 0xFF : (g < 0xA0 ? 0x00 : 0xFF);
}

/* the bottom-right corner: with the resize box, or (for a window that has none) just the border turning the corner */
static void ZF_DrawCorner(const Rect* f, Boolean active, Boolean grow) {
    int W = f->right - f->left, H = f->bottom - f->top;
    if (!grow) {                                              /* the last six columns and rows of the art's corner */
        for (int y = 0; y < ZF_BOTTOM; y++)
            for (int x = 0; x < ZF_RIGHT; x++)
                WM_ChromePixel(f->left + W - ZF_RIGHT + x, f->top + H - ZF_BOTTOM + y, ZF_Grey(ZF_BR[ZF_BR_H - ZF_BOTTOM + y][ZF_BR_W - ZF_RIGHT + x]));
        return;
    }
    for (int y = 0; y < ZF_BR_H; y++)
        for (int x = 0; x < ZF_BR_W; x++)
            WM_ChromePixel(f->left + W - ZF_BR_W + x, f->top + H - ZF_BR_H + y, ZF_Grey(ZF_CornerGrey(active, x, y)));
}

/* Draw the whole frame of a window with the zinc look. gapL/gapR (frame-relative, 0 = none) leave the title's room
 * clear of stripes. */
static void ZF_DrawFrame(WindowPtr window, const Rect* f, int gapL, int gapR) {
    int W = f->right - f->left, H = f->bottom - f->top;
    Boolean active = window->hilited;
    Boolean hasClose = window->goAwayFlag, hasZoom = window->spareFlag;
    Boolean grow = (window->windowKind >= 0) && !WindowShade_IsShaded(window) && H >= ZF_BR_H + ZF_TOP;
    if (W < ZF_TL_W + ZF_TR_W + 8) return;                    /* narrower than the art's two corners: nothing sensible to draw */

    /* the sides */
    for (int y = ZF_TOP; y < H - ZF_BOTTOM; y++) {
        for (int x = 0; x < ZF_LEFT; x++)  WM_ChromePixel(f->left + x, f->top + y, ZF_Grey(ZF_L[x]));
        for (int x = 0; x < ZF_RIGHT; x++) WM_ChromePixel(f->left + W - ZF_RIGHT + x, f->top + y, ZF_Grey(ZF_R[x]));
    }

    /* the title bar */
    for (int y = 0; y < ZF_TOP; y++) {
        for (int x = 0; x < W; x++) {
            uint8_t g;
            if (x < ZF_TL_W)               g = ZF_TL[y][x];
            else if (x >= W - ZF_TR_W)     g = ZF_TR[y][x - (W - ZF_TR_W)];
            else                           g = ZF_TS[y];
            Boolean inBar = (y >= 3 && y <= 15);               /* the rows the stripes and the boxes live in */
            if (inBar) {
                int closeL = ZF_CLOSE_X, closeR = ZF_CLOSE_X + ZF_BOX;
                int shadeL = W - ZF_SHADE_FROM_RIGHT, zoomL = W - ZF_ZOOM_FROM_RIGHT;
                Boolean inClose = x >= closeL && x < closeR;
                Boolean inShadeZoom = (x >= shadeL && x < shadeL + ZF_BOX) || (x >= zoomL && x < zoomL + ZF_BOX);
                if (!active && x >= 4 && x < W - 4) g = 0xD9;                            /* no stripes, no buttons */
                else if (active && ((inClose && !hasClose) || (inShadeZoom && !hasZoom))) g = 0xD9;
                else if (active && gapR > gapL && x >= gapL && x < gapR) g = (x == gapL && y >= 4 && y <= 13) ? 0xA7 : 0xD9;   /* room for the title */
            }
            WM_ChromePixel(f->left + x, f->top + y, ZF_Grey(g));
        }
    }

    /* the bottom */
    for (int y = 0; y < ZF_BOTTOM; y++) {
        for (int x = 0; x < ZF_LEFT; x++) WM_ChromePixel(f->left + x, f->top + H - ZF_BOTTOM + y, ZF_Grey(ZF_BL[y][x]));
        for (int x = ZF_LEFT; x < W - ZF_RIGHT; x++) WM_ChromePixel(f->left + x, f->top + H - ZF_BOTTOM + y, ZF_Grey(ZF_BM[y]));
    }
    ZF_DrawCorner(f, active, grow);
}

/* The window's image at a different size, composed off-screen from its image at the old size (LiveDrag.c): the zinc frame is
 * drawn fresh at the new size into `out`, the title's pixels are carried over to its new centre, and the content is the old
 * content cropped to the new size (white where the window has grown), without the old scroll bars' place. */
void WM_ComposeResizeImage(WindowPtr w, const uint32_t* old, int ow, int oh, uint32_t* out, int nw, int nh) {
    if (!w || !old || !out || nw < ZF_TL_W + ZF_TR_W + 8 || nh < ZF_TOP + ZF_BOTTOM + 1) return;
    for (int i = 0; i < nw * nh; i++) out[i] = 0xFFFFFFFFu;

    /* where the title is, in each size (as DrawWindowFrame_Unclipped lays it out) */
    int tw = 0, oldL = 0, newL = 0, gapL = 0, gapR = 0;
    if (w->titleHandle && *w->titleHandle) {
        extern short StringWidth(ConstStr255Param str);
        extern void TextFace(short face);
        GrafPtr save, wm; extern void GetWMgrPort(GrafPtr* port); GetPort(&save); GetWMgrPort(&wm); SetPort(wm);
        HLock((Handle)w->titleHandle);
        unsigned char* t = (unsigned char*)*w->titleHandle;
        if (t[0] > 0 && t[0] < 128) {
            TextFace(w->hilited ? 1 : 0);
            tw = StringWidth(t);
            oldL = (ZF_TL_W + (ow - ZF_TR_W)) / 2 - tw / 2; if (oldL < ZF_TL_W + 5) oldL = ZF_TL_W + 5;
            newL = (ZF_TL_W + (nw - ZF_TR_W)) / 2 - tw / 2; if (newL < ZF_TL_W + 5) newL = ZF_TL_W + 5;
            gapL = newL - 4; gapR = newL + tw + 3;
            if (gapR > nw - ZF_TR_W) gapR = nw - ZF_TR_W;
            if (gapL < ZF_TL_W) gapL = ZF_TL_W;
        }
        HUnlock((Handle)w->titleHandle);
        SetPort(save);
    }

    /* the frame, drawn off-screen */
    gChromeBuf = out; gChromeBufW = nw; gChromeBufH = nh;
    Rect f = { 0, 0, (short)nh, (short)nw };
    ZF_DrawFrame(w, &f, gapL, gapR);
    gChromeBuf = NULL;

    /* the title's pixels, from the old image to the new place */
    for (int y = 3; y <= 16; y++)
        for (int x = 0; x < tw + 8; x++) {
            int ox = oldL - 4 + x, nx = newL - 4 + x;
            if (ox >= 0 && ox < ow && nx >= 0 && nx < nw && y < oh && y < nh && tw) out[y * nw + nx] = old[y * ow + ox];
        }

    /* the content: the old content's top-left, minus the strip scroll bars and the resize box used */
    int oc_w = ow - ZF_LEFT - ZF_RIGHT, oc_h = oh - ZF_TOP - ZF_BOTTOM;
    int nc_w = nw - ZF_LEFT - ZF_RIGHT, nc_h = nh - ZF_TOP - ZF_BOTTOM;
    int cw = (oc_w < nc_w ? oc_w : nc_w) - 21, ch = (oc_h < nc_h ? oc_h : nc_h) - 19;
    for (int y = 0; y < ch; y++)
        for (int x = 0; x < cw; x++)
            out[(ZF_TOP + y) * nw + ZF_LEFT + x] = old[(ZF_TOP + y) * ow + ZF_LEFT + x];
}

static void DrawWindowFrame(WindowPtr window);

/* Internal helper to draw window controls */
static void DrawWindowControls(WindowPtr window);

/* A window's blank content: white, except a modal dialog's, which is slate grey. */
static void FillWindowContent(WindowPtr window, RgnHandle rgn) {
    extern void RGBForeColor(const RGBColor*); extern void PaintRgn(RgnHandle);
    short p = window->windowProcID;
    if (p == dBoxProc || p == plainDBox || p == altDBoxProc || p == movableDBoxProc) {
        const RGBColor slate = {0x7070, 0x8080, 0x9090};
        RGBForeColor(&slate); PaintRgn(rgn); ForeColor(blackColor);
    } else FillRgn(rgn, &qd.white);
}

void PaintOne(WindowPtr window, RgnHandle clobberedRgn) {
    WM_LOG_TRACE("PaintOne: ENTRY, window=%p, visible=%d\n", window, window ? window->visible : -1);

    if (!window || !window->visible) {
        WM_LOG_TRACE("PaintOne: Early return\n");
        return;
    }

    WM_DEBUG("PaintOne: Painting window");
    WM_LOG_TRACE("PaintOne: About to GetPort/SetPort\n");

    /* Save current port */
    extern void GetWMgrPort(GrafPtr* port);
    GrafPtr savePort, wmgrPort;
    GetPort(&savePort);
    GetWMgrPort(&wmgrPort);

    /* CRITICAL: Fill window with white in WMgrPort using GLOBAL strucRgn coordinates
     * This ensures we always fill the correct screen position regardless of port state */
    SetPort(wmgrPort);
    WM_LOG_TRACE("PaintOne: Switched to WMgr port for backfill\n");

    /* Reset clip in WMgr port */
    extern void SetRectRgn(RgnHandle rgn, short left, short top, short right, short bottom);
    AutoRgnHandle fullClipWMgr = WM_NewAutoRgn();
    if (fullClipWMgr.rgn) {
        SetRectRgn(fullClipWMgr.rgn, -32768, -32768, 32767, 32767);
        SetClip(fullClipWMgr.rgn);
    }
    WM_DisposeAutoRgn(&fullClipWMgr);

    /* CRITICAL: Fill content region with white background BEFORE drawing chrome
     * This prevents garbage/dotted patterns from appearing in the window content area
     * The application will draw over this white background when handling update events
     *
     * EXCEPTION: Skip filling windows with refCon=0 (desktop background window)
     * as filling it with white would erase desktop icons.
     *
     * NOTE: The refCon=0 check works because the desktop window is a special singleton
     * created with NewWindow(nil,...,0), using refCon to distinguish it from regular windows.
     * This is a standard Mac OS pattern; refCon values are application-specific window identifiers. */
    extern void serial_puts(const char* str);
    static char dbgbuf[256];
    static int fill_log = 0;

    if (window->contRgn && *(window->contRgn)) {
        Region* rgn = *(window->contRgn);
        if (fill_log < 10) {
            snprintf(dbgbuf, sizeof(dbgbuf), "[PAINTONE] window=%p refCon=0x%08x fill=%d strucRgn=(%d,%d,%d,%d) contRgn=(%d,%d,%d,%d)\n",
                   window, (unsigned int)window->refCon, (window->refCon != 0),
                   (*(window->strucRgn))->rgnBBox.left, (*(window->strucRgn))->rgnBBox.top,
                   (*(window->strucRgn))->rgnBBox.right, (*(window->strucRgn))->rgnBBox.bottom,
                   rgn->rgnBBox.left, rgn->rgnBBox.top,
                   rgn->rgnBBox.right, rgn->rgnBBox.bottom);
            serial_puts(dbgbuf);
            fill_log++;
        }

        /* Don't fill the desktop background window (refCon=0) */
        if (window->refCon != 0) {
            extern void FillRgn(RgnHandle rgn, const Pattern* pat);
            extern QDGlobals qd;

            if (window->refCon == 0x4449534b && window->contRgn && *(window->contRgn)) {
                extern void serial_puts(const char *str);
                extern int snprintf(char* buf, size_t size, const char* fmt, ...);
                char filldbg[256];
                /* Use pointer to avoid struct assignment on ARM64 */
                Rect* fillBBoxPtr = &((*(window->contRgn))->rgnBBox);
                snprintf(filldbg, sizeof(filldbg), "[FILLRGN] DISK: About to fill region bbox=(%d,%d,%d,%d)\n",
                        fillBBoxPtr->left, fillBBoxPtr->top, fillBBoxPtr->right, fillBBoxPtr->bottom);
                serial_puts(filldbg);

                /* Log the current port state when filling */
                extern QDGlobals qd;
                GrafPtr currentPort = qd.thePort;
                if (currentPort) {
                    extern void* framebuffer;
                    uint8_t* fbStart = (uint8_t*)framebuffer;
                    uint8_t* baseAddr = (uint8_t*)currentPort->portBits.baseAddr;
                    int offset = baseAddr - fbStart;
                    snprintf(dbgbuf, sizeof(dbgbuf), "[FILLRGN] Port state: baseAddr=%p (offset=%d from fb), portRect=(%d,%d,%d,%d)\n",
                            currentPort->portBits.baseAddr, offset,
                            currentPort->portRect.left, currentPort->portRect.top,
                            currentPort->portRect.right, currentPort->portRect.bottom);
                    serial_puts(dbgbuf);
                }
            }

            /* OPTIMIZATION: Use dirty region to only fill/erase necessary areas
             * If clobberedRgn is provided, intersect with window content region to minimize fill operations.
             * This reduces framebuffer writes for incremental updates. */
            RgnHandle erasedRgn = NULL;
            AutoRgnHandle dirtyContent = { NULL, false };

            if (clobberedRgn && *clobberedRgn) {
                /* Calculate intersection of clobbered region with content region */
                extern void SectRgn(RgnHandle srcRgnA, RgnHandle srcRgnB, RgnHandle dstRgn);
                dirtyContent = WM_NewAutoRgn();
                if (dirtyContent.rgn) {
                    SectRgn(clobberedRgn, window->contRgn, dirtyContent.rgn);
                    if (dirtyContent.rgn && *(dirtyContent.rgn)) {
                        FillWindowContent(window, dirtyContent.rgn);
                        erasedRgn = dirtyContent.rgn;
                    }
                } else {
                    /* Fallback: if dirty region calculation fails, fill entire content region */
                    FillWindowContent(window, window->contRgn);
                    erasedRgn = window->contRgn;
                }
            } else {
                /* No dirty region provided, fill entire content region */
                FillWindowContent(window, window->contRgn);
                erasedRgn = window->contRgn;
            }

            /* The content we just erased is the application's to redraw, so it
             * has to go into the window's update region. Without this the erase
             * is silently destructive and whether content survives depends on
             * pure ordering: if PaintOne runs before the app's draw the content
             * appears, if it runs after, the window is left permanently blank.
             *
             * Both orderings occur in practice. Booting with a USB tablet
             * attached paints the Finder window before PaintOne and looks fine;
             * booting with only a PS/2 mouse and no input paints it after, and
             * the Macintosh HD window stays blank forever (REDRAW-004) - which
             * is what users see on real hardware.
             *
             * Note this over-invalidates: with regions still being rectangles
             * (REGION-001) the union is a bounding box, so we may repaint more
             * than was erased. That is safe - it costs a redraw, never content.
             * EndUpdate empties updateRgn, so this cannot loop.
             *
             * The damage is always recorded here; whether it is safe to repaint
             * yet is decided at service time in WM_FindWindowNeedingUpdate,
             * which defers windows that something is stacked on top of. */
            WM_AccumulateUpdateRgn(window, erasedRgn);
            WM_DisposeAutoRgn(&dirtyContent);
        }
    }

    /* NOW draw chrome on top of backfill */
    WM_LOG_TRACE("PaintOne: Drawing window chrome\n");
    WM_LOG_TRACE("PaintOne: About to call DrawWindowFrame, window=%p\n", window);
    DrawWindowFrame(window);
    WM_LOG_TRACE("PaintOne: DrawWindowFrame returned\n");
    DrawWindowControls(window);
    WM_LOG_TRACE("PaintOne: DrawWindowControls returned\n");

    /* Test content drawing temporarily disabled until Font Manager is linked */
    WM_LOG_TRACE("[TEXT] Text drawing disabled - Font Manager not linked\n");

    /* Window Manager draws chrome only - content is application's job */
    /* Application must draw content via BeginUpdate/EndUpdate in update event handler */

    SetPort(savePort);
    WM_LOG_TRACE("PaintOne: EXIT\n");
}

void PaintBehind(WindowPtr startWindow, RgnHandle clobberedRgn) {
    WindowManagerState* wmState = GetWindowManagerState();
    if (!wmState) return;

    WM_LOG_TRACE("[PaintBehind] Starting, startWindow=%p\n", startWindow);
    DumpWindowList("PaintBehind - START");

    /* Build list of windows in reverse order (back to front) */
    #define MAX_WINDOWS 32
    WindowPtr windows[MAX_WINDOWS];
    int count = 0;

    /* DEFENSIVE: Track visited windows to detect circular lists */
    WindowPtr visited[MAX_WINDOWS];
    int visitedCount = 0;

    /* Find start position */
    WindowPtr window = startWindow;
    if (!window) {
        window = wmState->windowList;
    }

    /* Collect visible windows */
    while (window && count < MAX_WINDOWS) {
        /* DEFENSIVE: Check for circular list by detecting revisited windows */
        for (int i = 0; i < visitedCount; i++) {
            if (visited[i] == window) {
                WM_LOG_TRACE("[PaintBehind] ERROR: Circular list detected at window %p! Breaking loop.\n", window);
                goto paint_windows;  /* Break out and paint what we have */
            }
        }

        if (visitedCount < MAX_WINDOWS) {
            visited[visitedCount++] = window;
        }

        if (window->visible) {
            windows[count++] = window;
        }
        window = window->nextWindow;
    }

paint_windows:

    /* Paint each window COMPLETELY (chrome + content) from BACK to FRONT
     * This ensures background windows never overdraw foreground windows */

    for (int i = count - 1; i >= 0; i--) {
        WindowPtr w = windows[i];

        /* Phase 1: Paint chrome */
        WM_LOG_TRACE("[PaintBehind] Painting chrome for window %p (index %d of %d)\n", w, i, count);
        {
            char logBuf[160];
            snprintf(logBuf, sizeof(logBuf), "[PaintBehind] Painting window=%p refCon=%p index=%d\n",
                     w, (void*)(intptr_t)w->refCon, i);
            serial_puts(logBuf);
        }
        PaintOne(w, clobberedRgn);

        /* Phase 2: Paint content with proper clipping */
        if (w->contRgn) {
            WM_LOG_TRACE("[PaintBehind] Painting content for window %p\n", w);
            extern void InvalRgn(RgnHandle badRgn);
            GrafPtr savePort;
            GetPort(&savePort);
            SetPort((GrafPtr)w);

            /* CRITICAL: Calculate visible region and clip to it to prevent overdraw!
             *
             * COPY visRgn into clipRgn - do not ALIAS the handles. This is the
             * same defect that was already found and fixed further down this
             * file (see the CopyRgn(window->contRgn, window->port.clipRgn) call
             * and its comment): assigning the handle leaves two owners for one
             * region, so a later ClipRect() writes through clipRgn and silently
             * destroys visRgn, while CalcVis() writing visRgn silently changes
             * the active clip. Whichever handle is disposed first leaves the
             * other dangling, and the freed block then reads back as the
             * allocator's poison - which is exactly what showed up during a
             * resize as portRect (-12851,-12851,-21589,-21589), i.e. 0xCDCD and
             * 0xABAB, the padding fill and the canary byte. */
            CalcVis(w);
            if (w->visRgn && *w->visRgn && w->port.clipRgn && *w->port.clipRgn) {
                CopyRgn(w->visRgn, w->port.clipRgn);
            }

            /* Marking the content dirty is all that is needed. The direct
             * FolderWindow_Draw call that used to follow was a workaround for
             * update events not being delivered; that is fixed (they are now
             * synthesised in GetNextEvent rather than posted into a queue they
             * overflowed), so the update event repaints this. Redrawing content
             * from inside a chrome-painting routine is also what let repaints
             * from different callers disagree - see ARCH-001. */
            InvalRgn(w->contRgn);

            SetPort(savePort);

            /* NOTE: Removed second PaintOne call - it was causing double rendering
             * The chrome is already drawn in Phase 1, and QuickDraw will preserve it
             * since we set proper clipRgn during content drawing */
        }
    }

    WM_LOG_TRACE("[PaintBehind] Complete, painted %d windows back-to-front\n", count);
}

void CalcVis(WindowPtr window) {
    if (!window) return;

    WM_DEBUG("CalcVis: Calculating visible region");

    /* Start with the window's content region */
    if (window->contRgn && window->visRgn) {
        CopyRgn(window->contRgn, window->visRgn);

        /* Subtract regions of windows in front */
        WindowManagerState* wmState = GetWindowManagerState();
        if (!wmState) return;

        WindowPtr frontWindow = wmState->windowList;
        while (frontWindow && frontWindow != window) {
            if (frontWindow->visible && frontWindow->strucRgn) {
                /* Subtract the structure region of windows in front to prevent overdraw */
                DiffRgn(window->visRgn, frontWindow->strucRgn, window->visRgn);
            }
            frontWindow = frontWindow->nextWindow;
        }
    }
}

void CalcVisBehind(WindowPtr startWindow, RgnHandle clobberedRgn) {
    WindowManagerState* wmState = GetWindowManagerState();
    if (!wmState) return;

    WM_DEBUG("CalcVisBehind: Recalculating visible regions");

    /* Find start position in window list */
    WindowPtr window = startWindow;
    if (!window) {
        window = wmState->windowList;
    }

    /* Recalculate visible regions for all windows */
    while (window) {
        CalcVis(window);
        window = window->nextWindow;
    }
}

void ClipAbove(WindowPtr window) {
    if (!window) return;

    WM_DEBUG("ClipAbove: Setting clip region");

    /* Create a region that excludes all windows above this one */
    AutoRgnHandle clipRgn = WM_NewAutoRgn();
    if (clipRgn.rgn) {
        /* Start with full screen */
        SetRectRgn(clipRgn.rgn, 0, 0, 1024, 768);

        /* Subtract regions of windows in front */
        WindowPtr frontWindow = FrontWindow();
        while (frontWindow && frontWindow != window) {
            if (frontWindow->visible && frontWindow->strucRgn) {
                /* Would subtract frontWindow->strucRgn from clipRgn.rgn */
                /* For now, simplified implementation */
            }
            frontWindow = frontWindow->nextWindow;
        }

        SetClip(clipRgn.rgn);
    }
    WM_DisposeAutoRgn(&clipRgn);
}

void SaveOld(WindowPtr window) {
    if (!window) return;

    WM_DEBUG("SaveOld: Saving window bits");

    /* Save the bits behind the window */
    /* This would typically copy screen bits to an offscreen buffer */
    /* For now, simplified implementation */
}

void DrawNew(WindowPtr window, Boolean update) {
    if (!window) return;
    WM_LOG_TRACE("DrawNew: ENTRY, window=%p\n", window);

    WM_DEBUG("DrawNew: Drawing window");

    /* Save current port */
    extern void GetWMgrPort(GrafPtr* port);
    GrafPtr savePort, wmgrPort;
    GetPort(&savePort);
    GetWMgrPort(&wmgrPort);

    /* Draw chrome in WMgr port */
    SetPort(wmgrPort);
    WM_LOG_TRACE("DrawNew: Drawing frame\n");
    DrawWindowFrame(window);
    DrawWindowControls(window);

    /* Switch to window port for content */
    SetPort((GrafPtr)window);

    if (update && window->updateRgn) {
        /* Only draw the update region */
        SetClip(window->updateRgn);
    }

    /* Content backfill is handled by application (Finder) draw code, not here */
    WM_LOG_TRACE("DrawNew: Content backfill handled by application draw code\n");

    SetPort(savePort);
    WM_LOG_TRACE("DrawNew: EXIT\n");
}

static void DrawWindowFrame_Unclipped(WindowPtr window);

/*
 * WM_RedrawWindowChrome - repaint a window's frame, title bar and controls.
 *
 * The title is part of the chrome, and chrome is painted by its own path
 * rather than through the content update region. SetWTitle used to call
 * InvalRect and expect that to bring the new title up, which it never could:
 * an update event repaints content, and the rectangle it invalidated was
 * computed from portRect and so was the top of the content area rather than
 * the title bar at all. Renaming a document left the old name on screen.
 */
void WM_RedrawWindowChrome(WindowPtr window)
{
    if (!window || !window->visible) return;
    DrawWindowFrame(window);
    DrawWindowControls(window);
}

/* Paint this window's chrome, limited to the pixels it actually owns. */
static void DrawWindowFrame(WindowPtr window) {
    AutoRgnHandle chromeClip;

    if (!window || !window->visible) return;

    WM_BeginChromeClip(window, &chromeClip);
    DrawWindowFrame_Unclipped(window);
    WM_EndChromeClip(&chromeClip);
}

static void DrawWindowFrame_Unclipped(WindowPtr window) {
    if (!window || !window->visible || !window->strucRgn || !*window->strucRgn) return;

    GrafPtr savePort, wmgrPort;
    extern void GetWMgrPort(GrafPtr* port);
    GetPort(&savePort);
    GetWMgrPort(&wmgrPort);
    SetPort(wmgrPort);
    PenNormal();

    Rect frame = (*window->strucRgn)->rgnBBox;

    if (!ZF_HasFrame(window)) {
        /* A modal dialog box is a plain box: a one-pixel outline and a two-pixel shadow on the right and bottom. With the
         * Appearance Manager it also has a blank title bar, and the outline and shadow take the accent colour (purple;
         * Platinum's is red) while the dialog is in front. */
        Boolean accent = WM_DialogHasTitleBar(window->windowProcID) && window->hilited;
        uint32_t line = accent ? ZINC_ACCENT_DARK : ZINC_OUTLINE, edge = accent ? ZINC_ACCENT_EDGE : ZINC_EDGE;
        for (int x = frame.left; x < frame.right; x++) { WM_ChromePixel(x, frame.top, line); WM_ChromePixel(x, frame.bottom - 1, line); }
        for (int y = frame.top; y < frame.bottom; y++) { WM_ChromePixel(frame.left, y, line); WM_ChromePixel(frame.right - 1, y, line); }
        for (int y = frame.top + 1; y < frame.bottom - 1; y++)
            for (int dx = 1; dx <= 2; dx++) WM_ChromePixel(frame.right - 1 - dx, y, edge);
        for (int dy = 1; dy <= 2; dy++)
            for (int x = frame.left + 1; x < frame.right - 3; x++) WM_ChromePixel(x, frame.bottom - 1 - dy, edge);
        /* The accent: a one-pixel white stripe just inside the shadow along the bottom of every dialog that cannot be resized
         * (modal ones above all). It began as an accident of the content fill and the user adopted it as part of the look. */
        for (int x = frame.left + 1; x < frame.right - 3; x++) WM_ChromePixel(x, frame.bottom - 4, 0xFFFFFFFFu);
        if (WM_DialogHasTitleBar(window->windowProcID)) {
            int barBottom = frame.top + ZF_TOP - 1;                         /* the bar's separator row, just above the content */
            if (window->contRgn && *window->contRgn && (*window->contRgn)->rgnBBox.top - 1 > barBottom)
                barBottom = (*window->contRgn)->rgnBBox.top - 1;        /* the content may start lower than the nominal bar: no gap between them */
            for (int y = frame.top + 1; y < barBottom; y++)
                for (int x = frame.left + 1; x < frame.right - 1; x++) {
                    uint32_t c = !window->hilited ? ZINC_BODY : (y == frame.top + 1 ? ZINC_ACCENT_LIGHT : ZINC_ACCENT);
                    WM_ChromePixel(x, y, c);
                }
            for (int x = frame.left; x < frame.right; x++) WM_ChromePixel(x, barBottom, accent ? ZINC_ACCENT_DARK : ZINC_OUTLINE);
            /* The content's drawing origin sits a couple of rows below the bar, and the slate fill follows the origin: close
             * the strip between them with slate. (The white stripe the same offset leaves at the bottom is kept: an accent.) */
            for (int y = barBottom + 1; y < window->port.portBits.bounds.top; y++)
                for (int x = frame.left + 1; x < frame.right - 3; x++) WM_ChromePixel(x, y, 0xFF708090);
        }
        SetPort(savePort);
        return;
    }

    /* The title, bold when the window is in front. It sits centred between the close box and the shade box, with the
     * stripes stopping short of it (the art leaves four pixels, then a one-pixel cap). */
    int W = frame.right - frame.left;
    unsigned char* titleStr = NULL; short textWidth = 0; short textLeft = 0;
    Boolean haveTitle = (window->titleHandle && *window->titleHandle);
    if (haveTitle) {
        extern short StringWidth(ConstStr255Param str);
        extern void TextFace(short face);
        HLock((Handle)window->titleHandle);
        titleStr = (unsigned char*)*window->titleHandle;
        if (titleStr[0] == 0 || titleStr[0] >= 128) haveTitle = false;
        else {
            TextFace(window->hilited ? 1 : 0);
            textWidth = StringWidth(titleStr);
            int stripeL = ZF_TL_W, stripeR = W - ZF_TR_W;                 /* the stripe region */
            textLeft = (short)(frame.left + (stripeL + stripeR) / 2 - textWidth / 2);
            if (textLeft < frame.left + stripeL + 5) textLeft = (short)(frame.left + stripeL + 5);
        }
    }
    int gapL = 0, gapR = 0;
    if (haveTitle) { gapL = textLeft - frame.left - 4; gapR = textLeft - frame.left + textWidth + 3; if (gapR > W - ZF_TR_W) gapR = W - ZF_TR_W; if (gapL < ZF_TL_W) gapL = ZF_TL_W; }

    ZF_DrawFrame(window, &frame, gapL, gapR);

    if (haveTitle) {
        extern void TextFace(short face);
        if (window->hilited) { PenPat(&qd.black); ForeColor(blackColor); }
        else                 { PenPat(&qd.gray);  ForeColor(8); }          /* a window behind has a grey title */
        MoveTo(textLeft, (short)(frame.top + 14));
        DrawString(titleStr);
        PenPat(&qd.black); ForeColor(blackColor);
    }
    if (window->titleHandle && *window->titleHandle) HUnlock((Handle)window->titleHandle);

    SetPort(savePort);
}

static void DrawWindowControls_Unclipped(WindowPtr window);

/* Paint this window's chrome, limited to the pixels it actually owns. */
static void DrawWindowControls(WindowPtr window) {
    AutoRgnHandle chromeClip;

    if (!window || !window->visible) return;

    WM_BeginChromeClip(window, &chromeClip);
    DrawWindowControls_Unclipped(window);
    WM_EndChromeClip(&chromeClip);
}

static void DrawWindowControls_Unclipped(WindowPtr window) {
    extern void uart_flush(void);
    serial_puts("[CONTROLS] enter\n");
    uart_flush();
    if (!window || !window->visible) return;

    serial_puts("[CONTROLS] visible check passed\n");
    uart_flush();

    /* Set up WMgr port for global coordinate drawing */
    extern void GetWMgrPort(GrafPtr* port);
    GrafPtr savePort, wmgrPort;
    GetPort(&savePort);
    GetWMgrPort(&wmgrPort);
    SetPort(wmgrPort);
    serial_puts("[CONTROLS] port setup\n");
    uart_flush();

    /* Set up pen for drawing black controls */
    extern void PenNormal(void);
    extern void PenSize(short width, short height);
    static const Pattern blackPat = {{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}};
    serial_puts("[CONTROLS] pen calls\n");
    uart_flush();
    PenNormal();
    serial_puts("[CONTROLS] PenNormal done\n");
    uart_flush();
    PenPat(&blackPat);
    serial_puts("[CONTROLS] PenPat done\n");
    uart_flush();
    PenSize(1, 1);
    serial_puts("[CONTROLS] PenSize done\n");
    uart_flush();

    /* The zoom and grow boxes take their places from the platform rects. */
    serial_puts("[CONTROLS] frame setup\n");
    uart_flush();

    /* Close box is drawn in DrawWindowFrame, not here */

    /* The close, shade and zoom boxes and the resize box are part of the frame (ZF_DrawFrame). */

    /* Draw scroll bars if present */
    ControlHandle control = window->controlList;
    while (control) {
        if ((*control)->contrlVis) {
            /* Would call Draw1Control(control) */
            /* For now, simplified implementation */
        }
        control = (*control)->nextControl;
    }

    /* Restore previous port */
    SetPort(savePort);
    serial_puts("[CONTROLS] done\n");
    uart_flush();
}


/* ============================================================================
 * Main Window Drawing Function - Draws Chrome Only
 * ============================================================================ */

void DrawWindow(WindowPtr window) {
    if (!window || !window->visible) {
        WM_LOG_TRACE("WindowManager: DrawWindow - window NULL or not visible\n");
        return;
    }

    WM_LOG_TRACE("WindowManager: DrawWindow ENTRY for window '%s'\n",
                  window->titleHandle ? (char*)*window->titleHandle : "Untitled");

    /* Save current port */
    extern void GetWMgrPort(GrafPtr* port);
    GrafPtr savePort, wmgrPort;
    GetPort(&savePort);
    GetWMgrPort(&wmgrPort);

    /* Draw chrome in WMgr port */
    SetPort(wmgrPort);
    DrawWindowFrame(window);
    DrawWindowControls(window);

    /* Switch to window port for content */
    SetPort((GrafPtr)window);

    /* Fill content area - LOCAL coords - use explicit field copy to avoid struct assignment on ARM64 */
    Rect contentRect;
    contentRect.top = window->port.portRect.top;
    contentRect.left = window->port.portRect.left;
    contentRect.bottom = window->port.portRect.bottom;
    contentRect.right = window->port.portRect.right;
    WM_LOG_TRACE("DrawWindow: Filling content rect (local) (%d,%d,%d,%d)\n",
        contentRect.left, contentRect.top, contentRect.right, contentRect.bottom);
    EraseRect(&contentRect);
    WM_LOG_TRACE("DrawWindow: Content filled\n");

    SetPort(savePort);
    WM_LOG_TRACE("DrawWindow: EXIT\n");
}

void DrawGrowIcon(WindowPtr window) {
    if (!window || !window->visible || window->windowKind < 0) return;
    if (WindowShade_IsShaded(window) || !ZF_HasFrame(window)) return;

    /* An application that has just painted its content calls this to put the resize box back. The part of the art's
     * corner that lies over the content (its top 19 rows and left 21 columns) is drawn through QuickDraw into the
     * window's port, so it lands in the window's offscreen buffer with the rest of the update; the part over the
     * border is the frame's own and is not touched. */
    GrafPtr savePort;
    GetPort(&savePort);
    SetPort((GrafPtr)window);

    short cw = (short)(window->port.portRect.right - window->port.portRect.left);
    short ch = (short)(window->port.portRect.bottom - window->port.portRect.top);
    short ox = (short)(window->port.portRect.left + cw - (ZF_BR_W - ZF_RIGHT));      /* the corner's left edge, in local coordinates */
    short oy = (short)(window->port.portRect.top + ch - (ZF_BR_H - ZF_BOTTOM));
    Boolean active = window->hilited;
    SInt32 savedFG = ((GrafPtr)window)->fgColor;
    PenNormal();
    for (int y = 0; y < ZF_BR_H - ZF_BOTTOM; y++) {
        int x = 0;
        while (x < ZF_BR_W - ZF_RIGHT) {
            uint8_t g = ZF_CornerGrey(active, x, y);
            int run = x;
            while (run < ZF_BR_W - ZF_RIGHT && ZF_CornerGrey(active, run, y) == g) run++;
            Rect r;
            SetRect(&r, (short)(ox + x), (short)(oy + y), (short)(ox + run), (short)(oy + y + 1));
            Appearance_PaintRectRGB(&r, ZF_Grey(g));
            x = run;
        }
    }
    ((GrafPtr)window)->fgColor = savedFG;
    SetPort(savePort);
}

/*-----------------------------------------------------------------------*/
/* Window Visibility Functions                                          */
/*-----------------------------------------------------------------------*/

void ShowWindow(WindowPtr window) {
    extern void serial_puts(const char*);
    extern void uart_flush(void);
    serial_puts("[SHOWWIN] enter\n");
    uart_flush();

    if (!window || window->visible) {
        serial_puts("[SHOWWIN] early return\n");
        uart_flush();
        return;
    }

    serial_puts("[SHOWWIN] set visible\n");
    uart_flush();
    window->visible = true;

    /* Calculate window regions (structure and content) */
    serial_puts("[SHOWWIN] CalcStdRgns\n");
    uart_flush();
    extern void WM_CalculateStandardWindowRegions(WindowPtr window, short varCode);
    WM_CalculateStandardWindowRegions(window, 0);
    serial_puts("[SHOWWIN] CalcStdRgns done\n");
    uart_flush();

    /* Calculate visible region */
    serial_puts("[SHOWWIN] CalcVis\n");
    uart_flush();
    CalcVis(window);
    serial_puts("[SHOWWIN] CalcVis done\n");
    uart_flush();

    /* CRITICAL: Redraw desktop icons BEFORE painting window to ensure icons appear behind window */
    extern DeskHookProc g_deskHook;
    if (g_deskHook && window->strucRgn) {
        extern void serial_puts(const char* str);
        serial_puts("[SHOWWIN] Redrawing desktop icons before window\n");

        /* Create region for area under window */
        AutoRgnHandle windowRgn = WM_NewAutoRgn();
        if (windowRgn.rgn) {
            CopyRgn(window->strucRgn, windowRgn.rgn);
            g_deskHook(windowRgn.rgn);  /* Redraw desktop icons in this region */
        }
        WM_DisposeAutoRgn(&windowRgn);
    }

    /* Paint the window */
    extern void serial_puts(const char* str);
    serial_puts("[SHOWWIN] About to call PaintOne for chrome\n");
    WM_LOG_TRACE("ShowWindow: About to call PaintOne\n");
    PaintOne(window, NULL);
    WM_LOG_TRACE("ShowWindow: PaintOne returned\n");
    serial_puts("[SHOWWIN] PaintOne returned, chrome should be visible\n");

    /* Invalidate content region to generate update event for application to draw content */
    if (window->contRgn) {
        WM_LOG_TRACE("ShowWindow: Invalidating content region to trigger update event\n");
        extern void InvalRgn(RgnHandle badRgn);
        extern void SetPort(GrafPtr port);

        /* InvalRgn operates on current port, so set port to window first */
        GrafPtr savePort;
        GetPort(&savePort);
        SetPort((GrafPtr)window);

        /* CRITICAL FIX: COPY contRgn to clipRgn, don't ALIAS the handles!
         *
         * BUG: Previous code did `clipRgn = contRgn` which made both handles point to
         * the SAME region. Later code calling ClipRect(&qd.screenBits.bounds) would
         * overwrite clipRgn, which accidentally overwrote contRgn to (0,0,800,600)!
         *
         * FIX: Use CopyRgn to copy region DATA, keeping handles separate.
         * This prevents content from overdrawing chrome while preserving contRgn. */
        CopyRgn(window->contRgn, window->port.clipRgn);

        InvalRgn(window->contRgn);

        /* WORKAROUND: Directly draw folder window content since update events may not flow yet */
        if (window->refCon == 0x4449534b || window->refCon == 0x54525348) {  /* 'DISK' or 'TRSH' */
            extern void FolderWindow_Draw(WindowPtr window);
            FolderWindow_Draw(window);
        }

        SetPort(savePort);
    }

    /* Recalculate regions for windows behind */
    serial_puts("[SHOWWIN] About to CalcVisBehind\n");
    CalcVisBehind(window->nextWindow, window->strucRgn);
    serial_puts("[SHOWWIN] CalcVisBehind returned\n");

    /* Don't call PaintBehind here - background windows are already painted.
     * Calling PaintBehind would cause background windows to paint over the front window. */

    /* A window shown at the front becomes the active one. Newly created
     * document windows arrive this way rather than through SelectWindow, and
     * without this nothing tells the application it now owns the front. */
    {
        WindowManagerState* wmState = GetWindowManagerState();
        if (wmState && wmState->windowList == window) {
            extern void WM_SetActiveWindow(WindowPtr w);
            WM_SetActiveWindow(window);
        }
    }

    serial_puts("[SHOWWIN] EXIT - window should be fully visible now\n");
    WM_LOG_TRACE("ShowWindow: EXIT\n");
}

/* Temporarily disable ALL WM logging to prevent heap corruption from variadic serial_logf */
#undef WM_LOG_DEBUG
#undef WM_LOG_TRACE
#undef WM_LOG_WARN
#undef WM_LOG_ERROR
#undef WM_DEBUG
#define WM_LOG_DEBUG(...) do {} while(0)
#define WM_LOG_TRACE(...) do {} while(0)
#define WM_LOG_WARN(...) do {} while(0)
#define WM_LOG_ERROR(...) do {} while(0)
#define WM_DEBUG(...) do {} while(0)

void HideWindow(WindowPtr window) {
    extern void serial_puts(const char*);
    extern void uart_flush(void);
    serial_puts("[HIDEW] enter\n");
    uart_flush();
    WM_LOG_DEBUG("[WM] HideWindow: ENTRY\n");

    if (!window) {
        serial_puts("[HIDEW] null window\n");
        WM_LOG_DEBUG("[WM] HideWindow: NULL window, returning\n");
        return;
    }

    serial_puts("[HIDEW] set visible\n");
    uart_flush();
    WM_LOG_DEBUG("[WM] HideWindow: Setting visible=false\n");
    window->visible = false;

    /* Save the region that needs repainting */
    serial_puts("[HIDEW] NewAutoRgn\n");
    uart_flush();
    WM_LOG_DEBUG("[WM] HideWindow: About to declare clobberedRgn\n");
    AutoRgnHandle clobberedRgn = WM_NewAutoRgn();
    serial_puts("[HIDEW] NewAutoRgn done\n");
    uart_flush();
    WM_LOG_DEBUG("[WM] HideWindow: clobberedRgn declared\n");
    WM_LOG_DEBUG("[WM] HideWindow: window pointer = 0x%08x\n", (unsigned int)P2UL(window));
    WM_LOG_DEBUG("[WM] HideWindow: &(window->strucRgn) = 0x%08x\n", (unsigned int)P2UL(&(window->strucRgn)));
    WM_LOG_DEBUG("[WM] HideWindow: About to read window->strucRgn value...\n");
    RgnHandle strucRgn_value = window->strucRgn;
    WM_LOG_DEBUG("[WM] HideWindow: strucRgn value = 0x%08x\n", (unsigned int)P2UL(strucRgn_value));
    WM_LOG_DEBUG("[WM] HideWindow: About to check if strucRgn is NULL\n");
    serial_puts("[HIDEW] CopyRgn\n");
    uart_flush();
    if (strucRgn_value && clobberedRgn.rgn) {
        WM_LOG_DEBUG("[WM] HideWindow: strucRgn is NOT NULL, allocation succeeded\n");
        WM_LOG_DEBUG("[WM] HideWindow: NewRgn returned 0x%08x\n", (unsigned int)P2UL(clobberedRgn.rgn));
        WM_DEBUG("HideWindow: Calling CopyRgn()");
        CopyRgn(strucRgn_value, clobberedRgn.rgn);
        WM_DEBUG("HideWindow: CopyRgn returned");
    }
    serial_puts("[HIDEW] CopyRgn done\n");
    uart_flush();

    /* Erase the window's area with desktop pattern FIRST */
    serial_puts("[HIDEW] erase\n");
    uart_flush();
    WM_DEBUG("HideWindow: About to erase region, clobberedRgn=0x%08x", (unsigned int)P2UL(clobberedRgn.rgn));
    if (clobberedRgn.rgn) {
        extern void EraseRgn(RgnHandle rgn);
        extern void GetWMgrPort(GrafPtr* port);
        extern void SetPort(GrafPtr port);
        extern void GetPort(GrafPtr* port);

        GrafPtr savePort, wmPort;
        WM_DEBUG("HideWindow: Calling GetPort()");
        GetPort(&savePort);
        WM_DEBUG("HideWindow: GetPort returned, savePort=0x%08x", (unsigned int)P2UL(savePort));

        WM_DEBUG("HideWindow: Calling GetWMgrPort()");
        GetWMgrPort(&wmPort);
        WM_DEBUG("HideWindow: GetWMgrPort returned, wmPort=0x%08x", (unsigned int)P2UL(wmPort));

        if (wmPort) {
            WM_DEBUG("HideWindow: Calling SetPort(wmPort)");
            SetPort(wmPort);  /* Set to desktop port for erasing */
            WM_DEBUG("HideWindow: SetPort returned");
        }

        serial_puts("[HIDEW] EraseRgn\n");
        uart_flush();
        WM_DEBUG("HideWindow: Calling EraseRgn()");
        EraseRgn(clobberedRgn.rgn);
        serial_puts("[HIDEW] EraseRgn done\n");
        uart_flush();
        WM_DEBUG("HideWindow: EraseRgn returned");

        WM_DEBUG("HideWindow: Restoring port");
        SetPort(savePort);  /* Restore previous port */
        WM_DEBUG("HideWindow: Port restored");
    }

    /* Recalculate visible regions */
    serial_puts("[HIDEW] CalcVisBehind\n");
    uart_flush();
    WM_DEBUG("HideWindow: Calling CalcVisBehind()");
    CalcVisBehind(window->nextWindow, clobberedRgn.rgn);
    serial_puts("[HIDEW] CalcVisBehind done\n");
    uart_flush();
    WM_DEBUG("HideWindow: CalcVisBehind returned");

    /* Repaint windows behind */
    serial_puts("[HIDEW] PaintBehind\n");
    uart_flush();
    WM_DEBUG("HideWindow: Calling PaintBehind()");
    PaintBehind(window->nextWindow, clobberedRgn.rgn);
    serial_puts("[HIDEW] PaintBehind done\n");
    uart_flush();
    WM_DEBUG("HideWindow: PaintBehind returned");

    WM_DisposeAutoRgn(&clobberedRgn);

    serial_puts("[HIDEW] done\n");
    uart_flush();
    WM_DEBUG("HideWindow: RETURN");
}

void ShowHide(WindowPtr window, Boolean showFlag) {
    if (showFlag) {
        ShowWindow(window);
    } else {
        HideWindow(window);
    }
}

/*-----------------------------------------------------------------------*/
/* Window Highlighting Functions                                        */
/*-----------------------------------------------------------------------*/

void HiliteWindow(WindowPtr window, Boolean fHilite) {
    if (!window) return;

    if (window->hilited == fHilite) {
        WM_LOG_TRACE("[HILITE] Window %p already has hilite=%d, skipping\n", window, fHilite);
        return;
    }

    WM_LOG_TRACE("[HILITE] Window %p: changing hilite %d -> %d\n", window, window->hilited, fHilite);

    window->hilited = fHilite;

    /* Redraw the window frame to show highlight state */
    /* NOTE: DrawWindowFrame and DrawWindowControls set their own ports to WMgrPort */
    MemoryManager_CheckSuspectBlock("HiliteWindow_pre_DrawWindowFrame");
    DrawWindowFrame(window);
    MemoryManager_CheckSuspectBlock("HiliteWindow_post_DrawWindowFrame");
    MemoryManager_CheckSuspectBlock("HiliteWindow_pre_DrawWindowControls");
    DrawWindowControls(window);
    MemoryManager_CheckSuspectBlock("HiliteWindow_post_DrawWindowControls");

    WM_LOG_TRACE("[HILITE] Window %p: frame redrawn with hilite=%d\n", window, fHilite);
}

/*-----------------------------------------------------------------------*/
/* Window Debugging Functions                                           */
/*-----------------------------------------------------------------------*/

static void DumpWindowList(const char* context) {
    WindowManagerState* wmState = GetWindowManagerState();
    if (!wmState) {
        WM_LOG_TRACE("[WINLIST] %s: No WM state\n", context);
        return;
    }

    WM_LOG_TRACE("[WINLIST] === %s ===\n", context);
    int count = 0;
    WindowPtr w = wmState->windowList;
    while (w && count < 20) {
        WM_LOG_TRACE("[WINLIST]   [%d] Win=%p visible=%d hilited=%d next=%p refCon=0x%08x\n",
                     count, w, w->visible, w->hilited, w->nextWindow, (unsigned int)w->refCon);
        if (w == w->nextWindow) {
            WM_LOG_TRACE("[WINLIST]   ERROR: Circular reference detected!\n");
            break;
        }
        w = w->nextWindow;
        count++;
    }
    WM_LOG_TRACE("[WINLIST] === Total: %d windows ===\n", count);
}

/*-----------------------------------------------------------------------*/
/* Window Ordering Functions                                            */
/*-----------------------------------------------------------------------*/

void BringToFront(WindowPtr window) {
    if (!window) return;

    WindowManagerState* wmState = GetWindowManagerState();
    if (!wmState) return;

    WM_DEBUG("BringToFront: Moving window to front");
    DumpWindowList("BringToFront - START");
    serial_puts("[MEM] BringToFront start\n");
    MemoryManager_CheckSuspectBlock("BringToFront_start");

    /* CRITICAL: Save the current front window BEFORE modifying the list */
    WindowPtr prevFront = wmState->windowList;

    /* If already at front, just ensure it's hilited */
    if (prevFront == window) {
        WM_LOG_TRACE("[HILITE] Window already at front, ensuring hilited\n");
        serial_puts("[BTF] Already at front, calling HiliteWindow\n");
        extern void uart_flush(void);
        uart_flush();
        HiliteWindow(window, true);
        serial_puts("[BTF] HiliteWindow done, returning\n");
        uart_flush();
        return;
    }

    /* Remove window from current position */
    WindowPtr prev = NULL;
    WindowPtr current = wmState->windowList;

    while (current && current != window) {
        prev = current;
        current = current->nextWindow;
    }

    if (!current) return;  /* Window not in list */

    /* Remove from list - CRITICAL: Handle both cases to prevent circular list! */
    if (prev) {
        prev->nextWindow = window->nextWindow;
    } else {
        /* Window was at front of list - must update windowList head! */
        wmState->windowList = window->nextWindow;
    }

    /* Add to front */
    window->nextWindow = wmState->windowList;
    wmState->windowList = window;

    /* Unhighlight the window that will be demoted (if any) */
    if (prevFront) {
        WM_LOG_TRACE("[HILITE] Unhiliting previous front window %p\n", prevFront);
        MemoryManager_CheckSuspectBlock("BringToFront_pre_unhilite");
        HiliteWindow(prevFront, false);
        MemoryManager_CheckSuspectBlock("BringToFront_post_unhilite");
    }

    /* Now hilite and paint the new front window */
    MemoryManager_CheckSuspectBlock("BringToFront_pre_hilite_new");
    serial_puts("[BTF] HiliteWindow new\n");
    extern void uart_flush(void);
    uart_flush();
    HiliteWindow(window, true);
    serial_puts("[BTF] HiliteWindow done\n");
    uart_flush();
    MemoryManager_CheckSuspectBlock("BringToFront_post_hilite_new");

    /* Recalculate visible regions */
    serial_puts("[BTF] CalcVisBehind\n");
    uart_flush();
    CalcVisBehind(window, NULL);
    serial_puts("[BTF] CalcVisBehind done\n");
    uart_flush();
    MemoryManager_CheckSuspectBlock("BringToFront_post_CalcVisBehind");

    /* CRITICAL: Repaint entire window stack from back to front to ensure proper z-order */
    serial_puts("[BTF] PaintBehind\n");
    uart_flush();
    PaintBehind(NULL, NULL);
    serial_puts("[BTF] PaintBehind done\n");
    uart_flush();
    MemoryManager_CheckSuspectBlock("BringToFront_post_PaintBehind");

    DumpWindowList("BringToFront - END");
    serial_puts("[BTF] BringToFront done\n");
    uart_flush();
}

void SendBehind(WindowPtr window, WindowPtr behindWindow) {
    if (!window) return;

    WindowManagerState* wmState = GetWindowManagerState();
    if (!wmState) return;

    WM_DEBUG("SendBehind: Moving window behind another");
    DumpWindowList("SendBehind - START");

    /* Remove window from current position */
    WindowPtr prev = NULL;
    WindowPtr current = wmState->windowList;

    while (current && current != window) {
        prev = current;
        current = current->nextWindow;
    }

    if (!current) return;  /* Window not in list */

    /* Remove from list */
    if (prev) {
        prev->nextWindow = window->nextWindow;
    } else {
        wmState->windowList = window->nextWindow;
    }

    /* Insert after behindWindow */
    if (behindWindow) {
        window->nextWindow = behindWindow->nextWindow;
        behindWindow->nextWindow = window;
    } else {
        /* Send to back */
        current = wmState->windowList;
        while (current && current->nextWindow) {
            current = current->nextWindow;
        }
        if (current) {
            current->nextWindow = window;
        } else {
            wmState->windowList = window;
        }
        window->nextWindow = NULL;
    }

    /* Update highlight states */
    WindowPtr front = FrontWindow();
    current = wmState->windowList;
    while (current) {
        HiliteWindow(current, current == front);
        current = current->nextWindow;
    }

    /* Recalculate visible regions */
    CalcVisBehind(window, NULL);

    /* Repaint affected windows */
    PaintBehind(window, window->strucRgn);

    DumpWindowList("SendBehind - END");
}

/*-----------------------------------------------------------------------*/
/* Window Selection Functions                                           */
/*-----------------------------------------------------------------------*/

/*
 * WM_SetActiveWindow - hand activation from one window to another, or to none.
 *
 * The front window changes in more places than SelectWindow: a document window
 * is created in front of everything, a hidden window is shown, the active
 * window closes and the one below it takes over. Those paths either said
 * nothing or simply nulled out activeWindow, so no application ever learned
 * the front window had moved. SimpleText installs its menu bar from its
 * activate event, so its menus never appeared and Save, Close, Font and Style
 * were unreachable; closing a document left no window active at all. This is
 * now the only place that knows how activation moves, and every front-window
 * change goes through it.
 *
 * Pass NULL to deactivate whatever is active without activating anything.
 */
void WM_SetActiveWindow(WindowPtr window)
{
    extern OSErr PostEventWithModifiers(EventMask what, unsigned long message,
                                        UInt16 modifiers);
    extern void WM_OnActivate(WindowPtr w);
    extern void WM_OnDeactivate(WindowPtr w);

    WindowManagerState* wmState = GetWindowManagerState();
    if (!wmState) return;

    WindowPtr previous = wmState->activeWindow;
    if (previous == window) return;

    /* Take it out of the state first: WM_OnDeactivate and HiliteWindow can
     * both draw, and neither should see a window that is half-way out. */
    wmState->activeWindow = NULL;

    if (previous) {
        WM_OnDeactivate(previous);
        HiliteWindow(previous, false);
        /* The message is the window. Whether this is an activate or a
         * deactivate lives in the modifiers - activeFlag is a modifiers bit,
         * and ORing it into the message only corrupts the pointer. */
        PostEventWithModifiers(activateEvt, (unsigned long)(uintptr_t)previous, 0);
    }

    if (window) {
        wmState->activeWindow = window;
        WM_OnActivate(window);
        HiliteWindow(window, true);
        PostEventWithModifiers(activateEvt, (unsigned long)(uintptr_t)window, activeFlag);
    }
}

/*
 * WM_ActiveWindowClosed - the active window has left the window list.
 *
 * The window is already gone, so it gets no deactivate event - there is
 * nothing left to deactivate. Activation passes to the frontmost window still
 * standing, which is what makes the Finder's menu bar come back when the last
 * document window closes.
 */
void WM_ActiveWindowClosed(void)
{
    WindowManagerState* wmState = GetWindowManagerState();
    if (!wmState) return;

    wmState->activeWindow = NULL;

    WindowPtr next = wmState->windowList;
    while (next && !next->visible) {
        next = next->nextWindow;
    }
    WM_SetActiveWindow(next);
}

void SelectWindow(WindowPtr window) {
    if (!window) return;

    WM_DEBUG("SelectWindow: Selecting window");
    DumpWindowList("SelectWindow - START");

    BringToFront(window);
    WM_SetActiveWindow(window);
}

/*-----------------------------------------------------------------------*/
/* Window Query Functions                                               */
/*-----------------------------------------------------------------------*/

WindowPtr FrontWindow(void) {
    WindowManagerState* wmState = GetWindowManagerState();
    if (!wmState) {
        WM_LOG_TRACE("WindowManager: FrontWindow - wmState is NULL\n");
        return NULL;
    }

    static int call_count = 0;
    call_count++;

    /* Find first visible window */
    WindowPtr window = wmState->windowList;

    if (call_count <= 5 || (call_count % 5000) == 0) {
        WM_LOG_TRACE("WindowManager: FrontWindow #%d - list head=%p\n", call_count, window);
    }

    int count = 0;
    while (window) {
        if (call_count <= 5 || (call_count % 5000) == 0) {
            WM_LOG_TRACE("WindowManager: FrontWindow - checking window %p, visible=%d\n", window, window->visible);
        }
        if (window->visible) {
            if (call_count <= 5 || (call_count % 5000) == 0) {
                WM_LOG_TRACE("WindowManager: FrontWindow - returning visible window %p\n", window);
            }
            return window;
        }
        window = window->nextWindow;
        count++;
        if (count > 100) {
            WM_LOG_TRACE("WindowManager: FrontWindow - LOOP DETECTED, breaking\n");
            break;
        }
    }

    if (call_count <= 5 || (call_count % 5000) == 0) {
        WM_LOG_TRACE("WindowManager: FrontWindow - returning NULL (no visible window found)\n");
    }
    return NULL;
}

WindowPtr WM_FindWindowAt(Point pt) {
    WindowManagerState* wmState = GetWindowManagerState();

    WM_DEBUG("WM_FindWindowAt: Finding window at point (%d, %d)", pt.h, pt.v);

    /* Search windows from front to back */
    WindowPtr current = wmState->windowList;
    while (current) {
        if (current->visible && current->strucRgn) {
            if (Platform_PtInRgn(pt, current->strucRgn)) {
                WM_DEBUG("WM_FindWindowAt: Found window");
                return current;
            }
        }
        current = current->nextWindow;
    }

    WM_DEBUG("WM_FindWindowAt: No window found at point");
    return NULL;
}

WindowPtr WM_GetNextVisibleWindow(WindowPtr window) {
    if (window == NULL) return NULL;

    WindowPtr current = window->nextWindow;
    while (current) {
        if (current->visible) {
            return current;
        }
        current = current->nextWindow;
    }

    return NULL;
}

WindowPtr WM_GetPreviousWindow(WindowPtr window) {
    if (window == NULL) return NULL;

    WindowManagerState* wmState = GetWindowManagerState();
    WindowPtr current = wmState->windowList;

    /* Find the window that points to our window */
    while (current && current->nextWindow != window) {
        current = current->nextWindow;
    }

    return current;
}

/* FindWindow - Determine which part of the screen was clicked */
/* [WM-050] FindWindow canonical implementation in WindowEvents.c - removed incomplete duplicate */

/*-----------------------------------------------------------------------*/
/* Desktop Hook and Display Update Functions                            */
/*-----------------------------------------------------------------------*/

/* DeskHook type definition if not in headers */
typedef void (*DeskHookProc)(RgnHandle invalidRgn);

/* DeskHook support */
DeskHookProc g_deskHook = NULL;  /* Non-static so WindowDragging.c can access it */

/* Tracks if display needs updating to avoid constant flashing */
static Boolean gDisplayDirty = true;
static int gLastWindowCount = -1;
static int gUpdateThrottle = 0;

void SetDeskHook(DeskHookProc proc) {
    g_deskHook = proc;
}

/* Public function to mark display as dirty (used by AppSwitcher and others) */
void WM_InvalidateDisplay_Public(void) {
    gDisplayDirty = true;
}

/* Window Manager update pipeline functions */
/* WM_Update is needed by main.c even when other stubs are disabled */
void WM_Update(void) {

    /* Throttle updates to reduce flashing - only update periodically */
    gUpdateThrottle++;
    if (gUpdateThrottle < 1) {  /* Update every frame for testing */
        return;
    }
    gUpdateThrottle = 0;

    /* Create a screen port if qd.thePort is NULL */
    static GrafPort screenPort;
    if (qd.thePort == NULL) {
        /* Initialize the screen port */
        OpenPort(&screenPort);
        screenPort.portBits = qd.screenBits;  /* Use screen bitmap */
        screenPort.portRect = qd.screenBits.bounds;
        qd.thePort = &screenPort;
    }

    /* Check if window count has changed */
    int currentWindowCount = 0;
    {
        extern WindowPtr FrontWindow(void);
        WindowPtr w = FrontWindow();
        while (w) {
            currentWindowCount++;
            w = w->nextWindow;
        }
    }

    /* Skip full redraw if nothing changed */
    if (!gDisplayDirty && currentWindowCount == gLastWindowCount) {
        return;
    }

    gLastWindowCount = currentWindowCount;
    gDisplayDirty = false;

    /* Use QuickDraw to draw desktop */
    GrafPtr savePort;
    GetPort(&savePort);
    QD_SetScreenPort();  /* the desktop is drawn in global coordinates */

    extern uint32_t desk_width, desk_height;
    /* 1. Draw desktop pattern first */
    Rect desktopRect;
    SetRect(&desktopRect, 0, 20,
            (SInt16)desk_width,
            (SInt16)desk_height);
    FillRect(&desktopRect, &qd.gray);  /* Gray desktop pattern */

    /* 2. Call DeskHook BEFORE windows to draw desktop icons behind windows */
    if (g_deskHook) {
        /* Create a region for the desktop */
        AutoRgnHandle desktopRgn = WM_NewAutoRgn();
        if (desktopRgn.rgn) {
            extern void RectRgn(RgnHandle rgn, const Rect* r);
            RectRgn(desktopRgn.rgn, &desktopRect);
            g_deskHook(desktopRgn.rgn);
        }
        WM_DisposeAutoRgn(&desktopRgn);
    }

    /* 3. Draw all visible windows on top of desktop icons */
    /* Use Window Manager's PaintOne to properly render windows */
    {
        extern WindowPtr FrontWindow(void);
        extern void PaintOne(WindowPtr window, RgnHandle clobberedRgn);

        /* Build window list (back to front order) */
        WindowPtr window = FrontWindow();
        WindowPtr* windowStack = NULL;
        int windowCount = currentWindowCount;

        /* Allocate and fill window stack */
        if (windowCount > 0) {
            /* Check for integer overflow in size calculation */
            if (windowCount > SIZE_MAX / sizeof(WindowPtr)) {
                return;  /* Too many windows, cannot allocate */
            }

            windowStack = (WindowPtr*)NewPtr(windowCount * sizeof(WindowPtr));
            if (windowStack) {
                /* Initialize array to NULL to avoid uninitialized access */
                memset(windowStack, 0, windowCount * sizeof(WindowPtr));

                WindowPtr w = window;
                for (int i = 0; i < windowCount && w; i++) {
                    windowStack[i] = w;
                    w = w->nextWindow;
                }

                /* Draw windows from back to front (reverse order) */
                for (int i = windowCount - 1; i >= 0; i--) {
                    WindowPtr wnd = windowStack[i];
                    if (wnd && wnd->visible) {
                        /* Use sophisticated window drawing from WindowDisplay.c */
                        PaintOne(wnd, NULL);
                    }
                }

                DisposePtr((Ptr)windowStack);
            }
        }
    }

    /* Draw menu bar LAST to ensure clean pen position */
    MoveTo(0, 0);  /* Reset pen position before drawing menu bar */
    extern void DrawMenuBar(void);
    DrawMenuBar();  /* Menu Manager draws the menu bar */

    /* Draw application switcher overlay if active */
    extern Boolean AppSwitcher_IsActive(void);
    extern void AppSwitcher_Draw(void);
    if (AppSwitcher_IsActive()) {
        AppSwitcher_Draw();
    }

    /* Mouse cursor is now drawn separately in main.c for better performance */
    /* Old cursor drawing code removed to prevent double cursor issue */

    SetPort(savePort);
}

/*
 * WM_UpdateWindowVisibility - Update window visibility state
 */
void WM_UpdateWindowVisibility(WindowPtr window) {
    if (!window) {
        WM_LOG_DEBUG("WM_UpdateWindowVisibility: NULL window\n");
        return;
    }

    WM_LOG_DEBUG("WM_UpdateWindowVisibility: Updating visibility for window at %p\n", window);

    /* Update window visibility state */
    if (window->visible) {
        /* Ensure window is drawn */
        extern void InvalRect(const Rect* rect);
        GrafPort* port = (GrafPort*)window;
        InvalRect(&port->portRect);
    }
}
