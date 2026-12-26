/*
 * Login: the program that takes over at start-up once the machine has a second user or a root password ('LOGN' 'FNDR', in the System
 * Folder). Its dialog is the DLOG and DITL (ID 128) of its own resource fork, shown at the root of the desktop: a window with no frame,
 * no background and no shadow (refCon 'NOFR'), so the items sit straight on the wallpaper. The first edit text is the name, the second
 * the password. The name and password go to the kernel (LZLogin), which checks them against Posix Files:etc (passwd, shadow); the
 * shadow file itself is never readable from here. A wrong pair makes the dialog shake; a right one dismisses it, and the program
 * leaves with status 0 (the Finder then starts). Status 2 and up: it cannot show its dialog (the kernel then starts without it).
 * Original code against the Toolbox as the kernel exports it to user processes (include/Platform/UserAPI.h).
 */
#include "SystemTypes.h"
#include "UserMain.h"
#include "Platform/UserAPI.h"
#include "Platform/UserResourceManager.h"

[[noreturn]] extern void LZExit(int status);         /* the process's exit status: returning from user_main does not set one */

enum { kStatText = 8, kEditText = 16, kButton = 4, kDisabled = 128, kMaxItems = 12, kMax = 31, kPushButton = 0, kShakeSteps = 10 };

typedef struct { Rect r; unsigned char type; unsigned char text[64]; } Item;

static void*  g_win;
static Item   g_item[kMaxItems];
static int    g_nitems, g_name = -1, g_pass = -1;                  /* the indexes of the two edit texts */
static long   g_button;
static char   g_text[2][kMax + 1];
static int    g_len[2];
static int    g_field;
static int    g_shake;                                              /* steps of the shake still to go */
static short  g_homeH, g_homeV;                                     /* where the dialog sits, in global coordinates */
static int    g_failed;

static unsigned char g_ps[4][256]; static int g_psi;
static ConstStr255Param ps(const char* s) { unsigned char* p = g_ps[g_psi++ & 3]; int n = 0; while (s[n] && n < 255) { p[1 + n] = (unsigned char)s[n]; n++; } p[0] = (unsigned char)n; return p; }
static void text_at(short h, short v, const char* s) { MoveTo(h, v); DrawString(ps(s)); }

/* Text straight on the wallpaper: an outline all round each glyph in the colour the window system turns into its translucent orange
 * (255,1,255), then the glyph itself in the colour it leaves out (magenta), so the letters are see-through. */
static void label_at(short h, short v, const char* s) {
    LZTextRGB(0xFFFF02FFul);                                                 /* the dark halo, two pixels out, so the outline shows on a bright wallpaper */
    for (short dy = -2; dy <= 2; dy++) for (short dx = -2; dx <= 2; dx++) if (dx || dy) text_at((short)(h + dx), (short)(v + dy), s);
    LZTextRGB(0xFFFF01FFul);
    for (short dy = -1; dy <= 1; dy++) for (short dx = -1; dx <= 1; dx++) if (dx || dy) text_at((short)(h + dx), (short)(v + dy), s);
    LZTextRGB(0xFFFF00FFul);
    text_at(h, v, s);
    LZTextRGB(0xFF000000ul);
}
/* The greeting is the first line with text of Posix Files:etc:issue, the usual POSIX file. \s in it is the system name, \m the machine and
 * \\ a backslash, \: a colon; the other escapes (a getty's \l, \n ...) have nothing to say here and are left out. Further lines are deferred. Without
 * the file the DITL's own text stays. */
static void read_issue(short vref, long dir) {
    short ref; if (HOpenDF(vref, dir, ps("Posix Files:etc:issue"), 1, &ref) != 0) return;
    char buf[256]; long n = (long)sizeof buf;
    short err = FSRead(ref, &n, buf); FSClose(ref);
    if (n <= 0 || (err != 0 && err != -39)) return;                      /* -39: eofErr, with the bytes that were there */
    unsigned k = 0; unsigned char out[64];
    long i = 0;
    while (i < n && (buf[i] == '\n' || buf[i] == '\r')) i++;             /* blank lines first */
    for (; i < n && buf[i] != '\n' && buf[i] != '\r'; i++) {
        const char* add; char one[2] = { buf[i], 0 };
        if (buf[i] == '\\' && i + 1 < n) {
            char e = buf[++i];
            add = e == 's' ? "LazarusOS" : e == 'm' ? "x86_64" : e == '\\' ? "\\" : e == ':' ? ":" : "";
        } else add = one;
        for (const char* p = add; *p && k < 63; p++) out[1 + k++] = (unsigned char)*p;
    }
    if (k == 0) return;
    out[0] = (unsigned char)k;
    for (unsigned j = 0; j <= k; j++) g_item[0].text[j] = out[j];
}

