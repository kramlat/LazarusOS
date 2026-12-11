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
#include "Appearance/Appearance.h"
#include "MenuManager/MenuDefProcs.h"
#include "MenuManager/MenuBarSkin.h"

/* The managers paint the bar through the current MBDF; MBDF 0's routine is MBDF0_PaintBar below. */
void MenuBar_PaintBackground(const Rect* r) {
    if (!r) return;
    MBDF_Current()->paintBar(r);
}

/* MBDF 0: paint the part of `r` that lies on the menu bar with the zinc background,
 * one row of the skin at a time through QuickDraw (RGBForeColor + PaintRect). */
void MBDF0_PaintBar(const Rect* r) {
    const short kSystem7MenuBarHeight = MBDF_Current()->height;
    if (!r) return;

    PenNormal();
    short top = r->top < 0 ? 0 : r->top;
    short bottom = r->bottom > kSystem7MenuBarHeight ? kSystem7MenuBarHeight : r->bottom;

    for (short y = top; y < bottom; y++) {
        unsigned src = ((unsigned)y * ZINC_MENUBAR_H) / kSystem7MenuBarHeight;   /* nearest row */
        unsigned rgb = kZincMenuBarRows[src];
        Rect line;
        SetRect(&line, r->left, y, r->right, (short)(y + 1));
        Appearance_PaintRectRGB(&line, 0xFF000000u | rgb);
    }
}

/* ---- pull-down menus ---------------------------------------------------
 * Zinc menus: a light grey face (the bar's dark edge is not repeated), black
 * frame and text, and a two-tone separator. Colours are from the supplied
 * zinc menu mock-up. */
static void MenuSkin_Fill(const Rect* r, unsigned rgb) {
    Appearance_PaintRectRGB(r, 0xFF000000u | rgb);
}

void MenuBar_PaintMenuFace(const Rect* r) {
    if (r) MenuSkin_Fill(r, MDEF_Current()->face & 0xFFFFFFu);
}

/* A separator: a darker line over a lighter one, spanning `lineRect` (2 rows high). */
void MenuBar_PaintSeparator(const Rect* lineRect) {
    if (!lineRect) return;
    Rect top = *lineRect, bottom = *lineRect;
    top.bottom = (short)(top.top + 1);
    bottom.top = top.bottom;
    bottom.bottom = (short)(bottom.top + 1);
    MenuSkin_Fill(&top, MDEF_Current()->ruleDark & 0xFFFFFFu);
    MenuSkin_Fill(&bottom, MDEF_Current()->ruleLight & 0xFFFFFFu);
}
