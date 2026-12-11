/**
 * @file ScrollbarControls.c
 * @brief System 7-style Scrollbar Controls Implementation
 *
 * Implements vertical and horizontal scrollbar controls with classic Mac semantics:
 * - Arrow buttons (up/down or left/right) with repeat-on-hold
 * - Page areas (click-to-scroll by visible span) with repeat-on-hold
 * - Draggable thumb with proportional sizing
 * - Integration with List Manager via LAttachScrollbars()
 *
 * Copyright (c) 2024 - System 7.1 Portable Toolbox Project
 * Licensed under MIT License
 */

#include "SystemTypes.h"
#include "ControlManager/ControlManager.h"
#include "ControlManager/ControlTypes.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "QuickDraw/ColorQuickDraw.h"
#include "Appearance/Appearance.h"
#include "QuickDraw/QuickDrawPlatform.h"
#include "EventManager/EventManager.h"
#include "MemoryMgr/MemoryManager.h"
#include "System71StdLib.h"
#include "ControlManager/ControlDefProcs.h"

/* External QuickDraw functions */
extern void GetPort(GrafPtr* port);
extern void SetPort(GrafPtr port);
extern void GetClip(RgnHandle rgn);
extern void SetClip(RgnHandle rgn);
extern RgnHandle NewRgn(void);
extern void DisposeRgn(RgnHandle rgn);
extern void ClipRect(const Rect* r);
extern void FrameRect(const Rect* r);
extern void PaintRect(const Rect* r);
extern void EraseRect(const Rect* r);
extern void InvertRect(const Rect* r);
extern void MoveTo(short h, short v);
extern void LineTo(short h, short v);
extern void FillRect(const Rect* r, const Pattern* pat);
extern void PenPat(const Pattern* pat);
extern void PenMode(short mode);
extern Boolean PtInRect(Point pt, const Rect* r);
extern struct QDGlobals qd;

/* Logging helpers */
#define CTRL_LOG_DEBUG(fmt, ...) serial_logf(kLogModuleControl, kLogLevelDebug, "[CTRL] " fmt, ##__VA_ARGS__)
#define CTRL_LOG_TRACE(fmt, ...) serial_logf(kLogModuleControl, kLogLevelTrace, "[CTRL] " fmt, ##__VA_ARGS__)

/* Scrollbar constants */
#define SCROLLBAR_WIDTH     16
#define MIN_THUMB_SIZE      10
#define ARROW_INITIAL_DELAY 8   /* Ticks before first repeat */
#define ARROW_REPEAT_RATE   3   /* Ticks between repeats */
#define PAGE_INITIAL_DELAY  8
#define PAGE_REPEAT_RATE    4

/* Scrollbar procID (must match registration) */
#define scrollBarProc       16

/* Internal scrollbar data structure */
typedef struct ScrollBarData {
    Boolean vertical;           /* True for vertical, false for horizontal */
    short visibleSpan;         /* Visible rows/cols (for thumb sizing) */

    /* Cached geometry */
    Rect upArrow;              /* Up or left arrow rect */
    Rect downArrow;            /* Down or right arrow rect */
    Rect trackRect;            /* Total track area */
    Rect thumbRect;            /* Current thumb rect */
    Rect pageUpRect;           /* Page up/left area */
    Rect pageDownRect;         /* Page down/right area */

    /* Tracking state */
    short pressedPart;         /* Currently pressed part (0 = none) */
    UInt32 lastActionTime;     /* Tick of last action */
    Boolean initialDelay;      /* True if waiting for initial delay */
} ScrollBarData;

/* Forward declarations */
static void CalcScrollbarRegions(ControlHandle c);
static void CalcThumbRect(ControlHandle c);
static void CalcThumbRectForValue(ControlHandle c, short value, Rect* thumbRect);
static void DrawScrollbarArrow(GrafPtr port, const Rect* r, short direction, Boolean hilite);
static void DrawScrollbarThumb(GrafPtr port, ControlHandle c, Boolean hilite);
static void DrawScrollbarTrack(GrafPtr port, const Rect* r);
static short HitTestScrollbar(ControlHandle c, Point pt);
static short CalcThumbValue(ControlHandle c, Point pt);

/* QuickDraw state restoration macro */
#define RESTORE_QD(savePort, saveClip) do { \
    if (saveClip) { SetClip(saveClip); DisposeRgn(saveClip); } \
    SetPort(savePort); \
} while(0)

/* Zinc scroll bar (from the supplied art: a dark frame, white arrow boxes with line
 * arrows, a white track). The thumb is a purple box; the colour is a fixed choice
 * for now and the Appearance Manager will make it configurable. */
/* the colours and margin belong to CDEF 1 (ControlDefProcs.c), which the System file's record overrides */
#define ZSB_FRAME        (CDEF_ScrollBar()->border)
#define ZSB_FACE         (CDEF_ScrollBar()->face)
#define ZSB_FACE_PRESSED (CDEF_ScrollBar()->facePressed)
#define ZSB_ARROW        (CDEF_ScrollBar()->arrow)
#define ZSB_ARROW_OFF    (CDEF_ScrollBar()->arrowOff)   /* arrows of a bar with nothing to scroll */
#define ZSB_THUMB        (CDEF_ScrollBar()->thumb)
#define ZSB_THUMB_DOWN   (CDEF_ScrollBar()->thumbPressed)
#define ZSB_MARGIN       (CDEF_ScrollBar()->margin)     /* dark frame around each part, in pixels */

