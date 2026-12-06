/**
 * @file ControlSmoke.c
 * @brief Standard Controls smoke test
 *
 * Demonstrates buttons, checkboxes, and radio buttons in a test dialog.
 * Activated with CTRL_SMOKE_TEST=1 compile flag.
 *
 * Copyright (c) 2024 - System 7.1 Portable Toolbox Project
 * Licensed under MIT License
 */

#include "SystemTypes.h"
#include "ControlManager/ControlManager.h"
#include "ControlManager/ControlTypes.h"
#include "ControlManager/StandardControls.h"
#include "Appearance/Appearance.h"     /* SetRadioGroup */
#include "WindowManager/WindowManager.h"
#include "EventManager/EventManager.h"
#include "QuickDraw/QuickDraw.h"
#include "DialogManager/DialogManager.h"
#include "System71StdLib.h"

#ifdef CTRL_SMOKE_TEST

/* Convenience logging helpers */
#define CTRL_SMOKE_LOG(fmt, ...) serial_logf(kLogModuleControl, kLogLevelDebug, "[CTRL SMOKE] " fmt, ##__VA_ARGS__)
#define CTRL_SMOKE_WARN(fmt, ...) serial_logf(kLogModuleControl, kLogLevelWarn, "[CTRL SMOKE] " fmt, ##__VA_ARGS__)

/* External functions */
extern void GlobalToLocal(Point* pt);

/* Test window and controls */
static WindowPtr gTestWindow = NULL;
static ControlHandle gOKButton = NULL;
static ControlHandle gCancelButton = NULL;
static ControlHandle gCheckbox = NULL;
static ControlHandle gRadio1 = NULL;
static ControlHandle gRadio2 = NULL;
static ControlHandle gRadio3 = NULL;
static WindowPtr gGalleryWindow = NULL;
static WindowPtr gLiveWindow = NULL;
static void ControlGallery_Draw(void);

/**
 * Create smoke test window with controls
 */
