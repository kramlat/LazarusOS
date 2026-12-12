/*
 * Date & Time as a control panel: an LO64 PEF fragment that is the data fork of System Folder:Control Panels:Date & Time
 * ('APPC' 'dtcp'). Original code against the Toolbox as the kernel exports it to user processes (include/Platform/UserAPI.h).
 *
 * The date and the time are fields: click one (or Tab to it) and type, or use the arrows beside the group. The clock is the
 * kernel's (LZClock): setting it changes an offset from the hardware clock, which is never written. The time zone and daylight
 * saving time move the clock by the difference, as the clock here is the local one. The menu bar clock's choices are settings
 * (LZSetting, ControlPanels/SystemSettings.h) that the menu bar follows at once.
 */
#include "SystemTypes.h"
#include "UserMain.h"
#include "Platform/UserAPI.h"
#include "ControlPanels/SystemSettings.h"

enum { cpCheck = 1, kGroupBoxProc = 160 };
enum { kWinW = 340, kWinH = 352, kFields = 7 };
enum { fMonth, fDay, fYear, fHour, fMinute, fSecond, fAmPm };

typedef struct { short group; short l, w; short digits; } FieldSpec;
static const FieldSpec kSpec[kFields] = {
    { 0, 24, 34, 2 }, { 0, 70, 34, 2 }, { 0, 116, 50, 4 },
    { 1, 24, 34, 2 }, { 1, 70, 34, 2 }, { 1, 116, 34, 2 }, { 1, 160, 38, 2 },
};
static const short kGroupTop[2] = { 5, 83 };      /* the Date and Time groups: their fields are 20 high, 28 below the group's top */

static void* g_win;
static long  g_show, g_sec, g_dow, g_h24;         /* the check boxes */
static long  g_daylight;
static int   g_quit;
static int   g_sel = -1;                          /* the field being edited, -1 for none */
static char  g_typed[8]; static int g_ntyped;     /* what has been typed into it */
static long  g_val[kFields];                      /* the fields' values from the clock */
static long  g_tz;                                /* the time zone, in quarter hours */

static long get_setting(long key) { return LZSetting(key, 0, 0); }
static long set_setting(long key, long value) { return LZSetting(key, value, 1); }

static unsigned char g_ps[4][256]; static int g_psi;
static ConstStr255Param ps(const char* s) { unsigned char* p = g_ps[g_psi++ & 3]; int n = 0; while (s[n] && n < 255) { p[1 + n] = (unsigned char)s[n]; n++; } p[0] = (unsigned char)n; return p; }
static void text_at(short h, short v, const char* s) { MoveTo(h, v); DrawString(ps(s)); }
static void group(short l, short t, short r, short b, const char* title) {   /* the theme's group box, a control (created last, so it is drawn first) */
    Rect f = { t, l, b, r }; NewControl(g_win, &f, ps(title), 1, 0, 0, 0, kGroupBoxProc, 0);
}
static void groups(void) {
    group(11, kGroupTop[0], 329, 72, "Current Date");
    group(11, kGroupTop[1], 329, 150, "Current Time");
    group(11, 160, 329, 222, "Time Zone");
    group(11, 270, 329, 346, "Menu Bar Clock");
}

/* ---- the calendar: days are counted from 1 January 1904 ---- */
static long days_from_civil(long y, long m, long d) {
    y -= m <= 2;
    long era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    long doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468 + 24107;
}
static void civil_from_days(long z, long* y, long* m, long* d) {
    z += 719468 - 24107;
    long era = (z >= 0 ? z : z - 146096) / 146097, doe = z - era * 146097;
    long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    long mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1; *m = mp < 10 ? mp + 3 : mp - 9; *y = yoe + era * 400 + (*m <= 2);
}
static int days_in(long y, long m) {
    static const char dim[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return m == 2 && (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0)) ? 29 : dim[m - 1];
}

/* The fields' values (hour as shown: 1-12 with am/pm, or 0-23). */
static void split_clock(unsigned long secs, long v[kFields]) {
    long days = (long)(secs / 86400), rem = (long)(secs % 86400);
    civil_from_days(days, &v[fYear], &v[fMonth], &v[fDay]);
    long h = rem / 3600; v[fMinute] = rem / 60 % 60; v[fSecond] = rem % 60;
    v[fAmPm] = h >= 12;
    v[fHour] = g_h24 ? h : (h % 12 ? h % 12 : 12);
}
static unsigned long join_clock(const long v[kFields]) {
    long d = v[fDay], mx = days_in(v[fYear], v[fMonth]);
    if (d > mx) d = mx;
    long h = g_h24 ? v[fHour] : (v[fHour] % 12) + (v[fAmPm] ? 12 : 0);
    return (unsigned long)(days_from_civil(v[fYear], v[fMonth], d)) * 86400ul + (unsigned long)(h * 3600 + v[fMinute] * 60 + v[fSecond]);
}

