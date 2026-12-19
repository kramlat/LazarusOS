/* diaglog.c - a memory of the driver log, kept for the debug report: serial_puts hands every line to DiagLog_Tap, the driver lines
 * ([XHCI], [HDA], [PCI]) are kept, and DiagLog_Flush puts them in the firmware's NVRAM (the loader writes \LZDEBUG.TXT from there on the next
 * boot) and in a file named "debug" in the boot volume. */
#include "SystemTypes.h"
#include "Platform/x86_64/diaglog.h"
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
    if (strncmp(s, "[XHCI]", 6) && strncmp(s, "[HDA]", 5) && strncmp(s, "[PCI]", 5) && strncmp(s, "[APIC]", 6) && strncmp(s, "[ACPI]", 6) && strncmp(s, "[VK]", 4) && strncmp(s, "[GPU]", 5) && strncmp(s, "WATCHDOG", 8)) return;
    g_inTap = 1;
    for (int i = 0; s[i] && g_allLen < ALLMAX - 2 && s[i] != '\n'; i++) g_all[g_allLen++] = s[i];   /* the whole log, for the file */
    if (g_allLen < ALLMAX - 1) { g_all[g_allLen++] = '\n'; g_dirty = 1; }
    char* d = g_npin < PIN ? g_pin[g_npin++] : g_tail[g_ntail++ % TAIL];
    int n = 0; while (s[n] && s[n] != '\n' && n < LEN - 1) { d[n] = s[n]; n++; } d[n] = 0;
    g_inTap = 0;
}

/* The log to a file named "debug" (TEXT, creator ttxt) in the root of the boot volume, so a machine with no serial port and no input can be
 * read afterwards from another computer. From the main loop only (never from the tap): at most every 6 s, only when something is new. */
#include "FS/vfs.h"
#include "LoaderServices.h"
#include "Platform/x86_64/crash.h"
static FileID g_fileId; static int g_busy;
static void flush_out(void) {
    FileID id = g_fileId;
    g_busy = 1;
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
    g_fileId = id;
    g_busy = 0;
}
void DiagLog_Flush(unsigned ticks) {
    static unsigned last;
    if (g_busy || !g_dirty || ticks < 600 || ticks - last < 360) return;
    last = ticks;
    flush_out();
}
/* Before a driver step that can hang the machine or leave the screen dark: the log as it is, now, whatever the time. */
void DiagLog_FlushNow(void) { if (!g_busy && g_dirty) flush_out(); }