void CreateControlSmokeWindow(void) {
    Rect bounds;
    Str255 title;

    if (gTestWindow) {
        return; /* Already created */
    }

    /* Create test window */
    bounds.left = 100;
    bounds.top = 100;
    bounds.right = 400;
    bounds.bottom = 300;

    title[0] = 18;
    memcpy(&title[1], "Control Smoke Test", 18);

    gTestWindow = NewWindow(NULL, &bounds, title, true, documentProc, (WindowPtr)-1, true, 0);
    if (!gTestWindow) {
        CTRL_SMOKE_WARN("Failed to create test window\n");
        return;
    }

    CTRL_SMOKE_LOG("Test window created at (%d,%d)-(%d,%d)\n",
                   bounds.left, bounds.top, bounds.right, bounds.bottom);

    /* Create OK button (default, varCode=1 for default) */
    bounds.left = 220;
    bounds.top = 250;
    bounds.right = 280;
    bounds.bottom = 270;

    title[0] = 2;
    memcpy(&title[1], "OK", 2);

    CTRL_SMOKE_LOG("About to create OK button with procID=%d\n", pushButProc);
    gOKButton = NewControl(gTestWindow, &bounds, title, true, 0, 0, 1, pushButProc, 1);
    CTRL_SMOKE_LOG("NewControl returned: 0x%08x\n", (unsigned int)P2UL(gOKButton));
    if (gOKButton) {
        CTRL_SMOKE_LOG("OK button created (default, varCode=1)\n");
    }

    /* Create Cancel button (varCode=2 for cancel) */
    bounds.left = 140;
    bounds.top = 250;
    bounds.right = 210;
    bounds.bottom = 270;

    title[0] = 6;
    memcpy(&title[1], "Cancel", 6);

    gCancelButton = NewControl(gTestWindow, &bounds, title, true, 0, 0, 1, pushButProc, 2);
    if (gCancelButton) {
        CTRL_SMOKE_LOG("Cancel button created\n");
    }

    /* Create checkbox */
    bounds.left = 20;
    bounds.top = 50;
    bounds.right = 200;
    bounds.bottom = 66;

    title[0] = 16;
    memcpy(&title[1], "Show hidden files", 16);

    gCheckbox = NewControl(gTestWindow, &bounds, title, true, 0, 0, 1, checkBoxProc, 3);
    if (gCheckbox) {
        CTRL_SMOKE_LOG("Checkbox created\n");
    }

    /* Create radio button group (View options) */
    bounds.left = 20;
    bounds.top = 90;
    bounds.right = 120;
    bounds.bottom = 106;

    title[0] = 5;
    memcpy(&title[1], "Icons", 5);

    gRadio1 = NewControl(gTestWindow, &bounds, title, true, 1, 0, 1, radioButProc, 4);
    if (gRadio1) {
        SetRadioGroup(gRadio1, 1); /* Group ID = 1 */
        CTRL_SMOKE_LOG("Radio 1 (Icons) created, group=1\n");
    }

    bounds.top = 115;
    bounds.bottom = 131;

    title[0] = 4;
    memcpy(&title[1], "List", 4);

    gRadio2 = NewControl(gTestWindow, &bounds, title, true, 0, 0, 1, radioButProc, 5);
    if (gRadio2) {
        SetRadioGroup(gRadio2, 1); /* Group ID = 1 */
        CTRL_SMOKE_LOG("Radio 2 (List) created, group=1\n");
    }

    bounds.top = 140;
    bounds.bottom = 156;

    title[0] = 7;
    memcpy(&title[1], "Columns", 7);

    gRadio3 = NewControl(gTestWindow, &bounds, title, true, 0, 0, 1, radioButProc, 6);
    if (gRadio3) {
        SetRadioGroup(gRadio3, 1); /* Group ID = 1 */
        CTRL_SMOKE_LOG("Radio 3 (Columns) created, group=1\n");
    }

    CTRL_SMOKE_LOG("All controls created successfully\n");

    /* Set initial keyboard focus to OK button */
    if (gOKButton) {
        extern void DM_SetKeyboardFocus(WindowPtr window, ControlHandle newFocus);
        DM_SetKeyboardFocus(gTestWindow, gOKButton);
        CTRL_SMOKE_LOG("Initial focus set to OK button\n");
    }

    /* the gallery window beside it */
    {
        Rect gb; Str255 gt;
        gb.left = 420; gb.top = 60; gb.right = 760; gb.bottom = 420;
        gt[0] = 15; memcpy(&gt[1], "Control Gallery", 15);
        gGalleryWindow = NewWindow(NULL, &gb, gt, true, documentProc, (WindowPtr)-1, true, 0);
        ControlGallery_Draw();
    }

    /* a window of live controls (real NewControl objects, not painters): slider, disclosure, progress, tabs, arrows */
    {
        Rect lb; Str255 lt;
        lb.left = 420; lb.top = 440; lb.right = 760; lb.bottom = 600;
        lt[0] = 13; memcpy(&lt[1], "Live Controls", 13);
        WindowPtr lw = NewWindow(NULL, &lb, lt, true, documentProc, (WindowPtr)-1, true, 0);
        gLiveWindow = lw;
        SetPort((GrafPtr)lw);
        Rect cr; Str255 e = {0}, tabs, grp;
        tabs[0] = 20; memcpy(&tabs[1], "Disk|Network|Trash  ", 20); tabs[0] = 18; 
        grp[0] = 5; memcpy(&grp[1], "Group", 5);
        SetRect(&cr, 10, 10, 160, 30);   NewControl(lw, &cr, e, true, 40, 0, 100, 48, 0);
        SetRect(&cr, 170, 10, 190, 30);  NewControl(lw, &cr, e, true, 1, 0, 1, 64, 0);
        SetRect(&cr, 200, 14, 320, 26);  NewControl(lw, &cr, e, true, 3, 0, 0, 80, 0);
        SetRect(&cr, 10, 40, 150, 62);   NewControl(lw, &cr, tabs, true, 2, 1, 3, 128, 0);
        SetRect(&cr, 160, 40, 181, 62);  NewControl(lw, &cr, e, true, 0, 0, 0, 96, 0);
        SetRect(&cr, 190, 40, 210, 62);  NewControl(lw, &cr, e, true, 1, 0, 1, 224, 0);
        SetRect(&cr, 220, 40, 236, 56);  NewControl(lw, &cr, e, true, 4, 0, 11, 112, 0);
        SetRect(&cr, 10, 70, 330, 150);  NewControl(lw, &cr, grp, true, 0, 0, 0, 160, 0);
        DrawControls(lw);
    }

    CTRL_SMOKE_LOG("Try clicking buttons, checkbox, and radio buttons\n");
    CTRL_SMOKE_LOG("Keyboard: Tab/Shift+Tab=focus, Space=toggle, Return/Esc=activate\n");
}

/**
 * The control gallery: every painter in ControlDefProcs.c drawn once, so the art can be checked by eye
 * (checkbox and radio in all three states, push buttons, pop-up, text box, slider, progress, table, tabs).
 */
