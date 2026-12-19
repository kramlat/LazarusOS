/*
 * Appearance.c - monochrome setting and the zinc-to-black-and-white rule
 */
#include "FontManager/FontManager.h"
#include "Appearance/Appearance.h"
#include "Platform/PRAM.h"
#include "ControlManager/ControlDefProcs.h"
#include "ControlManager/StandardControls.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDraw/ColorQuickDraw.h"
#include "QuickDrawConstants.h"
#include "FontManager/FontManagerCore.h"
#include "MemoryMgr/MemoryManager.h"
#include "WindowManager/WindowEvents.h"
#include "main.h"
#include "WindowManager/WindowManager.h"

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
static uint32_t gHighlight = 0xFF6F6BB8u;          /* the colour of selected text and rows: Primary Highlight */

/* The settings live in PRAM (Platform/PRAM.h), so they survive a restart and the startup card already draws in them:
 * they are read the first time anything asks (the boot screen does, before the Window Manager exists) and written through
 * when they change. */
static char gTheme[32];                                   /* defined with its initial value below */
static Boolean gLoaded = false;
static void LoadSettings(void) {
    if (gLoaded) return;
    gLoaded = true;
    uint8_t b[4]; uint32_t v;
    PRAM_Read(kPramSelection, b, 4); v = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
    if (v) gSelection = 0xFF000000u | (v & 0xFFFFFFu);
    PRAM_Read(kPramHighlight, b, 4); v = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
    if (v) gHighlight = 0xFF000000u | (v & 0xFFFFFFu);
    gScrollArrows = PRAM_GetByte(kPramScrollArrows) == kScrollArrowsTogether ? kScrollArrowsTogether : kScrollArrowsSplit;
    char nm[32]; PRAM_Read(kPramThemeName, nm, 32); nm[31] = 0;
    if (nm[0]) { strncpy(gTheme, nm, sizeof gTheme - 1); gTheme[sizeof gTheme - 1] = 0; }   /* a saved theme other than Zinc */
}
static void SaveWord(unsigned off, uint32_t v) { uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) }; PRAM_Write(off, b, 4); }

uint32_t Appearance_GetSelectionColor(void)        { LoadSettings(); return gSelection; }
void     Appearance_SetSelectionColor(uint32_t c)  { LoadSettings(); gSelection = 0xFF000000u | (c & 0xFFFFFFu); SaveWord(kPramSelection, gSelection == kDefaultSelection ? 0 : (gSelection & 0xFFFFFFu)); }
uint32_t Appearance_GetHighlightColor(void)        { LoadSettings(); return gHighlight; }
void     Appearance_SetHighlightColor(uint32_t c)  { LoadSettings(); gHighlight = 0xFF000000u | (c & 0xFFFFFFu); SaveWord(kPramHighlight, gHighlight & 0xFFFFFFu); }
short    Appearance_GetScrollArrows(void)          { LoadSettings(); return gScrollArrows; }
void     Appearance_SetScrollArrows(short placement) { LoadSettings(); gScrollArrows = placement == kScrollArrowsTogether ? kScrollArrowsTogether : kScrollArrowsSplit; PRAM_SetByte(kPramScrollArrows, (uint8_t)gScrollArrows); }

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
    LoadSettings();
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
        case kThemeBrushPrimaryHighlightColor:         LoadSettings(); return gHighlight;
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
OSStatus DrawThemePlacard(const Rect* r, [[maybe_unused]] ThemeDrawState st) {
    if (!r) return -50;
    CTL_DrawWindowHeader(r);                   /* a placard is the table header button's cell */
    return 0;
}
OSStatus DrawThemeGenericWell(const Rect* r, ThemeDrawState st, Boolean fillCtr) {
    if (!r) return -50;
    if (fillCtr) CTL_DrawImageWell(r, st != kThemeStateInactive); else CTL_DrawGroupBox(r, NULL, st != kThemeStateInactive);
    return 0;
}
OSStatus DrawThemeFocusRect(const Rect* r, Boolean has) {
    if (!r || !has) return 0;
    Rect t = *r; t.bottom = t.top + 2; Appearance_PaintRectRGB(&t, Appearance_Accent(0xFFCD7DF7u));
    t = *r; t.top = t.bottom - 2;      Appearance_PaintRectRGB(&t, Appearance_Accent(0xFFCD7DF7u));
    t = *r; t.right = t.left + 2;      Appearance_PaintRectRGB(&t, Appearance_Accent(0xFFCD7DF7u));
    t = *r; t.left = t.right - 2;      Appearance_PaintRectRGB(&t, Appearance_Accent(0xFFCD7DF7u));
    return 0;
}
OSStatus DrawThemePrimaryGroup(const Rect* r, ThemeDrawState st)   { return DrawThemeGenericWell(r, st, false); }
OSStatus DrawThemeSecondaryGroup(const Rect* r, ThemeDrawState st) { return DrawThemeGenericWell(r, st, false); }

