/*
 * Appearance - the control panel (an APPC, type 'APPC' / creator 'apcp', as in Mac OS 8.5 and later)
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
#include "MenuManager/PopUpList.h"
#include "PatternMgr/pattern_manager.h"
#include "Image/Wallpaper.h"
#include "StandardFile/StandardFile.h"
#include "PatternMgr/pattern_resources.h"
#include "ResourceMgr/ResourceMgr.h"
#include "ResourceMgr/SystemPreferences.h"
#include "ResourceMgr/SystemFileWriter.h"
#include "WindowManager/WindowManager.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "EventManager/EventManager.h"
#include "Appearance/Appearance.h"
#include "ControlManager/ControlDefProcs.h"
#include "MenuManager/MenuManager.h"
#include "ControlManager/ControlManager.h"
#include "Finder/Icon/icon_port.h"
#include "FS/vfs.h"
#include "System71StdLib.h"
#include <string.h>
#include "FontManager/FontManagerCore.h"
#include "MemoryMgr/MemoryManager.h"
#include "main.h"
#include "FontManager/FontManager.h"
#include "EventManager/ModernInput.h"
#include "EventManager/MouseEvents.h"
#include "PS2Controller.h"
#include "TimeManager/TimeBase.h"
#include "stdio.h"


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

/* the Desktop tab's pattern list: every 'PAT ' 16..47 and every 'ppat' that is really in the resource chain and decodes */
#define kMaxPatterns  512
#define kTotal        gTotal
typedef struct { Boolean ppat; int16_t id; } PatEntry;
static PatEntry gList[kMaxPatterns];
static int gTotal;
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
enum { kHitNone, kHitTheme, kHitSetPattern, kHitPlacePicture, kHitRemovePicture, kHitPosition, kHitHighlight, kHitVariation,
       kHitSmooth, kHitSoundTrack, kHitSndMenus, kHitSndWindows, kHitSndControls, kHitSndFinder,
       kHitWindowShade, kHitScrollProportional, kHitArrowsTogether, kHitArrowsApart, kHitTranslucentOutlines, kHitWindowShadows, kHitTranslucentMenus, kHitSaveTheme, kHitThemeLeft, kHitThemeRight, kHitThemeCell0 };
typedef struct { Rect r; int id; Boolean enabled; } Hit;
static Hit gHits[16];
static int gNHits;

/* ---- the panel's settings (kept in memory; Appearance Preferences takes them later) --- */

static struct {
    Boolean smooth, sndMenus, sndWindows, sndControls, sndFinder, windowShade, scrollProportional, arrowsTogether;
    int highlight, variation, position, soundSet;
} gOpt = { true, true, true, true, true, true, true, false, 0 /* Lavender */, 7 /* Purple */, 0, -1 };

/* Variation: the rainbow, each at the default purple's saturation and brightness; it is the colour of every control
 * (Appearance_SetSelectionColor). Purple (7) is the art as drawn. */
static const uint32_t kVariations[] = { 0xFFF77C7Cu, 0xFFF7BA7Cu, 0xFFF7ED7Cu, 0xFF7CF77Cu, 0xFF7CF7EDu, 0xFF7CAFF7u, 0xFF867CF7u, 0xFFCD7DF7u, 0xFFF77CC4u };
static const char* const kVariationNames[] = { "Red", "Orange", "Yellow", "Green", "Teal", "Blue", "Indigo", "Purple", "Pink" };
#define kVariationCount 9
/* Highlight Color: the colour of selected text and list rows (Appearance_SetHighlightColor). */
static const uint32_t kHighlights[] = { 0xFF6F6BB8u, 0xFF4F7FC8u, 0xFF4FA36Au, 0xFFC8884Fu, 0xFFB85F8Fu };
static const char* const kHighlightNames[] = { "Lavender", "Blue", "Green", "Amber", "Rose" };
#define kHighlightCount 5
/* in the order of WallpaperMode */
static const char* const kPositionNames[] = { "Tile on Screen", "Center on Screen", "Scale to Screen", "Fill Screen", "Fit to Screen" };
#define kPositionCount 5

/* ---- state -------------------------------------------------------------------------- */

