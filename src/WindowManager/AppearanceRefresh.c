/*
 * AppearanceRefresh.c - make a change to the Appearance settings show at once
 *
 * The selection colour, the highlight colour and where the scroll bars put their arrows are read when something is
 * drawn (or, for a scroll bar control, when its parts are calculated). After one of them changes, Appearance_Refresh
 * recalculates every control of every open window, invalidates the windows so they repaint, and redraws the frames
 * and the menu bar - so the change is seen on the fly, with no window needing to be closed and reopened.
 */
#include "SystemTypes.h"
#include "Appearance/Appearance.h"
#include "ControlManager/ControlManager.h"
#include "ControlManager/ControlTypes.h"
#include "WindowManager/WindowManager.h"
#include "MenuManager/MenuManager.h"
#include "QuickDraw/QuickDraw.h"
#include "MenuManager/MenuManagerCore.h"


void Appearance_Refresh(void) {
    GrafPtr save; GetPort(&save);
    for (WindowPtr w = FrontWindow(); w; w = (WindowPtr)((WindowPeek)w)->nextWindow) {
        for (ControlHandle c = ((WindowPeek)w)->controlList; c; c = (*c)->nextControl)
            _CallControlDefProc(c, calcCRgns, 0);              /* a scroll bar re-lays its arrows out */
        SetPort((GrafPtr)w);
        Rect r = ((WindowPeek)w)->port.portRect;
        InvalRect(&r);                                          /* the contents repaint on the update event */
    }
    SetPort(save);
    WM_InvalidateDisplay_Public();                              /* frames (the dialog title bar) and the desktop */
    DrawMenuBar();
}