OSStatus DrawThemeTabPane(const Rect* r, ThemeDrawState st) {
    if (!r) return -50;
    CTL_DrawTabPane(r, st != kThemeStateInactive);
    return 0;
}

OSStatus DrawThemeTab(const Rect* r, ThemeTabStyle style, ThemeTabDirection dir, ThemeTabTitleDrawProcPtr label, UInt32 user) {
    if (!r) return -50;
    Boolean front = (style == kThemeTabFront || style == kThemeTabFrontInactive || style == kThemeTabFrontUnavailable);
    Rect t = *r;
    if (dir == kThemeTabNorth && front) t.top--;        /* the front tab is a little taller, and joins the pane */
    if (dir == kThemeTabNorth) t.bottom++;
    CTL_DrawTab(&t, front);
    if (label) label(&t, style, dir, 32, true, user);
    return 0;
}


OSStatus DrawThemeButton(const Rect* r, ThemeButtonKind kind, const ThemeButtonDrawInfo* info, const ThemeButtonDrawInfo* prev,
                         void* eraseProc, ThemeButtonDrawProcPtr label, UInt32 user) {
    (void)prev; (void)eraseProc;
    if (!r || !info) return -50;
    ThemeDrawState st = info->state;
    Boolean off = (st == kThemeStateInactive || st == kThemeStateUnavailable || st == kThemeStateUnavailableInactive);
    Boolean pressed = (st == kThemeStatePressed);
    /* every button kind is drawn by the control set (ControlDefProcs.c), so a panel and a dialog cannot disagree */
    if (kind == kThemePushButton || kind == kThemeBevelButton) {                  /* a bevel button is a push button face with no title: the content goes on it */
        static const unsigned char none[1] = { 0 };
        CTL_DrawPushButton(r, none, (info->adornment & kThemeAdornmentDefault) != 0, !off, pressed);
    } else if (kind == kThemePopupButton) {
        CTL_DrawPopupButton(r, !off, pressed);
    } else if (kind == kThemeRadioButton) {
        CTL_DrawRadio(r, info->value == kThemeButtonMixed ? 2 : (info->value == kThemeButtonOn ? 1 : 0), !off, pressed);
    } else {                                                                  /* check box */
        CTL_DrawCheckBox(r, info->value == kThemeButtonMixed ? 2 : (info->value == kThemeButtonOn ? 1 : 0), !off, pressed);
    }
    if (label) label(r, kind, info, user, 32, true);
    return 0;
}

static Boolean gShadeOnDoubleClick = true;
Boolean Appearance_GetShadeOnDoubleClick(void) { return gShadeOnDoubleClick; }
void Appearance_SetShadeOnDoubleClick(Boolean on) { gShadeOnDoubleClick = on; }

/* Compositing: what the Compositing Extension draws, when it is installed - translucent drag outlines (else the classic XOR frames)
 * soft shadows under windows and menus, and a translucent menu bar and menus. Kept in PRAM; all on until turned off. */
