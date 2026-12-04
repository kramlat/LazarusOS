/*
 * Appearance - the control panel (an APPC, type 'APPC' / creator 'appr')
 *
 * Six tabs, as the Appearance control panel has had since Mac OS 8.5, drawn in the Zinc theme
 * through the Appearance Manager (Appearance.h): Themes, Appearance, Fonts, Desktop, Sound, Options.
 * The Desktop tab replaces the old Desktop Patterns panel and takes the wallpaper pictures too:
 * a pattern preview with a scroll bar over all 74 patterns (PAT 16-47, the marble, and the 41
 * generated ppat tiles), and the Desktop Pictures controls.
 *
 * The file keeps its old name; the entry points (OpenDesktopCdev and friends) are what the Finder,
 * the Control Strip and the process list already call.
 */

#include "ControlPanels/DesktopPatterns.h"
#include "PatternMgr/pattern_manager.h"
#include "PatternMgr/pattern_resources.h"
#include "WindowManager/WindowManager.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "EventManager/EventManager.h"
#include "Appearance/Appearance.h"
#include "Finder/Icon/icon_port.h"
#include "FS/vfs.h"
#include "System71StdLib.h"
#include <string.h>

extern QDGlobals qd;
extern UInt32 TickCount(void);
extern void TextFont(short font);
extern void TextSize(short size);
extern void TextFace(short face);
extern short StringWidth(ConstStr255Param s);
extern void HLock(Handle h);
extern void HUnlock(Handle h);
extern Size GetHandleSize(Handle h);
extern void DisposeHandle(Handle h);

/* ---- layout ------------------------------------------------------------------------- */

#define kWinW      400
#define kWinH      316                   /* content height; the window frame adds its title bar */
#define kTabX0     10
#define kTabW      63
#define kTabT      6
#define kTabB      28
#define kPaneL     6
#define kPaneT     28
#define kPaneR     (kWinW - 6)
#define kPaneB     (kWinH - 6)

enum { kTabThemes, kTabAppearance, kTabFonts, kTabDesktop, kTabSound, kTabOptions, kTabCount };
static const char* const kTabNames[kTabCount] = { "Themes", "Appearance", "Fonts", "Desktop", "Sound", "Options" };

/* the Desktop tab's pattern list: PAT 16..47, ppat 128 (marble), ppat 129..(128+kExtraTiles) */
#define kPatCount     32
#define kExtraTiles   41
#define kTotal        (kPatCount + 1 + kExtraTiles)
#define kPrevL   18
#define kPrevT   44
#define kPrevR   262
#define kPrevB   194
#define kBarL    18
#define kBarR    262
#define kBarT    214
#define kBarB    230
#define kArrowW  16
#define kThumbW  18

/* clickable things; each tab's draw pass fills the table, and a click looks the point up in it */
enum { kHitNone, kHitSetPattern, kHitPlacePicture, kHitRemovePicture, kHitPosition, kHitHighlight, kHitVariation,
       kHitSmooth, kHitSoundTrack, kHitSndMenus, kHitSndWindows, kHitSndControls, kHitSndFinder,
       kHitWindowShade, kHitScrollProportional, kHitArrowsTogether, kHitArrowsApart, kHitSaveTheme, kHitThemeCell0 };
typedef struct { Rect r; int id; Boolean enabled; } Hit;
static Hit gHits[16];
static int gNHits;

/* ---- the panel's settings (kept in memory; Appearance Preferences takes them later) --- */

static struct {
    Boolean smooth, sndMenus, sndWindows, sndControls, sndFinder, windowShade, scrollProportional, arrowsTogether;
    int highlight, variation, position, soundSet;
} gOpt = { true, true, true, true, true, true, true, false, 0, 0, 0, -1 };

static const uint32_t kHighlights[] = { 0xFF6F6BB8u, 0xFF4F7FC8u, 0xFF4FA36Au, 0xFFC8884Fu, 0xFFB85F8Fu };
static const char* const kHighlightNames[] = { "Lavender", "Blue", "Green", "Amber", "Rose" };
static const char* const kVariationNames[] = { "Default", "Graphite", "Light" };
static const char* const kPositionNames[] = { "Tile on Screen", "Center on Screen", "Scale to Screen", "Fill Screen" };