static int field_of(int item) { return item == g_name ? 0 : 1; }

/* The DITL: count - 1, then per item four bytes, the rect, the type, a length and the text, the whole padded to even. */
static int load_items(const unsigned char* d, long len) {
    if (len < 2) return 0;
    int n = ((d[0] << 8) | d[1]) + 1; long o = 2;
    for (int i = 0; i < n && g_nitems < kMaxItems; i++) {
        if (o + 14 > len) return 0;
        Item* it = &g_item[g_nitems];
        const unsigned char* p = d + o + 4;
        it->r.top = (short)((p[0] << 8) | p[1]); it->r.left = (short)((p[2] << 8) | p[3]);
        it->r.bottom = (short)((p[4] << 8) | p[5]); it->r.right = (short)((p[6] << 8) | p[7]);
        it->type = p[8]; unsigned tl = p[9]; if (o + 14 + (long)tl > len) return 0;
        unsigned k = tl > 63 ? 63 : tl;
        for (unsigned j = 0; j < k; j++) it->text[1 + j] = p[10 + j];
        it->text[0] = (unsigned char)k;
        o += 14 + tl; if (o & 1) o++;
        unsigned base = it->type & 0x7F;
        if (base == kEditText) { if (g_name < 0) g_name = g_nitems; else if (g_pass < 0) g_pass = g_nitems; }
        g_nitems++;
    }
    return g_name >= 0 && g_pass >= 0;
}

static void draw_field(int idx) {
    Rect r = g_item[idx].r; EraseRect(&r); FrameRect(&r);
    int f = field_of(idx); char shown[kMax + 2]; int n = g_len[f];
    for (int i = 0; i < n; i++) shown[i] = f == 1 ? '*' : g_text[f][i];     /* the password is never shown */
    if (idx == (g_field ? g_pass : g_name) && n < kMax) shown[n++] = '|';
    shown[n] = 0;
    text_at((short)(r.left + 4), (short)(r.bottom - 5), shown);
}

static void draw_all(void) {
    Rect whole = { 0, 0, 170, 320 };
    whole.bottom = (short)(g_item[g_nitems - 1].r.bottom + 22); whole.right = 320;
    LZFillRGB(&whole, 0xFFFF00FF);                                          /* magenta is what a frameless window leaves out: the desktop shows through it */
    TextFont(0); TextSize(12); TextFace(0);
    for (int i = 0; i < g_nitems; i++) {
        unsigned base = g_item[i].type & 0x7F;
        if (base == kStatText) {                                           /* text on the wallpaper */
            char s[64]; for (int j = 0; j < g_item[i].text[0]; j++) s[j] = (char)g_item[i].text[1 + j];
            s[g_item[i].text[0]] = 0;
            label_at((short)(g_item[i].r.left + 4), (short)(g_item[i].r.bottom - 5), s);
        } else if (base == kEditText) draw_field(i);
    }
    if (g_failed) label_at(104, 118, "Login incorrect.");
    DrawControls(g_win);
}

static int try_login(void) {
    g_text[0][g_len[0]] = 0; g_text[1][g_len[1]] = 0;
    long r = LZLogin(ps(g_text[0]), ps(g_text[1]));
    for (int i = 0; i < kMax + 1; i++) g_text[1][i] = 0;                    /* the password does not stay here */
    g_len[1] = 0;
    return r == 0;
}

