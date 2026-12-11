/*
 * MenuAppIcon.c - the Application menu, at the right end of the menu bar
 *
 * Shows the frontmost application's icon and name (the "label") after the
 * clock; its menu lists the running applications. The label is separate from
 * the icon so a later Appearance Manager can slide it in and out (the Mac OS
 * 8.5+ handle between the clock and this menu) - for now it is always shown.
 */
#include "MenuManager/MenuAppIcon.h"
#include "main.h"
#include "Finder/app_palette.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "FontManager/FontManager.h"
#include "FontManager/FontTypes.h"
#include "Finder/Icon/icon_types.h"
#include "Finder/Icon/icon_system.h"
#include "System71StdLib.h"
#include "Appearance/Appearance.h"
#include "EventManager/EventManager.h"
#include <string.h>
#include "MenuManager/MenuManagerCore.h"
#include "EventManager/ModernInput.h"
#include "EventManager/MouseEvents.h"
#include "PS2Controller.h"
#include "SystemInternal.h"

#define kAppIconSize   16
#define kAppMenuGap    4     /* icon to label */
#define kAppMenuPad    6     /* either side of the whole menu */
#define kGripW         9     /* the resize grip at the menu's left edge (Mac OS 8.5+) */

static char gAppName[32] = "Finder";
static Boolean gShowLabel = true;

void MenuAppIcon_SetName(const char* name) {
    if (!name) return;
    strncpy(gAppName, name, sizeof gAppName - 1);
    gAppName[sizeof gAppName - 1] = '\0';
}

void MenuAppIcon_SetLabelVisible(Boolean visible) { gShowLabel = visible; }

/* The icon of the application in front: its own, from its file's bundle (none: the generic application's). */
static IconHandle gAppIcon; static Boolean gHaveAppIcon;
void MenuAppIcon_SetApplicationFile(short vref, long fileID, unsigned long creator) {
    gHaveAppIcon = false;
    if (!fileID) return;
    FileKind fk; memset(&fk, 0, sizeof fk);
    fk.type = FOURCC('A','P','P','L'); fk.creator = (uint32_t)creator; fk.vref = vref; fk.fileID = (uint32_t)fileID;
    IconHandle r; memset(&r, 0, sizeof r);
    if (Icon_ResolveForNode(&fk, &r) && r.fam) { gAppIcon = r; gHaveAppIcon = true; }
}

static short LabelWidth(void) {
    if (!gShowLabel) return 0;
    Str255 p;
    c2pstrcpy(p, gAppName);
    TextFont(chicagoFont);
    TextSize(12);
    TextFace(bold);
    return StringWidth(p);
}

/* Total width of the menu title: padding, icon, gap, label. */
short MenuAppIcon_Width(void) {
    short w = (short)(kGripW + kAppMenuPad + kAppIconSize + kAppMenuPad);
    short label = LabelWidth();
    if (label) w = (short)(w + kAppMenuGap + label);
    return w;
}

short MenuAppIcon_Draw(struct GrafPort* port, short left, short top, Boolean highlighted)
{
    short width = MenuAppIcon_Width();
    if (!port) return width;

    GrafPtr prev;
    GetPort(&prev);
    SetPort(port);

    /* The icon: the Finder's, 16x16 (1-bit in monochrome). */
    IconHandle h;
    memset(&h, 0, sizeof h);
    h.fam = IconSys_Finder();
    if (strcmp(gAppName, "Finder") != 0) {          /* another application is in front: its own kind of icon, the generic application's */
        FileKind fk; memset(&fk, 0, sizeof fk); fk.type = FOURCC('A','P','P','L');
        IconHandle r; memset(&r, 0, sizeof r);
        if (Icon_ResolveForNode(&fk, &r) && r.fam) h.fam = r.fam;
        if (gHaveAppIcon) h = gAppIcon;                  /* a ring-3 application's own icon */
    }
    /* The grip, as the 8.5 handle between the clock and this menu: a light strip the height of the bar with a column of
     * small grey dots down it. The Appearance Manager maps the colours to black and white in monochrome. */
    {
        Rect strip = { top, (short)(left + 1), (short)(top + 19), (short)(left + 7) };
        Appearance_PaintRectRGB(&strip, 0xFFD2D2D2u);
        for (short k = 0; k < 5; k++) {
            Rect dot = { (short)(top + 1 + k * 4), (short)(left + 3), (short)(top + 3 + k * 4), (short)(left + 5) };
            Appearance_PaintRectRGB(&dot, 0xFF606060u);
        }
    }
    Icon_Draw16(&h, left + kGripW + kAppMenuPad, top + 2);

    /* The label, in black (white on the purple selection). */
    if (gShowLabel) {
        Str255 p;
        c2pstrcpy(p, gAppName);
        TextFont(chicagoFont);
        TextSize(12);
        TextFace(bold);
        ForeColor(highlighted ? whiteColor : blackColor);
        MoveTo(left + kGripW + kAppMenuPad + kAppIconSize + kAppMenuGap, top + 14);
        DrawString(p);
        ForeColor(blackColor);
    }

    SetPort(prev);
    return width;
}

/* Is the point (global) on the grip? */
Boolean MenuAppIcon_GripHit(Point where) {
    short left = (short)(qd.screenBits.bounds.right - MenuAppIcon_Width());
    return where.v >= 0 && where.v < 20 && where.h >= left && where.h < left + kGripW;
}

/* Drag the grip: left slides the name out, right slides it back in. The menu bar is redrawn as the width changes, which
 * moves the grip under the pointer, so the drag is measured from where the last change happened. */
void MenuAppIcon_TrackGrip(Point where) {





    Point start = where, cur;
    for (;;) {
        ProcessModernInput();                       /* the mouse is polled, not interrupt-driven: without this the release is never seen */
        if (!Button()) break;
        GetMouse(&cur);
        if (cur.v - where.v > 14) { AppPalette_TearOff(cur); return; }   /* dragged down: the menu comes away as a palette */
        short dx = (short)(cur.h - start.h);
        Boolean change = false;
        if (gShowLabel && dx > 10) { gShowLabel = false; change = true; }
        else if (!gShowLabel && dx < -10) { gShowLabel = true; change = true; }
        if (change) { start = cur; CursorLift(); DrawMenuBar(); CursorDrop(); }   /* the pointer is drawn in software: off the bar while the bar changes, or it leaves afterimages */
        UpdateCursorDisplay();
    }
}

Boolean MenuAppIcon_LabelVisible(void) { return gShowLabel; }
