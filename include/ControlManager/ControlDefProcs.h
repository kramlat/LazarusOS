/*
 * ControlDefProcs.h - LazarusOS's own control definitions: CDEF 0 (push button) and CDEF 1 (scroll bar)
 *
 * The same idea as the menu and window definitions (MenuDefProcs.h, WindowDefProcs.h): one merged set, in the System
 * file under the System's own IDs (CDEF 0 is the button family, CDEF 1 the scroll bar), original and native. Only the
 * controls that have been drawn for LazarusOS are here; checkboxes, radio buttons, pop-ups and the rest keep the classic
 * drawing until their art exists, and move over one at a time as it arrives.
 *
 *   CDEF 0  push button: a flat, slightly dark rounded face in a 2 px border, bold title, heavier ring when default
 *   CDEF 1  scroll bar:  zinc - dark frame, white track, arrow boxes, purple thumb
 */
#ifndef CONTROL_DEF_PROCS_H
#define CONTROL_DEF_PROCS_H

#include "SystemTypes.h"

/* Colours are 0xAARRGGBB. */
typedef struct CDEFPushButton {
    SInt16 id;                              /* CDEF resource ID: 0 */
    UInt32 edge;                            /* border and title of an enabled button, and the default ring */
    UInt32 face;                            /* the rounded face */
    UInt32 gap;                             /* grey gap between a default button and its ring */
    UInt32 pressed;                         /* the face while the mouse is down */
    UInt32 dim;                             /* border and title of a disabled button */
} CDEFPushButton;

typedef struct CDEFScrollBar {
    SInt16 id;                              /* CDEF resource ID: 1 */
    SInt16 margin;                          /* dark frame around each part, in pixels */
    UInt32 border;                          /* the dark frame */
    UInt32 face;                            /* track and arrow-box face */
    UInt32 facePressed;                     /* an arrow box while pressed */
    UInt32 arrow;                           /* arrow ink */
    UInt32 arrowOff;                        /* arrow ink on a bar with nothing to scroll */
    UInt32 thumb;                           /* the thumb (purple) */
    UInt32 thumbPressed;                    /* the thumb while dragged */
} CDEFScrollBar;

typedef struct CDEFTab {
    SInt16 id;                              /* CDEF resource ID: 8 */
    SInt16 padding;                         /* space either side of a tab's title, in pixels */
    UInt32 outline;                         /* the 1 px border around each tab */
    UInt32 face;                            /* a tab that is not selected */
    UInt32 faceSelected;                    /* the selected tab (light, with a purple tint) */
    UInt32 text;                            /* title ink */
    UInt32 textDisabled;                    /* title ink of a disabled tab bar */
} CDEFTab;

const CDEFPushButton* CDEF_PushButton(void);
const CDEFScrollBar*  CDEF_ScrollBar(void);
const CDEFTab*        CDEF_Tab(void);

/* Draw a checkbox's box with its top left at box->left/top in the current port, ZCB_SIZE (14) pixels square.
 * state: 0 unchecked, 1 checked (X), 2 mixed. */
void CTL_DrawCheckBox(const Rect* box, short state, Boolean enabled, Boolean pressed);
#define CTL_CHECKBOX_SIZE 14

/* Draw a radio button's circle, the same size and states as the checkbox (0 off, 1 on, 2 mixed). */
void CTL_DrawRadio(const Rect* box, short state, Boolean enabled, Boolean pressed);

/* Draw a row of tabs filling `bounds` in the current port (local coordinates): titles[0..count-1] left to right, each
 * as wide as its title plus the padding, `selected` (0-based, or -1) drawn light and joined to the pane below. Returns the
 * x position just past the last tab, so a caller can place something after it. */
short CTL_DrawTabs(const Rect* bounds, const unsigned char* const titles[], short count, short selected, Boolean enabled);

/* Read CDEF 0 and CDEF 1 from the System file (needs the Resource Manager). A missing or malformed record leaves the
 * built-in look. Returns how many of the two came from the file (0-2). */
int ControlDef_LoadFromSystem(void);

#endif /* CONTROL_DEF_PROCS_H */