static WindowPtr   gWin = NULL;
static GrafPtr     gPrevPort = NULL;
static int         gTab = kTabThemes;
static int         gIndex = 0;                   /* the pattern shown on the Desktop tab */
static DesktopPref gPref;
static uint32_t    gTile[512 * 512];
static uint16_t    gTileW = 8, gTileH = 8;
static int         gZoom = 4;
static int         gThemeCount = 1, gCurrentTheme = 0, gThemeFirst = 0;      /* gThemeFirst: the first theme the strip shows */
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
    Rect rc; SetRect(&rc, x, y, x + w, y + 22);
    ThemeButtonDrawInfo pinfo = { kThemeStateActive, kThemeButtonOff, 0 };
    DrawThemeButton(&rc, kThemePopupButton, &pinfo, NULL, NULL, NULL, 0);          /* the control set's pop-up button */
    text_at((short)(x + 10), (short)(y + 15), value, 0);
    add_hit(x, y, (short)(x + w), (short)(y + 22), id, id != kHitNone);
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
    gPictureCount = Wallpaper_Count();                       /* the loader's pictures and any other file in System Folder:Appearance:Desktop Pictures */
    { int m; if (Wallpaper_Current(NULL, 0, &m)) gOpt.position = m; }
    gSoundSetCount = 0;
    n = 0;
    if ((d = appearance_subfolder(&v, "Sound Sets")) && VFS_Enumerate(v, d, ents, 32, &n)) {
        for (int i = 0; i < n && gSoundSetCount < 8; i++) { strncpy(gSoundSets[gSoundSetCount], ents[i].name, 31); gSoundSets[gSoundSetCount++][31] = 0; }
    }
}

/* ---- the pattern list --------------------------------------------------------------- */

static Boolean index_is_ppat(int i)  { return gList[i].ppat; }
static int16_t index_to_id(int i)    { return gList[i].id; }

static void list_add(Boolean ppat, int16_t id) {
    if (gTotal >= kMaxPatterns) return;
    for (int i = 0; i < gTotal; i++) if (gList[i].ppat == ppat && gList[i].id == id) return;
    gList[gTotal].ppat = ppat; gList[gTotal].id = id; gTotal++;
}

/* find the patterns that are there: the 'PAT ' resources, then each 'ppat' in the chain, in ID order, skipping any that will not decode */
static void build_list(void) {
    gTotal = 0;
    for (int16_t id = 16; id < 48; id++) { Pattern pat; if (PM_LoadPAT(id, &pat)) list_add(false, id); }
    int16_t ids[kMaxPatterns]; int n = 0;
    short count = CountResources(kPixPatternResourceType);
    for (short i = 1; i <= count && n < kMaxPatterns; i++) {
        ResID rid = 0;
        if (!GetIndResourceID(kPixPatternResourceType, i, &rid)) continue;
        int seen = 0; for (int k = 0; k < n; k++) if (ids[k] == rid) seen = 1;
        if (!seen) ids[n++] = (int16_t)rid;
    }
    for (int i = 0; i < n; i++) if (ids[i] == 128) for (int k = 0; k < n; k++) if (ids[k] == 16) { ids[i] = ids[--n]; break; }   /* the marble is ppat 16, and 128 is a copy of it */
    for (int i = 1; i < n; i++) { int16_t v = ids[i]; int j = i - 1; while (j >= 0 && ids[j] > v) { ids[j + 1] = ids[j]; j--; } ids[j + 1] = v; }
    for (int i = 0; i < n; i++) {
        Handle h = PM_LoadPPAT(ids[i]);
        if (!h) continue;
        HLock(h);
        uint16_t w, hh;
        Boolean ok = DecodePixPat((const uint8_t*)*h, (size_t)GetHandleSize(h), gTile, &w, &hh);   /* gTile is scratch here; load_tile fills it afterwards */
        HUnlock(h); DisposeHandle(h);
        if (ok) list_add(true, ids[i]);
    }
    if (gTotal == 0) list_add(false, 16);
}