static inline UInt32 ScrollGray(UInt8 level) {
    return QDPlatform_RGBToPixel(level, level, level);
}

/* Fill a rect (port-local) with a solid colour, through QuickDraw so it lands in
 * whatever the port draws into. Writing the framebuffer directly was undone the
 * moment the window's update was copied to the screen. */
static inline void FillSolidRectInPort(GrafPtr port, const Rect* r, UInt32 color) {
    if (!port || !r) return;
    GrafPtr save;
    GetPort(&save);
    SetPort(port);
    Appearance_PaintRectRGB(r, Appearance_Accent(color));   /* zinc colour, or its monochrome form */
    SetPort(save);
}

/**
 * NewVScrollBar - Create vertical scrollbar control
 */
ControlHandle NewVScrollBar(WindowPtr w, const Rect* bounds, short min, short max, short value)
{
    ControlHandle c;
    ScrollBarData* data;

    if (!w || !bounds) return NULL;

    c = NewControl(w, bounds, (ConstStr255Param)"", true, value, min, max, scrollBarProc, 0);
    if (!c) return NULL;

    /* Scrollbar data initialized in initCntl message */
    if ((*c)->contrlData) {
        data = (ScrollBarData*)(*(*c)->contrlData);
        data->vertical = true;
        data->visibleSpan = 1;
        CalcScrollbarRegions(c);
        CalcThumbRect(c);
    }

    return c;
}

/**
 * NewHScrollBar - Create horizontal scrollbar control
 */
ControlHandle NewHScrollBar(WindowPtr w, const Rect* bounds, short min, short max, short value)
{
    ControlHandle c;
    ScrollBarData* data;

    if (!w || !bounds) return NULL;

    c = NewControl(w, bounds, (ConstStr255Param)"", true, value, min, max, scrollBarProc, 0);
    if (!c) return NULL;

    if ((*c)->contrlData) {
        data = (ScrollBarData*)(*(*c)->contrlData);
        data->vertical = false;
        data->visibleSpan = 1;
        CalcScrollbarRegions(c);
        CalcThumbRect(c);
    }

    return c;
}

/**
 * UpdateScrollThumb - Update thumb for new range/value/visibleSpan
 * Called by List Manager when content changes
 */
void UpdateScrollThumb(ControlHandle c, short value, short min, short max, short visibleSpan)
{
    ScrollBarData* data;

    if (!c || !(*c)->contrlData) return;

    data = (ScrollBarData*)(*(*c)->contrlData);

    (*c)->contrlMin = min;
    (*c)->contrlMax = max;
    (*c)->contrlValue = value;
    data->visibleSpan = visibleSpan > 0 ? visibleSpan : 1;

    CalcThumbRect(c);

    /* Redraw if visible */
    if ((*c)->contrlVis) {
        Draw1Control(c);
    }
}

/**
 * ScrollBarCDEF - Scrollbar control definition function
 */
SInt32 ScrollBarCDEF(SInt16 varCode, ControlHandle theControl, SInt16 message, SInt32 param)
{
    ScrollBarData* data;
    Point pt;
    Rect bounds;

    (void)varCode; /* Unused */

    if (!theControl) return 0;

    switch (message) {
    case initCntl:
        /* Allocate scrollbar data */
        (*theControl)->contrlData = NewHandle(sizeof(ScrollBarData));
        if ((*theControl)->contrlData) {
            data = (ScrollBarData*)(*(*theControl)->contrlData);
            bounds = (*theControl)->contrlRect;

            /* Determine orientation from aspect ratio */
            data->vertical = (bounds.bottom - bounds.top) > (bounds.right - bounds.left);
            data->visibleSpan = 1;
            data->pressedPart = 0;
            data->lastActionTime = 0;
            data->initialDelay = true;

            CalcScrollbarRegions(theControl);
            CalcThumbRect(theControl);
        }
        break;

    case dispCntl:
        if ((*theControl)->contrlData) {
            DisposeHandle((*theControl)->contrlData);
            (*theControl)->contrlData = NULL;
        }
        break;

    case drawCntl:
        DrawScrollBar(theControl);
        break;

    case testCntl:
        pt.h = (short)((param >> 16) & 0xFFFF);
        pt.v = (short)(param & 0xFFFF);
        return HitTestScrollbar(theControl, pt);

    case posCntl:
    case calcCRgns:
    case calcCntlRgn:
        CalcScrollbarRegions(theControl);
        CalcThumbRect(theControl);
        break;
        default: break;
    }

    return 0;
}

/**
 * DrawScrollBar - Draw complete scrollbar
 */
Boolean gZincScrollbarDisabled = false;   /* set by DrawScrollBar for the arrow painter */