#include "ControlManager/ControlDefProcs.h"

static void ControlGallery_Draw(void) {
    if (!gGalleryWindow) return;
    GrafPtr save; GetPort(&save);
    SetPort((GrafPtr)gGalleryWindow);
    Rect r;
    /* checkboxes and radios: normal, pressed, inactive, for the three states */
    for (short st = 0; st < 3; st++) {
        SetRect(&r, (short)(10 + st * 20), 10, (short)(24 + st * 20), 24); CTL_DrawCheckBox(&r, st, true, false);
        SetRect(&r, (short)(10 + st * 20), 30, (short)(24 + st * 20), 44); CTL_DrawCheckBox(&r, st, true, true);
        SetRect(&r, (short)(10 + st * 20), 50, (short)(24 + st * 20), 64); CTL_DrawCheckBox(&r, st, false, false);
        SetRect(&r, (short)(90 + st * 20), 10, (short)(104 + st * 20), 24); CTL_DrawRadio(&r, st, true, false);
        SetRect(&r, (short)(90 + st * 20), 30, (short)(104 + st * 20), 44); CTL_DrawRadio(&r, st, true, true);
        SetRect(&r, (short)(90 + st * 20), 50, (short)(104 + st * 20), 64); CTL_DrawRadio(&r, st, false, false);
    }
    SetRect(&r, 170, 10, 296, 32);  CTL_DrawStepperField(&r, true, 0);
    SetRect(&r, 170, 38, 296, 60);  CTL_DrawStepperField(&r, false, 0);
    CTL_DrawLittleArrows(300, 10, true, 1); CTL_DrawLittleArrows(300, 38, true, 2);
    CTL_DrawDisclosure(303, 66, false, true, false); CTL_DrawDisclosure(318, 66, true, true, true);
    SetRect(&r, 325, 10, 332, 62);  CTL_DrawSplitter(&r, true);
    SetRect(&r, 10, 74, 150, 96);   CTL_DrawPopupButton(&r, true, false);
    SetRect(&r, 160, 74, 300, 96);  CTL_DrawEditFrame(&r, true);
    SetRect(&r, 10, 104, 150, 126); CTL_DrawPopupButton(&r, false, false);
    SetRect(&r, 160, 104, 300, 126); CTL_DrawEditFrame(&r, false);
    SetRect(&r, 10, 136, 150, 160);  CTL_DrawSlider(&r, 0, 0, 100, true, false);
    SetRect(&r, 10, 164, 150, 188);  CTL_DrawSlider(&r, 50, 0, 100, true, true);
    SetRect(&r, 10, 192, 150, 216);  CTL_DrawSlider(&r, 100, 0, 100, false, false);
    SetRect(&r, 160, 140, 300, 154); CTL_DrawProgress(&r, 18, 100, true);
    SetRect(&r, 160, 162, 300, 176); CTL_DrawProgress(&r, 60, 100, true);
    SetRect(&r, 160, 184, 300, 198); CTL_DrawProgress(&r, 100, 100, true);
    SetRect(&r, 160, 202, 300, 216); CTL_DrawProgressBusy(&r, 3, true);
    SetRect(&r, 160, 217, 300, 224); CTL_DrawSplitterH(&r, true);
    CTL_DrawChasingArrows(306, 138, 0, true); CTL_DrawChasingArrows(306, 156, 3, true);
    CTL_DrawPlacard(306, 176, 0, true); CTL_DrawPlacard(306, 192, 1, true); CTL_DrawPlacard(306, 208, 2, true);
    { static const short cols[3] = { 60, 100, 136 };
      SetRect(&r, 10, 224, 150, 330); CTL_DrawListBox(&r, 14, 3, cols, 0, 14, 1); }
    { static const unsigned char gt[] = "\x05" "Group";
      SetRect(&r, 160, 256, 330, 330); CTL_DrawGroupBox(&r, gt, true); }
    { static const unsigned char t1[] = "\x0c" "LazarusOS HD", t2[] = "\x06" "Google", t3[] = "\x05" "Trash";
      const unsigned char* titles[3] = { t1, t2, t3 };
      SetRect(&r, 160, 224, 330, 246); CTL_DrawTabs(&r, titles, 3, 1, true); }
    SetPort(save);
}

/* called from the main loop in a CTRL_SMOKE_TEST build: the Window Manager repaints the gallery window's content when it
 * updates, so the gallery is simply redrawn every half second */