static int index_from_pref(const DesktopPref* p) {
    int16_t id = p->usePixPat ? p->ppatID : p->patID;
    if (p->usePixPat && id == 128) id = 16;                  /* the marble is the same tile under both IDs */
    for (int i = 0; i < gTotal; i++) if (gList[i].ppat == (Boolean)p->usePixPat && gList[i].id == id) return i;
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
    int wpW = 0, wpH = 0;
    uint32_t* wp = Wallpaper_LayoutOver(gTile, gTileW, gTileH, &wpW, &wpH);          /* the picture as laid out over the pattern being browsed, shrunk to the preview */
    if (wp) {
        int pw = kPrevR - kPrevL - 2, ph = kPrevB - kPrevT - 2;
        for (int y = 0; y < ph; y++) {
            int sy0 = (int)((int64_t)y * wpH / ph), sy1 = (int)((int64_t)(y + 1) * wpH / ph); if (sy1 <= sy0) sy1 = sy0 + 1;
            for (int x = 0; x < pw; x++) {
                int sx0 = (int)((int64_t)x * wpW / pw), sx1 = (int)((int64_t)(x + 1) * wpW / pw); if (sx1 <= sx0) sx1 = sx0 + 1;
                unsigned r = 0, g = 0, b = 0, n = 0;
                for (int j = sy0; j < sy1; j += 2) for (int i = sx0; i < sx1; i += 2) { uint32_t c = wp[(size_t)j * wpW + i]; r += (c >> 16) & 255; g += (c >> 8) & 255; b += c & 255; n++; }
                if (!n) n = 1;
                IconPort_WritePixel(kPrevL + 1 + x, kPrevT + 1 + y, 0xFF000000u | (r / n) << 16 | (g / n) << 8 | (b / n));
            }
        }
        Wallpaper_LayoutDone(wp);
    } else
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

/* The pattern scroll bar is the system's zinc scroll bar, like every other one (ZincScrollBar_*). */
static short gBarPressed;
static void bar_rect(Rect* r) { SetRect(r, kBarL, kBarT, kBarR, kBarB); }

static void draw_bar(void) {
    Rect r; bar_rect(&r);
    ZincScrollBar_Draw((GrafPtr)gWin, &r, false, gIndex, kTotal - 1, 1, kTotal, gBarPressed);
}

/* ---- the tabs ----------------------------------------------------------------------- */

static void tab_label(const Rect* b, [[maybe_unused]] ThemeTabStyle style, ThemeTabDirection dir, SInt16 depth, Boolean color, UInt32 user) {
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
    Rect pb; SetRect(&pb, l + 50, t + 80, l + w - 28, t + 94);                                   /* a progress bar */
    CTL_DrawProgress(&pb, 50, 100, true);
    paint_box((short)(l + w - 40), (short)(t + 22), (short)(l + w - 20), (short)(t + 42), 0xFFB4B4B4u);   /* a folder */
}

static void draw_tab_themes(void) {
    const short cellW = 186, cellH = 120, top = 40;
    if (gThemeFirst > gThemeCount - 2) gThemeFirst = gThemeCount - 2;
    if (gThemeFirst < 0) gThemeFirst = 0;
    for (int k = 0; k < 2 && gThemeFirst + k < gThemeCount; k++) {
        int i = gThemeFirst + k;
        short l = (short)(14 + k * (cellW + 4));
        Boolean sel = (i == gCurrentTheme);
        paint_box(l, top, (short)(l + cellW), (short)(top + cellH + 20), sel ? Appearance_Accent(0xFFC4C1EAu) : 0xFFD9D9D9u);   /* the selected cell takes the selection colour */
        theme_preview((short)(l + 6), (short)(top + 6), (short)(cellW - 12), (short)(cellH - 12));
        text_at((short)(l + (cellW - text_w(gThemeNames[i])) / 2), (short)(top + cellH + 12), gThemeNames[i], 0);
        add_hit(l, top, (short)(l + cellW), (short)(top + cellH + 20), kHitThemeCell0 + i, true);
    }
    /* the strip's scroll bar: Zinc's own theme and every theme file in Appearance:Theme Files; it scrolls when there are more than two */
    { Rect sbr; SetRect(&sbr, 14, 186, 14 + 2 * cellW + 4, 202);
      Boolean more = gThemeCount > 2;
      ZincScrollBar_Draw((GrafPtr)gWin, &sbr, false, gThemeFirst, more ? gThemeCount - 2 : 0, 2, gThemeCount, 0);
      if (more) { short mid = (short)((sbr.left + sbr.right) / 2); add_hit(sbr.left, sbr.top, mid, sbr.bottom, kHitThemeLeft, true); add_hit(mid, sbr.top, sbr.right, sbr.bottom, kHitThemeRight, true); } }
    char buf[64]; snprintf(buf, sizeof buf, "Current Theme: %s", gThemeNames[gCurrentTheme]);
    text_at(16, 224, buf, 1);
    text_at(16, 242, "To create a new theme, modify the settings in the", 0);
    text_at(16, 256, "other sections, then choose Save Theme.", 0);
    button(kPaneR - 14 - 100, kPaneB - 36, kPaneR - 14, kPaneB - 14, "Save Theme...", kHitSaveTheme, false);
}

static void draw_tab_appearance(void) {
    popup(24, 130, 52, 220, "Appearance:", gThemeNames[gCurrentTheme], kHitTheme);
    popup(24, 130, 84, 220, "Highlight Color:", kHighlightNames[gOpt.highlight], kHitHighlight);
    paint_box(358, 86, 374, 102, 0xFF303030u);
    paint_box(359, 87, 373, 101, kHighlights[gOpt.highlight]);
    popup(24, 130, 116, 220, "Variation:", kVariationNames[gOpt.variation], kHitVariation);
    paint_box(358, 118, 374, 134, 0xFF303030u);
    paint_box(359, 119, 373, 133, kVariations[gOpt.variation]);
    text_at(24, 166, "The highlight colour is used for selected text and", 0);
    text_at(24, 180, "list rows; the variation colours every control.", 0);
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
    button(276, 44, 384, 66, "Place Picture...", kHitPlacePicture, gPictureCount > 0);
    button(276, 74, 384, 96, "Remove Picture", kHitRemovePicture, Wallpaper_Current(NULL, 0, NULL));
    text_at(276, 120, "Position:", 0);
    popup(0, 270, 126, 118, "", kPositionNames[gOpt.position], kHitPosition);
    char buf[40]; snprintf(buf, sizeof buf, "%d picture%s in", gPictureCount, gPictureCount == 1 ? "" : "s");
    text_at(276, 174, buf, 0);
    text_at(276, 188, "Desktop Pictures", 0);
    if (Wallpaper_CoversPattern()) { text_at(276, 212, "The picture covers", 0); text_at(276, 226, "the whole pattern.", 0); }   /* a pattern set now would not show */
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
    radio(40, 176, "Together, at the bottom or right end", gOpt.arrowsTogether, kHitArrowsTogether);
    AppearanceCompositing comp;                                 /* the Compositing Extension's; without it, the classic look */
    Appearance_GetCompositing(&comp);
    text_at(24, 212, "Compositing:", 1);
    checkbox(40, 226, "Translucent outlines when dragging", comp.translucentOutlines, kHitTranslucentOutlines);
    checkbox(40, 246, "Shadows under windows and menus", comp.windowShadows, kHitWindowShadows);
    checkbox(40, 266, "Translucent menu bar and menus", comp.translucentMenus, kHitTranslucentMenus);
}

static void draw_all(void) {
    SetPort((GrafPtr)gWin);
    HideCursor();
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
    ShowCursor();
}

/* ---- behaviour ---------------------------------------------------------------------- */

static void select_index(int i) {
    if (i < 0) i = 0;
    if (i > kTotal - 1) i = kTotal - 1;
    if (i == gIndex) return;
    gIndex = i;
    load_tile(gIndex);
    HideCursor();                                            /* the preview is written pixel by pixel: the pointer must not be under it, or its saved background goes stale */
    draw_preview();
    draw_counter();
    draw_bar();
    ShowCursor();
}

static void track_bar(Point pt) {
    Rect bar; bar_rect(&bar);
    long maxScroll = kTotal - 1;
    short part = ZincScrollBar_HitTest(&bar, false, gIndex, maxScroll, 1, kTotal, pt);
    if (part == 0) return;
    long startIndex = gIndex, ratio = ZincScrollBar_DragRatio(&bar, false, maxScroll, 1, kTotal);
    Point startPt = pt;
    UInt32 nextAction = 0; Boolean first = true;
    gBarPressed = part; draw_bar();
    if (part != 5) {                                         /* an arrow or page click steps at once: a quick click may be over before the first poll */
        int step = (part == 1 || part == 2) ? 1 : 8;
        select_index(gIndex + ((part == 1 || part == 3) ? -step : step));
        nextAction = TickCount() + 20; first = false;
    }
    while (StillDown()) {
        EventPumpYield();                                    /* the button state is only refreshed by the input pump: without it the release is never seen */
        Point m; GetMouse(&m);
        int target = gIndex;
        if (part == 5) {
            target = (int)(startIndex + ((m.h - startPt.h) * ratio) / 1024);
        } else {
            short under = ZincScrollBar_HitTest(&bar, false, gIndex, maxScroll, 1, kTotal, m);
            short was = gBarPressed; gBarPressed = (under == part) ? part : 0;
            if (was != gBarPressed) draw_bar();
            UInt32 now = TickCount();
            if (under == part && (first || now >= nextAction)) {
                int step = (part == 1 || part == 2) ? 1 : 8;
                target = gIndex + ((part == 1 || part == 3) ? -step : step);
                nextAction = now + (first ? 20 : 3); first = false;
            }
        }
        select_index(target);
    }
    gBarPressed = 0; draw_bar();
}

static void set_desktop_pattern(void) {
    DesktopPref pref = gPref;
    if (SystemFile_SetDesktopPattern(gTile, gTileW, gTileH)) {      /* the choice becomes ppat 16 in the System file, which the desktop shows at every start */
        pref.usePixPat = true; pref.ppatID = kDesktopPatternID;
    } else {                                                 /* could not write the file: still show it for this session */
        pref.usePixPat = index_is_ppat(gIndex);
        if (pref.usePixPat) pref.ppatID = index_to_id(gIndex); else pref.patID = index_to_id(gIndex);
    }
    PM_SaveDesktopPref(&pref);
    PM_ApplyDesktopPref(&pref);
    Wallpaper_Refresh();                                     /* a picture stays; the new pattern shows behind it */
    {  WM_InvalidateDisplay_Public(); }      /* PM invalidates in the current (window-local) port; this repaints the real desktop */
    gPref = pref;
}

/* press a push button: shown pressed while the mouse is down inside it; true if released inside */
static Boolean track_button(const Hit* h) {
    Boolean inside = true;
    ThemeButtonDrawInfo info = { kThemeStatePressed, kThemeButtonOff, 0 };
    DrawThemeButton(&h->r, kThemePushButton, &info, NULL, NULL, NULL, 0);
    while (StillDown()) {  EventPumpYield(); Point m; GetMouse(&m); inside = PtInRect(m, &h->r); }
    return inside;
}


/* A drop-down: the choices open as a pop-up menu at the control, the current one under the pointer. Returns the item
 * chosen (0-based), or -1 if the menu was dismissed. */
static int drop_down(const Hit* h, const char* const names[], int count, int current) {
    Point p; p.v = h->r.top; p.h = h->r.left;
    GrafPtr save; GetPort(&save); SetPort((GrafPtr)gWin); LocalToGlobal(&p); SetPort(save);

    return PopUpList_Choose(p.h, (short)(p.v + 20), (short)(h->r.right - h->r.left), names, count, current);
}

/* the wallpaper changed (a new picture, a new position, or none): repaint the desktop, and the panel's own preview and buttons */
static void wallpaper_changed(void) {
    WM_InvalidateDisplay_Public();
    SetPort((GrafPtr)gWin);
    draw_all();
}

static void handle_hit(const Hit* h) {
    int id = h->id;
    if (!h->enabled) return;
    switch (id) {
        case kHitSetPattern:
            if (track_button(h)) set_desktop_pattern();
            break;
        case kHitTheme: {
            const char* names[8]; for (int i = 0; i < gThemeCount; i++) names[i] = gThemeNames[i];
            int t = drop_down(h, names, gThemeCount, gCurrentTheme);
            if (t >= 0 && SetTheme(gThemeNames[t]) == 0) { gCurrentTheme = t; Appearance_Refresh(); }
            break;
        }
        case kHitHighlight: { int v = drop_down(h, kHighlightNames, kHighlightCount, gOpt.highlight);
            if (v >= 0) { gOpt.highlight = v; Appearance_SetHighlightColor(kHighlights[v]); Appearance_Refresh(); } break; }
        case kHitVariation: { int v = drop_down(h, kVariationNames, kVariationCount, gOpt.variation);      /* the controls' colour */
            if (v >= 0) { gOpt.variation = v; Appearance_SetSelectionColor(kVariations[v]); Appearance_Refresh(); } break; }
        case kHitPosition: { int v = drop_down(h, kPositionNames, kPositionCount, gOpt.position);
            if (v >= 0) { gOpt.position = v; if (Wallpaper_SetMode(v)) wallpaper_changed(); else draw_all(); } break; }
        case kHitPlacePicture: {                              /* a push button: the Open dialog, in the Desktop Pictures folder */
            if (!track_button(h)) break;
            int pv; long pd;
            if (Wallpaper_PicturesFolder(&pv, &pd)) StandardFile_SetStartFolder((short)pv, pd);
            StandardFileReply reply;
            StandardGetFile(NULL, -1, NULL, &reply);
            if (reply.sfGood) {
                char nm[64]; unsigned n = reply.sfFile.name[0]; if (n > 63) n = 63;
                memcpy(nm, reply.sfFile.name + 1, n); nm[n] = 0;
                if (Wallpaper_SetFile(reply.sfFile.vRefNum, reply.sfFile.parID, nm, gOpt.position)) wallpaper_changed();
            }
            break; }
        case kHitRemovePicture:
            if (track_button(h)) { Wallpaper_Remove(); wallpaper_changed(); }
            break;
        case kHitSmooth:     gOpt.smooth = !gOpt.smooth; break;
        case kHitSoundTrack: gOpt.soundSet++; if (gOpt.soundSet >= gSoundSetCount) gOpt.soundSet = -1; break;
        case kHitSndMenus:   gOpt.sndMenus = !gOpt.sndMenus; break;
        case kHitThemeLeft:  if (gThemeFirst > 0) gThemeFirst--; break;
        case kHitThemeRight: if (gThemeFirst < gThemeCount - 2) gThemeFirst++; break;
        case kHitSndWindows: gOpt.sndWindows = !gOpt.sndWindows; break;
        case kHitSndControls: gOpt.sndControls = !gOpt.sndControls; break;
        case kHitSndFinder:  gOpt.sndFinder = !gOpt.sndFinder; break;
        case kHitWindowShade: gOpt.windowShade = !gOpt.windowShade; Appearance_SetShadeOnDoubleClick(gOpt.windowShade); break;
        case kHitTranslucentOutlines: case kHitWindowShadows: case kHitTranslucentMenus: {
            AppearanceCompositing comp;
            Appearance_GetCompositing(&comp);
            if (id == kHitTranslucentOutlines) comp.translucentOutlines = !comp.translucentOutlines;
            else if (id == kHitWindowShadows) comp.windowShadows = !comp.windowShadows;
            else comp.translucentMenus = !comp.translucentMenus;
            Appearance_SetCompositing(&comp);
            break;
        }
        case kHitScrollProportional: gOpt.scrollProportional = !gOpt.scrollProportional; break;
        case kHitArrowsApart:    gOpt.arrowsTogether = false; Appearance_SetScrollArrows(kScrollArrowsSplit); Appearance_Refresh(); break;
        case kHitArrowsTogether: gOpt.arrowsTogether = true; Appearance_SetScrollArrows(kScrollArrowsTogether); Appearance_Refresh(); break;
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

    /* the panel shows what the system is using - what was saved in PRAM and applied at boot */
    for (int i = 0; i < kVariationCount; i++) if ((kVariations[i] & 0xFFFFFFu) == (Appearance_GetSelectionColor() & 0xFFFFFFu)) gOpt.variation = i;
    for (int i = 0; i < kHighlightCount; i++) if ((kHighlights[i] & 0xFFFFFFu) == (Appearance_GetHighlightColor() & 0xFFFFFFu)) gOpt.highlight = i;
    gOpt.arrowsTogether = Appearance_GetScrollArrows() == kScrollArrowsTogether;
    scan_folders();
    build_list();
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
    Wallpaper_PreviewRelease();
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
                default: break;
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
