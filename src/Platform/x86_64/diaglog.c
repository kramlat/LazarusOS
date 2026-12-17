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
#define ALLMAX 32768
static char g_all[ALLMAX]; static int g_allLen, g_dirty;

void DiagLog_Tap(const char* s) {
    if (g_inTap || !s) return;
    if (strncmp(s, "[XHCI]", 6) && strncmp(s, "[HDA]", 5) && strncmp(s, "[PCI]", 5) && strncmp(s, "WATCHDOG", 8)) return;
    g_inTap = 1;
    for (int i = 0; s[i] && g_allLen < ALLMAX - 2 && s[i] != '\n'; i++) g_all[g_allLen++] = s[i];   /* the whole log, for the file */
    if (g_allLen < ALLMAX - 1) { g_all[g_allLen++] = '\n'; g_dirty = 1; }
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

/* The log to a file named "debug" (TEXT, creator ttxt) in the root of the boot volume, so a machine with no serial port and no input can be
 * read afterwards from another computer. From the main loop only (never from the tap): at most every 6 s, only when something is new. */
#include "FS/vfs.h"
#include "LoaderServices.h"
#include "Platform/x86_64/crash.h"
void DiagLog_Flush(unsigned ticks) {
    static unsigned last; static FileID id; static int busy;
    if (busy || !g_dirty || ticks < 600 || ticks - last < 360) return;
    busy = 1; last = ticks;
    if (g_loader_services && g_loader_services->size >= sizeof(LoaderServices) && g_loader_services->version >= 7 && g_loader_services->debug_store) {
        /* machines that boot with no way to mount the volume: the log goes to the firmware's NVRAM, and the loader writes it to the
         * EFI System Partition on the next boot. NVRAM is small: keep the start (what was found) and the end (what is happening). */
        static char out[8192]; int n = g_allLen;
        if (n <= 8000) memcpy(out, g_all, (size_t)n);
        else { memcpy(out, g_all, 4800); memcpy(out + 4800, "\n[... middle of the log left out ...]\n", 38); memcpy(out + 4838, g_all + n - 3100, 3100); n = 4838 + 3100; }
        g_loader_services->debug_store(out, (uint32_t)n);
    }
    VRefNum bv = VFS_GetBootVRef(); VFSFile* f = 0;
    if (!id) { CatEntry e; if (VFS_Lookup(bv, 2, "debug", &e)) id = e.id; else VFS_CreateFile(bv, 2, "debug", 0x54455854, 0x74747874, &id); }
    if (id) f = VFS_OpenFile(bv, id, false);
    if (f) {
        int n = g_allLen; g_dirty = 0; uint32_t w = 0;
        VFS_SetFileSize(f, 0); VFS_SeekFile(f, 0); VFS_WriteFile(f, g_all, (uint32_t)n, &w); VFS_CloseFile(f);
    }
    busy = 0;
}