void Appearance_GetCompositing(AppearanceCompositing* out) {
    if (!out) return;
    uint8_t b = PRAM_GetByte(kPramCompositing);
    out->translucentOutlines = (b & 1) == 0;
    out->windowShadows = (b & 2) == 0;
    out->translucentMenus = (b & 4) == 0;
}
void Appearance_SetCompositing(const AppearanceCompositing* in) {
    if (in) PRAM_SetByte(kPramCompositing, (uint8_t)((in->translucentOutlines ? 0 : 1) | (in->windowShadows ? 0 : 2) | (in->translucentMenus ? 0 : 4)));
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
    PRAM_Write(kPramThemeName, strcmp(name, "Zinc") == 0 ? "\0" : name, strcmp(name, "Zinc") == 0 ? 1 : (unsigned)strlen(name) + 1 > 32 ? 32 : (unsigned)strlen(name) + 1);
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
        if ((ents[i].type == 0x74686D65u /* 'thme' */ || ents[i].type == 0x706C746Eu /* 'pltn', a theme file */) && !proc(ents[i].name, 0x74686D65u, user)) break;
    return 0;
}

void Appearance_FindTheme(const char* name, Boolean* found) {
    VRefNum v; DirID d = ThemeFilesDir(&v);
    CatEntry e;
    *found = d && VFS_Lookup(v, d, name, &e);
}

/* ===========================================================================================
 * Tier 1: more drawers, button geometry, grow boxes, drawing state and theme fonts
 * ======================================================================================== */

Boolean IsThemeInColor(SInt16 depth, Boolean isColorDev) { return !gMonochrome && isColorDev && depth > 2; }

OSStatus SetThemeWindowBackground(WindowPtr w, ThemeBrush brush, Boolean update) {
    if (!w) return -50;
    uint32_t a = Appearance_BrushRGB(brush);
    GrafPtr save; GetPort(&save); SetPort((GrafPtr)w);
    RGBColor c; c.red = (UInt16)(((a >> 16) & 0xFF) * 257); c.green = (UInt16)(((a >> 8) & 0xFF) * 257); c.blue = (UInt16)((a & 0xFF) * 257);
    RGBBackColor(&c);
    if (update) { Rect all = w->port.portRect; InvalRect(&all); }
    SetPort(save);
    return 0;
}

OSStatus ApplyThemeBackground(ThemeBackgroundKind kind, const Rect* r, ThemeDrawState st, SInt16 depth, Boolean isColor) {
    ThemeBrush b;
    Boolean on = st != kThemeStateInactive;
    switch (kind) {
        case kThemeBackgroundTabPane:              b = kThemeBrushTabPaneBackground; break;
        case kThemeBackgroundPlacard:              b = on ? kThemeBrushButtonFaceActive : kThemeBrushButtonFaceInactive; break;
        case kThemeBackgroundWindowHeader:
        case kThemeBackgroundListViewWindowHeader: b = on ? kThemeBrushButtonFaceActive : kThemeBrushButtonFaceInactive; break;
        case kThemeBackgroundSecondaryGroupBox:   b = on ? kThemeBrushDialogBackgroundActive : kThemeBrushDialogBackgroundInactive; break;
        default: return -50;
    }
    (void)r;
    return SetThemeBackground(b, depth, isColor);
}

OSStatus DrawThemeWindowHeader(const Rect* r, ThemeDrawState st)         { (void)st; if (!r) return -50; CTL_DrawWindowHeader(r); return 0; }
OSStatus DrawThemeWindowListViewHeader(const Rect* r, ThemeDrawState st) { (void)st; if (!r) return -50; CTL_DrawWindowHeader(r); return 0; }
OSStatus DrawThemeEditTextFrame(const Rect* r, ThemeDrawState st)        { if (!r) return -50; CTL_DrawEditFrame(r, st != kThemeStateInactive && st != kThemeStateUnavailable); return 0; }
OSStatus DrawThemeListBoxFrame(const Rect* r, ThemeDrawState st)         { return DrawThemeEditTextFrame(r, st); }
OSStatus DrawThemeModelessDialogFrame(const Rect* r, ThemeDrawState st) {
    if (!r) return -50;
    Box(r, st == kThemeStateInactive ? 0xFFA8A8A8u : 0xFF6A6A6Au, Appearance_BrushRGB(st == kThemeStateInactive ? kThemeBrushModelessDialogBackgroundInactive : kThemeBrushModelessDialogBackgroundActive));
    return 0;
}

