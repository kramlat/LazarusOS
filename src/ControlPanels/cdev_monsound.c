/*
 * Monitors & Sound - the control panel (type 'APPC' / creator 'alav', as the original panel is an 'alav' application)
 *
 * One window, four sections along the top, drawn with the control set like the Appearance panel:
 *   Monitors  the display, its resolution (a drop-down of the modes its driver offers) and its colours
 *   Arrange   how the displays sit next to each other, and video mirroring
 *   Sound     the system volume (0-7, applied to every sound the system plays) and mute
 *   Alerts    the alert sound SysBeep plays; clicking one plays it
 * Everything takes effect at once and is saved in parameter RAM (volume, alert, mirroring; the resolution is the
 * loader's business, PRAM kPramMainW/H). The panel's files are System Folder:Control Panels:Monitors & Sound and
 * System Folder:Preferences:Monitors & Sound Preferences ('alpf'), as in the original.
 */
#include "ControlPanels/MonitorsSound.h"
#include "MenuManager/PopUpList.h"
#include "Display/DisplayManager.h"
#include "Image/Wallpaper.h"
#include "Platform/PRAM.h"
#include "ResourceMgr/ResourceMgr.h"
#include "SoundManager/SoundManager.h"
#include "SoundManager/SoundEffects.h"
#include "WindowManager/WindowManager.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "EventManager/EventManager.h"
#include "Appearance/Appearance.h"
#include "ControlManager/ControlDefProcs.h"
#include "ControlManager/ControlManager.h"
#include "System71StdLib.h"
#include <string.h>
#include <stdio.h>
#include "ControlPanels/cdev_monsound.h"
#include "FontManager/FontManagerCore.h"
#include "main.h"
#include "FontManager/FontManager.h"
#include "EventManager/ModernInput.h"
#include "EventManager/MouseEvents.h"
#include "PS2Controller.h"
#include "SystemInternal.h"



#define kWinW   400
#define kWinH   250
#define kTabX0  10
#define kTabW   84
#define kTabT   6
#define kTabB   28
#define kPaneL  6
#define kPaneT  28
#define kPaneR  (kWinW - 6)
#define kPaneB  (kWinH - 6)

enum { kTabMonitors, kTabArrange, kTabSound, kTabAlerts, kTabCount };
static const char* const kTabNames[kTabCount] = { "Monitors", "Arrange", "Sound", "Alerts" };

enum { kHitNone, kHitDisplay, kHitResolution, kHitMirror, kHitMute, kHitPlay, kHitScrollUp, kHitScrollDown, kHitPageUp, kHitPageDown, kHitAlert0 = 20 };
typedef struct { Rect r; int id; Boolean enabled; } Hit;
static Hit gHits[24];
static int gNHits;

/* the alert sounds: the 'snd ' resources of the System file, in ID order (read when the panel opens) */
#define kMaxAlerts 32
#define kAlertRows 10                                    /* rows showing at once; the list scrolls */
static ResID gAlertID[kMaxAlerts];
static char  gAlertName[kMaxAlerts][32];
static int   gAlertCount, gAlertTop;                    /* how many, and the first one showing */

static WindowPtr gWin = NULL;
static GrafPtr   gPrevPort = NULL;
static int       gTab = kTabMonitors;
static int       gDisplay = 0;                   /* the display the Monitors section shows */
static int       gVolume = 7, gLastVolume = 7;   /* 0..7 */
static int       gAlert = 0;                     /* index into gAlertID */

#define kSliderL 24
#define kSliderR 284
#define kSliderT 76
#define kSliderB 96

/* ---- drawing helpers (the same set as the Appearance panel) ---------------------------------------------------- */