void DrawScrollBar(ControlHandle scrollBar)
{
    GrafPtr savePort;
    RgnHandle saveClip;
    ScrollBarData* data;
    Boolean hiliteUp, hiliteDown, hiliteThumb;
    Boolean disabled;

    if (!scrollBar || !(*scrollBar)->contrlData) return;

    data = (ScrollBarData*)(*(*scrollBar)->contrlData);

    /* Save QD state */
    GetPort(&savePort);
    SetPort((GrafPtr)(*scrollBar)->contrlOwner);
    GrafPtr ownerPort = (GrafPtr)(*scrollBar)->contrlOwner;
    saveClip = NewRgn();
    if (saveClip) {
        GetClip(saveClip);
        /* no ClipRect here: it replaced the window's own clip, and a bar drawn inside an update came out blank. The parts paint only inside the bar's rect anyway. */
    }

    SInt32 savedFG = ((GrafPtr)(*scrollBar)->contrlOwner)->fgColor;
    SInt32 savedBG = ((GrafPtr)(*scrollBar)->contrlOwner)->bkColor;

    ForeColor(blackColor);
    BackColor(whiteColor);

    /* Check if disabled */
    disabled = ((*scrollBar)->contrlMax <= (*scrollBar)->contrlMin) ||
               ((*scrollBar)->contrlHilite == (UInt8)inactiveHilite);

    /* Determine hilite states */
    hiliteUp = (data->pressedPart == inUpButton);
    hiliteDown = (data->pressedPart == inDownButton);
    hiliteThumb = (data->pressedPart == inThumb);

    gZincScrollbarDisabled = disabled;

    /* Draw track */
    DrawScrollbarTrack(ownerPort, &data->trackRect);

    /* Draw arrows */
    DrawScrollbarArrow(ownerPort, &data->upArrow, data->vertical ? 0 : 3, hiliteUp);
    DrawScrollbarArrow(ownerPort, &data->downArrow, data->vertical ? 1 : 2, hiliteDown);

    /* A bar with nothing to scroll shows no thumb and light arrows (set above). */
    if (!disabled) {
        DrawScrollbarThumb(ownerPort, scrollBar, hiliteThumb);
    }

    ForeColor(savedFG);
    BackColor(savedBG);

    RESTORE_QD(savePort, saveClip);
}

/**
 * ScrollbarHilite - Highlight a scrollbar part (internal helper)
 */
static void ScrollbarHilite(ControlHandle c, short part)
{
    ScrollBarData* data;

    if (!c || !(*c)->contrlData) return;

    data = (ScrollBarData*)(*(*c)->contrlData);
    data->pressedPart = part;

    if ((*c)->contrlVis) {
        Draw1Control(c);
    }
}

/* Note: TestControl is provided by ControlManager core - no need to redefine */

/**
 * TrackScrollbar - Track mouse in scrollbar until button release
 * Returns part code and sets *outDelta to value change
 * Note: Use this instead of TrackControl for scrollbars when you need delta values
 */
