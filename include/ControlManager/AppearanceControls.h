/* AppearanceControls.h - controls for the Appearance-numbered CDEFs LazarusOS draws itself (see AppearanceControls.c) */
#ifndef APPEARANCE_CONTROLS_H
#define APPEARANCE_CONTROLS_H
#include "SystemTypes.h"

/* procIDs for NewControl (CDEF number * 16 + variant) */
enum {
    kSliderProc        = 48,    /* part inThumb (129), inPageUp (22), inPageDown (23) */
    kDisclosureProc    = 64,    /* part 1; value 0 closed, 1 open; TrackControl toggles it on release */
    kProgressProc      = 80,    /* value/min/max; max 0 = barber pole, value is the animation step */
    kLittleArrowsProc  = 96,    /* parts inUpButton (20), inDownButton (21): use the action proc */
    kChasingArrowsProc = 112,   /* value 0..11 is the step */
    kTabBarProc        = 128,   /* title "A|B|C", value = selected tab (1-based), part = tab; TrackControl selects */
    kGroupBoxProc      = 160,   /* title = the box's title; takes no clicks */
    kPlacardProc       = 224    /* diamond button, part 1; value 1 = selected */
};

void RegisterAppearanceControlTypes(void);

/* Called by TrackControl first: runs the drag/toggle for the controls above and returns true (with the part in *result),
 * or returns false for any other control. */
Boolean Appearance_TrackControl(ControlHandle c, Point start, SInt16 part, SInt16* result);

/* ---- internal declarations (were defined without a prototype) ---- */
SInt32 ChasingArrowsCDEF(SInt16 varCode, ControlHandle c, SInt16 msg, SInt32 param);
SInt32 TabBarCDEF(SInt16 varCode, ControlHandle c, SInt16 msg, SInt32 param);
SInt32 GroupBoxCDEF(SInt16 varCode, ControlHandle c, SInt16 msg, SInt32 param);
SInt32 PlacardCDEF(SInt16 varCode, ControlHandle c, SInt16 msg, SInt32 param);
SInt32 SliderCDEF(SInt16 varCode, ControlHandle c, SInt16 msg, SInt32 param);
SInt32 DisclosureCDEF(SInt16 varCode, ControlHandle c, SInt16 msg, SInt32 param);
SInt32 ProgressCDEF(SInt16 varCode, ControlHandle c, SInt16 msg, SInt32 param);
SInt32 LittleArrowsCDEF(SInt16 varCode, ControlHandle c, SInt16 msg, SInt32 param);
#endif
