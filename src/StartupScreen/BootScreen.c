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
#include "LoaderServices.h"
#include "BootCard.h"

extern void* framebuffer;
extern uint32_t fb_width, fb_height, fb_pitch;
extern uint32_t pack_color(uint8_t r, uint8_t g, uint8_t b);
extern void hal_framebuffer_present(void);
extern const LoaderServices* g_loader_services;

static int g_active;
extern void BootKeys_Poll(void);

static void card_fb(BootCardFB* f) {
    f->fb = (uint8_t*)framebuffer; f->pitch = fb_pitch; f->w = fb_width; f->h = fb_height; f->pack = pack_color;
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
    BootCardFB f; card_fb(&f);
    bc_progress(&f, percent);
    hal_framebuffer_present();
}

/* "Extensions Off" between the caption and the progress bar. */
void BootScreen_ExtensionsOff(void) {
    if (!g_active) return;
    BootCardFB f; card_fb(&f);
    int x0, y0; bc_origin(&f, &x0, &y0);
    bc_text(&f, x0 + 14, y0 + 229, "Extensions Off", f.pack(0, 0, 0));
    hal_framebuffer_present();
}