/* ---- state -------------------------------------------------------------------------- */

static WindowPtr   gWin = NULL;
static GrafPtr     gPrevPort = NULL;
static int         gTab = kTabThemes;
static int         gIndex = 0;                   /* the pattern shown on the Desktop tab */
static DesktopPref gPref;
static uint32_t    gTile[512 * 512];
static uint16_t    gTileW = 8, gTileH = 8;
static int         gZoom = 4;
static int         gThemeCount = 1, gCurrentTheme = 0;
static char        gThemeNames[8][32];
static int         gPictureCount = 0, gSoundSetCount = 0;
static char        gSoundSets[8][32];

/* ---- helpers ------------------------------------------------------------------------ */

static void paint_box(short l, short t, short r, short b, uint32_t argb) {
    Rect rc; SetRect(&rc, l, t, r, b); Appearance_PaintRectRGB(&rc, argb);
}

static void text_at(short x, short y, const char* s, short face) {
    Str255 ps; c2pstrcpy(ps, s);
    TextFont(3); TextSize(10); TextFace(face); ForeColor(33);
    MoveTo(x, y); DrawString(ps);
    TextFace(0);
}
static short text_w(const char* s) { Str255 ps; c2pstrcpy(ps, s); TextFont(3); TextSize(10); return StringWidth(ps); }

static void add_hit(short l, short t, short r, short b, int id, Boolean enabled) {
    if (gNHits < 16) { SetRect(&gHits[gNHits].r, l, t, r, b); gHits[gNHits].id = id; gHits[gNHits].enabled = enabled; gNHits++; }
}

static void button(short l, short t, short r, short b, const char* label, int id, Boolean enabled) {
    Rect rc; SetRect(&rc, l, t, r, b);
    ThemeButtonDrawInfo info = { enabled ? kThemeStateActive : kThemeStateUnavailable, kThemeButtonOff, 0 };
    DrawThemeButton(&rc, kThemePushButton, &info, NULL, NULL, NULL, 0);
    short w = text_w(label);
    short x = (short)((l + r - w) / 2), y = (short)(t + (b - t) / 2 + 4);
    if (enabled) {
        text_at(x, y, label, 0);
    } else {
        Str255 ps; c2pstrcpy(ps, label);
        TextFont(3); TextSize(10); TextFace(0); SetThemeTextColor(kThemeTextColorPushButtonInactive, 32, true);
        MoveTo(x, y); DrawString(ps); ForeColor(33);
    }
    add_hit(l, t, r, b, id, enabled);
}

static void check_or_radio(ThemeButtonKind kind, short x, short y, const char* label, Boolean on, int id) {
    Rect rc; SetRect(&rc, x, y, x + 12, y + 12);
    ThemeButtonDrawInfo info = { kThemeStateActive, on ? kThemeButtonOn : kThemeButtonOff, 0 };
    DrawThemeButton(&rc, kind, &info, NULL, NULL, NULL, 0);
    text_at((short)(x + 18), (short)(y + 10), label, 0);
    add_hit(x, y, (short)(x + 20 + text_w(label)), (short)(y + 12), id, true);
}
static void checkbox(short x, short y, const char* label, Boolean on, int id) { check_or_radio(kThemeCheckBox, x, y, label, on, id); }
static void radio(short x, short y, const char* label, Boolean on, int id)    { check_or_radio(kThemeRadioButton, x, y, label, on, id); }

/* a pop-up: its label to the left, a placard-faced box with the current choice and a down arrow */
static void popup(short labelX, short x, short y, short w, const char* label, const char* value, int id) {
    if (label[0]) text_at(labelX, (short)(y + 14), label, 0);
    Rect rc; SetRect(&rc, x, y, x + w, y + 20);
    DrawThemePlacard(&rc, kThemeStateActive);
    paint_box((short)(x + 1), (short)(y + 1), (short)(x + w - 1), (short)(y + 2), 0xFFFFFFFFu);
    text_at((short)(x + 8), (short)(y + 14), value, 0);
    for (int k = 0; k < 4; k++) paint_box((short)(x + w - 16 + k), (short)(y + 7 + k), (short)(x + w - 6 - k), (short)(y + 8 + k), 0xFF303030u);
    add_hit(x, y, (short)(x + w), (short)(y + 20), id, id != kHitNone);
}

