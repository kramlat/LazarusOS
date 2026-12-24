/*
 * Login: the program that takes over at start-up once the machine has a second user or a root password ('LOGN' 'FNDR', in the System
 * Folder). It asks for a name and a password and gives them to the kernel (LZLogin), which checks them against Posix Files:etc (passwd,
 * shadow); the shadow file itself is never readable from here. It leaves with status 0 when someone has logged in, and the Finder then
 * starts. Original code against the Toolbox as the kernel exports it to user processes (include/Platform/UserAPI.h).
 */
#include "SystemTypes.h"
#include "UserMain.h"
#include "Platform/UserAPI.h"

enum { kFieldName, kFieldPassword, kFieldCount, kMax = 31, kPushButton = 0 };

static void* g_win;
static long  g_button;
static char  g_text[kFieldCount][kMax + 1];
static int   g_len[kFieldCount];
static int   g_field;
static int   g_failed;

static unsigned char g_ps[4][256]; static int g_psi;
static ConstStr255Param ps(const char* s) { unsigned char* p = g_ps[g_psi++ & 3]; int n = 0; while (s[n] && n < 255) { p[1 + n] = (unsigned char)s[n]; n++; } p[0] = (unsigned char)n; return p; }
static void text_at(short h, short v, const char* s) { MoveTo(h, v); DrawString(ps(s)); }

static Rect field_rect(int f) { Rect r = { (short)(46 + f * 36), 100, (short)(66 + f * 36), 300 }; return r; }

static void draw_field(int f) {
    Rect r = field_rect(f); EraseRect(&r); FrameRect(&r);
    char shown[kMax + 2]; int n = g_len[f];
    for (int i = 0; i < n; i++) shown[i] = f == kFieldPassword ? '*' : g_text[f][i];   /* the password is never shown */
    if (f == g_field && n < kMax) shown[n++] = '|';
    shown[n] = 0;
    text_at((short)(r.left + 4), (short)(r.bottom - 5), shown);
}

static void draw_window(void) {
    Rect all = { 0, 0, 170, 320 }; EraseRect(&all);
    TextFont(0); TextSize(12); TextFace(0);
    text_at(16, 20, "Log in to LazarusOS");
    text_at(16, 62, "Name:"); text_at(16, 98, "Password:");
    draw_field(kFieldName); draw_field(kFieldPassword);
    if (g_failed) text_at(100, 126, "Login incorrect.");
    DrawControls(g_win);
}

static int try_login(void) {
    g_text[kFieldName][g_len[kFieldName]] = 0; g_text[kFieldPassword][g_len[kFieldPassword]] = 0;
    long r = LZLogin(ps(g_text[kFieldName]), ps(g_text[kFieldPassword]));
    for (int i = 0; i < kMax + 1; i++) g_text[kFieldPassword][i] = 0;      /* the password does not stay here */
    g_len[kFieldPassword] = 0;
    return r == 0;
}

int user_main(long arg) {
    (void)arg;
    Rect b = { 250, 352, 250 + 170, 352 + 320 };
    g_win = NewWindow(0, &b, ps("Login"), 1, 1, (void*)-1, 0, 0);       /* a dialog box: no title bar, no close box */
    if (!g_win) return 1;
    SetPort(g_win);
    Rect br = { 136, 228, 158, 304 }; g_button = NewControl(g_win, &br, ps("Log In"), 1, 0, 0, 1, kPushButton, 0);
    int ok = 0;
    for (;;) {
        EventRecord e;
        if (!WaitNextEvent(0xFFFF, &e, 4, 0) || !e.what) continue;
        int go = 0;
        if (e.what == 3 || e.what == 5) {                                // key down, auto key
            unsigned char c = (unsigned char)(e.message & 0xFF);
            if (c == 13 || c == 3) go = 1;
            else if (c == 9) { g_field = (g_field + 1) % kFieldCount; }
            else if (c == 8) { if (g_len[g_field]) g_len[g_field]--; }
            else if (c >= 32 && c < 127 && g_len[g_field] < kMax) g_text[g_field][g_len[g_field]++] = (char)c;
            SetPort(g_win); draw_field(kFieldName); draw_field(kFieldPassword);
        } else if (e.what == 1) {
            void* hit = 0; short part = FindWindow(e.where, &hit);
            if (hit == g_win && part == 3) {
                Point lp = e.where; SetPort(g_win); GlobalToLocal(&lp);
                long c = 0; short cp = FindControl(lp, g_win, &c);
                if (cp && c == g_button && TrackControl(c, lp, 0)) go = 1;
                else for (int f = 0; f < kFieldCount; f++) { Rect r = field_rect(f); if (lp.h >= r.left && lp.h < r.right && lp.v >= r.top && lp.v < r.bottom) { g_field = f; draw_field(kFieldName); draw_field(kFieldPassword); } }
            }
        } else if (e.what == 6 && (void*)e.message == g_win) { BeginUpdate(g_win); draw_window(); EndUpdate(g_win); }
        if (go) {
            if (try_login()) { ok = 1; break; }
            g_failed = 1; SysBeep(1); g_field = kFieldPassword;
            Rect all = { 0, 0, 170, 320 }; InvalRect(&all);
        }
    }
    DisposeControl(g_button);
    DisposeWindow(g_win);
    return ok ? 0 : 1;
}