/* a solid triangle in a size x size cell centred in bounds, pointing the given way */
OSStatus DrawThemePopupArrow(const Rect* r, ThemeArrowOrientation o, ThemePopupArrowSize sz, ThemeDrawState st, ThemeEraseProcPtr eraseProc, UInt32 eraseData) {
    if (!r) return -50;
    if (eraseProc) eraseProc(r, eraseData, 32, true);
    int n = 3 + 2 * (int)sz;                                   /* the arrow's long edge: 3, 5, 7 or 9 points */
    int half = n / 2, cx = (r->left + r->right) / 2, cy = (r->top + r->bottom) / 2;
    uint32_t col = Appearance_BrushRGB(st == kThemeStateInactive || st == kThemeStateUnavailable ? kThemeBrushPopupArrowInactive
                                       : st == kThemeStatePressed ? kThemeBrushPopupArrowPressed : kThemeBrushPopupArrowActive);
    for (int k = 0; k <= half; k++) {                          /* row/column k is (n - 2k) points wide */
        int len = n - 2 * k; Rect s;
        switch (o) {
            case kThemeArrowDown:  SetRect(&s, cx - len / 2, cy - half + k, cx - len / 2 + len, cy - half + k + 1); break;
            case kThemeArrowUp:    SetRect(&s, cx - len / 2, cy + half - k, cx - len / 2 + len, cy + half - k + 1); break;
            case kThemeArrowRight: SetRect(&s, cx - half + k, cy - len / 2, cx - half + k + 1, cy - len / 2 + len); break;
            default:               SetRect(&s, cx + half - k, cy - len / 2, cx + half - k + 1, cy - len / 2 + len); break;
        }
        Appearance_PaintRectRGB(&s, col);
    }
    return 0;
}

OSStatus DrawThemeChasingArrows(const Rect* r, UInt32 index, ThemeDrawState st, ThemeEraseProcPtr eraseProc, UInt32 eraseData) {
    if (!r) return -50;
    if (eraseProc) eraseProc(r, eraseData, 32, true);
    CTL_DrawChasingArrows(r->left, r->top, (short)(index % 12), st != kThemeStateInactive);
    return 0;
}

/* The grow box: 15 x 15 (10 x 10 small) with its corner at origin, the diagonal grip lines drawn toward the corner. */
OSStatus GetThemeStandaloneGrowBoxBounds(Point o, ThemeGrowDirection dir, Boolean small, Rect* out) {
    if (!out) return -50;
    short n = small ? 10 : 15;
    out->left = (dir & kThemeGrowLeft) ? (short)(o.h - n) : o.h;   /* "grow left" boxes sit left of the origin */
    out->top = (dir & kThemeGrowUp) ? (short)(o.v - n) : o.v;
    out->right = (short)(out->left + n); out->bottom = (short)(out->top + n);
    return 0;
}
static void GrowGrips(const Rect* b, ThemeGrowDirection dir, ThemeDrawState st, Boolean grips) {
    Appearance_PaintRectRGB(b, 0xFFD9D9D9u);
    uint32_t dark = st == kThemeStateInactive ? 0xFFA8A8A8u : 0xFF6A6A6Au;
    if (!grips) return;
    int n = b->right - b->left;
    for (int g = 3; g < n - 1; g += 4) {                      /* three parallel diagonal grips */
        for (int i = 0; i < g; i++) {
            int x = (dir & kThemeGrowLeft) ? b->left + i + 1 : b->right - 2 - i;
            int y = (dir & kThemeGrowUp)   ? b->top + (g - i) : b->bottom - 2 - (g - i) + 1;
            Rect px; SetRect(&px, (short)x, (short)y, (short)(x + 1), (short)(y + 1));
            Appearance_PaintRectRGB(&px, dark);
        }
    }
}
OSStatus DrawThemeStandaloneGrowBox(Point o, ThemeGrowDirection dir, Boolean small, ThemeDrawState st) {
    Rect b; GetThemeStandaloneGrowBoxBounds(o, dir, small, &b); GrowGrips(&b, dir, st, true); return 0;
}
OSStatus DrawThemeStandaloneNoGrowBox(Point o, ThemeGrowDirection dir, Boolean small, ThemeDrawState st) {
    Rect b; GetThemeStandaloneGrowBoxBounds(o, dir, small, &b); GrowGrips(&b, dir, st, false); return 0;
}