/* ---- the folders under System Folder:Appearance ------------------------------------- */

static DirID appearance_subfolder(VRefNum* v, const char* name) {
    *v = VFS_GetBootVRef();
    CatEntry e, a;
    if (!VFS_Lookup(*v, 2, "System Folder", &e)) return 0;
    if (!VFS_Lookup(*v, e.id, "Appearance", &a)) return 0;
    if (!VFS_Lookup(*v, a.id, name, &e)) return 0;
    return e.id;
}

static Boolean collect_theme(const char* name, UInt32 type, void* user) {
    (void)type; (void)user;
    if (gThemeCount < 8) { strncpy(gThemeNames[gThemeCount], name, 31); gThemeNames[gThemeCount][31] = 0; gThemeCount++; }
    return true;
}

static void scan_folders(void) {
    static CatEntry ents[32]; int n = 0;
    VRefNum v; DirID d;
    gThemeCount = 0;
    IterateThemes(collect_theme, NULL);                    /* Zinc first, then the 'thme' files */
    gCurrentTheme = 0;
    char cur[32]; GetTheme(cur, sizeof cur);
    for (int i = 0; i < gThemeCount; i++) if (strcmp(gThemeNames[i], cur) == 0) gCurrentTheme = i;
    gPictureCount = 0;
    if ((d = appearance_subfolder(&v, "Desktop Pictures")) && VFS_Enumerate(v, d, ents, 32, &n)) gPictureCount = n;
    gSoundSetCount = 0;
    n = 0;
    if ((d = appearance_subfolder(&v, "Sound Sets")) && VFS_Enumerate(v, d, ents, 32, &n)) {
        for (int i = 0; i < n && gSoundSetCount < 8; i++) { strncpy(gSoundSets[gSoundSetCount], ents[i].name, 31); gSoundSets[gSoundSetCount++][31] = 0; }
    }
}

/* ---- the pattern list --------------------------------------------------------------- */

static Boolean index_is_ppat(int i)  { return i >= kPatCount; }
static int16_t index_to_id(int i)    { return (int16_t)(i < kPatCount ? 16 + i : (i == kPatCount ? 128 : 129 + (i - kPatCount - 1))); }

static int index_from_pref(const DesktopPref* p) {
    if (p->usePixPat) {
        if (p->ppatID == 16 || p->ppatID == 128) return kPatCount;
        if (p->ppatID >= 129 && p->ppatID < 129 + kExtraTiles) return kPatCount + 1 + (p->ppatID - 129);
        return kPatCount;
    }
    if (p->patID >= 16 && p->patID < 16 + kPatCount) return p->patID - 16;
    return 0;
}

static void load_tile(int i) {
    gTileW = gTileH = 8;
    for (int k = 0; k < 64; k++) gTile[k] = 0xFFC0C0C0u;
    if (!index_is_ppat(i)) {
        Pattern pat;
        if (PM_LoadPAT(index_to_id(i), &pat))
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++)
                    gTile[y * 8 + x] = ((pat.pat[y] >> (7 - x)) & 1) ? 0xFF000000u : 0xFFFFFFFFu;
    } else {
        Handle h = PM_LoadPPAT(index_to_id(i));
        if (h) {
            HLock(h);
            uint16_t w, hh;
            if (DecodePixPat((const uint8_t*)*h, (size_t)GetHandleSize(h), gTile, &w, &hh)) { gTileW = w; gTileH = hh; }
            HUnlock(h);
            DisposeHandle(h);
        }
    }
    gZoom = gTileW <= 8 ? 4 : (gTileW <= 32 ? 2 : 1);
}

/* ---- the Desktop tab's pattern preview and scroll bar -------------------------------- */