static void field_rect(int i, Rect* r) {
    short top = (short)(kGroupTop[kSpec[i].group] + 24);
    *r = (Rect){ top, kSpec[i].l, (short)(top + 20), (short)(kSpec[i].l + kSpec[i].w) };
}

static int field_shown(int i) { return !(i == fAmPm && g_h24); }

static void draw_field(int i) {
    if (!field_shown(i)) return;
    Rect r; field_rect(i, &r);
    EraseRect(&r); LZThemeFrame(0, &r, 0);
    char b[8]; int n = 0;
    if (i == g_sel && g_ntyped) { for (; n < g_ntyped; n++) b[n] = g_typed[n]; }
    else if (i == fAmPm) { b[n++] = g_val[i] ? 'P' : 'A'; b[n++] = 'M'; }
    else { long v = g_val[i]; int dg = kSpec[i].digits; char t[6]; int k = 0; do { t[k++] = (char)('0' + v % 10); v /= 10; } while (v); while (k < dg && i != fYear && i != fHour) t[k++] = '0'; while (k) b[n++] = t[--k]; }
    b[n] = 0;
    short w = StringWidth(ps(b));
    text_at((short)(r.left + (r.right - r.left - w) / 2), (short)(r.top + 15), b);
    if (i == g_sel) { Rect in = { (short)(r.top + 2), (short)(r.left + 2), (short)(r.bottom - 2), (short)(r.right - 2) }; InvertRect(&in); }
}

static void arrow_rects(int group, Rect* up, Rect* down) {
    short top = (short)(kGroupTop[group] + 22);
    *up = (Rect){ top, 286, (short)(top + 12), 306 }; *down = (Rect){ (short)(top + 14), 286, (short)(top + 26), 306 };
}
static void draw_arrow(const Rect* r, int dir) {
    LZThemeFrame(3, r, 0);
    short cx = (short)((r->left + r->right) / 2), cy = (short)((r->top + r->bottom) / 2);
    for (short k = 0; k < 4; k++) { MoveTo((short)(cx - k), (short)(cy + (dir < 0 ? k - 2 : 2 - k))); LineTo((short)(cx + k), (short)(cy + (dir < 0 ? k - 2 : 2 - k))); }
}

static void tz_text(char* b) {
    long q = g_tz, a = q < 0 ? -q : q; int n = 0;
    b[n++] = 'U'; b[n++] = 'T'; b[n++] = 'C'; b[n++] = q < 0 ? '-' : '+';
    b[n++] = (char)('0' + a / 4 / 10); b[n++] = (char)('0' + a / 4 % 10); b[n++] = ':';
    b[n++] = (char)('0' + a % 4 * 15 / 10); b[n++] = (char)('0' + a % 4 * 15 % 10); b[n] = 0;
}

static Rect tz_up(void)   { return (Rect){ 186, 286, 198, 306 }; }
static Rect tz_down(void) { return (Rect){ 200, 286, 212, 306 }; }
static void draw_tz(void) {
    Rect box = { 188, 24, 210, 140 }; EraseRect(&box); LZThemeFrame(0, &box, 0);
    char b[16]; tz_text(b); text_at(32, 203, b);
}

static void draw_window(void) {
    Rect all = { 0, 0, kWinH, kWinW }; EraseRect(&all);
    TextFont(0); TextSize(12); TextFace(0);
    text_at(60, 49, "/"); text_at(106, 49, "/");
    text_at(60, 127, ":"); text_at(106, 127, ":");
    for (int i = 0; i < kFields; i++) draw_field(i);
    Rect u, d;
    for (int g = 0; g < 2; g++) { arrow_rects(g, &u, &d); draw_arrow(&u, -1); draw_arrow(&d, 1); }
    draw_tz();
    u = tz_up(); d = tz_down(); draw_arrow(&u, -1); draw_arrow(&d, 1);
    DrawControls(g_win);
}

