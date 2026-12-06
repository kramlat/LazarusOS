/*
 * Appearance.c - monochrome setting and the zinc-to-black-and-white rule
 */
#include "Appearance/Appearance.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDraw/ColorQuickDraw.h"
#include "QuickDrawConstants.h"

#ifndef LAZARUS_MONO
#define LAZARUS_MONO 0          /* build with LAZARUS_MONO=1 to start in monochrome */
#endif

static Boolean gMonochrome = LAZARUS_MONO;

Boolean Appearance_IsMonochrome(void)        { return gMonochrome; }
void    Appearance_SetMonochrome(Boolean m)  { gMonochrome = m; }

/* ---- the selection colour and the scroll bar arrow placement (the Appearance Manager's own settings) ------------------
 * Everything purple, pink or magenta in a control is "selection colour": the art was drawn in the default purple, and
 * Appearance_Accent() turns any colour of the art into the same colour in the chosen hue, keeping each one's brightness
 * and its saturation in proportion, so shading and bevels survive. A grey (saturation 0) or a colour outside the purple/
 * pink range is returned as it is. With the default selection colour nothing changes at all. */
#define kDefaultSelection 0xFFCD7DF7u
static uint32_t gSelection = kDefaultSelection;
static short gScrollArrows = kScrollArrowsSplit;

uint32_t Appearance_GetSelectionColor(void)        { return gSelection; }
void     Appearance_SetSelectionColor(uint32_t c)  { gSelection = 0xFF000000u | (c & 0xFFFFFFu); }
short    Appearance_GetScrollArrows(void)          { return gScrollArrows; }
void     Appearance_SetScrollArrows(short placement) { gScrollArrows = placement == kScrollArrowsTogether ? kScrollArrowsTogether : kScrollArrowsSplit; }

/* hue in degrees (0..359), saturation and value 0..255; false for a grey */
static Boolean ToHSV(uint32_t c, int* hue, int* sat, int* val) {
    int r = (c >> 16) & 0xFF, g = (c >> 8) & 0xFF, b = c & 0xFF;
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b), d = mx - mn;
    *val = mx; *sat = mx ? d * 255 / mx : 0;
    if (d == 0) { *hue = 0; return false; }
    int h;                                                   /* 0..1535, 256 to a sextant */
    if (mx == r)      h = (g - b) * 256 / d;
    else if (mx == g) h = 512 + (b - r) * 256 / d;
    else              h = 1024 + (r - g) * 256 / d;
    h = ((h % 1536) + 1536) % 1536;
    *hue = h * 360 / 1536;
    return true;
}