static void draw_preview(void) {
    for (int y = kPrevT + 1; y < kPrevB - 1; y++) {
        int ty = (((y - kPrevT - 1) / gZoom) % gTileH);
        const uint32_t* row = gTile + ty * gTileW;
        for (int x = kPrevL + 1; x < kPrevR - 1; x++)
            IconPort_WritePixel(x, y, row[((x - kPrevL - 1) / gZoom) % gTileW] | 0xFF000000u);
    }
    paint_box(kPrevL, kPrevT, kPrevR, kPrevT + 1, 0xFF000000u);
    paint_box(kPrevL, kPrevB - 1, kPrevR, kPrevB, 0xFF000000u);
    paint_box(kPrevL, kPrevT, kPrevL + 1, kPrevB, 0xFF000000u);
    paint_box(kPrevR - 1, kPrevT, kPrevR, kPrevB, 0xFF000000u);
}

static void draw_counter(void) {
    paint_box(kPrevR - 60, kPrevB + 2, kPrevR, kPrevB + 16, 0xFFD9D9D9u);
    char buf[16]; snprintf(buf, sizeof buf, "%d/%d", gIndex + 1, kTotal);
    text_at((short)(kPrevR - 2 - text_w(buf)), (short)(kPrevB + 13), buf, 0);
}

static short thumb_left(void) {
    short track = (kBarR - kArrowW) - (kBarL + kArrowW) - kThumbW;
    return (short)(kBarL + kArrowW + (kTotal > 1 ? gIndex * track / (kTotal - 1) : 0));
}

static void draw_arrow(short l, short top, short bottom, Boolean left) {
    paint_box(l, top, l + kArrowW, bottom, 0xFFD9D9D9u);
    paint_box(l, top, l + kArrowW, top + 1, 0xFF6A6A6Au);
    paint_box(l, bottom - 1, l + kArrowW, bottom, 0xFF6A6A6Au);
    paint_box(left ? l : l + kArrowW - 1, top, left ? l + 1 : l + kArrowW, bottom, 0xFF6A6A6Au);
    short cx = (short)(l + kArrowW / 2), cy = (short)((top + bottom) / 2);
    for (int k = 0; k < 4; k++) {
        short x = left ? (short)(cx - 2 + k) : (short)(cx + 2 - k);
        paint_box(x, (short)(cy - k), (short)(x + 1), (short)(cy + k + 1), 0xFF303030u);
    }
}

static void draw_bar(void) {
    short tl = kBarL + kArrowW, tr = kBarR - kArrowW;
    paint_box(tl, kBarT, tr, kBarB, 0xFFB4B4B4u);
    paint_box(tl, kBarT, tr, kBarT + 1, 0xFF6A6A6Au);
    paint_box(tl, kBarB - 1, tr, kBarB, 0xFF6A6A6Au);
    draw_arrow(kBarL, kBarT, kBarB, true);
    draw_arrow((short)(kBarR - kArrowW), kBarT, kBarB, false);
    short t = thumb_left();
    paint_box(t, kBarT, (short)(t + kThumbW), kBarB, 0xFF6A6A6Au);
    paint_box((short)(t + 1), kBarT + 1, (short)(t + kThumbW - 1), kBarB - 1, 0xFFE6E6E6u);
    paint_box((short)(t + 1), kBarT + 1, (short)(t + kThumbW - 1), kBarT + 2, 0xFFFFFFFFu);
    for (int k = 0; k < 3; k++) {
        short gx = (short)(t + 6 + k * 3);
        paint_box(gx, kBarT + 4, (short)(gx + 1), kBarB - 4, 0xFF6A6A6Au);
    }
}

/* ---- the tabs ----------------------------------------------------------------------- */

static void tab_label(const Rect* b, ThemeTabStyle style, ThemeTabDirection dir, SInt16 depth, Boolean color, UInt32 user) {
    (void)dir; (void)depth; (void)color;
    const char* s = kTabNames[user];
    text_at((short)((b->left + b->right - text_w(s)) / 2), (short)(b->top + 15), s, 0);
}

