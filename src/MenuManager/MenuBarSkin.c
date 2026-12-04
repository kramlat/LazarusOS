/*
 * MenuBarSkin.c - the menu bar's background
 *
 * The "zinc" menu bar: a grey fill over a dark bottom edge, supplied as art
 * (resources/appearance/zinc_menubar.png, one colour per row). The art is taller
 * than the System 7 menu bar it replaces the white-with-black-line of, so for
 * now its rows are scaled down to the existing 20-pixel bar; the Appearance
 * Manager will own this later.
 */
#include "SystemTypes.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDraw/ColorQuickDraw.h"
#include "QuickDrawConstants.h"
#include "MenuManager/MenuManager.h"
#include "zinc_menubar.h"

#define kSystem7MenuBarHeight 20

/* Paint the part of `r` that lies on the menu bar with the zinc background,
 * one row of the skin at a time through QuickDraw (RGBForeColor + PaintRect). */
void MenuBar_PaintBackground(const Rect* r) {
    if (!r) return;

    PenNormal();
    short top = r->top < 0 ? 0 : r->top;
    short bottom = r->bottom > kSystem7MenuBarHeight ? kSystem7MenuBarHeight : r->bottom;

    for (short y = top; y < bottom; y++) {
        unsigned src = ((unsigned)y * ZINC_MENUBAR_H) / kSystem7MenuBarHeight;   /* nearest row */
        unsigned rgb = kZincMenuBarRows[src];
        RGBColor c;
        c.red   = (UInt16)(((rgb >> 16) & 0xFF) * 257);
        c.green = (UInt16)(((rgb >> 8) & 0xFF) * 257);
        c.blue  = (UInt16)((rgb & 0xFF) * 257);
        RGBForeColor(&c);

        Rect line;
        SetRect(&line, r->left, y, r->right, (short)(y + 1));
        PaintRect(&line);
    }
    ForeColor(blackColor);
}

/* ---- pull-down menus ---------------------------------------------------
 * Zinc menus: a light grey face (the bar's dark edge is not repeated), black
 * frame and text, and a two-tone separator. Colours are from the supplied
 * zinc menu mock-up. */
static void MenuSkin_Fill(const Rect* r, unsigned rgb) {
    RGBColor c;
    c.red   = (UInt16)(((rgb >> 16) & 0xFF) * 257);
    c.green = (UInt16)(((rgb >> 8) & 0xFF) * 257);
    c.blue  = (UInt16)((rgb & 0xFF) * 257);
    PenNormal();
    RGBForeColor(&c);
    PaintRect(r);
    ForeColor(blackColor);
}

void MenuBar_PaintMenuFace(const Rect* r) {
    if (r) MenuSkin_Fill(r, 0xD6D6D6);
}

/* A separator: a darker line over a lighter one, spanning `lineRect` (2 rows high). */
void MenuBar_PaintSeparator(const Rect* lineRect) {
    if (!lineRect) return;
    Rect top = *lineRect, bottom = *lineRect;
    top.bottom = (short)(top.top + 1);
    bottom.top = top.bottom;
    bottom.bottom = (short)(bottom.top + 1);
    MenuSkin_Fill(&top, 0x9A9A9A);
    MenuSkin_Fill(&bottom, 0xF2F2F2);
}