/* The lines that close off a window's scroll bars: one along the bar's inner edge on each side that has a bar. */
OSStatus DrawThemeScrollBarDelimiters(ThemeWindowType flavor, const Rect* c, ThemeDrawState st, ThemeWindowAttributes attr) {
    (void)flavor;
    if (!c) return -50;
    uint32_t col = Appearance_BrushRGB(st == kThemeStateInactive ? kThemeBrushScrollBarDelimiterInactive : kThemeBrushScrollBarDelimiterActive);
    if (attr & kThemeWindowHasVerticalScrollBar)   { Rect l; SetRect(&l, (short)(c->right - 17), c->top, (short)(c->right - 16), c->bottom); Appearance_PaintRectRGB(&l, col); }
    if (attr & kThemeWindowHasHorizontalScrollBar) { Rect l; SetRect(&l, c->left, (short)(c->bottom - 17), c->right, (short)(c->bottom - 16)); Appearance_PaintRectRGB(&l, col); }
    return 0;
}

/* Button geometry: the Zinc push button draws its 2 px frame inside bounds and a default button a 3 px ring around it. */
OSStatus GetThemeButtonContentBounds(const Rect* b, ThemeButtonKind k, const ThemeButtonDrawInfo* info, Rect* out) {
    (void)info;
    if (!b || !out) return -50;
    *out = *b;
    short inset = k == kThemePushButton ? 6 : (k == kThemePopupButton ? 6 : (k == kThemeBevelButton ? 4 : 0));
    if (k == kThemeCheckBox || k == kThemeRadioButton) { out->left = (short)(b->left + 18); return 0; }    /* the label to the right of the box */
    out->left = (short)(b->left + inset); out->right = (short)(b->right - inset);
    out->top = (short)(b->top + 2); out->bottom = (short)(b->bottom - 2);
    return 0;
}
OSStatus GetThemeButtonBackgroundBounds(const Rect* b, ThemeButtonKind k, const ThemeButtonDrawInfo* info, Rect* out) {
    if (!b || !out) return -50;
    *out = *b;
    short grow = (k == kThemePushButton && info && (info->adornment & kThemeAdornmentDefault)) ? 3 : 0;
    if (info && (info->adornment & kThemeAdornmentFocus)) grow = (short)(grow + 2);
    out->left = (short)(out->left - grow); out->top = (short)(out->top - grow);
    out->right = (short)(out->right + grow); out->bottom = (short)(out->bottom + grow);
    return 0;
}

/* Drawing state: pen colour, background colour, pen size/mode and the text attributes, saved and restored as a unit. */
struct ThemeDrawingStateRec { SInt32 fg, bk; Point pnSize; SInt16 pnMode, txFont, txSize, txMode; UInt8 txFace; };

OSStatus NormalizeThemeDrawingState(void) {
    GrafPtr port; GetPort(&port);
    if (!port) return -50;
    PenNormal();
    port->fgColor = blackColor; port->bkColor = whiteColor;
    port->txMode = 1 /* srcOr */;
    return 0;
}
OSStatus GetThemeDrawingState(ThemeDrawingState* out) {
    GrafPtr port; GetPort(&port);
    if (!out || !port) return -50;
    ThemeDrawingState s = (ThemeDrawingState)NewPtr(sizeof *s);
    if (!s) return -108;
    s->fg = port->fgColor; s->bk = port->bkColor; s->pnSize = port->pnSize; s->pnMode = port->pnMode;
    s->txFont = port->txFont; s->txSize = port->txSize; s->txMode = port->txMode; s->txFace = port->txFace;
    *out = s;
    return 0;
}
OSStatus DisposeThemeDrawingState(ThemeDrawingState s) { if (!s) return -50; DisposePtr((Ptr)s); return 0; }
OSStatus SetThemeDrawingState(ThemeDrawingState s, Boolean disposeNow) {
    GrafPtr port; GetPort(&port);
    if (!s || !port) return -50;
    port->fgColor = s->fg; port->bkColor = s->bk; port->pnSize = s->pnSize; port->pnMode = s->pnMode;
    port->txMode = s->txMode;
    TextFont(s->txFont); TextSize(s->txSize); TextFace(s->txFace);
    if (disposeNow) DisposePtr((Ptr)s);
    return 0;
}