static void draw_tabs(void) {
    Rect pane; SetRect(&pane, kPaneL, kPaneT, kPaneR, kPaneB);
    DrawThemeTabPane(&pane, kThemeStateActive);
    for (int i = 0; i < kTabCount; i++) {
        if (i == gTab) continue;
        Rect t; SetRect(&t, kTabX0 + i * kTabW, kTabT, kTabX0 + (i + 1) * kTabW + 1, kTabB);
        DrawThemeTab(&t, kThemeTabNonFront, kThemeTabNorth, tab_label, (UInt32)i);
    }
    Rect t; SetRect(&t, kTabX0 + gTab * kTabW, kTabT, kTabX0 + (gTab + 1) * kTabW + 1, kTabB);
    DrawThemeTab(&t, kThemeTabFront, kThemeTabNorth, tab_label, (UInt32)gTab);
}

/* a miniature of the Zinc theme, for the Themes strip */
static void theme_preview(short l, short t, short w, short h) {
    paint_box(l, t, (short)(l + w), (short)(t + h), 0xFF8E8EA8u);                                /* the desktop behind it */
    paint_box((short)(l + 18), (short)(t + 14), (short)(l + 108), (short)(t + 70), 0xFF6A6A6Au);  /* a window */
    paint_box((short)(l + 19), (short)(t + 15), (short)(l + 107), (short)(t + 69), 0xFFD9D9D9u);
    paint_box((short)(l + 19), (short)(t + 15), (short)(l + 107), (short)(t + 26), 0xFFB4B4B4u);
    paint_box((short)(l + 22), (short)(t + 18), (short)(l + 29), (short)(t + 25), 0xFFE6E6E6u);
    text_at((short)(l + 60), (short)(t + 24), "Aa", 1);
    Rect cb;
    ThemeButtonDrawInfo on = { kThemeStateActive, kThemeButtonOn, 0 }, off = { kThemeStateActive, kThemeButtonOff, 0 };
    SetRect(&cb, l + 26, t + 34, l + 38, t + 46); DrawThemeButton(&cb, kThemeRadioButton, &off, NULL, NULL, NULL, 0);
    SetRect(&cb, l + 26, t + 50, l + 38, t + 62); DrawThemeButton(&cb, kThemeRadioButton, &on, NULL, NULL, NULL, 0);
    SetRect(&cb, l + 60, t + 34, l + 72, t + 46); DrawThemeButton(&cb, kThemeCheckBox, &on, NULL, NULL, NULL, 0);
    Rect pb; SetRect(&pb, l + 50, t + 76, l + w - 28, t + 96);                                   /* a progress bar */
    Appearance_PaintRectRGB(&pb, 0xFF4A4A4Au);
    paint_box((short)(pb.left + 1), (short)(pb.top + 1), (short)(pb.right - 1), (short)(pb.bottom - 1), 0xFF000000u);
    paint_box((short)(pb.left + 2), (short)(pb.top + 2), (short)(pb.left + (pb.right - pb.left) / 2), (short)(pb.bottom - 2), 0xFF9D99D6u);
    paint_box((short)(l + w - 40), (short)(t + 22), (short)(l + w - 20), (short)(t + 42), 0xFFB4B4B4u);   /* a folder */
}

static void draw_tab_themes(void) {
    const short cellW = 186, cellH = 120, top = 40;
    for (int i = 0; i < gThemeCount && i < 2; i++) {
        short l = (short)(14 + i * (cellW + 4));
        Boolean sel = (i == gCurrentTheme);
        paint_box(l, top, (short)(l + cellW), (short)(top + cellH + 20), sel ? 0xFFC4C1EAu : 0xFFD9D9D9u);   /* the selected cell is lavender */
        theme_preview((short)(l + 6), (short)(top + 6), (short)(cellW - 12), (short)(cellH - 12));
        text_at((short)(l + (cellW - text_w(gThemeNames[i])) / 2), (short)(top + cellH + 12), gThemeNames[i], 0);
        add_hit(l, top, (short)(l + cellW), (short)(top + cellH + 20), kHitThemeCell0 + i, true);
    }
    /* the strip's scroll bar: every theme fits, so the thumb fills the track */
    short sl = 14, sr = (short)(14 + 2 * cellW + 4);
    paint_box(sl, 186, sr, 202, 0xFFB4B4B4u);
    paint_box(sl, 186, sr, 187, 0xFF6A6A6Au);
    paint_box(sl, 201, sr, 202, 0xFF6A6A6Au);
    draw_arrow(sl, 186, 202, true);
    draw_arrow((short)(sr - kArrowW), 186, 202, false);
    paint_box((short)(sl + kArrowW), 187, (short)(sr - kArrowW), 201, 0xFFE6E6E6u);
    char buf[64]; snprintf(buf, sizeof buf, "Current Theme: %s", gThemeNames[gCurrentTheme]);
    text_at(16, 224, buf, 1);
    text_at(16, 242, "To create a new theme, modify the settings in the", 0);
    text_at(16, 256, "other sections, then choose Save Theme.", 0);
    button(kPaneR - 14 - 100, kPaneB - 36, kPaneR - 14, kPaneB - 14, "Save Theme...", kHitSaveTheme, false);
}

