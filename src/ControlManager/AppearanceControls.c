/*
 * AppearanceControls.c - the control definitions for the controls drawn for LazarusOS (see ControlDefProcs.c for the art)
 *
 * Each is a classic CDEF-shaped function registered under its Appearance number (procID = CDEF * 16 + variant):
 *   slider 48, disclosure triangle 64, progress bar 80, little arrows 96, chasing arrows 112, tab bar 128,
 *   group box 160, placard 224.
 * Values live in the usual contrlValue/Min/Max. A tab bar keeps its titles in the control title separated by '|'
 * ("Disk|Network|Trash") and its selected tab, 1-based, in the value; a group box's title is its control title.
 * TrackControl hands the controls that need a drag or a toggle (slider, disclosure triangle, tab bar, placard) to
 * Appearance_TrackControl below.
 */
#include "SystemTypes.h"
#include "ControlManager/ControlManager.h"
#include "ControlManager/ControlTypes.h"
#include "ControlManager/ControlDefProcs.h"
#include "ControlManager/AppearanceControls.h"
#include "QuickDraw/QuickDraw.h"
#include "EventManager/EventManager.h"
#include "ControlManager/ControlPoint.h"
#include "Platform/x86_64/ps2.h"
#include "EventManager/MouseEvents.h"
#include "PS2Controller.h"
#include "TimeManager/TimeBase.h"


static Boolean Active(ControlHandle c) { return (*c)->contrlHilite != inactiveHilite; }

static short Variant16(ControlHandle c) { return (short)(GetControlVariant(c) & 0xFFF0); }

/* a tab bar's titles, split at '|' into Pascal strings */
#define kMaxTabs 8
typedef struct { unsigned char s[kMaxTabs][64]; const unsigned char* p[kMaxTabs]; short n; } TabTitles;
static void SplitTabs(ControlHandle c, TabTitles* t) {
    t->n = 0;
    const unsigned char* title = (*c)->contrlTitle;
    short len = title[0], start = 1;
    for (short i = 1; i <= len + 1 && t->n < kMaxTabs; i++) {
        if (i == len + 1 || title[i] == '|') {
            short l = (short)(i - start); if (l > 63) l = 63;
            t->s[t->n][0] = (unsigned char)l;
            for (short k = 0; k < l; k++) t->s[t->n][k + 1] = title[start + k];
            t->p[t->n] = t->s[t->n];
            t->n++;
            start = (short)(i + 1);
        }
    }
}

SInt32 SliderCDEF(SInt16 varCode, ControlHandle c, SInt16 msg, SInt32 param) {
    (void)varCode;
    Rect* r = &(*c)->contrlRect;
    switch (msg) {
    case drawCntl:
        EraseRect(r);
        CTL_DrawSlider(r, (*c)->contrlValue, (*c)->contrlMin, (*c)->contrlMax, Active(c), (*c)->contrlHilite == inThumb);
        break;
    case testCntl: {
        Point pt = ControlParamToPoint(param);
        if (!PtInRect(pt, r)) return 0;
        Rect th; CTL_SliderThumbRect(r, (*c)->contrlValue, (*c)->contrlMin, (*c)->contrlMax, &th);
        if (PtInRect(pt, &th)) return inThumb;
        return pt.h < th.left ? inPageUp : inPageDown;
    }
        default: break;
    }
    return 0;
}

SInt32 DisclosureCDEF(SInt16 varCode, ControlHandle c, SInt16 msg, SInt32 param) {
    (void)varCode;
    Rect* r = &(*c)->contrlRect;
    switch (msg) {
    case drawCntl: {
        EraseRect(r);
        short l = (short)(r->left + (r->right - r->left - CTL_DISCLOSURE_SIZE) / 2);
        short t = (short)(r->top + (r->bottom - r->top - CTL_DISCLOSURE_SIZE) / 2);
        CTL_DrawDisclosure(l, t, (*c)->contrlValue != 0, Active(c), (*c)->contrlHilite == 1);
        break;
    }
    case testCntl: return PtInRect(ControlParamToPoint(param), r) ? 1 : 0;
        default: break;
    }
    return 0;
}

