/*
 * PopUpList.c - a drop-down list that opens over the screen, for panels and controls that are not in the menu bar
 *
 * PopUpList_Choose(left, top, width, names, count, current) opens the list at a global position with the current item
 * under (top), tracks the mouse until the choice is made, restores what was behind it and returns the item (0-based), or
 * -1 for none. It draws with the menu definition's own colours (MDEF_Current), so it looks like every other menu. As with
 * a classic pop-up: hold and drag to a choice and let go, or click and release in place to keep it open, then click a choice.
 */
#include "SystemTypes.h"
#include "MenuManager/PopUpList.h"
#include "MenuManager/MenuDefProcs.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "EventManager/EventManager.h"
#include "FontManager/FontManager.h"
#include "Appearance/Appearance.h"
#include "string.h"
#include "Platform/x86_64/ps2.h"
#include "QuickDraw/ColorQuickDraw.h"
#include "main.h"
#include "EventManager/ModernInput.h"
#include "PS2Controller.h"
#include "QuickDraw/QDRegions.h"
#include "SystemInternal.h"
#include "Finder/Icon/icon_types.h"

#define kRowH 16

Handle SaveMenuBits(const Rect* menuRect);
OSErr DiscardBits(Handle bitsHandle);
OSErr RestoreBits(Handle bitsHandle);

static void DrawRow(const MDEFProc* d, short l, short t, short w, const char* name, const IconFamily* icon, Boolean hot) {
    Rect row; SetRect(&row, (short)(l + 1), (short)(t), (short)(l + w - 1), (short)(t + kRowH));
    Appearance_PaintRectRGB(&row, hot ? d->hilite : d->face);
    Str255 ps; short n = (short)strlen(name); if (n > 250) n = 250;
    ps[0] = (unsigned char)n; memcpy(&ps[1], name, (size_t)n);
    TextFont(0); TextSize(12); TextFace(0);
    RGBColor ink = hot ? (RGBColor){ 0xFFFF, 0xFFFF, 0xFFFF } : (RGBColor){ 0, 0, 0 };
    RGBForeColor(&ink);
    MoveTo((short)(l + (icon ? 28 : 10)), (short)(t + 12));
    DrawString(ps);
    if (icon) { IconHandle ih; memset(&ih, 0, sizeof ih); ih.fam = icon; Icon_Draw16(&ih, l + 8, t); }
    ForeColor(blackColor);
}

int PopUpList_ChooseIcons(short left, short top, short width, const char* const names[], const IconFamily* const icons[], int count, int current) {
    if (count <= 0) return -1;
    const MDEFProc* d = MDEF_Current();
    GrafPtr save; GetPort(&save);
    QD_SetScreenPort();

    short h = (short)(count * kRowH + 4);
    if (current >= 0 && current < count) top = (short)(top - 2 - current * kRowH);        /* the current item over the control */
    Rect screen = qd.screenBits.bounds;
    if (top + h + d->shadowSize > screen.bottom) top = (short)(screen.bottom - h - d->shadowSize);
    if (top < 22) top = 22;
    if (left + width + d->shadowSize > screen.right) left = (short)(screen.right - width - d->shadowSize);

    Rect all; SetRect(&all, left, top, (short)(left + width + d->shadowSize), (short)(top + h + d->shadowSize));
    Handle bits = SaveMenuBits(&all);

    Rect boxRect; SetRect(&boxRect, left, top, (short)(left + width), (short)(top + h));
    Rect sh; SetRect(&sh, (short)(left + d->shadowSize), (short)(top + d->shadowSize), (short)(left + width + d->shadowSize), (short)(top + h + d->shadowSize));
    Appearance_PaintRectRGB(&sh, d->shadow);
    Appearance_PaintRectRGB(&boxRect, 0xFF000000u);
    Rect inner = boxRect; InsetRect(&inner, 1, 1);
    Appearance_PaintRectRGB(&inner, d->face);
    for (int i = 0; i < count; i++) DrawRow(d, left, (short)(top + 2 + i * kRowH), width, names[i], icons ? icons[i] : NULL, false);

    int hot = -1, chosen = -1;
    Boolean sticky = false, done = false;
    Point start; GetMouse(&start);
    int spins = 0;
    while (!done) {
        EventPumpYield();
        UpdateCursorDisplay();                                              /* the pointer is drawn by this loop, as in menu tracking */
        Point p; GetMouse(&p);
        int item = (p.h >= left && p.h < left + width && p.v >= top + 2 && p.v < top + 2 + count * kRowH) ? (p.v - top - 2) / kRowH : -1;
        if (item != hot) {
            if (hot >= 0) DrawRow(d, left, (short)(top + 2 + hot * kRowH), width, names[hot], icons ? icons[hot] : NULL, false);
            if (item >= 0) DrawRow(d, left, (short)(top + 2 + item * kRowH), width, names[item], icons ? icons[item] : NULL, true);
            hot = item;
        }
        Boolean down = (GetMouseButtons() & 1) != 0;
        if (!sticky) {
            if (!down) {                                                    /* the button came up */
                if (hot >= 0 && (p.h != start.h || p.v != start.v || spins > 30)) { chosen = hot; done = true; }
                else if (hot >= 0 && spins <= 30) sticky = true;           /* a click in place: the list stays open */
                else done = true;
            }
        } else if (down) {                                                  /* sticky: the next press chooses (or dismisses) */
            while (GetMouseButtons() & 1) { EventPumpYield(); UpdateCursorDisplay(); }
            chosen = hot; done = true;
        }
        spins++;
    }

    if (bits) { RestoreBits(bits); DiscardBits(bits); }
    SetPort(save);
    return chosen;
}

int PopUpList_Choose(short left, short top, short width, const char* const names[], int count, int current) {
    return PopUpList_ChooseIcons(left, top, width, names, NULL, count, current);
}