static uint32_t FromHSV(int hue, int sat, int val, uint32_t alpha) {
    hue = ((hue % 360) + 360) % 360;
    int sext = hue / 60, f = (hue % 60) * 255 / 60;
    int p = val * (255 - sat) / 255, q = val * (255 - sat * f / 255) / 255, t = val * (255 - sat * (255 - f) / 255) / 255;
    int r, g, b;
    switch (sext) { case 0: r = val; g = t; b = p; break; case 1: r = q; g = val; b = p; break; case 2: r = p; g = val; b = t; break;
                    case 3: r = p; g = q; b = val; break; case 4: r = t; g = p; b = val; break; default: r = val; g = p; b = q; break; }
    return (alpha & 0xFF000000u) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

uint32_t Appearance_Accent(uint32_t argb) {
    if (gSelection == kDefaultSelection) return argb;
    int h, s, v;
    if (!ToHSV(argb, &h, &s, &v) || s < 8 || h < 225 || h > 345) return argb;     /* a grey, or not purple/pink/magenta */
    int refH, refS, refV, selH, selS, selV;
    ToHSV(kDefaultSelection, &refH, &refS, &refV);
    ToHSV(gSelection, &selH, &selS, &selV);
    int ns = refS ? s * selS / refS : s; if (ns > 255) ns = 255;
    return FromHSV(h + (selH - refH), ns, v, argb);
}

/* 0 black, 1 white, 2 grey. The cut points put zinc's outlines (#6D) and the
 * purple selection in black, its faces (#B3 and lighter) in white, and the bars
 * and bevels between in grey. */
static int MonoClass(uint32_t c) {
    unsigned r = (c >> 16) & 0xFF, g = (c >> 8) & 0xFF, b = c & 0xFF;
    unsigned lum = (299 * r + 587 * g + 114 * b) / 1000;
    if (lum < 115) return 0;
    if (lum > 172) return 1;
    return 2;
}

uint32_t Appearance_MonoPixel(uint32_t argb, int x, int y) {
    switch (MonoClass(argb)) {
        case 0:  return 0xFF000000u;
        case 1:  return 0xFFFFFFFFu;
        default: return ((x ^ y) & 1) ? 0xFF000000u : 0xFFFFFFFFu;
    }
}

void Appearance_PaintRectRGB(const Rect* r, uint32_t argb) {
    extern QDGlobals qd;
    GrafPtr port;
    GetPort(&port);
    if (!port || !r) return;
    SInt32 fg = port->fgColor, bk = port->bkColor;

    PenNormal();
    if (!gMonochrome) {
        RGBColor c;
        c.red   = (UInt16)(((argb >> 16) & 0xFF) * 257);
        c.green = (UInt16)(((argb >> 8) & 0xFF) * 257);
        c.blue  = (UInt16)((argb & 0xFF) * 257);
        RGBForeColor(&c);
        PaintRect(r);
    } else {
        switch (MonoClass(argb)) {
            case 0:  ForeColor(blackColor); PaintRect(r); break;
            case 1:  ForeColor(whiteColor); PaintRect(r); break;
            default: ForeColor(blackColor); BackColor(whiteColor); PenPat(&qd.gray); PaintRect(r); break;
        }
    }
    PenNormal();
    port->fgColor = fg;
    port->bkColor = bk;
}

/* ===========================================================================================
 * The Appearance Manager's Zinc renderer (see Appearance.h)
 * ======================================================================================== */
#include "FS/vfs.h"
#include <string.h>

extern void TextFont(short font);
extern void MoveTo(short h, short v);
extern void LineTo(short h, short v);

static int  gClientCount = 1;                 /* the system's own code is always a client */
static char gTheme[32] = "Zinc";

OSStatus RegisterAppearanceClient(void)   { gClientCount++; return 0; }
OSStatus UnregisterAppearanceClient(void) { if (gClientCount > 1) gClientCount--; return 0; }
Boolean  IsAppearanceClient(void)         { return gClientCount > 0; }

/* The Zinc palette: faces #D9, outlines #6A, the lavender highlight the boot bar uses. */
uint32_t Appearance_BrushRGB(ThemeBrush b) {
    switch (b) {
        case kThemeBrushBlack:                         return 0xFF000000u;
        case kThemeBrushWhite:                         return 0xFFFFFFFFu;
        case kThemeBrushPrimaryHighlightColor:         return 0xFF6F6BB8u;
        case kThemeBrushSecondaryHighlightColor:       return 0xFFC4C1EAu;
        case kThemeBrushDialogBackgroundActive:
        case kThemeBrushAlertBackgroundActive:
        case kThemeBrushModelessDialogBackgroundActive:
        case kThemeBrushUtilityWindowBackgroundActive:
        case kThemeBrushMovableModalBackground:
        case kThemeBrushTabPaneBackground:             return 0xFFD9D9D9u;
        case kThemeBrushDialogBackgroundInactive:
        case kThemeBrushAlertBackgroundInactive:
        case kThemeBrushModelessDialogBackgroundInactive:
        case kThemeBrushUtilityWindowBackgroundInactive: return 0xFFE6E6E6u;
        case kThemeBrushDocumentWindowBackground:
        case kThemeBrushFinderWindowBackground:
        case kThemeBrushListViewBackground:
        case kThemeBrushIconLabelBackground:           return 0xFFFFFFFFu;
        case kThemeBrushListViewSortColumnBackground:  return 0xFFF2F2F2u;
        case kThemeBrushListViewSeparator:
        case kThemeBrushScrollBarDelimiterActive:      return 0xFF6A6A6Au;
        case kThemeBrushScrollBarDelimiterInactive:    return 0xFFA8A8A8u;
        case kThemeBrushFocusHighlight:
        case kThemeBrushDragHilite:
        case kThemeBrushIconLabelBackgroundSelected:   return 0xFF6F6BB8u;
        case kThemeBrushStaticAreaFill:                return 0xFFD9D9D9u;
        case kThemeBrushActiveAreaFill:                return 0xFFB4B4B4u;
        case kThemeBrushButtonFrameActive:             return 0xFF303030u;
        case kThemeBrushButtonFrameInactive:           return 0xFF909090u;
        case kThemeBrushButtonFaceActive:              return 0xFFE6E6E6u;
        case kThemeBrushButtonFacePressed:             return 0xFFB4B4B4u;
        case kThemeBrushButtonFaceInactive:            return 0xFFD9D9D9u;
        case kThemeBrushButtonActiveDarkShadow:
        case kThemeBrushButtonPressedDarkShadow:
        case kThemeBrushBevelActiveDark:               return 0xFF6A6A6Au;
        case kThemeBrushButtonActiveLightShadow:
        case kThemeBrushButtonPressedLightShadow:
        case kThemeBrushBevelActiveLight:              return 0xFFFFFFFFu;
        case kThemeBrushButtonInactiveDarkShadow:
        case kThemeBrushBevelInactiveDark:             return 0xFFA8A8A8u;
        case kThemeBrushButtonInactiveLightShadow:
        case kThemeBrushBevelInactiveLight:            return 0xFFF2F2F2u;
        case kThemeBrushPopupArrowActive:
        case kThemeBrushPopupArrowPressed:             return 0xFF303030u;
        case kThemeBrushPopupArrowInactive:            return 0xFF909090u;
        default:                                       return 0xFFD9D9D9u;
    }
}

static uint32_t TextColorRGB(ThemeTextColor c) {
    switch (c) {
        case kThemeTextColorWhite:                return 0xFFFFFFFFu;
        case kThemeTextColorDialogInactive: case kThemeTextColorAlertInactive: case kThemeTextColorModelessDialogInactive:
        case kThemeTextColorWindowHeaderInactive: case kThemeTextColorPlacardInactive: case kThemeTextColorPushButtonInactive:
        case kThemeTextColorBevelButtonInactive: case kThemeTextColorPopupButtonInactive: return 0xFF808080u;
        default:                                  return 0xFF000000u;
    }
}

static void SetFgRGB(uint32_t argb) {
    RGBColor c; c.red = (UInt16)(((argb >> 16) & 0xFF) * 257); c.green = (UInt16)(((argb >> 8) & 0xFF) * 257); c.blue = (UInt16)((argb & 0xFF) * 257);
    RGBForeColor(&c);
}

OSStatus SetThemeBackground(ThemeBrush b, SInt16 d, Boolean isColor) {
    (void)d; (void)isColor;
    uint32_t a = Appearance_BrushRGB(b);
    RGBColor c; c.red = (UInt16)(((a >> 16) & 0xFF) * 257); c.green = (UInt16)(((a >> 8) & 0xFF) * 257); c.blue = (UInt16)((a & 0xFF) * 257);
    RGBBackColor(&c);
    return 0;
}
OSStatus SetThemePen(ThemeBrush b, SInt16 d, Boolean isColor) { (void)d; (void)isColor; SetFgRGB(Appearance_BrushRGB(b)); return 0; }
OSStatus SetThemeTextColor(ThemeTextColor c, SInt16 d, Boolean isColor) { (void)d; (void)isColor; SetFgRGB(TextColorRGB(c)); return 0; }

static void Box(const Rect* r, uint32_t edge, uint32_t face) {
    Appearance_PaintRectRGB(r, edge);
    Rect in = *r; in.left++; in.top++; in.right--; in.bottom--;
    if (face) Appearance_PaintRectRGB(&in, face);
}

OSStatus DrawThemeSeparator(const Rect* r, ThemeDrawState st) {
    if (!r) return -50;
    uint32_t dark = st == kThemeStateInactive ? 0xFFA8A8A8u : 0xFF6A6A6Au;
    Rect l = *r;
    if (r->right - r->left >= r->bottom - r->top) { l.bottom = l.top + 1; Appearance_PaintRectRGB(&l, dark); l.top++; l.bottom++; Appearance_PaintRectRGB(&l, 0xFFFFFFFFu); }
    else { l.right = l.left + 1; Appearance_PaintRectRGB(&l, dark); l.left++; l.right++; Appearance_PaintRectRGB(&l, 0xFFFFFFFFu); }
    return 0;
}
OSStatus DrawThemePlacard(const Rect* r, ThemeDrawState st) {
    if (!r) return -50;
    Box(r, st == kThemeStateInactive ? 0xFFA8A8A8u : 0xFF6A6A6Au, Appearance_BrushRGB(kThemeBrushButtonFaceActive));
    return 0;
}
OSStatus DrawThemeGenericWell(const Rect* r, ThemeDrawState st, Boolean fillCtr) {
    if (!r) return -50;
    Box(r, st == kThemeStateInactive ? 0xFFA8A8A8u : 0xFF6A6A6Au, fillCtr ? 0xFFFFFFFFu : 0);
    return 0;
}
OSStatus DrawThemeFocusRect(const Rect* r, Boolean has) {
    if (!r || !has) return 0;
    Rect t = *r; t.bottom = t.top + 2; Appearance_PaintRectRGB(&t, 0xFF6F6BB8u);
    t = *r; t.top = t.bottom - 2;      Appearance_PaintRectRGB(&t, 0xFF6F6BB8u);
    t = *r; t.right = t.left + 2;      Appearance_PaintRectRGB(&t, 0xFF6F6BB8u);
    t = *r; t.left = t.right - 2;      Appearance_PaintRectRGB(&t, 0xFF6F6BB8u);
    return 0;
}
OSStatus DrawThemePrimaryGroup(const Rect* r, ThemeDrawState st)   { return DrawThemeGenericWell(r, st, false); }
OSStatus DrawThemeSecondaryGroup(const Rect* r, ThemeDrawState st) { return DrawThemeGenericWell(r, st, false); }

OSStatus DrawThemeTabPane(const Rect* r, ThemeDrawState st) {
    if (!r) return -50;
    Box(r, st == kThemeStateInactive ? 0xFFA8A8A8u : 0xFF6A6A6Au, Appearance_BrushRGB(kThemeBrushTabPaneBackground));
    return 0;
}

OSStatus DrawThemeTab(const Rect* r, ThemeTabStyle style, ThemeTabDirection dir, ThemeTabTitleDrawProcPtr label, UInt32 user) {
    if (!r) return -50;
    Boolean front = (style == kThemeTabFront || style == kThemeTabFrontInactive || style == kThemeTabFrontUnavailable);
    uint32_t edge = (style == kThemeTabNonFrontInactive || style == kThemeTabFrontInactive) ? 0xFFA8A8A8u : 0xFF6A6A6Au;
    uint32_t face = front ? 0xFFDAD7F2u : 0xFFBDBDBDu;   /* the front tab is lavender, the others grey */
    if (style == kThemeTabNonFrontPressed) face = 0xFFA8A8A8u;
    Rect t = *r;
    if (dir == kThemeTabNorth) {
        /* the front tab is a little taller and open at the bottom so it joins the pane */
        if (front) t.top--;
        Rect body = t; body.bottom += 1;
        Box(&body, edge, face);
        if (front) { Rect open = { (short)(t.bottom), (short)(t.left + 1), (short)(t.bottom + 1), (short)(t.right - 1) }; Appearance_PaintRectRGB(&open, face); }
        Rect hi = { (short)(t.top + 1), (short)(t.left + 1), (short)(t.top + 2), (short)(t.right - 1) };
        Appearance_PaintRectRGB(&hi, 0xFFFFFFFFu);
    } else {
        Box(&t, edge, face);
    }
    if (label) label(&t, style, dir, 32, true, user);
    return 0;
}

/* a filled rounded rectangle, one row at a time: the corner inset of each row comes from the circle */
static int ISqrt(int n) { int r = 0; while ((r + 1) * (r + 1) <= n) r++; return r; }
static void RoundFill(const Rect* r, int radius, uint32_t col) {
    int h = r->bottom - r->top, w = r->right - r->left;
    if (radius * 2 > h) radius = h / 2;
    if (radius * 2 > w) radius = w / 2;
    for (int y = 0; y < h; y++) {
        int d = 0;
        if (y < radius) d = radius - y; else if (y >= h - radius) d = y - (h - radius) + 1;
        int inset = d ? radius - ISqrt(radius * radius - (d - 1) * (d - 1) - 0) : 0;
        if (d && inset < 0) inset = 0;
        Rect row = { (short)(r->top + y), (short)(r->left + inset), (short)(r->top + y + 1), (short)(r->right - inset) };
        if (row.right > row.left) Appearance_PaintRectRGB(&row, col);
    }
}
/* an outlined rounded box: the edge colour, then the face inside it */
static void RoundBox(const Rect* r, int radius, int edgeW, uint32_t edge, uint32_t face) {
    RoundFill(r, radius, edge);
    Rect in = { (short)(r->top + edgeW), (short)(r->left + edgeW), (short)(r->bottom - edgeW), (short)(r->right - edgeW) };
    RoundFill(&in, radius > edgeW ? radius - edgeW : 1, face);
}

OSStatus DrawThemeButton(const Rect* r, ThemeButtonKind kind, const ThemeButtonDrawInfo* info, const ThemeButtonDrawInfo* prev,
                         void* eraseProc, ThemeButtonDrawProcPtr label, UInt32 user) {
    (void)prev; (void)eraseProc;
    if (!r || !info) return -50;
    ThemeDrawState st = info->state;
    if (kind == kThemePushButton) {
        /* Zinc's push button: a flat light-grey face in a dark rounded outline; the default button
         * adds a second ring outside it, a grey gap between the two. */
        Boolean off = (st == kThemeStateInactive || st == kThemeStateUnavailable || st == kThemeStateUnavailableInactive);
        uint32_t edge = off ? 0xFF909090u : 0xFF4A4A4Au;
        uint32_t face = st == kThemeStatePressed ? 0xFFA8A8A8u : (off ? 0xFFD9D9D9u : 0xFFCFCFCFu);
        int radius = (r->bottom - r->top) / 2;
        if (radius > 9) radius = 9;
        if (info->adornment & kThemeAdornmentDefault) {
            Rect o = { (short)(r->top - 4), (short)(r->left - 4), (short)(r->bottom + 4), (short)(r->right + 4) };
            RoundFill(&o, radius + 4, edge);
            Rect g = { (short)(o.top + 2), (short)(o.left + 2), (short)(o.bottom - 2), (short)(o.right - 2) };
            RoundFill(&g, radius + 2, 0xFFA8A8A8u);
        }
        RoundBox(r, radius, 2, edge, face);
    } else {                                                                  /* check box / radio: a 12x12 well and its mark */
        Rect b = { (short)r->top, (short)r->left, (short)(r->top + 12), (short)(r->left + 12) };
        Box(&b, st == kThemeStateInactive ? 0xFF909090u : 0xFF303030u, 0xFFFFFFFFu);
        if (info->value == kThemeButtonOn || info->value == kThemeButtonMixed) {
            Rect m = { (short)(b.top + 3), (short)(b.left + 3), (short)(b.bottom - 3), (short)(b.right - 3) };
            if (info->value == kThemeButtonMixed) { m.top += 2; m.bottom -= 2; }
            Appearance_PaintRectRGB(&m, kind == kThemeRadioButton ? 0xFF6F6BB8u : 0xFF303030u);
        }
    }
    if (label) label(r, kind, info, user, 32, true);
    return 0;
}

OSStatus GetThemeMetric(ThemeMetric m, SInt32* out) {
    if (!out) return -50;
    switch (m) {
        case kThemeMetricScrollBarWidth: *out = 16; return 0;
        case kThemeMetricSmallScrollBarWidth: *out = 12; return 0;
        case kThemeMetricCheckBoxHeight: case kThemeMetricRadioButtonHeight: *out = 12; return 0;
        case kThemeMetricPushButtonHeight: *out = 20; return 0;
        case kThemeMetricTabFrameOverlap: *out = 1; return 0;
        case kThemeMetricTabHeight: *out = 22; return 0;
        case kThemeMetricMenuBarHeight: *out = 20; return 0;
        case kThemeMetricPopupButtonHeight: *out = 20; return 0;
        default: return -50;
    }
}

OSStatus GetTheme(char* out, UInt32 n) { if (!out || n == 0) return -50; strncpy(out, gTheme, n - 1); out[n - 1] = 0; return 0; }
OSStatus SetTheme(const char* name) {
    if (!name || !*name) return -50;
    if (strcmp(name, "Zinc") != 0) {                         /* other themes must exist as files in Appearance:Theme Files */
        Boolean found = false;
        Appearance_FindTheme(name, &found);
        if (!found) return -43;
    }
    strncpy(gTheme, name, sizeof gTheme - 1);
    return 0;
}

static DirID ThemeFilesDir(VRefNum* vref) {
    *vref = VFS_GetBootVRef();
    CatEntry e, a;
    if (!VFS_Lookup(*vref, 2, "System Folder", &e)) return 0;
    if (!VFS_Lookup(*vref, e.id, "Appearance", &a)) return 0;
    if (!VFS_Lookup(*vref, a.id, "Theme Files", &e)) return 0;
    return e.id;
}

OSStatus IterateThemes(ThemeIteratorProc proc, void* user) {
    if (!proc) return -50;
    if (!proc("Zinc", kThemeZincAppearance, user)) return 0;
    VRefNum v; DirID d = ThemeFilesDir(&v);
    if (!d) return 0;
    static CatEntry ents[32]; int n = 0;
    if (!VFS_Enumerate(v, d, ents, 32, &n)) return 0;
    for (int i = 0; i < n; i++)
        if (ents[i].type == 0x74686D65u /* 'thme' */ && !proc(ents[i].name, 0x74686D65u, user)) break;
    return 0;
}

void Appearance_FindTheme(const char* name, Boolean* found) {
    VRefNum v; DirID d = ThemeFilesDir(&v);
    CatEntry e;
    *found = d && VFS_Lookup(v, d, name, &e);
}