/* Theme fonts: Zinc uses the system font (Chicago's place) for menus and headings, Geneva 9 for small text, Geneva for lists. */
static Boolean ThemeFontSpec(ThemeFontID id, short* font, short* size, short* face, const char** name) {
    switch (id) {
        case kThemeSystemFont: case kThemeMenuTitleFont: case kThemeMenuItemFont: case kThemeWindowTitleFont:
        case kThemePushButtonFont: case kThemeAlertHeaderFont: case kThemeEmphasizedSystemFont:
            *font = 0; *size = 12; *face = (id == kThemeEmphasizedSystemFont || id == kThemeAlertHeaderFont) ? 1 : 0; *name = "Charcoal"; return true;
        case kThemeSmallSystemFont: case kThemeLabelFont: case kThemeUtilityWindowTitleFont: case kThemeToolbarFont:
            *font = 3; *size = 10; *face = 0; *name = "Geneva"; return true;
        case kThemeSmallEmphasizedSystemFont:
            *font = 3; *size = 10; *face = 1; *name = "Geneva"; return true;
        case kThemeMiniSystemFont:
            *font = 3; *size = 9; *face = 0; *name = "Geneva"; return true;
        case kThemeViewsFont: case kThemeApplicationFont:
            *font = 3; *size = 10; *face = 0; *name = "Geneva"; return true;
        case kThemeMenuItemMarkFont: case kThemeMenuItemCmdKeyFont:
            *font = 0; *size = 12; *face = 0; *name = "Charcoal"; return true;
        default: return false;
    }
}
OSStatus UseThemeFont(ThemeFontID id, ScriptCode script) {
    (void)script;
    short f, s, fc; const char* n;
    if (!ThemeFontSpec(id, &f, &s, &fc, &n)) return -50;
    TextFont(f); TextSize(s); TextFace(fc);
    return 0;
}
OSStatus GetThemeFont(ThemeFontID id, ScriptCode script, Str255 outName, SInt16* outSize, Style* outStyle) {
    (void)script;
    short f, s, fc; const char* n;
    if (!ThemeFontSpec(id, &f, &s, &fc, &n)) return -50;
    if (outName) { size_t l = strlen(n); outName[0] = (unsigned char)l; memcpy(outName + 1, n, l); }
    if (outSize) *outSize = s;
    if (outStyle) *outStyle = (Style)fc;
    return 0;
}

/* ===========================================================================================
 * Tier 2: tracks. A track is described by ThemeTrackDrawInfo; scroll bars are drawn and hit-tested by the Zinc scroll bar
 * (ZincScrollBar_*), sliders and progress bars by the control set (CTL_Draw*).
 * ======================================================================================== */

static Boolean TrackIsScroll(const ThemeTrackDrawInfo* d) { return d->kind == kThemeScrollBarMedium || d->kind == kThemeSmallScrollBar; }
static Boolean TrackIsSlider(const ThemeTrackDrawInfo* d) { return d->kind == kThemeSliderMedium; }

/* the scroll bar's numbers: scroll position, scrollable range, visible span and total content, in the Zinc bar's terms */
static void ScrollNums(const ThemeTrackDrawInfo* d, long* scroll, long* maxScroll, long* view, long* content) {
    *scroll = d->value - d->min; *maxScroll = d->max - d->min;
    *view = d->trackInfo.scrollbar.viewsize > 0 ? d->trackInfo.scrollbar.viewsize : 1;
    *content = *maxScroll + *view;
}

