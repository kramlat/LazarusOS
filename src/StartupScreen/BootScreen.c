/*
 * BootScreen.c - stage 2 of the startup screen
 *
 * The EFI loader shows the card with "Welcome to LazarusOS" (stage 1) while it finds the System and
 * loads the kernel. Here the kernel redraws the same card - same frame, same smiling sun (PICT -16506,
 * handed over by the loader) - with "LazarusOS is starting..." and a progress bar that advances as the
 * system initializes. Both stages use one renderer, include/BootCard.h, so they are the same picture.
 *
 * Nothing here needs the Toolbox: it runs from the first moments of kernel start, before the Memory
 * Manager or QuickDraw exist. The desktop paints over it when the Finder starts. */
#include <stdint.h>
#include "StartupScreen/BootKeys.h"
#include "StartupScreen/BootScreen.h"
#include "rom/rom_main.h"
#include "LoaderServices.h"
#include "BootCard.h"
#include "Platform/x86_64/hal_boot.h"
#include "Platform/x86_64/crash.h"
#include "main.h"
#include "Appearance/Appearance.h"
#include "PatternMgr/pattern_manager.h"



static int g_active, g_percent, g_extOff;


static void card_fb(BootCardFB* f) {
    f->fb = (uint8_t*)framebuffer; f->pitch = fb_pitch; f->w = fb_width; f->h = fb_height; f->pack = pack_color;
    /* the progress bar is drawn in the chosen Appearance variation: the periwinkle of the default look, turned to its hue */

    f->fillRGB = Appearance_Accent(0xFF9D99D6u) & 0xFFFFFFu;
    f->fillHiRGB = Appearance_Accent(0xFFC4C1EAu) & 0xFFFFFFu;
}

void BootScreen_Show(void) {
    if (!framebuffer || !fb_width || !fb_height) return;
    BootCardFB f; card_fb(&f);
    const uint8_t* pict = 0; uint32_t pictSize = 0;
    if (g_loader_services && g_loader_services->size >= sizeof(LoaderServices)) {
        pict = g_loader_services->startup_pict; pictSize = g_loader_services->startup_pict_size;
    }
    bc_checker(&f);
    bc_card(&f, pict, pictSize, "LazarusOS is starting...", 0, 0);
    hal_framebuffer_present();
    g_active = 1;
}

/* percent 0..100: moves the progress bar. */
void BootScreen_Progress(int percent) {
    if (!g_active) return;
    BootKeys_Poll();                                   /* keep track of the held keys while stage 2 runs */
    g_percent = percent;
    BootCardFB f; card_fb(&f);
    bc_progress(&f, percent);
    hal_framebuffer_present();
}

/* "Extensions Off" between the caption and the progress bar. */
void BootScreen_ExtensionsOff(void) {
    g_extOff = 1;
    if (!g_active) return;
    BootCardFB f; card_fb(&f);
    int x0, y0; bc_origin(&f, &x0, &y0);
    bc_text(&f, x0 + 14, y0 + 229, "Extensions Off", f.pack(0, 0, 0));
    hal_framebuffer_present();
}

/* ShowInitIcon: the extension icon row along the bottom-left of the startup screen. 32x32 ARGB icons start
 * at left+8, bottom-40 and each advancing call moves 40 px right, wrapping to the row above when the
 * right edge (minus 8) is reached. moveX false redraws in place. */
static int g_iconH = 8, g_iconV = -1;

void BootScreen_ShowInitIcon(const uint32_t* argb32, int moveX) {
    if (!g_active || !argb32) return;
    if (g_iconV < 0) g_iconV = (int)fb_height - 40;
    if (g_iconH + 32 > (int)fb_width - 8) { g_iconH = 8; g_iconV -= 40; }
    BootCardFB f; card_fb(&f);
    for (int y = 0; y < 32; y++) {
        int Y = g_iconV + y; if (Y < 0 || Y >= (int)fb_height) continue;
        uint32_t* row = (uint32_t*)((uint8_t*)f.fb + (uint64_t)Y * f.pitch);
        for (int x = 0; x < 32; x++) {
            uint32_t p = argb32[y * 32 + x]; unsigned a = p >> 24; if (!a) continue;
            int X = g_iconH + x; if (X >= (int)fb_width) continue;
            unsigned r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
            if (a < 255) {                                  /* blend over what is there (the checkerboard) */
                uint32_t d = row[X];
                uint32_t bg = f.pack(0, 0, 0), wh = f.pack(255, 255, 255);
                unsigned base = (d == wh) ? 255 : (d == bg ? 0 : 128);
                r = (r * a + base * (255 - a)) / 255; g = (g * a + base * (255 - a)) / 255; b = (b * a + base * (255 - a)) / 255;
            }
            row[X] = f.pack((uint8_t)r, (uint8_t)g, (uint8_t)b);
        }
    }
    if (moveX) g_iconH += 40;
    hal_framebuffer_present();
}

/* The chosen wallpaper behind the card: stage 1 (the loader) can only show the checkerboard, but once the file system and
 * parameter RAM are up the kernel loads the saved picture and redraws the whole screen over it - the same wallpaper the
 * desktop is about to show, so the startup screen flows into it. */
void BootScreen_ShowWallpaper(void) {

    const uint32_t* wp = 0; int w = 0, h = 0;
    if (!g_active || !PM_GetWallpaper(&wp, &w, &h)) return;
    BootCardFB f; card_fb(&f);
    for (uint32_t y = 0; y < f.h && (int)y < h; y++) {
        uint32_t* row = (uint32_t*)(f.fb + (uint64_t)y * f.pitch);
        for (uint32_t x = 0; x < f.w && (int)x < w; x++) { uint32_t c = wp[(uint64_t)y * (uint32_t)w + x]; row[x] = f.pack((c >> 16) & 255, (c >> 8) & 255, c & 255); }
    }
    const uint8_t* pict = 0; uint32_t pictSize = 0;
    if (g_loader_services && g_loader_services->size >= sizeof(LoaderServices)) { pict = g_loader_services->startup_pict; pictSize = g_loader_services->startup_pict_size; }
    bc_card(&f, pict, pictSize, "LazarusOS is starting...", 0, 0);
    bc_progress(&f, g_percent);
    if (g_extOff) { int x0, y0; bc_origin(&f, &x0, &y0); bc_text(&f, x0 + 14, y0 + 229, "Extensions Off", f.pack(0, 0, 0)); }
    g_iconH = 8; g_iconV = -1;
    hal_framebuffer_present();
}

/* The splash is done with: the card and its bar give way to the bare wallpaper (the checkerboard if there is none yet), and the
 * progress calls that follow draw nothing. Used when something must be asked before the desktop loads. */
void BootScreen_Dismiss(void) {
    if (!g_active) return;
    g_active = 0;
    BootCardFB f; card_fb(&f);
    const uint32_t* wp = 0; int w = 0, h = 0;
    if (!PM_GetWallpaper(&wp, &w, &h)) { bc_checker(&f); hal_framebuffer_present(); return; }
    for (uint32_t y = 0; y < f.h && (int)y < h; y++) {
        uint32_t* row = (uint32_t*)(f.fb + (uint64_t)y * f.pitch);
        for (uint32_t x = 0; x < f.w && (int)x < w; x++) { uint32_t c = wp[(uint64_t)y * (uint32_t)w + x]; row[x] = f.pack((c >> 16) & 255, (c >> 8) & 255, c & 255); }
    }
    hal_framebuffer_present();
}