static void paint_box(short l, short t, short r, short b, uint32_t argb) { Rect rc; SetRect(&rc, l, t, r, b); Appearance_PaintRectRGB(&rc, argb); }
static void text_at(short x, short y, const char* s, short face) {
    Str255 ps; c2pstrcpy(ps, s);
    TextFont(3); TextSize(10); TextFace(face); ForeColor(33);
    MoveTo(x, y); DrawString(ps); TextFace(0);
}
static short text_w(const char* s) { Str255 ps; c2pstrcpy(ps, s); TextFont(3); TextSize(10); return StringWidth(ps); }
static void add_hit(short l, short t, short r, short b, int id, Boolean enabled) {
    if (gNHits < 24) { SetRect(&gHits[gNHits].r, l, t, r, b); gHits[gNHits].id = id; gHits[gNHits].enabled = enabled; gNHits++; }
}
static void button(short l, short t, short r, short b, const char* label, int id, Boolean enabled) {
    Rect rc; SetRect(&rc, l, t, r, b);
    ThemeButtonDrawInfo info = { enabled ? kThemeStateActive : kThemeStateUnavailable, kThemeButtonOff, 0 };
    DrawThemeButton(&rc, kThemePushButton, &info, NULL, NULL, NULL, 0);
    text_at((short)((l + r - text_w(label)) / 2), (short)(t + (b - t) / 2 + 4), label, 0);
    add_hit(l, t, r, b, id, enabled);
}
static void checkbox(short x, short y, const char* label, Boolean on, int id, Boolean enabled) {
    Rect rc; SetRect(&rc, x, y, x + 12, y + 12);
    ThemeButtonDrawInfo info = { enabled ? kThemeStateActive : kThemeStateUnavailable, on ? kThemeButtonOn : kThemeButtonOff, 0 };
    DrawThemeButton(&rc, kThemeCheckBox, &info, NULL, NULL, NULL, 0);
    text_at((short)(x + 18), (short)(y + 10), label, 0);
    add_hit(x, y, (short)(x + 20 + text_w(label)), (short)(y + 12), id, enabled);
}
static void popup(short labelX, short x, short y, short w, const char* label, const char* value, int id, Boolean enabled) {
    if (label[0]) text_at(labelX, (short)(y + 14), label, 0);
    Rect rc; SetRect(&rc, x, y, x + w, y + 22);
    ThemeButtonDrawInfo pinfo = { enabled ? kThemeStateActive : kThemeStateUnavailable, kThemeButtonOff, 0 };
    DrawThemeButton(&rc, kThemePopupButton, &pinfo, NULL, NULL, NULL, 0);
    text_at((short)(x + 10), (short)(y + 15), value, 0);
    add_hit(x, y, (short)(x + w), (short)(y + 22), id, enabled);
}

/* ---- the tabs ------------------------------------------------------------------------------------------------- */

