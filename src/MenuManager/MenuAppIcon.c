/*
 * MenuAppIcon.c - the Application menu, at the right end of the menu bar
 *
 * Shows the frontmost application's icon and name (the "label") after the
 * clock; its menu lists the running applications. The label is separate from
 * the icon so a later Appearance Manager can slide it in and out (the Mac OS
 * 8.5+ handle between the clock and this menu) - for now it is always shown.
 */
#include "MenuManager/MenuAppIcon.h"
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

#define kAppIconSize   16
#define kAppMenuGap    4     /* icon to label */
#define kAppMenuPad    6     /* either side of the whole menu */
#define kGripW         9     /* the resize grip at the menu's left edge (Mac OS 8.5+) */

extern QDGlobals qd;
static char gAppName[32] = "Finder";
static Boolean gShowLabel = true;

void MenuAppIcon_SetName(const char* name) {
    if (!name) return;
    strncpy(gAppName, name, sizeof gAppName - 1);
    gAppName[sizeof gAppName - 1] = '\0';
}

void MenuAppIcon_SetLabelVisible(Boolean visible) { gShowLabel = visible; }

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
        FileKind fk; memset(&fk, 0, sizeof fk); fk.type = 'APPL';
        IconHandle r; memset(&r, 0, sizeof r);
        if (Icon_ResolveForNode(&fk, &r) && r.fam) h.fam = r.fam;
    }
    /* The grip: one groove, a dark line beside a light one, nearly the height of the bar, as the 8.5 handle between the clock
     * and this menu. The Appearance Manager maps the colours to black and white in monochrome. */
    {
        Rect dark = { (short)(top + 2), (short)(left + 3), (short)(top + 17), (short)(left + 4) };
        Rect light = dark; light.left++; light.right++;
        Appearance_PaintRectRGB(&dark, 0xFF4D4A4Au);
        Appearance_PaintRectRGB(&light, 0xFFF2F2F2u);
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
    extern void DrawMenuBar(void);
    Point start = where, cur;
    while (Button()) {
        GetMouse(&cur);
        short dx = (short)(cur.h - start.h);
        if (gShowLabel && dx > 10) { gShowLabel = false; start = cur; DrawMenuBar(); }
        else if (!gShowLabel && dx < -10) { gShowLabel = true; start = cur; DrawMenuBar(); }
    }
}

Boolean MenuAppIcon_LabelVisible(void) { return gShowLabel; }