OSStatus DrawThemeTrack(const ThemeTrackDrawInfo* d, RgnHandle ghost, ThemeEraseProcPtr eraseProc, UInt32 eraseData) {
    (void)ghost;
    if (!d) return -50;
    if (eraseProc) eraseProc(&d->bounds, eraseData, 32, true);
    Boolean on = d->enableState == kThemeTrackActive;
    if (TrackIsScroll(d)) {
        GrafPtr port; GetPort(&port);
        long sc, mx, vw, ct; ScrollNums(d, &sc, &mx, &vw, &ct);
        short pressed = 0;
        switch (d->trackInfo.scrollbar.pressState) {          /* the part held down, as a control part code */
            case kThemePartUpButton: pressed = 1; break; case kThemePartDownButton: pressed = 2; break;
            case kThemePartPageUpArea: pressed = 3; break; case kThemePartPageDownArea: pressed = 4; break;
            case kThemePartIndicator: pressed = 5; break; default: break;
        }
        if (d->enableState == kThemeTrackNothingToScroll || d->enableState == kThemeTrackDisabled) mx = 0;
        ZincScrollBar_Draw(port, &d->bounds, (d->attributes & kThemeTrackHorizontal) == 0, sc, mx, vw, ct, pressed);
    } else if (TrackIsSlider(d)) {
        CTL_DrawSlider(&d->bounds, d->value, d->min, d->max, on, d->trackInfo.slider.pressState != 0);
    } else if (d->kind == kThemeProgressBarMedium) {
        CTL_DrawProgress(&d->bounds, d->value - d->min, d->max - d->min, on);
    } else if (d->kind == kThemeIndeterminateBarMedium) {
        CTL_DrawProgressBusy(&d->bounds, d->trackInfo.progress.phase, on);
    } else return -50;
    return 0;
}

Boolean HitTestThemeTrack(const ThemeTrackDrawInfo* d, Point pt, ControlPartCode* part) {
    if (!d || !part) return false;
    *part = 0;
    if (pt.h < d->bounds.left || pt.h >= d->bounds.right || pt.v < d->bounds.top || pt.v >= d->bounds.bottom) return false;
    if (TrackIsScroll(d)) {
        long sc, mx, vw, ct; ScrollNums(d, &sc, &mx, &vw, &ct);
        short h = ZincScrollBar_HitTest(&d->bounds, (d->attributes & kThemeTrackHorizontal) == 0, sc, mx, vw, ct, pt);
        static const ControlPartCode map[6] = { 0, kThemePartUpButton, kThemePartDownButton, kThemePartPageUpArea, kThemePartPageDownArea, kThemePartIndicator };
        *part = h >= 0 && h < 6 ? map[h] : 0;
        return *part != 0;
    }
    if (TrackIsSlider(d)) {
        Rect th; CTL_SliderThumbRect(&d->bounds, d->value, d->min, d->max, &th);
        Boolean in = pt.h >= th.left && pt.h < th.right && pt.v >= th.top && pt.v < th.bottom;
        *part = in ? kThemePartIndicator : ((d->attributes & kThemeTrackHorizontal) ? (pt.h < th.left ? kThemePartPageUpArea : kThemePartPageDownArea)
                                                                                    : (pt.v < th.top ? kThemePartPageUpArea : kThemePartPageDownArea));
        return true;
    }
    return false;
}

OSStatus GetThemeTrackBounds(const ThemeTrackDrawInfo* d, Rect* out) { if (!d || !out) return -50; *out = d->bounds; return 0; }

OSStatus GetThemeTrackThumbBounds(const ThemeTrackDrawInfo* d, Rect* out) {
    if (!d || !out) return -50;
    if (TrackIsScroll(d)) { long sc, mx, vw, ct; ScrollNums(d, &sc, &mx, &vw, &ct); ZincScrollBar_GetThumb(&d->bounds, (d->attributes & kThemeTrackHorizontal) == 0, sc, mx, vw, ct, out); return 0; }
    if (TrackIsSlider(d)) { CTL_SliderThumbRect(&d->bounds, d->value, d->min, d->max, out); return 0; }
    return -50;
}