short TrackScrollbar(ControlHandle c, [[maybe_unused]] Point startLocal, short startPart,
                     short modifiers, short* outDelta)
{
    ScrollBarData* data;
    short startValue, newValue, delta;
    Point pt;
    Boolean stillInPart;
    UInt32 now;
    short trackPart;

    (void)modifiers; /* Unused */

    if (!c || !(*c)->contrlData || !outDelta) return 0;

    data = (ScrollBarData*)(*(*c)->contrlData);
    startValue = (*c)->contrlValue;  /* Save initial value for final delta */
    delta = 0;
    trackPart = startPart;

    /* Highlight pressed part */
    ScrollbarHilite(c, startPart);

    if (startPart == inThumb) {
        /* Thumb drag tracking */
        const UInt32 MAX_THUMB_ITERATIONS = 100000;  /* Safety timeout: ~1666 seconds at 60Hz */
        UInt32 loopCount = 0;

        while (StillDown() && loopCount < MAX_THUMB_ITERATIONS) {
            loopCount++;
            GetMouse(&pt);
            newValue = CalcThumbValue(c, pt);
            if (newValue != (*c)->contrlValue) {
                /* OPTIMIZATION: Invalidate only the region affected by thumb movement
                 * instead of redrawing the entire scrollbar control */
                short oldValue = (*c)->contrlValue;
                Rect oldThumbRect, newThumbRect, updateRect;

                /* Calculate old thumb position */
                CalcThumbRectForValue(c, oldValue, &oldThumbRect);

                /* Calculate new thumb position */
                CalcThumbRectForValue(c, newValue, &newThumbRect);

                /* Get union of old and new thumb rectangles */
                extern void UnionRect(const Rect* src1, const Rect* src2, Rect* dstRect);
                UnionRect(&oldThumbRect, &newThumbRect, &updateRect);

                /* Update the control value without full redraw */
                (*c)->contrlValue = newValue;

                /* Invalidate only the affected region for efficient redraw */
                if ((*c)->contrlOwner) {
                    extern void InvalRect(const Rect* badRect);
                    InvalRect(&updateRect);
                }

                /* Redraw just the affected area */
                Draw1Control(c);
            }
        }

        if (loopCount >= MAX_THUMB_ITERATIONS) {
            /* Safety timeout reached - log warning */
            CTRL_LOG_DEBUG("ScrollbarControls: Thumb drag loop timeout after %u iterations\n", loopCount);
        }
    } else if (startPart == inUpButton || startPart == inDownButton ||
               startPart == inPageUp || startPart == inPageDown) {
        /* Arrow or page tracking with repeat */
        Boolean isPage;
        UInt32 initialDelay, repeatRate;

        /* Determine timing based on part type */
        isPage = (startPart == inPageUp || startPart == inPageDown);
        initialDelay = ARROW_INITIAL_DELAY;  /* Same value for both (8 ticks) */
        repeatRate = isPage ? PAGE_REPEAT_RATE : ARROW_REPEAT_RATE;

        data->initialDelay = true;
        data->lastActionTime = TickCount();

        /* Perform initial action */
        if (startPart == inUpButton) {
            delta = -1;
        } else if (startPart == inDownButton) {
            delta = 1;
        } else if (startPart == inPageUp) {
            delta = -data->visibleSpan;
        } else if (startPart == inPageDown) {
            delta = data->visibleSpan;
        }

        newValue = (*c)->contrlValue + delta;
        if (newValue < (*c)->contrlMin) newValue = (*c)->contrlMin;
        if (newValue > (*c)->contrlMax) newValue = (*c)->contrlMax;
        SetControlValue(c, newValue);

        /* Track with repeat using part-specific timing */
        const UInt32 MAX_REPEAT_ITERATIONS = 100000;  /* Safety timeout */
        UInt32 loopCount = 0;

        while (StillDown() && loopCount < MAX_REPEAT_ITERATIONS) {
            loopCount++;
            GetMouse(&pt);
            stillInPart = (HitTestScrollbar(c, pt) == startPart);

            if (stillInPart) {
                now = TickCount();
                if (data->initialDelay) {
                    if (now - data->lastActionTime >= initialDelay) {
                        data->initialDelay = false;
                        data->lastActionTime = now;
                    }
                } else {
                    if (now - data->lastActionTime >= repeatRate) {
                        /* Repeat action */
                        if (startPart == inUpButton) {
                            delta = -1;
                        } else if (startPart == inDownButton) {
                            delta = 1;
                        } else if (startPart == inPageUp) {
                            delta = -data->visibleSpan;
                        } else {
                            delta = data->visibleSpan;
                        }

                        newValue = (*c)->contrlValue + delta;
                        if (newValue < (*c)->contrlMin) newValue = (*c)->contrlMin;
                        if (newValue > (*c)->contrlMax) newValue = (*c)->contrlMax;
                        SetControlValue(c, newValue);

                        data->lastActionTime = now;
                    }
                }

                /* Keep highlighted */
                if (data->pressedPart != startPart) {
                    ScrollbarHilite(c, startPart);
                }
            } else {
                /* Mouse left part - unhighlight */
                if (data->pressedPart == startPart) {
                    ScrollbarHilite(c, 0);
                }
            }
        }

        if (loopCount >= MAX_REPEAT_ITERATIONS) {
            /* Safety timeout reached - log warning */
            CTRL_LOG_DEBUG("ScrollbarControls: Repeat tracking loop timeout after %u iterations\n", loopCount);
        }
    }

    /* Unhighlight */
    ScrollbarHilite(c, 0);

    /* Compute final delta from start to end */
    *outDelta = (*c)->contrlValue - startValue;

    CTRL_LOG_TRACE("TrackScrollbar: part=%d delta=%d\n", trackPart, *outDelta);

    return trackPart;
}

/* ================================================================
 * INTERNAL IMPLEMENTATION
 * ================================================================ */

/**
 * CalcScrollbarRegions - Compute arrow and track rects
 */
static void CalcScrollbarRegions(ControlHandle c)
{
    ScrollBarData* data;
    Rect bounds;

    if (!c || !(*c)->contrlData) return;

    data = (ScrollBarData*)(*(*c)->contrlData);
    bounds = (*c)->contrlRect;

    if (Appearance_GetScrollArrows() == kScrollArrowsTogether) {      /* both arrows at the bottom / right end */
        data->trackRect = bounds;
        data->downArrow = bounds; data->upArrow = bounds;
        if (data->vertical) {
            data->downArrow.top = bounds.bottom - SCROLLBAR_WIDTH;
            data->upArrow.bottom = data->downArrow.top; data->upArrow.top = data->upArrow.bottom - SCROLLBAR_WIDTH;
            data->trackRect.bottom = data->upArrow.top;
        } else {
            data->downArrow.left = bounds.right - SCROLLBAR_WIDTH;
            data->upArrow.right = data->downArrow.left; data->upArrow.left = data->upArrow.right - SCROLLBAR_WIDTH;
            data->trackRect.right = data->upArrow.left;
        }
        return;
    }
    if (data->vertical) {
        /* Vertical: arrows at top/bottom */
        data->upArrow = bounds;
        data->upArrow.bottom = data->upArrow.top + SCROLLBAR_WIDTH;

        data->downArrow = bounds;
        data->downArrow.top = data->downArrow.bottom - SCROLLBAR_WIDTH;

        data->trackRect = bounds;
        data->trackRect.top = data->upArrow.bottom;
        data->trackRect.bottom = data->downArrow.top;
    } else {
        /* Horizontal: arrows at left/right */
        data->upArrow = bounds;
        data->upArrow.right = data->upArrow.left + SCROLLBAR_WIDTH;

        data->downArrow = bounds;
        data->downArrow.left = data->downArrow.right - SCROLLBAR_WIDTH;

        data->trackRect = bounds;
        data->trackRect.left = data->upArrow.right;
        data->trackRect.right = data->downArrow.left;
    }
}