static long g_cShow, g_cSec, g_cDow, g_cH24, g_cDst;
static void build(void) {
    Rect r;
    r = (Rect){ 230, 24, 246, 320 };  g_cDst = NewControl(g_win, &r, ps("Daylight saving time is in effect"), 1, (short)g_daylight, 0, 1, cpCheck, 0);
    r = (Rect){ 288, 24, 304, 320 };  g_cShow = NewControl(g_win, &r, ps("Show the clock in the menu bar"), 1, (short)g_show, 0, 1, cpCheck, 0);
    r = (Rect){ 306, 24, 322, 320 };  g_cSec = NewControl(g_win, &r, ps("Display the time with seconds"), 1, (short)g_sec, 0, 1, cpCheck, 0);
    r = (Rect){ 324, 24, 340, 320 };  g_cDow = NewControl(g_win, &r, ps("Show the day of the week"), 1, (short)g_dow, 0, 1, cpCheck, 0);
}

static void refresh_values(void) {
    long v[kFields]; split_clock((unsigned long)LZClock(0, 0), v);
    for (int i = 0; i < kFields; i++) if (v[i] != g_val[i]) { g_val[i] = v[i]; if (!(i == g_sel && g_ntyped) && FrontWindow() == g_win) { SetPort(g_win); draw_field(i); } }   /* (behind another window the update event redraws it) */
}

static void apply(void) { LZClock(1, (long)join_clock(g_val)); }

static void commit_typed(void) {
    if (g_sel < 0 || !g_ntyped) { g_ntyped = 0; return; }
    long v = 0; for (int k = 0; k < g_ntyped; k++) v = v * 10 + (g_typed[k] - '0');
    long lo = 0, hi = 59;
    switch (g_sel) {
        case fMonth: lo = 1; hi = 12; break;
        case fDay: lo = 1; hi = days_in(g_val[fYear], g_val[fMonth]); break;
        case fYear: lo = 1904; hi = 2040; if (g_ntyped <= 2) v += 2000; break;
        case fHour: lo = g_h24 ? 0 : 1; hi = g_h24 ? 23 : 12; break;
        default: break;
    }
    g_val[g_sel] = v < lo ? lo : v > hi ? hi : v;
    g_ntyped = 0;
    apply();
    SetPort(g_win); draw_field(g_sel);
}

static void select_field(int i) {
    int old = g_sel;
    if (old != i) commit_typed();
    g_sel = i; g_ntyped = 0;
    SetPort(g_win);
    if (old >= 0 && old != i) draw_field(old);
    if (i >= 0) draw_field(i);
}

static void step(int i, int dir) {
    long lo = 0, hi = 59, v = g_val[i];
    switch (i) {
        case fMonth: lo = 1; hi = 12; break;
        case fDay: lo = 1; hi = days_in(g_val[fYear], g_val[fMonth]); break;
        case fYear: lo = 1904; hi = 2040; break;
        case fHour: lo = g_h24 ? 0 : 1; hi = g_h24 ? 23 : 12; break;
        case fAmPm: lo = 0; hi = 1; break;
        default: break;
    }
    v += dir; if (v > hi) v = lo; if (v < lo) v = hi;
    g_val[i] = v;
    apply();
    SetPort(g_win); draw_field(i);
}

/* Moves the clock by a number of seconds (the time zone and daylight saving time do). */
static void shift_clock(long delta) { LZClock(1, LZClock(0, 0) + delta); refresh_values(); }

static void key(EventRecord* e) {
    unsigned char ch = (unsigned char)(e->message & 0xFF);
    if (ch == 9) { select_field(g_sel < 0 ? 0 : (g_sel + 1 >= kFields || (g_sel + 1 == fAmPm && g_h24)) ? 0 : g_sel + 1); return; }
    if (g_sel < 0) return;
    if (ch == 13 || ch == 3) { commit_typed(); select_field(-1); return; }
    if (ch == 27) { g_ntyped = 0; SetPort(g_win); draw_field(g_sel); return; }
    if (ch == 0x1E || ch == 0x1F) { commit_typed(); step(g_sel, ch == 0x1E ? 1 : -1); return; }
    if (ch == 8 || ch == 0x7F) { if (g_ntyped) { g_ntyped--; SetPort(g_win); draw_field(g_sel); } return; }
    if (ch >= '0' && ch <= '9' && g_sel != fAmPm) {
        if (g_ntyped >= kSpec[g_sel].digits) g_ntyped = 0;
        g_typed[g_ntyped++] = (char)ch;
        SetPort(g_win); draw_field(g_sel);
        return;
    }
    if (g_sel == fAmPm && (ch == 'a' || ch == 'A' || ch == 'p' || ch == 'P')) { g_val[fAmPm] = ch == 'p' || ch == 'P'; apply(); SetPort(g_win); draw_field(fAmPm); }
}

