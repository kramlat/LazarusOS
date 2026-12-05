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
#include <string.h>

#define kAppIconSize   16
#define kAppMenuGap    4     /* icon to label */
#define kAppMenuPad    6     /* either side of the whole menu */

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
    short w = (short)(kAppMenuPad + kAppIconSize + kAppMenuPad);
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
    Icon_Draw16(&h, left + kAppMenuPad, top + 2);

    /* The label, in black (white on the purple selection). */
    if (gShowLabel) {
        Str255 p;
        c2pstrcpy(p, gAppName);
        TextFont(chicagoFont);
        TextSize(12);
        TextFace(bold);
        ForeColor(highlighted ? whiteColor : blackColor);
        MoveTo(left + kAppMenuPad + kAppIconSize + kAppMenuGap, top + 14);
        DrawString(p);
        ForeColor(blackColor);
    }

    SetPort(prev);
    return width;
}