int user_main(long arg) {
    if (arg % 1000 == 1) LZExit(0);                                          /* passive (no password to ask for; 1000 x restarts is added by the Process Manager): no screen, done */
    short sv; long sd;
    if (LZGetSystemFolder(&sv, &sd) != 0) LZExit(2);
    short ref = HOpenResFile(sv, sd, ps("Login"), 1);
    if (ref <= 0) LZExit(3);
    UseResFile(ref);
    char** ditl = Get1Resource(FOURCC('D','I','T','L'), 128); char** dlog = Get1Resource(FOURCC('D','L','O','G'), 128);
    if (!ditl || !dlog) LZExit(4);
    if (GetHandleSize(dlog) < 20 || !load_items((const unsigned char*)*ditl, GetHandleSize(ditl))) LZExit(5);
    if ((g_item[0].type & 0x7F) == kStatText) read_issue(sv, sd);
    const unsigned char* dl = (const unsigned char*)*dlog;                  /* bounds, procID, visible, goAway, refCon, DITL ID */
    Rect b; b.top = (short)((dl[0] << 8) | dl[1]); b.left = (short)((dl[2] << 8) | dl[3]); b.bottom = (short)((dl[4] << 8) | dl[5]); b.right = (short)((dl[6] << 8) | dl[7]);
    short proc = (short)((dl[8] << 8) | dl[9]);
    long refCon = ((long)dl[14] << 24) | ((long)dl[15] << 16) | ((long)dl[16] << 8) | dl[17];
    {   /* the form sits in the middle of the screen */
        long sz = LZScreenSize(); short sw = (short)(sz >> 16), sh = (short)(sz & 0xFFFF), w = (short)(b.right - b.left), h = (short)(b.bottom - b.top);
        if (sw > w && sh > h) { b.left = (short)((sw - w) / 2); b.top = (short)((sh - h) / 2); b.right = (short)(b.left + w); b.bottom = (short)(b.top + h); }
    }
    g_homeH = b.left; g_homeV = b.top;       /* the structure is the content: no frame to allow for */
    g_win = NewWindow(0, &b, ps(""), 1, proc, (void*)-1, 0, refCon);
    if (!g_win) LZExit(6);
    SetPort(g_win);
    for (int i = 0; i < g_nitems; i++) if ((g_item[i].type & 0x7F) == kButton) { g_button = NewControl(g_win, &g_item[i].r, g_item[i].text, 1, 0, 0, 1, kPushButton, 0); break; }
    int ok = 0;
    for (;;) {
        EventRecord e;
        short sleep = g_shake ? 2 : 4;
        if (g_shake) {                                                       /* the shake: left and right, smaller each time, then home */
            int step = kShakeSteps - g_shake; int amp = 14 * g_shake / kShakeSteps;
            MoveWindow(g_win, (short)(g_homeH + ((step & 1) ? -amp : amp)), g_homeV, 0);
            if (--g_shake == 0) MoveWindow(g_win, g_homeH, g_homeV, 0);
        }
        if (!WaitNextEvent(0xFFFF, &e, sleep, 0) || !e.what) continue;
        int go = 0;
        if (e.what == 3 || e.what == 5) {                                    /* key down, auto key */
            unsigned char c = (unsigned char)(e.message & 0xFF);
            if (c == 13 || c == 3) go = 1;
            else if (c == 9) g_field = !g_field;
            else if (c == 8) { if (g_len[g_field]) g_len[g_field]--; }
            else if (c >= 32 && c < 127 && g_len[g_field] < kMax) g_text[g_field][g_len[g_field]++] = (char)c;
            SetPort(g_win); draw_field(g_name); draw_field(g_pass);
        } else if (e.what == 1) {
            void* hit = 0; short part = FindWindow(e.where, &hit);
            if (hit == g_win && part == 3) {
                Point lp = e.where; SetPort(g_win); GlobalToLocal(&lp);
                long c = 0; short cp = FindControl(lp, g_win, &c);
                if (cp && c == g_button && TrackControl(c, lp, 0)) go = 1;
                else for (int f = 0; f < 2; f++) { int idx = f ? g_pass : g_name; const Rect* r = &g_item[idx].r; if (lp.h >= r->left && lp.h < r->right && lp.v >= r->top && lp.v < r->bottom) { g_field = f; draw_field(g_name); draw_field(g_pass); } }
            }
        } else if (e.what == 6 && (void*)e.message == g_win) { BeginUpdate(g_win); draw_all(); EndUpdate(g_win); }
        if (go && !g_shake) {
            if (try_login()) { ok = 1; break; }
            g_failed = 1; SysBeep(1); g_field = 1; g_shake = kShakeSteps;
            Rect all = { 0, 0, (short)(b.bottom - b.top), (short)(b.right - b.left) }; InvalRect(&all);
        }
    }
    DisposeControl(g_button);
    DisposeWindow(g_win);                                                    /* dismissed */
    LZExit(ok ? 0 : 1);
}