OSStatus GetThemeTrackThumbRgn(const ThemeTrackDrawInfo* d, RgnHandle rgn) {
    Rect t;
    if (!rgn) return -50;
    OSStatus e = GetThemeTrackThumbBounds(d, &t);
    if (e) return e;
    RectRgn(rgn, &t);
    return 0;
}

/* where the thumb's top-left may travel: the bar less its arrow boxes (scroll bar) or the track (slider) */
OSStatus GetThemeTrackDragRect(const ThemeTrackDrawInfo* d, Rect* out) {
    if (!d || !out) return -50;
    *out = d->bounds;
    if (TrackIsScroll(d) && !(d->attributes & kThemeTrackNoScrollBarArrows)) {
        if (d->attributes & kThemeTrackHorizontal) { out->left = (short)(out->left + 16); out->right = (short)(out->right - 16); }
        else { out->top = (short)(out->top + 16); out->bottom = (short)(out->bottom - 16); }
    }
    return 0;
}

/* the thumb dragged by thumbOffset from where it is: the new position as 0..(max-min), proportional to the travel */
OSStatus GetThemeTrackThumbPositionFromOffset(const ThemeTrackDrawInfo* d, Point off, SInt32* rel) {
    if (!d || !rel) return -50;
    Boolean horiz = (d->attributes & kThemeTrackHorizontal) != 0;
    SInt32 range = d->max - d->min, delta = horiz ? off.h : off.v;
    if (TrackIsScroll(d)) {
        long sc, mx, vw, ct; ScrollNums(d, &sc, &mx, &vw, &ct);
        long ratio = ZincScrollBar_DragRatio(&d->bounds, !horiz, mx, vw, ct);           /* scroll units per 1024 px of travel */
        SInt32 pos = (SInt32)(sc + (delta * ratio) / 1024);
        *rel = pos < 0 ? 0 : (pos > range ? range : pos);
        return 0;
    }
    if (TrackIsSlider(d)) {
        Rect th; CTL_SliderThumbRect(&d->bounds, d->value, d->min, d->max, &th);
        short at = (short)((horiz ? th.left : th.top) + delta);
        *rel = (SInt32)(CTL_SliderValueAt(&d->bounds, at, d->min, d->max) - d->min);
        if (*rel < 0) { *rel = 0; }
        if (*rel > range) { *rel = range; }
        return 0;
    }
    return -50;
}

OSStatus GetThemeTrackLiveValue(const ThemeTrackDrawInfo* d, SInt32 rel, SInt32* value) {
    if (!d || !value) return -50;
    *value = d->min + rel;
    return 0;
}

OSStatus DrawThemeTrackTickMarks(const ThemeTrackDrawInfo* d, UInt32 ticks, ThemeEraseProcPtr eraseProc, UInt32 eraseData) {
    (void)eraseProc; (void)eraseData;
    if (!d || !TrackIsSlider(d) || ticks < 2) return -50;
    Boolean horiz = (d->attributes & kThemeTrackHorizontal) != 0;
    uint32_t col = Appearance_BrushRGB(kThemeBrushButtonFrameActive);
    for (UInt32 i = 0; i < ticks; i++) {
        Rect t;
        if (horiz) { short x = (short)(d->bounds.left + 6 + (long)(d->bounds.right - d->bounds.left - 12) * (long)i / (long)(ticks - 1)); SetRect(&t, x, (short)(d->bounds.bottom - 4), (short)(x + 1), d->bounds.bottom); }
        else       { short y = (short)(d->bounds.top + 6 + (long)(d->bounds.bottom - d->bounds.top - 12) * (long)i / (long)(ticks - 1)); SetRect(&t, (short)(d->bounds.right - 4), y, d->bounds.right, (short)(y + 1)); }
        Appearance_PaintRectRGB(&t, col);
    }
    return 0;
}
