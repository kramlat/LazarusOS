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

/* The controls drawn from the supplied art, all in the current port and local coordinates.
 * Pop-up button (CDEF 25): the rounded bar with its arrow cap at the right; 22 px tall is the drawing's height.
 * Text box (CDEF 17): the frame only; the text is the caller's. */
void CTL_DrawPopupButton(const Rect* r, Boolean enabled, Boolean pressed);
void CTL_DrawEditFrame(const Rect* r, Boolean enabled);

/* Little arrows (CDEF 6): the 21 x 22 up/down pair with its top left at (left, top). pressedPart: 0 none, 1 up, 2 down.
 * Stepper field: a text frame with the little arrows at its right edge, for number fields (and the clock); 22 px tall.
 * Disclosure triangle (CDEF 4): a 12 x 12 chevron, right-pointing closed, down-pointing open.
 * Splitter: a vertical pane divider, CTL_SPLITTER_W wide, as tall as r, with four grip dots in the middle. */
#define CTL_LITTLE_ARROWS_W 21
#define CTL_LITTLE_ARROWS_H 22
#define CTL_DISCLOSURE_SIZE 12
#define CTL_SPLITTER_W 7
void CTL_DrawLittleArrows(short left, short top, Boolean enabled, short pressedPart);
void CTL_DrawStepperField(const Rect* r, Boolean enabled, short pressedPart);
void CTL_DrawDisclosure(short left, short top, Boolean open, Boolean enabled, Boolean pressed);
void CTL_DrawSplitter(const Rect* r, Boolean enabled);

/* Window header (CDEF 21): a table header button's cell stretched across r, with its 2 px line along the bottom. */
void CTL_DrawWindowHeader(const Rect* r);

/* Horizontal splitter (panes stacked top and bottom): CTL_SPLITTER_W tall, as wide as r.
 * Image well (CDEF 11): the text box frame around a picture.
 * Placard (CDEF 14): a 16 x 16 diamond button; state 0 normal, 1 pressed, 2 selected.
 * Chasing arrows (CDEF 7): 16 x 16, phase 0..11 turns it a step clockwise each. Busy progress bar: barber pole. */
#define CTL_PLACARD_SIZE 16
#define CTL_CHASING_SIZE 16
void CTL_DrawSplitterH(const Rect* r, Boolean enabled);
void CTL_DrawImageWell(const Rect* r, Boolean enabled);
void CTL_DrawPlacard(short left, short top, short state, Boolean enabled);
void CTL_DrawChasingArrows(short left, short top, short phase, Boolean enabled);
void CTL_DrawProgressBusy(const Rect* r, long phase, Boolean enabled);

/* Slider (CDEF 3): track across `r`, thumb (12 x 20) at value's place between minV and maxV. */
/* Geometry the slider control needs: the thumb for a value, and the value for a thumb position. */
void CTL_SliderThumbRect(const Rect* r, long value, long minV, long maxV, Rect* thumb);
long CTL_SliderValueAt(const Rect* r, short thumbLeft, long minV, long maxV);
short CTL_TabHit(const Rect* bounds, const unsigned char* const titles[], short count, Point pt);
void CTL_DrawSlider(const Rect* r, long value, long minV, long maxV, Boolean enabled, Boolean pressed);

/* Progress bar (CDEF 5): black frame and track, bevelled fill for value/maxV. ~14 px tall looks right. */
void CTL_DrawProgress(const Rect* r, long value, long maxV, Boolean enabled);

/* Table (CDEF 22): the frame, an optional header of cells and striped rows. colRight[i] is column i's right edge from
 * r->left; selCol is the sorted column (-1 none); headerH 0 means no header. firstRow is the 1-based number of the first
 * row shown: the stripes show odd/even rows (odd lavender, even white), so they follow the data when the list scrolls.
 * The scroll bars, header titles and row contents are the caller's. CTL_ListRowColour(row) is a row's background. */
void   CTL_DrawListBox(const Rect* r, short headerH, short nCols, const short colRight[], short selCol, short rowH, long firstRow);
UInt32 CTL_ListRowColour(long row);

/* Group box (CDEF 10): a rounded purple panel with its bold title centred at the top. The colours are estimates until
 * the drawing is available as a file. title may be NULL. */
void CTL_DrawGroupBox(const Rect* r, const unsigned char* title, Boolean enabled);

/* Draw a row of tabs filling `bounds` in the current port (local coordinates): titles[0..count-1] left to right, each
 * as wide as its title plus the padding, `selected` (0-based, or -1) drawn light and joined to the pane below. Returns the
 * x position just past the last tab, so a caller can place something after it. */
void CTL_DrawTab(const Rect* tab, Boolean selected);
void CTL_DrawTabPane(const Rect* r, Boolean enabled);
short CTL_DrawTabs(const Rect* bounds, const unsigned char* const titles[], short count, short selected, Boolean enabled);

/* Read CDEF 0 and CDEF 1 from the System file (needs the Resource Manager). A missing or malformed record leaves the
 * built-in look. Returns how many of the two came from the file (0-2). */
int ControlDef_LoadFromSystem(void);

#endif /* CONTROL_DEF_PROCS_H */