static void draw_tab_appearance(void) {
    popup(24, 130, 52, 220, "Appearance:", gThemeNames[gCurrentTheme], kHitNone);
    popup(24, 130, 84, 220, "Highlight Color:", kHighlightNames[gOpt.highlight], kHitHighlight);
    paint_box(358, 86, 374, 102, 0xFF303030u);
    paint_box(359, 87, 373, 101, kHighlights[gOpt.highlight]);
    popup(24, 130, 116, 220, "Variation:", kVariationNames[gOpt.variation], kHitVariation);
    text_at(24, 166, "The highlight colour is used for selections, progress", 0);
    text_at(24, 180, "bars and focus rings in every window.", 0);
}

static void draw_tab_fonts(void) {
    popup(24, 150, 48, 200, "Large System Font:", "Unifont Bold", kHitNone);
    popup(24, 150, 78, 200, "Small System Font:", "Liberation Mono 9", kHitNone);
    popup(24, 150, 108, 140, "Views Font:", "Liberation Mono", kHitNone);
    popup(0, 300, 108, 50, "", "10", kHitNone);
    checkbox(24, 146, "Smooth all fonts on screen", gOpt.smooth, kHitSmooth);
    text_at(24, 184, "Minimum size:", 0);
    popup(0, 150, 170, 60, "", "9", kHitNone);
}

static void draw_tab_desktop(void) {
    draw_preview();
    draw_counter();
    draw_bar();
    button(kPrevL, 244, kPrevL + 170, 266, "Set Desktop Pattern", kHitSetPattern, true);
    button(276, 44, 384, 66, "Place Picture...", kHitPlacePicture, false);
    button(276, 74, 384, 96, "Remove Picture", kHitRemovePicture, false);
    text_at(276, 120, "Position:", 0);
    popup(0, 270, 126, 118, "", kPositionNames[gOpt.position], kHitPosition);
    char buf[40]; snprintf(buf, sizeof buf, "%d picture%s in", gPictureCount, gPictureCount == 1 ? "" : "s");
    text_at(276, 174, buf, 0);
    text_at(276, 188, "Desktop Pictures", 0);
}

static void draw_tab_sound(void) {
    popup(24, 130, 48, 220, "Sound Track:", gOpt.soundSet < 0 ? "None" : gSoundSets[gOpt.soundSet], kHitSoundTrack);
    text_at(24, 96, "Play sounds for:", 1);
    checkbox(40, 108, "Menus", gOpt.sndMenus, kHitSndMenus);
    checkbox(40, 128, "Windows", gOpt.sndWindows, kHitSndWindows);
    checkbox(40, 148, "Controls", gOpt.sndControls, kHitSndControls);
    checkbox(40, 168, "Finder", gOpt.sndFinder, kHitSndFinder);
    char buf[48]; snprintf(buf, sizeof buf, "%d sound set%s found", gSoundSetCount, gSoundSetCount == 1 ? "" : "s");
    text_at(24, 214, buf, 0);
}

static void draw_tab_options(void) {
    checkbox(24, 50, "Collapse windows when double-clicking the title bar", gOpt.windowShade, kHitWindowShade);
    text_at(24, 92, "Smart Scrolling:", 1);
    checkbox(40, 106, "Scroll box is proportional to the document", gOpt.scrollProportional, kHitScrollProportional);
    text_at(24, 142, "Scroll arrows:", 1);
    radio(40, 156, "At the top and bottom", !gOpt.arrowsTogether, kHitArrowsApart);
    radio(40, 176, "Together, at both ends", gOpt.arrowsTogether, kHitArrowsTogether);
}