/* Progress bar: value between min and max. A maximum of 0 means the amount is unknown: the barber pole, whose value is the
 * animation step (the owner bumps it on a timer). */
SInt32 ProgressCDEF(SInt16 varCode, ControlHandle c, SInt16 msg, SInt32 param) {
    (void)varCode; (void)param;
    if (msg == drawCntl) {
        Rect* r = &(*c)->contrlRect;
        if ((*c)->contrlMax == 0)           /* maximum 0: indeterminate, the value is the animation step */
            CTL_DrawProgressBusy(r, (*c)->contrlValue, Active(c));
        else
            CTL_DrawProgress(r, (*c)->contrlValue - (*c)->contrlMin, (*c)->contrlMax - (*c)->contrlMin, Active(c));
    }
    return 0;
}

/* Little arrows: part 20 = up, 21 = down; hilite says which is pressed. */
SInt32 LittleArrowsCDEF(SInt16 varCode, ControlHandle c, SInt16 msg, SInt32 param) {
    (void)varCode;
    Rect* r = &(*c)->contrlRect;
    switch (msg) {
    case drawCntl:
        CTL_DrawLittleArrows(r->left, r->top, Active(c), (*c)->contrlHilite == inUpButton ? 1 : ((*c)->contrlHilite == inDownButton ? 2 : 0));
        break;
    case testCntl: {
        Point pt = ControlParamToPoint(param);
        if (!PtInRect(pt, r)) return 0;
        return pt.v < (r->top + r->bottom) / 2 ? inUpButton : inDownButton;
    }
        default: break;
    }
    return 0;
}

/* Chasing arrows: the value is the step (0..11); the owner bumps it on a timer. */
SInt32 ChasingArrowsCDEF(SInt16 varCode, ControlHandle c, SInt16 msg, SInt32 param) {
    (void)varCode; (void)param;
    if (msg == drawCntl) {
        Rect* r = &(*c)->contrlRect;
        EraseRect(r);
        CTL_DrawChasingArrows(r->left, r->top, (*c)->contrlValue, Active(c));
    }
    return 0;
}

/* Tab bar: parts 1..n are the tabs; the pane below is the owner's. */
SInt32 TabBarCDEF(SInt16 varCode, ControlHandle c, SInt16 msg, SInt32 param) {
    (void)varCode;
    TabTitles t;
    switch (msg) {
    case drawCntl:
        SplitTabs(c, &t);
        EraseRect(&(*c)->contrlRect);
        CTL_DrawTabs(&(*c)->contrlRect, t.p, t.n, (*c)->contrlValue - 1, Active(c));
        break;
    case testCntl:
        SplitTabs(c, &t);
        return (SInt32)(CTL_TabHit(&(*c)->contrlRect, t.p, t.n, ControlParamToPoint(param)) + 1);
        default: break;
    }
    return 0;
}

SInt32 GroupBoxCDEF(SInt16 varCode, ControlHandle c, SInt16 msg, SInt32 param) {
    (void)varCode; (void)param;
    if (msg == drawCntl) CTL_DrawGroupBox(&(*c)->contrlRect, (*c)->contrlTitle, Active(c));
    return 0;                                      /* a group box takes no clicks: testCntl is 0 */
}