/**
 * CalcThumbRect - Compute thumb rect based on value/range/visibleSpan
 */
static void CalcThumbRect(ControlHandle c)
{
    ScrollBarData* data;
    short range, trackLen, thumbLen, thumbPos;
    short value;

    if (!c || !(*c)->contrlData) return;

    data = (ScrollBarData*)(*(*c)->contrlData);
    range = (*c)->contrlMax - (*c)->contrlMin;
    value = (*c)->contrlValue - (*c)->contrlMin;

    if (data->vertical) {
        trackLen = data->trackRect.bottom - data->trackRect.top;
    } else {
        trackLen = data->trackRect.right - data->trackRect.left;
    }

    if (range <= 0 || trackLen <= 0) {
        /* Disabled or invalid - thumb fills track */
        data->thumbRect = data->trackRect;
        data->pageUpRect = data->trackRect;
        data->pageUpRect.bottom = data->pageUpRect.top;
        data->pageDownRect = data->trackRect;
        data->pageDownRect.top = data->pageDownRect.bottom;
        return;
    }

    /* Proportional thumb: size = (visible / total) * trackLen */
    thumbLen = (data->visibleSpan * trackLen) / (range + data->visibleSpan);
    if (thumbLen < MIN_THUMB_SIZE) thumbLen = MIN_THUMB_SIZE;
    if (thumbLen > trackLen) thumbLen = trackLen;

    /* Thumb position */
    if (range > 0) {
        thumbPos = (value * (trackLen - thumbLen)) / range;
    } else {
        thumbPos = 0;
    }

    /* Build thumb rect */
    if (data->vertical) {
        data->thumbRect = data->trackRect;
        data->thumbRect.top += thumbPos;
        data->thumbRect.bottom = data->thumbRect.top + thumbLen;

        /* Page areas */
        data->pageUpRect = data->trackRect;
        data->pageUpRect.bottom = data->thumbRect.top;

        data->pageDownRect = data->trackRect;
        data->pageDownRect.top = data->thumbRect.bottom;
    } else {
        data->thumbRect = data->trackRect;
        data->thumbRect.left += thumbPos;
        data->thumbRect.right = data->thumbRect.left + thumbLen;

        data->pageUpRect = data->trackRect;
        data->pageUpRect.right = data->thumbRect.left;

        data->pageDownRect = data->trackRect;
        data->pageDownRect.left = data->thumbRect.right;
    }
}

/**
 * CalcThumbRectForValue - Compute thumb rect for a specific value
 * This is a helper function for optimized scrollbar dragging
 */
static void CalcThumbRectForValue(ControlHandle c, short value, Rect* thumbRect)
{
    ScrollBarData* data;
    short range, trackLen, thumbLen, thumbPos;
    short relValue;

    if (!c || !(*c)->contrlData || !thumbRect) return;

    data = (ScrollBarData*)(*(*c)->contrlData);
    range = (*c)->contrlMax - (*c)->contrlMin;
    relValue = value - (*c)->contrlMin;

    if (data->vertical) {
        trackLen = data->trackRect.bottom - data->trackRect.top;
    } else {
        trackLen = data->trackRect.right - data->trackRect.left;
    }

    if (range <= 0 || trackLen <= 0) {
        /* Disabled or invalid - thumb fills track */
        *thumbRect = data->trackRect;
        return;
    }

    /* Proportional thumb: size = (visible / total) * trackLen */
    thumbLen = (data->visibleSpan * trackLen) / (range + data->visibleSpan);
    if (thumbLen < MIN_THUMB_SIZE) thumbLen = MIN_THUMB_SIZE;
    if (thumbLen > trackLen) thumbLen = trackLen;

    /* Thumb position */
    if (range > 0) {
        thumbPos = (relValue * (trackLen - thumbLen)) / range;
    } else {
        thumbPos = 0;
    }

    /* Build thumb rect */
    if (data->vertical) {
        *thumbRect = data->trackRect;
        thumbRect->top += thumbPos;
        thumbRect->bottom = thumbRect->top + thumbLen;
    } else {
        *thumbRect = data->trackRect;
        thumbRect->left += thumbPos;
        thumbRect->right = thumbRect->left + thumbLen;
    }
}