static void draw_all(void) {
    SetPort((GrafPtr)gWin);
    Rect all = gWin->port.portRect;
    Appearance_PaintRectRGB(&all, 0xFFD9D9D9u);
    gNHits = 0;
    draw_tabs();
    switch (gTab) {
        case kTabThemes:     draw_tab_themes(); break;
        case kTabAppearance: draw_tab_appearance(); break;
        case kTabFonts:      draw_tab_fonts(); break;
        case kTabDesktop:    draw_tab_desktop(); break;
        case kTabSound:      draw_tab_sound(); break;
        default:             draw_tab_options(); break;
    }
    ForeColor(33);
}

/* ---- behaviour ---------------------------------------------------------------------- */

static void select_index(int i) {
    if (i < 0) i = 0;
    if (i > kTotal - 1) i = kTotal - 1;
    if (i == gIndex) return;
    gIndex = i;
    load_tile(gIndex);
    draw_preview();
    draw_counter();
    draw_bar();
}

static void track_bar(Point pt) {
    short t = thumb_left();
    if (pt.h < kBarL + kArrowW || pt.h >= kBarR - kArrowW) {
        Boolean left = pt.h < kBarL + kArrowW;
        UInt32 next = TickCount() + 20;
        select_index(gIndex + (left ? -1 : 1));
        while (StillDown()) {
            Point m; GetMouse(&m);
            Boolean on = left ? (m.h >= kBarL && m.h < kBarL + kArrowW) : (m.h >= kBarR - kArrowW && m.h < kBarR);
            if (on && TickCount() >= next) { select_index(gIndex + (left ? -1 : 1)); next = TickCount() + 3; }
        }
    } else if (pt.h < t || pt.h >= t + kThumbW) {
        select_index(gIndex + (pt.h < t ? -8 : 8));
    } else {
        short grab = (short)(pt.h - t);
        short track = (kBarR - kArrowW) - (kBarL + kArrowW) - kThumbW;
        while (StillDown()) {
            Point m; GetMouse(&m);
            int pos = m.h - grab - (kBarL + kArrowW);
            if (pos < 0) pos = 0;
            if (pos > track) pos = track;
            select_index((pos * (kTotal - 1) + track / 2) / track);
        }
    }
}

static void set_desktop_pattern(void) {
    DesktopPref pref = gPref;
    pref.usePixPat = index_is_ppat(gIndex);
    if (pref.usePixPat) pref.ppatID = index_to_id(gIndex); else pref.patID = index_to_id(gIndex);
    PM_SaveDesktopPref(&pref);
    PM_ApplyDesktopPref(&pref);
    gPref = pref;
}

/* press a push button: shown pressed while the mouse is down inside it; true if released inside */
static Boolean track_button(const Hit* h) {
    Boolean inside = true;
    ThemeButtonDrawInfo info = { kThemeStatePressed, kThemeButtonOff, 0 };
    DrawThemeButton(&h->r, kThemePushButton, &info, NULL, NULL, NULL, 0);
    while (StillDown()) { Point m; GetMouse(&m); inside = PtInRect(m, &h->r); }
    return inside;
}

static void handle_hit(const Hit* h) {
    int id = h->id;
    if (!h->enabled) return;
    switch (id) {
        case kHitSetPattern:
            if (track_button(h)) set_desktop_pattern();
            break;
        case kHitHighlight:  gOpt.highlight = (gOpt.highlight + 1) % 5; break;
        case kHitVariation:  gOpt.variation = (gOpt.variation + 1) % 3; break;
        case kHitPosition:   gOpt.position = (gOpt.position + 1) % 4; break;
        case kHitSmooth:     gOpt.smooth = !gOpt.smooth; break;
        case kHitSoundTrack: gOpt.soundSet++; if (gOpt.soundSet >= gSoundSetCount) gOpt.soundSet = -1; break;
        case kHitSndMenus:   gOpt.sndMenus = !gOpt.sndMenus; break;
        case kHitSndWindows: gOpt.sndWindows = !gOpt.sndWindows; break;
        case kHitSndControls: gOpt.sndControls = !gOpt.sndControls; break;
        case kHitSndFinder:  gOpt.sndFinder = !gOpt.sndFinder; break;
        case kHitWindowShade: gOpt.windowShade = !gOpt.windowShade; break;
        case kHitScrollProportional: gOpt.scrollProportional = !gOpt.scrollProportional; break;
        case kHitArrowsApart:    gOpt.arrowsTogether = false; break;
        case kHitArrowsTogether: gOpt.arrowsTogether = true; break;
        default:
            if (id >= kHitThemeCell0 && id < kHitThemeCell0 + 8) {
                int t = id - kHitThemeCell0;
                if (t < gThemeCount && SetTheme(gThemeNames[t]) == 0) gCurrentTheme = t;
            }
            break;
    }
    draw_all();
}

