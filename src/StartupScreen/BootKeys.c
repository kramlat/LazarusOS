/*
 * BootKeys.c - startup keys
 *
 * The kernel reads the keyboard controller directly during stage 2 of the startup, long before the Event Manager
 * or the PS/2 driver exist, and follows which modifier keys are down (a held key repeats its make code, so a key
 * that is still down keeps showing up). The system looks at them where they matter:
 *
 *   Shift held while stage 2 runs        - Extensions Off, the emergency boot: no INIT, GBLY, appe, cdev or APPC is
 *                                          loaded or opened ("Extensions Off" shows on the startup card).
 *   Alt + Windows held as the Finder starts - rebuild the Desktop file.
 *
 * (USB keyboards that the firmware does not present as PS/2 are not seen here yet.) */
#include <stdint.h>
#include "StartupScreen/BootKeys.h"
#include <stdbool.h>

static inline uint8_t kb_in(uint16_t port) { uint8_t v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port)); return v; }

static bool g_shift, g_alt, g_win, g_ext;
static bool g_extOff, g_latched, g_altAtFinder;

/* Drain the controller's output buffer and keep the modifier state. */
void BootKeys_Poll(void) {
    for (int guard = 0; guard < 32; guard++) {
        uint8_t st = kb_in(0x64);
        if (!(st & 1)) break;
        uint8_t c = kb_in(0x60);
        if (st & 0x20) continue;                       /* a mouse byte */
        if (c == 0xE0) { g_ext = true; continue; }
        bool down = !(c & 0x80); uint8_t k = c & 0x7F;
        if (!g_ext && (k == 0x2A || k == 0x36)) g_shift = down;
        else if (k == 0x38) g_alt = down;               /* left or (extended) right Alt */
        else if (g_ext && (k == 0x5B || k == 0x5C)) g_win = down;
        g_ext = false;
    }
}

/* Called as the extensions would load: if Shift is down now, Extensions Off for this boot. */
void BootKeys_LatchExtensions(void) {
    BootKeys_Poll();
    g_extOff = g_extOff || g_shift;                /* sticky: the display driver asks this early, long before the extensions load */
    g_latched = true;
}

bool BootKeys_ExtensionsOff(void) { return g_extOff; }

/* Alt + Windows, sampled as the Finder starts. */
bool BootKeys_RebuildDesktopHeld(void) { BootKeys_Poll(); g_altAtFinder = g_alt; return g_alt && g_win; }

/* Alt (Option) as the Finder started: it skips reopening the windows that were open at the last shut down. */
bool BootKeys_OptionAtFinderStart(void) { return g_altAtFinder; }
