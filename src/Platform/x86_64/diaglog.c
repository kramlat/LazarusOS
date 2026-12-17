/* diaglog.c - a short memory of the driver log, and an on-screen report when the machine has no input.
 *
 * On bare metal there is often no serial port to read, and a machine with no keyboard and no mouse cannot be asked anything.
 * serial_puts hands every line to DiagLog_Tap; the driver lines ([XHCI], [HDA]) are kept, the first sixteen for good (what
 * was found at start) and the last eight as they come (what is happening now). If a few seconds after boot no USB input
 * device exists, DiagOverlay_Tick draws them over the desktop so a photograph of the screen says what the drivers saw. */
#include "SystemTypes.h"
#include "QuickDraw/QuickDraw.h"
#include "WindowManager/WindowManager.h"
#include "Platform/x86_64/diaglog.h"
#include "FontManager/FontManager.h"
#include <stdint.h>
#include <string.h>

#define PIN 16
#define TAIL 8
#define LEN 100
static char g_pin[PIN][LEN]; static int g_npin;
static char g_tail[TAIL][LEN]; static int g_ntail;                   /* total lines seen after the pinned ones */
static int g_inTap;

void DiagLog_Tap(const char* s) {
    if (g_inTap || !s) return;
    if (strncmp(s, "[XHCI]", 6) && strncmp(s, "[HDA]", 5) && strncmp(s, "WATCHDOG", 8)) return;
    g_inTap = 1;
    char* d = g_npin < PIN ? g_pin[g_npin++] : g_tail[g_ntail++ % TAIL];
    int n = 0; while (s[n] && s[n] != '\n' && n < LEN - 1) { d[n] = s[n]; n++; } d[n] = 0;
    g_inTap = 0;
}

static void line(short x, short y, const char* t) {
    unsigned char p[LEN + 1]; int n = 0; while (t[n] && n < LEN) { p[n + 1] = (unsigned char)t[n]; n++; } p[0] = (unsigned char)n;
    /* black outline, then white text: legible over any desktop without needing a backing box */
    ForeColor(33);
    for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) if (dx || dy) { MoveTo((short)(x + dx), (short)(y + dy)); DrawString((ConstStr255Param)p); }
    ForeColor(30); MoveTo(x, y); DrawString((ConstStr255Param)p);
}

void DiagOverlay_Tick(int inputPresent, unsigned ticks) {
    static unsigned lastDraw; static int gaveUp;
    if (inputPresent || gaveUp) return;
    if (ticks < 480 || ticks - lastDraw < 180) return;               /* from 8 s after boot, refreshed every 3 s */
    lastDraw = ticks;
    GrafPtr wp; GetWMgrPort(&wp); if (!wp) return;
    GrafPtr save; GetPort(&save); SetPort(wp);
    int tail = g_ntail < TAIL ? g_ntail : TAIL;
    PenNormal();
    TextFont(3); TextSize(9); TextFace(0);
    short y = 36;
    line(10, y, "No USB keyboard or mouse was found. What the drivers saw:"); y += 11;
    for (int i = 0; i < g_npin; i++) { line(10, y, g_pin[i]); y += 11; }
    if (g_ntail) { line(10, y, "..."); y += 11; for (int i = 0; i < tail; i++) { line(10, y, g_tail[(g_ntail > TAIL ? g_ntail - TAIL + i : i) % TAIL]); y += 11; } }
    SetPort(save);
}