/* ---- window ------------------------------------------------------------------------- */

void OpenDesktopCdev(void) {
    if (gWin) { SelectWindow(gWin); return; }

    Rect winRect;
    SetRect(&winRect, 60, 60, 60 + kWinW + 12, 60 + kWinH + 25);   /* the frame adds 6 + 6 across and 19 + 6 down */
    static Str255 winTitle;
    c2pstrcpy(winTitle, "Appearance");
    gWin = NewWindow(NULL, &winRect, winTitle, true, documentProc, (WindowPtr)-1L, true, 0);
    if (!gWin) return;

    GetPort(&gPrevPort);
    SetPort((GrafPtr)gWin);
    ForeColor(33);
    BackColor(30);

    scan_folders();
    gPref = PM_GetSavedDesktopPref();
    gIndex = index_from_pref(&gPref);
    load_tile(gIndex);

    draw_all();
    ShowWindow(gWin);
}

void CloseDesktopCdev(void) {
    if (!gWin) return;
    if (gPrevPort) { SetPort(gPrevPort); gPrevPort = NULL; }
    DisposeWindow(gWin);
    gWin = NULL;
}

Boolean DesktopPatterns_HandleEvent(EventRecord* event) {
    if (!event || !gWin) return false;

    switch (event->what) {
        case updateEvt:
            if ((WindowPtr)(uintptr_t)event->message != gWin) return false;
            BeginUpdate(gWin);
            draw_all();
            EndUpdate(gWin);
            return true;

        case keyDown:
        case autoKey: {
            if (FrontWindow() != gWin || gTab != kTabDesktop) return false;
            char c = (char)(event->message & 0xFF);
            if (c == 0x1C) { select_index(gIndex - 1); return true; }
            if (c == 0x1D) { select_index(gIndex + 1); return true; }
            return false;
        }

        case mouseDown: {
            WindowPtr w;
            short part = FindWindow(event->where, &w);
            if (w != gWin) return false;
            switch (part) {
                case inContent: {
                    if (FrontWindow() != gWin) SelectWindow(gWin);
                    SetPort((GrafPtr)gWin);
                    Point where = event->where;
                    GlobalToLocal(&where);
                    if (where.v >= kTabT && where.v < kTabB && where.h >= kTabX0 && where.h < kTabX0 + kTabCount * kTabW) {
                        int t = (where.h - kTabX0) / kTabW;
                        if (t != gTab) { gTab = t; draw_all(); }
                        break;
                    }
                    if (gTab == kTabDesktop && where.v >= kBarT && where.v < kBarB && where.h >= kBarL && where.h < kBarR) {
                        track_bar(where);
                        break;
                    }
                    for (int i = 0; i < gNHits; i++)
                        if (PtInRect(where, &gHits[i].r)) { Hit h = gHits[i]; handle_hit(&h); break; }
                    break;
                }
                case inDrag:
                    DragWindow(gWin, event->where, &qd.screenBits.bounds);
                    break;
                case inGoAway:
                    if (TrackGoAway(gWin, event->where)) CloseDesktopCdev();
                    break;
            }
            return true;
        }

        default:
            break;
    }
    return false;
}

Boolean DesktopPatterns_IsWindow(WindowPtr window) { return window != NULL && window == gWin; }
WindowPtr DesktopPatterns_GetWindow(void) { return gWin; }