static void tab_label(const Rect* b, ThemeTabStyle style, ThemeTabDirection dir, SInt16 depth, Boolean color, UInt32 user) {
    (void)style; (void)dir; (void)depth; (void)color;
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

static const char* colours_name(int depth) {
    return depth >= 24 ? "Millions" : (depth >= 15 ? "Thousands" : (depth >= 8 ? "256" : "Black & White"));
}

/* the mode names of a display, for the drop-down */
static char gModeNames[DM_MAX_MODES][16];
static const char* gModePtrs[DM_MAX_MODES];
static int gModeCount, gModeCurrent;

static void load_modes(void) {
    DMDisplayInfo info; gModeCount = 0; gModeCurrent = -1;
    if (DM_GetInfo(gDisplay, &info) != 0) return;
    int n = DM_CountModes(gDisplay); if (n > DM_MAX_MODES) n = DM_MAX_MODES;
    for (int i = 0; i < n; i++) {
        int w, h; if (DM_GetMode(gDisplay, i, &w, &h) != 0) continue;
        snprintf(gModeNames[gModeCount], sizeof gModeNames[0], "%d x %d", w, h);
        gModePtrs[gModeCount] = gModeNames[gModeCount];
        if (w == info.width && h == info.height) gModeCurrent = gModeCount;
        gModeCount++;
    }
}

static void draw_tab_monitors(void) {
    DMDisplayInfo info;
    if (DM_GetInfo(gDisplay, &info) != 0) { text_at(24, 60, "No display found.", 0); return; }
    char buf[64];
    snprintf(buf, sizeof buf, "%s%s", info.name, info.isMain ? " (main)" : "");
    popup(24, 110, 44, 262, "Display:", buf, kHitDisplay, DM_Count() > 1);
    snprintf(buf, sizeof buf, "%d x %d", info.width, info.height);
    load_modes();
    popup(24, 110, 78, 262, "Resolution:", gModeCurrent >= 0 ? gModePtrs[gModeCurrent] : buf, kHitResolution, info.canSwitch && gModeCount > 1);
    text_at(24, 124 + 18, "Colors:", 0);
    text_at(110, 142, colours_name(info.depth), 0);
    if (!info.canSwitch) text_at(24, 178, "This display's driver cannot change its resolution.", 0);
    else text_at(24, 178, "The resolution changes at once; the wallpaper is laid out again.", 0);
}

static void draw_tab_arrange(void) {
    int n = DM_Count(); if (n > DM_MAX_DISPLAYS) n = DM_MAX_DISPLAYS;
    /* the layout in a box: every display's rectangle scaled to fit */
    short bl = 24, bt = 44, bw = 352, bh = 110;
    paint_box(bl, bt, (short)(bl + bw), (short)(bt + bh), 0xFF8E8EA8u);
    int minL = 0, minT = 0, maxR = 1, maxB = 1;
    for (int i = 0; i < n; i++) { DMDisplayInfo d; if (DM_GetInfo(i, &d)) continue;
        if (d.rect.left < minL) minL = d.rect.left;
        if (d.rect.top < minT) minT = d.rect.top;
        if (d.rect.right > maxR) maxR = d.rect.right;
        if (d.rect.bottom > maxB) maxB = d.rect.bottom; }
    long spanW = maxR - minL, spanH = maxB - minT;
    long scale1000 = 1000L * (bw - 24) / spanW; long s2 = 1000L * (bh - 24) / spanH; if (s2 < scale1000) scale1000 = s2;
    short ox = (short)(bl + (bw - spanW * scale1000 / 1000) / 2), oy = (short)(bt + (bh - spanH * scale1000 / 1000) / 2);
    for (int i = 0; i < n; i++) {
        DMDisplayInfo d; if (DM_GetInfo(i, &d)) continue;
        short l = (short)(ox + (d.rect.left - minL) * scale1000 / 1000), t = (short)(oy + (d.rect.top - minT) * scale1000 / 1000);
        short r = (short)(ox + (d.rect.right - minL) * scale1000 / 1000), b = (short)(oy + (d.rect.bottom - minT) * scale1000 / 1000);
        paint_box(l, t, r, b, 0xFF000000u); paint_box((short)(l + 1), (short)(t + 1), (short)(r - 1), (short)(b - 1), 0xFFE6E6E6u);
        if (d.isMain) paint_box((short)(l + 1), (short)(t + 1), (short)(r - 1), (short)(t + 4), 0xFF000000u);          /* the menu bar */
        char num[8]; snprintf(num, sizeof num, "%d", i + 1);
        text_at((short)((l + r - text_w(num)) / 2), (short)((t + b) / 2 + 4), num, 1);
    }
    checkbox(24, 170, "Mirror the main screen on the other displays", DM_GetMirror() != 0, kHitMirror, n > 1);
    if (n < 2) text_at(24, 204, "Only one display is attached.", 0);
}

static void draw_tab_sound(void) {
    text_at(24, 62, "System Volume:", 1);
    Rect sr; SetRect(&sr, kSliderL, kSliderT, kSliderR, kSliderB);
    CTL_DrawSlider(&sr, gVolume, 0, 7, true, false);
    text_at(kSliderL, 116, "Off", 0); text_at((short)(kSliderR - text_w("Full")), 116, "Full", 0);
    checkbox(24, 138, "Mute", gVolume == 0, kHitMute, true);
    button(24, 168, 134, 190, "Play Sample", kHitPlay, true);
    text_at(24, 214, "The volume applies to every sound the system plays.", 0);
}

static void draw_tab_alerts(void) {
    text_at(24, 52, "Alert Sound:", 1);
    short rowH = 16, top = 60;
    int rows = gAlertCount < kAlertRows ? gAlertCount : kAlertRows;
    int maxTop = gAlertCount - rows; if (gAlertTop > maxTop) gAlertTop = maxTop; if (gAlertTop < 0) gAlertTop = 0;
    paint_box(24, top, 224, (short)(top + 2 + rows * rowH), 0xFF000000u);
    paint_box(25, (short)(top + 1), 223, (short)(top + 1 + rows * rowH), 0xFFFFFFFFu);
    for (int r = 0; r < rows; r++) {
        int i = gAlertTop + r;
        short t = (short)(top + 1 + r * rowH);
        if (i == gAlert) paint_box(25, t, 223, (short)(t + rowH), Appearance_Accent(0xFFC4C1EAu));
        text_at(32, (short)(t + 12), gAlertName[i], i == gAlert ? 1 : 0);
        add_hit(25, t, 223, (short)(t + rowH), kHitAlert0 + i, true);
    }
    if (gAlertCount > rows) {                                                       /* a scroll bar: arrows at each end, a thumb between */
        short bt = top, bb = (short)(top + 2 + rows * rowH), l = 228, r2 = 242;
        paint_box(l, bt, r2, bb, 0xFF808080u); paint_box((short)(l + 1), (short)(bt + 1), (short)(r2 - 1), (short)(bb - 1), 0xFFE6E6E6u);
        paint_box((short)(l + 1), (short)(bt + 1), (short)(r2 - 1), (short)(bt + 15), 0xFFC8C8C8u); text_at((short)(l + 4), (short)(bt + 12), "^", 0);
        paint_box((short)(l + 1), (short)(bb - 15), (short)(r2 - 1), (short)(bb - 1), 0xFFC8C8C8u); text_at((short)(l + 4), (short)(bb - 4), "v", 0);
        short trk0 = (short)(bt + 15), trk1 = (short)(bb - 15), tl = (short)(trk1 - trk0);
        short th = (short)(tl * rows / gAlertCount); if (th < 12) th = 12;
        short ty = (short)(trk0 + (tl - th) * gAlertTop / (maxTop ? maxTop : 1));
        paint_box((short)(l + 1), ty, (short)(r2 - 1), (short)(ty + th), Appearance_Accent(0xFF9C98D8u));
        add_hit((short)(l + 1), (short)(bt + 1), (short)(r2 - 1), (short)(bt + 15), kHitScrollUp, true);
        add_hit((short)(l + 1), (short)(bb - 15), (short)(r2 - 1), (short)(bb - 1), kHitScrollDown, true);
        add_hit((short)(l + 1), trk0, (short)(r2 - 1), ty, kHitPageUp, true);
        add_hit((short)(l + 1), (short)(ty + th), (short)(r2 - 1), trk1, kHitPageDown, true);
    }
    button(256, 60, 376, 82, "Play", kHitPlay, true);
    text_at(256, 110, "Click a sound to hear it", 0);
    text_at(256, 124, "and make it the alert.", 0);
}

static void draw_all(void) {
    SetPort((GrafPtr)gWin);
    Rect all = gWin->port.portRect;
    Appearance_PaintRectRGB(&all, 0xFFD9D9D9u);
    gNHits = 0;
    draw_tabs();
    switch (gTab) {
        case kTabMonitors: draw_tab_monitors(); break;
        case kTabArrange:  draw_tab_arrange(); break;
        case kTabSound:    draw_tab_sound(); break;
        default:           draw_tab_alerts(); break;
    }
    ForeColor(33);
}

/* ---- behaviour ------------------------------------------------------------------------------------------------ */

static void set_volume(int v) {
    if (v < 0) v = 0;
    if (v > 7) v = 7;
    gVolume = v; if (v > 0) gLastVolume = v;
    SetSysBeepVolume(v);
    PRAM_SetByte(kPramVolume, (uint8_t)v);
}

static void load_alerts(void) {                                                  /* the System file's 'snd ' resources, by ID */
    gAlertCount = 0;
    short n = CountResources(FOURCC('s','n','d',' '));
    for (short k = 1; k <= n && gAlertCount < kMaxAlerts; k++) {
        Handle h = GetIndResource(FOURCC('s','n','d',' '), k);
        if (!h) continue;
        ResID id = 0; ResType t = 0; unsigned char nm[256]; nm[0] = 0;
        GetResInfo(h, &id, &t, (char*)nm);                                          /* the name comes as a Pascal string */
        char name[32]; int len = nm[0] < sizeof name - 1 ? nm[0] : (int)sizeof name - 1;
        memcpy(name, nm + 1, (size_t)len); name[len] = 0;
        ReleaseResource(h);                                                         /* only the ID and name were wanted: not the sound's data, kept in the heap */
        int at = gAlertCount++;
        while (at > 0 && gAlertID[at - 1] > id) { gAlertID[at] = gAlertID[at - 1]; memcpy(gAlertName[at], gAlertName[at - 1], sizeof gAlertName[0]); at--; }
        gAlertID[at] = id; snprintf(gAlertName[at], sizeof gAlertName[0], "%s", len ? name : "Sound");
    }
}
static void set_alert(int i) {
    if (i < 0 || i >= gAlertCount) return;
    gAlert = i;
    SoundManager_SetAlertSound((short)gAlertID[i]);
    PRAM_SetWord(kPramAlertSnd, (uint16_t)gAlertID[i]);
}

static void play_alert(void) { SysBeep(1); }

static Boolean track_button(const Hit* h) {
    Boolean inside = true;
    ThemeButtonDrawInfo info = { kThemeStatePressed, kThemeButtonOff, 0 };
    DrawThemeButton(&h->r, kThemePushButton, &info, NULL, NULL, NULL, 0);
    while (StillDown()) { EventPumpYield(); UpdateCursorDisplay(); Point m; GetMouse(&m); SetPort((GrafPtr)gWin); GlobalToLocal(&m); inside = PtInRect(m, &h->r); }   /* the rectangles are in the window's coordinates */
    return inside;
}

static int drop_down(const Hit* h, const char* const names[], int count, int current) {
    Point p; p.v = h->r.top; p.h = h->r.left;
    GrafPtr save; GetPort(&save); SetPort((GrafPtr)gWin); LocalToGlobal(&p); SetPort(save);
    return PopUpList_Choose(p.h, (short)(p.v + 20), (short)(h->r.right - h->r.left), names, count, current);
}

static void track_slider(Point where) {
    Rect sr; SetRect(&sr, kSliderL, kSliderT, kSliderR, kSliderB);
    int last = gVolume;
    while (StillDown()) {
        EventPumpYield(); UpdateCursorDisplay();
        Point m; GetMouse(&m); SetPort((GrafPtr)gWin); GlobalToLocal(&m);
        int v = (int)CTL_SliderValueAt(&sr, (short)(m.h - 6), 0, 7);          /* the thumb's left edge is half its width left of the pointer */
        if (v != last) { set_volume(v); last = v; CTL_DrawSlider(&sr, gVolume, 0, 7, true, true); }
    }
    (void)where;
    play_alert();                                                               /* the sample at the new level, as the classic panel */
}

static void handle_hit(const Hit* h) {
    if (!h->enabled) return;
    switch (h->id) {
        case kHitDisplay: {
            const char* names[DM_MAX_DISPLAYS]; static char nm[DM_MAX_DISPLAYS][40]; int n = DM_Count(); if (n > DM_MAX_DISPLAYS) n = DM_MAX_DISPLAYS;
            for (int i = 0; i < n; i++) { DMDisplayInfo d; DM_GetInfo(i, &d); snprintf(nm[i], sizeof nm[0], "%s", d.name); names[i] = nm[i]; }
            int v = drop_down(h, names, n, gDisplay); if (v >= 0) gDisplay = v;
            break; }
        case kHitResolution: {
            int v = drop_down(h, gModePtrs, gModeCount, gModeCurrent);
            if (v >= 0 && v != gModeCurrent) {
                int w, hh; if (DM_GetMode(gDisplay, v, &w, &hh) == 0 && DM_SetMode(gDisplay, w, hh) == 0) {
                    Wallpaper_Relayout();                                       /* the picture is laid out for the new size */
                    WM_InvalidateDisplay_Public();
                }
            }
            break; }
        case kHitMirror: DM_SetMirror(!DM_GetMirror()); PRAM_SetByte(kPramMirror, (uint8_t)DM_GetMirror()); break;
        case kHitMute: set_volume(gVolume == 0 ? gLastVolume : 0); break;
        case kHitPlay: if (track_button(h)) play_alert(); break;
        default:
            if (h->id == kHitScrollUp) { gAlertTop--; draw_all(); break; }
            if (h->id == kHitScrollDown) { gAlertTop++; draw_all(); break; }
            if (h->id == kHitPageUp) { gAlertTop -= kAlertRows - 1; draw_all(); break; }
            if (h->id == kHitPageDown) { gAlertTop += kAlertRows - 1; draw_all(); break; }
            if (h->id >= kHitAlert0 && h->id < kHitAlert0 + gAlertCount) { set_alert(h->id - kHitAlert0); draw_all(); play_alert(); }
            break;
    }
}

/* ---- window --------------------------------------------------------------------------------------------------- */

void OpenMonitorsSoundCdev(void) {
    if (gWin) { SelectWindow(gWin); return; }
    Rect winRect;
    SetRect(&winRect, 70, 70, 70 + kWinW + 12, 70 + kWinH + 25);
    static Str255 winTitle;
    c2pstrcpy(winTitle, "Monitors & Sound");
    gWin = NewWindow(NULL, &winRect, winTitle, true, documentProc, (WindowPtr)-1L, true, 0);
    if (!gWin) return;
    GetPort(&gPrevPort);
    SetPort((GrafPtr)gWin);
    ForeColor(33); BackColor(30);

    SInt32 v = 7; GetSysBeepVolume(&v); gVolume = (int)v; if (gVolume > 0) gLastVolume = gVolume;
    load_alerts();
    gAlert = 0; for (int i = 0; i < gAlertCount; i++) if (gAlertID[i] == SoundManager_GetAlertSound()) gAlert = i;
    gAlertTop = gAlert >= kAlertRows ? gAlert - kAlertRows + 1 : 0;                  /* the chosen one in view */
    gDisplay = 0;
    draw_all();
    ShowWindow(gWin);
}

void CloseMonitorsSoundCdev(void) {
    if (!gWin) return;
    if (gPrevPort) { SetPort(gPrevPort); gPrevPort = NULL; }
    DisposeWindow(gWin);
    gWin = NULL;
}

Boolean MonitorsSound_HandleEvent(EventRecord* event) {
    if (!event || !gWin) return false;
    switch (event->what) {
        case updateEvt:
            if ((WindowPtr)(uintptr_t)event->message != gWin) return false;
            BeginUpdate(gWin);
            draw_all();
            EndUpdate(gWin);
            return true;
        case mouseDown: {
            WindowPtr w; short part = FindWindow(event->where, &w);
            if (w != gWin) return false;
            switch (part) {
                case inContent: {
                    if (FrontWindow() != gWin) SelectWindow(gWin);
                    SetPort((GrafPtr)gWin);
                    Point where = event->where; GlobalToLocal(&where);
                    if (where.v >= kTabT && where.v < kTabB && where.h >= kTabX0 && where.h < kTabX0 + kTabCount * kTabW) {
                        int t = (where.h - kTabX0) / kTabW;
                        if (t != gTab) { gTab = t; draw_all(); }
                        break;
                    }
                    if (gTab == kTabSound && where.v >= kSliderT - 4 && where.v < kSliderB + 4 && where.h >= kSliderL - 8 && where.h < kSliderR + 8) {
                        int v = (int)CTL_SliderValueAt(&(Rect){ kSliderT, kSliderL, kSliderB, kSliderR }, (short)(where.h - 6), 0, 7);
                        set_volume(v); track_slider(where); draw_all();
                        break;
                    }
                    for (int i = 0; i < gNHits; i++)
                        if (PtInRect(where, &gHits[i].r)) { Hit h = gHits[i]; handle_hit(&h); draw_all(); break; }
                    break;
                }
                case inDrag: DragWindow(gWin, event->where, &qd.screenBits.bounds); break;
                case inGoAway: if (TrackGoAway(gWin, event->where)) CloseMonitorsSoundCdev(); break;
                default: break;
            }
            return true;
        }
        default: break;
    }
    return false;
}

Boolean MonitorsSound_IsWindow(WindowPtr window) { return window != NULL && window == gWin; }
void MonitorsSound_WindowClosed(WindowPtr window) { if (window != NULL && window == gWin) { gWin = NULL; gPrevPort = NULL; } }
WindowPtr MonitorsSound_GetWindow(void) { return gWin; }