/* Placard: a diamond button; value 0 normal, 1 selected, pressed while the mouse is down. */
SInt32 PlacardCDEF(SInt16 varCode, ControlHandle c, SInt16 msg, SInt32 param) {
    (void)varCode;
    Rect* r = &(*c)->contrlRect;
    switch (msg) {
    case drawCntl: {
        EraseRect(r);
        short l = (short)(r->left + (r->right - r->left - CTL_PLACARD_SIZE) / 2), t = (short)(r->top + (r->bottom - r->top - CTL_PLACARD_SIZE) / 2);
        CTL_DrawPlacard(l, t, (*c)->contrlHilite == 1 ? 1 : ((*c)->contrlValue ? 2 : 0), Active(c));
        break;
    }
    case testCntl: return PtInRect(ControlParamToPoint(param), r) ? 1 : 0;
        default: break;
    }
    return 0;
}

void RegisterAppearanceControlTypes(void) {
    RegisterControlType(48,  SliderCDEF);
    RegisterControlType(64,  DisclosureCDEF);
    RegisterControlType(80,  ProgressCDEF);
    RegisterControlType(96,  LittleArrowsCDEF);
    RegisterControlType(112, ChasingArrowsCDEF);
    RegisterControlType(128, TabBarCDEF);
    RegisterControlType(160, GroupBoxCDEF);
    RegisterControlType(224, PlacardCDEF);
}

/* ---- tracking ------------------------------------------------------------------------------------------------------ */
static Point LocalMouse(ControlHandle c) {
    Point p; GrafPtr save; GetPort(&save);
    if ((*c)->contrlOwner) SetPort((GrafPtr)(*c)->contrlOwner);
    GetMouseLocal(&p);
    SetPort(save);
    return p;
}

static SInt16 TrackSlider(ControlHandle c, Point start, SInt16 part) {
    Rect r = (*c)->contrlRect;
    SInt16 min = (*c)->contrlMin, max = (*c)->contrlMax;
    if (part == inThumb) {
        Rect th; CTL_SliderThumbRect(&r, (*c)->contrlValue, min, max, &th);
        short grab = (short)(start.h - th.left);
        HiliteControl(c, inThumb);
        while (StillDown()) {
            Point p = LocalMouse(c);
            SetControlValue(c, (SInt16)CTL_SliderValueAt(&r, (short)(p.h - grab), min, max));
        }
        HiliteControl(c, 0);
        return inThumb;
    }
    /* the track: step a tenth of the range toward the mouse, repeating while it is held and the thumb has not arrived */
    SInt16 step = (SInt16)((max - min) / 10); if (step < 1) step = 1;
    UInt32 last = 0;
    while (StillDown()) {
        UInt32 now = TickCount();
        if (now - last >= 6) {
            Point p = LocalMouse(c); Rect th; CTL_SliderThumbRect(&r, (*c)->contrlValue, min, max, &th);
            if (p.h < th.left) SetControlValue(c, (SInt16)((*c)->contrlValue - step));
            else if (p.h >= th.right) SetControlValue(c, (SInt16)((*c)->contrlValue + step));
            last = now;
        }
    }
    return part;
}

/* hold the part pressed while the mouse is inside it; true if it was released inside */
static Boolean HoldPressed(ControlHandle c, SInt16 part) {
    HiliteControl(c, part);
    while (StillDown()) {
        Point p = LocalMouse(c);
        SInt16 now = TestControl(c, p) ? part : 0;
        if ((*c)->contrlHilite != now) HiliteControl(c, now);
    }
    Boolean inside = (*c)->contrlHilite == part;
    HiliteControl(c, 0);
    return inside;
}

Boolean Appearance_TrackControl(ControlHandle c, Point start, SInt16 part, SInt16* result) {
    switch (Variant16(c)) {
    case 48:  *result = TrackSlider(c, start, part); return true;
    case 64:  if (HoldPressed(c, part)) { SetControlValue(c, (*c)->contrlValue ? 0 : 1); *result = part; } else *result = 0; return true;
    case 128: SetControlValue(c, (SInt16)part); *result = part; while (StillDown()) {} return true;   /* a tab selects as the mouse goes down */
    case 224: *result = HoldPressed(c, part) ? part : 0; return true;
        default: break;
    }
    return false;
}