/**
 * DrawScrollbarArrow - Draw arrow button
 * direction: 0=up, 1=down, 2=right, 3=left
 */
/* A 9x9 line arrow pointing up: a shaft with an open chevron head. The other
 * three directions are the same bitmap flipped or transposed. */
static const char kZincArrowUp[9][10] = {
    "....#....",
    "...###...",
    "..#.#.#..",
    ".#..#..#.",
    "....#....",
    "....#....",
    "....#....",
    "....#....",
    "....#....",
};

static void DrawScrollbarArrow(GrafPtr port, const Rect* r, short direction, Boolean hilite)
{
    /* Disabled bars (nothing to scroll) draw their arrows light. */
    extern Boolean gZincScrollbarDisabled;
    UInt32 ink = gZincScrollbarDisabled ? ZSB_ARROW_OFF : ZSB_ARROW;

    /* Dark frame fills the whole button; the white box sits inside it. */
    FillSolidRectInPort(port, r, ZSB_FRAME);
    Rect box = *r;
    box.left += ZSB_MARGIN; box.top += ZSB_MARGIN; box.right -= ZSB_MARGIN; box.bottom -= ZSB_MARGIN;
    FillSolidRectInPort(port, &box, hilite ? ZSB_FACE_PRESSED : ZSB_FACE);

    /* The arrow, centred in the box. direction: 0 up, 1 down, 2 right, 3 left. */
    short ox = (short)(box.left + ((box.right - box.left) - 9) / 2);
    short oy = (short)(box.top + ((box.bottom - box.top) - 9) / 2);
    for (short row = 0; row < 9; row++) {
        for (short col = 0; col < 9; col++) {
            short sr, sc;                       /* source pixel in the upward bitmap */
            switch (direction) {
                case 0:  sr = row;       sc = col;       break;   /* up */
                case 1:  sr = 8 - row;   sc = col;       break;   /* down */
                case 2:  sr = 8 - col;   sc = row;       break;   /* right: up rotated clockwise */
                default: sr = col;       sc = 8 - row;   break;   /* left: up rotated counter-clockwise */
            }
            if (kZincArrowUp[sr][sc] == '#') {
                Rect px;
                SetRect(&px, ox + col, oy + row, ox + col + 1, oy + row + 1);
                FillSolidRectInPort(port, &px, ink);
            }
        }
    }
}

/**
 * DrawScrollbarThumb - the purple thumb box (not drawn on a disabled bar)
 */
static void DrawZincThumb(GrafPtr port, Rect thumb, Boolean vertical, Boolean pressed)
{
    /* Keep the thumb inside the track's white face, not over its dark frame. */
    if (vertical) { thumb.left += ZSB_MARGIN; thumb.right -= ZSB_MARGIN; }
    else          { thumb.top += ZSB_MARGIN;  thumb.bottom -= ZSB_MARGIN; }

    if (thumb.right <= thumb.left + 2 || thumb.bottom <= thumb.top + 2) {
        return;
    }

    FillSolidRectInPort(port, &thumb, ZSB_FRAME);                  /* 1-pixel outline */
    Rect face = thumb;
    face.left += 1; face.top += 1; face.right -= 1; face.bottom -= 1;
    FillSolidRectInPort(port, &face, pressed ? ZSB_THUMB_DOWN : ZSB_THUMB);
}

static void DrawScrollbarThumb(GrafPtr port, ControlHandle c, Boolean hilite)
{
    ScrollBarData* data;

    if (!c || !(*c)->contrlData) return;

    data = (ScrollBarData*)(*(*c)->contrlData);
    DrawZincThumb(port, data->thumbRect, data->vertical, hilite);
}

/**
 * DrawScrollbarTrack - the track: a dark frame with a white face
 */
static void DrawScrollbarTrack(GrafPtr port, const Rect* r)
{
    FillSolidRectInPort(port, r, ZSB_FRAME);
    /* The frame between a button and the track is the button's own margin, so the
     * face only needs insetting across the bar's width. */
    Rect face = *r;
    if ((r->bottom - r->top) >= (r->right - r->left)) { face.left += ZSB_MARGIN; face.right -= ZSB_MARGIN; }   /* vertical */
    else                                              { face.top += ZSB_MARGIN;  face.bottom -= ZSB_MARGIN; }  /* horizontal */
    FillSolidRectInPort(port, &face, ZSB_FACE);
}

/**
 * HitTestScrollbar - Return part code for point
 */
static short HitTestScrollbar(ControlHandle c, Point pt)
{
    ScrollBarData* data;

    if (!c || !(*c)->contrlData) return 0;

    /* Disabled scrollbars return inNothing (0) */
    if ((*c)->contrlMax <= (*c)->contrlMin ||
        (*c)->contrlHilite == (UInt8)inactiveHilite) {
        return 0;
    }

    data = (ScrollBarData*)(*(*c)->contrlData);

    if (PtInRect(pt, &data->upArrow)) return inUpButton;
    if (PtInRect(pt, &data->downArrow)) return inDownButton;
    if (PtInRect(pt, &data->thumbRect)) return inThumb;
    if (PtInRect(pt, &data->pageUpRect)) return inPageUp;
    if (PtInRect(pt, &data->pageDownRect)) return inPageDown;

    return 0;
}