void ControlGallery_Tick(void);
void ControlGallery_Tick(void) {
    extern UInt32 TickCount(void);
    static UInt32 last = 0;
    UInt32 now = TickCount();
    if (!gGalleryWindow || now - last < 30) return;
    last = now;
    ControlGallery_Draw();
    if (gLiveWindow) { GrafPtr sv; GetPort(&sv); SetPort((GrafPtr)gLiveWindow); DrawControls(gLiveWindow); SetPort(sv); }
}

/**
 * Handle click in smoke test window
 */
Boolean HandleControlSmokeClick(WindowPtr window, Point where) {
    ControlHandle control;
    SInt16 part;

    if (window != gTestWindow) {
        return false;
    }

    /* Convert to local coordinates */
    GlobalToLocal(&where);

    /* Find which control was clicked */
    part = FindControl(where, window, &control);
    if (part == 0 || !control) {
        CTRL_SMOKE_LOG("Click at (%d,%d) - no control hit\n", where.h, where.v);
        return true;
    }

    /* Track the control */
    part = TrackControl(control, where, NULL);
    if (part == 0) {
        CTRL_SMOKE_LOG("TrackControl returned 0 (mouse released outside)\n");
        return true;
    }

    /* Handle control action */
    if (control == gOKButton) {
        CTRL_SMOKE_LOG("OK button clicked (refCon=%d)\n",
                       (int)GetControlReference(gOKButton));
        CTRL_SMOKE_LOG("Checkbox value: %d\n", GetControlValue(gCheckbox));
        CTRL_SMOKE_LOG("Radio group values: R1=%d R2=%d R3=%d\n",
                       GetControlValue(gRadio1),
                       GetControlValue(gRadio2),
                       GetControlValue(gRadio3));
    } else if (control == gCancelButton) {
        CTRL_SMOKE_LOG("Cancel button clicked (refCon=%d)\n",
                       (int)GetControlReference(gCancelButton));
    } else if (control == gCheckbox) {
        SInt16 newVal = GetControlValue(gCheckbox) ? 0 : 1;
        SetControlValue(gCheckbox, newVal);
        CTRL_SMOKE_LOG("Checkbox toggled to %d\n", newVal);
    } else if (control == gRadio1 || control == gRadio2 || control == gRadio3) {
        SetControlValue(control, 1);
        CTRL_SMOKE_LOG("Radio button %d selected (refCon=%d)\n",
                       control == gRadio1 ? 1 : (control == gRadio2 ? 2 : 3),
                       (int)GetControlReference(control));
        CTRL_SMOKE_LOG("Radio group state: R1=%d R2=%d R3=%d\n",
                       GetControlValue(gRadio1),
                       GetControlValue(gRadio2),
                       GetControlValue(gRadio3));
    }

    return true;
}

/**
 * Handle keyboard event in smoke test window
 */
Boolean HandleControlSmokeKey(WindowPtr window, EventRecord* evt) {
    SInt16 itemHit;

    if (window != gTestWindow) {
        return false;
    }

    /* Use Dialog Manager keyboard handlers */
    if (DM_HandleDialogKey(window, evt, &itemHit)) {
        CTRL_SMOKE_LOG("Keyboard handled: itemHit=%d\n", itemHit);

        /* Check if OK or Cancel was activated */
        if (itemHit == 1) { /* OK button refCon */
            CTRL_SMOKE_LOG("OK activated via keyboard\n");
            CTRL_SMOKE_LOG("Final state: Checkbox=%d, Radios: R1=%d R2=%d R3=%d\n",
                           GetControlValue(gCheckbox),
                           GetControlValue(gRadio1),
                           GetControlValue(gRadio2),
                           GetControlValue(gRadio3));
        } else if (itemHit == 2) { /* Cancel button refCon */
            CTRL_SMOKE_LOG("Cancel activated via keyboard\n");
        }

        return true;
    }

    return false;
}

/**
 * Initialize Control smoke test
 */
void InitControlSmokeTest(void) {
    CTRL_SMOKE_LOG("Enabled (CTRL_SMOKE_TEST=1)\n");
    CTRL_SMOKE_LOG("Creating test window...\n");
    CreateControlSmokeWindow();
}

#else

/* Stubs when smoke test is disabled */
void CreateControlSmokeWindow(void) {}
Boolean HandleControlSmokeClick(WindowPtr window, Point where) {
    (void)window;
    (void)where;
    return false;
}
Boolean HandleControlSmokeKey(WindowPtr window, EventRecord* evt) {
    (void)window;
    (void)evt;
    return false;
}
void InitControlSmokeTest(void) {}

#endif /* CTRL_SMOKE_TEST */