static int in_rect(Point p, Rect r) { return p.h >= r.left && p.h < r.right && p.v >= r.top && p.v < r.bottom; }

static void click(EventRecord* e) {
    Point lp = e->where; SetPort(g_win); GlobalToLocal(&lp);
    long c = 0; short cp = FindControl(lp, g_win, &c);
    if (cp && c) {
        TrackControl(c, lp, 0);
        long v = GetControlValue(c);
        if (c == g_cShow) set_setting(kClockShow, v);
        else if (c == g_cSec) set_setting(kClockSeconds, v);
        else if (c == g_cDow) set_setting(kClockDayOfWeek, v);
        else if (c == g_cH24) { commit_typed(); set_setting(kClock24Hour, v); g_h24 = v; refresh_values(); SetPort(g_win); draw_window(); }
        else if (c == g_cDst) { shift_clock(v ? 3600 : -3600); g_daylight = v; set_setting(kClockDaylight, v); }
        return;
    }
    for (int i = 0; i < kFields; i++) { Rect r; if (!field_shown(i)) continue; field_rect(i, &r); if (in_rect(lp, r)) { select_field(i); return; } }
    for (int g = 0; g < 2; g++) {
        Rect u, d; arrow_rects(g, &u, &d);
        int dir = in_rect(lp, u) ? 1 : in_rect(lp, d) ? -1 : 0;
        if (!dir) continue;
        if (g_sel < 0 || kSpec[g_sel].group != g) select_field(g ? fHour : fMonth);
        commit_typed(); step(g_sel, dir);
        return;
    }
    Rect tu = tz_up(), td = tz_down();
    int dz = in_rect(lp, tu) ? 1 : in_rect(lp, td) ? -1 : 0;
    if (dz && g_tz + dz >= -48 && g_tz + dz <= 56) {
        g_tz += dz; set_setting(kClockTimeZone, g_tz);
        shift_clock(dz * 900L);
        SetPort(g_win); draw_tz();
        return;
    }
    select_field(-1);
}

int user_main(long arg) {
    (void)arg;
    Rect b = { 50, 110, 50 + kWinH + 25, 110 + kWinW + 12 };
    g_win = NewWindow(0, &b, ps("Date & Time"), 1, 4, (void*)-1, 1, 0);
    if (!g_win) return 1;
    SetPort(g_win);
    g_show = get_setting(kClockShow); g_sec = get_setting(kClockSeconds); g_dow = get_setting(kClockDayOfWeek); g_h24 = get_setting(kClock24Hour);
    g_daylight = get_setting(kClockDaylight); g_tz = get_setting(kClockTimeZone);
    build();
    { Rect r = { 250, 24, 266, 320 }; g_cH24 = NewControl(g_win, &r, ps("Use a 24 hour clock"), 1, (short)g_h24, 0, 1, cpCheck, 0); }
    groups();
    for (int i = 0; i < kFields; i++) g_val[i] = -1;
    refresh_values();
    unsigned long last = 0;
    for (;;) {
        EventRecord e;
        if (g_quit) break;
        if (!WaitNextEvent(0xFFFF, &e, 4, 0) || !e.what) {
            unsigned long t = (unsigned long)LZClock(0, 0);
            if (t != last) { last = t; refresh_values(); }
            continue;
        }
        if (e.what == 1) {
            void* hit = 0; short part = FindWindow(e.where, &hit);
            Rect drag = { 30, 0, 700, 1400 };
            if (hit != g_win) continue;
            if (part == 3) { if (FrontWindow() != g_win) SelectWindow(g_win); else click(&e); }
            else if (part == 6) { if (TrackGoAway(g_win, e.where)) g_quit = 1; }
            else if (part == 4) { if (FrontWindow() != g_win) SelectWindow(g_win); DragWindow(g_win, e.where, &drag); }
        } else if ((e.what == 3 || e.what == 5) && FrontWindow() == g_win) key(&e);
        else if (e.what == 6 && (void*)e.message == g_win) { BeginUpdate(g_win); draw_window(); EndUpdate(g_win); }
    }
    commit_typed();
    DisposeControl(g_cShow); DisposeControl(g_cSec); DisposeControl(g_cDow); DisposeControl(g_cH24); DisposeControl(g_cDst);
    DisposeWindow(g_win);
    return 0;
}