/**
 * CalcThumbValue - Calculate value from thumb drag point
 */
static short CalcThumbValue(ControlHandle c, Point pt)
{
    ScrollBarData* data;
    short range, trackLen, thumbLen;
    short mousePos, trackStart;
    SInt32 newValue;

    if (!c || !(*c)->contrlData) return (*c)->contrlValue;

    data = (ScrollBarData*)(*(*c)->contrlData);
    range = (*c)->contrlMax - (*c)->contrlMin;

    if (range <= 0) return (*c)->contrlValue;

    if (data->vertical) {
        trackLen = data->trackRect.bottom - data->trackRect.top;
        thumbLen = data->thumbRect.bottom - data->thumbRect.top;
        mousePos = pt.v;
        trackStart = data->trackRect.top;
    } else {
        trackLen = data->trackRect.right - data->trackRect.left;
        thumbLen = data->thumbRect.right - data->thumbRect.left;
        mousePos = pt.h;
        trackStart = data->trackRect.left;
    }

    if (trackLen <= thumbLen) return (*c)->contrlValue;

    /* Map mouse position to value */
    newValue = ((mousePos - trackStart) * (SInt32)range) / (trackLen - thumbLen);
    newValue += (*c)->contrlMin;

    /* Clamp */
    if (newValue < (*c)->contrlMin) newValue = (*c)->contrlMin;
    if (newValue > (*c)->contrlMax) newValue = (*c)->contrlMax;

    return (short)newValue;
}

/**
 * RegisterScrollBarControlType - Register scrollbar CDEF
 */
void RegisterScrollBarControlType(void)
{
    RegisterControlType(scrollBarProc, ScrollBarCDEF);
    CTRL_LOG_DEBUG("Scrollbar control type registered (procID=%d)\n", scrollBarProc);
}

/**
 * IsScrollBarControl - Check if control is a scrollbar
 */
Boolean IsScrollBarControl(ControlHandle c)
{
    if (!c) return false;
    return (GetControlVariant(c) & 0xFFF0) == scrollBarProc;
}

/**
 * SetScrollBarPageSize - Set page size (visibleSpan)
 */
void SetScrollBarPageSize(ControlHandle c, SInt16 pageSize)
{
    ScrollBarData* data;

    if (!c || !(*c)->contrlData || pageSize < 1) return;

    data = (ScrollBarData*)(*(*c)->contrlData);
    data->visibleSpan = pageSize;

    CalcThumbRect(c);
    if ((*c)->contrlVis) Draw1Control(c);
}

/**
 * GetScrollBarPageSize - Get page size
 */
SInt16 GetScrollBarPageSize(ControlHandle c)
{
    ScrollBarData* data;

    if (!c || !(*c)->contrlData) return 0;

    data = (ScrollBarData*)(*(*c)->contrlData);
    return data->visibleSpan;
}

/**
 * SetScrollBarLiveTracking - Enable/disable live tracking (ignored for now)
 */
void SetScrollBarLiveTracking(ControlHandle c, Boolean liveTracking)
{
    (void)c;
    (void)liveTracking;
    /* Live tracking always enabled in this implementation */
}

/**
 * GetScrollBarLiveTracking - Get live tracking state
 */
Boolean GetScrollBarLiveTracking(ControlHandle c)
{
    (void)c;
    return true; /* Always enabled */
}

/* Usage example (for documentation):
 *
 * // Create scrollbars
 * ControlHandle vScroll = NewVScrollBar(win, &vRect, 0, maxRows - 1, 0);
 * ControlHandle hScroll = NewHScrollBar(win, &hRect, 0, maxCols - 1, 0);
 *
 * // Attach to list
 * LAttachScrollbars(list, vScroll, hScroll);
 *
 * // On mouse down in scrollbar
 * short part = TestControl(vScroll, localPt);
 * if (part) {
 *     short delta = 0;
 *     TrackScrollbar(vScroll, localPt, part, 0, &delta);
 *     if (delta) {
 *         LScroll(list, delta, 0);
 *     }
 * }
 */


/* ---- Zinc scroll bars for windows that scroll themselves (the Finder) ----------
 * No control record: the caller owns the scroll position and passes it in. Rects
 * are in the port's local coordinates. A bar is: arrow button, track, arrow button.
 *   scroll   0 .. maxScroll        where the view is now
 *   viewSpan / contentSpan         visible length and total length, for the thumb size
 */
static void ZincBarParts(const Rect* r, Boolean vertical, Rect* a1, Rect* a2, Rect* track)
{
    *a1 = *r; *a2 = *r; *track = *r;
    if (Appearance_GetScrollArrows() == kScrollArrowsTogether) {      /* both arrows at the bottom / right end */
        if (vertical) { a2->top = a2->bottom - SCROLLBAR_WIDTH; a1->bottom = a2->top; a1->top = a1->bottom - SCROLLBAR_WIDTH; track->bottom = a1->top; }
        else          { a2->left = a2->right - SCROLLBAR_WIDTH; a1->right = a2->left; a1->left = a1->right - SCROLLBAR_WIDTH; track->right = a1->left; }
        return;
    }
    if (vertical) {
        a1->bottom = a1->top + SCROLLBAR_WIDTH;
        a2->top = a2->bottom - SCROLLBAR_WIDTH;
        track->top = a1->bottom; track->bottom = a2->top;
    } else {
        a1->right = a1->left + SCROLLBAR_WIDTH;
        a2->left = a2->right - SCROLLBAR_WIDTH;
        track->left = a1->right; track->right = a2->left;
    }
}

/* The thumb's rectangle within the bar; empty if there is nothing to scroll. */
void ZincScrollBar_GetThumb(const Rect* r, Boolean vertical, long scroll, long maxScroll,
                            long viewSpan, long contentSpan, Rect* thumb)
{
    Rect a1, a2, track;
    ZincBarParts(r, vertical, &a1, &a2, &track);
    SetRect(thumb, 0, 0, 0, 0);
    if (maxScroll <= 0 || contentSpan <= 0) return;

    long trackLen = vertical ? (track.bottom - track.top) : (track.right - track.left);
    if (trackLen <= 0) return;
    long thumbLen = trackLen * viewSpan / contentSpan;
    if (thumbLen < 16) thumbLen = 16;
    if (thumbLen > trackLen) thumbLen = trackLen;
    if (scroll < 0) scroll = 0;
    if (scroll > maxScroll) scroll = maxScroll;
    long pos = (trackLen - thumbLen) * scroll / maxScroll;

    *thumb = track;
    if (vertical) { thumb->top = (short)(track.top + pos); thumb->bottom = (short)(thumb->top + thumbLen); }
    else          { thumb->left = (short)(track.left + pos); thumb->right = (short)(thumb->left + thumbLen); }
}

/* pressedPart: 0 none, 1 first arrow, 2 second arrow, 5 thumb (as ZincScrollBar_HitTest). */
void ZincScrollBar_Draw(GrafPtr port, const Rect* r, Boolean vertical, long scroll, long maxScroll,
                        long viewSpan, long contentSpan, short pressedPart)
{
    Rect a1, a2, track, thumb;
    ZincBarParts(r, vertical, &a1, &a2, &track);
    Boolean enabled = (maxScroll > 0 && contentSpan > 0);

    gZincScrollbarDisabled = !enabled;
    DrawScrollbarTrack(port, &track);
    DrawScrollbarArrow(port, &a1, vertical ? 0 : 3, enabled && pressedPart == 1);
    DrawScrollbarArrow(port, &a2, vertical ? 1 : 2, enabled && pressedPart == 2);
    gZincScrollbarDisabled = false;

    if (enabled) {
        ZincScrollBar_GetThumb(r, vertical, scroll, maxScroll, viewSpan, contentSpan, &thumb);
        if (thumb.right > thumb.left && thumb.bottom > thumb.top)
            DrawZincThumb(port, thumb, vertical, pressedPart == 5);
    }
}

/* 0 none, 1 first arrow (up/left), 2 second arrow (down/right), 3 page before the
 * thumb, 4 page after it, 5 the thumb. A disabled bar answers 0. */
short ZincScrollBar_HitTest(const Rect* r, Boolean vertical, long scroll, long maxScroll,
                            long viewSpan, long contentSpan, Point pt)
{
    if (pt.h < r->left || pt.h >= r->right || pt.v < r->top || pt.v >= r->bottom) return 0;
    if (maxScroll <= 0 || contentSpan <= 0) return 0;

    Rect a1, a2, track, thumb;
    ZincBarParts(r, vertical, &a1, &a2, &track);
    if (PtInRect(pt, &a1)) return 1;
    if (PtInRect(pt, &a2)) return 2;
    ZincScrollBar_GetThumb(r, vertical, scroll, maxScroll, viewSpan, contentSpan, &thumb);
    if (PtInRect(pt, &thumb)) return 5;
    long coord = vertical ? pt.v : pt.h;
    long thumbStart = vertical ? thumb.top : thumb.left;
    return coord < thumbStart ? 3 : 4;
}

/* How far one pixel of thumb travel moves the view, for dragging: scroll units per pixel x 1024. */
long ZincScrollBar_DragRatio(const Rect* r, Boolean vertical, long maxScroll, long viewSpan, long contentSpan)
{
    Rect a1, a2, track, thumb;
    ZincBarParts(r, vertical, &a1, &a2, &track);
    ZincScrollBar_GetThumb(r, vertical, 0, maxScroll, viewSpan, contentSpan, &thumb);
    long trackLen = vertical ? (track.bottom - track.top) : (track.right - track.left);
    long thumbLen = vertical ? (thumb.bottom - thumb.top) : (thumb.right - thumb.left);
    long travel = trackLen - thumbLen;
    return travel > 0 ? (maxScroll * 1024L / travel) : 0;
}
