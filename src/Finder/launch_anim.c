/* launch_anim.c - the application launch animation (see launch_anim.h). */
#define _FILE_DEFINED
#include <string.h>
#include "SystemTypes.h"
#include "System71StdLib.h"
#include "Finder/launch_anim.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "FontManager/FontManager.h"
#include "Appearance/Appearance.h"
#include "DeskManager/DeskManagerCore.h"
#include "MenuManager/MenuBarSkin.h"
#include "MenuManager/MenuManagerCore.h"
#include "Platform/x86_64/hal_boot.h"
#include "QuickDraw/CursorManager.h"
#include "TimeManager/TimeBase.h"
#include "main.h"
#include "DeskManager/DeskManager.h"
#include "MenuManager/MenuManager.h"
#include "SystemInternal.h"
#include "QuickDraw/QDVulkan.h"


#ifndef LAUNCH_ZOOM_TICKS_PER_FRAME
#define LAUNCH_ZOOM_TICKS_PER_FRAME 1      /* 60 Hz: 14 frames plus the trail is about a quarter of a second */
#endif

static Rect g_lastIcon; static Boolean g_haveIcon;
void LaunchAnim_NoteIconRect(const Rect* r) { if (r) { g_lastIcon = *r; g_haveIcon = true; } }
const Rect* LaunchAnim_LastIconRect(void) { return g_haveIcon ? &g_lastIcon : NULL; }

/* A rectangle outline, inverted into the screen (drawing it twice erases it) - or, with the Compositing Extension, a translucent overlay
 * over the screen, toggled the same way. */
static void xor_frame(const Rect* r) {
    if (QDVK_ToggleOutline(r)) return;
    if (!framebuffer) return;
    for (int t = 0; t < 2; t++) {
        int l = r->left + t, tp = r->top + t, rt = r->right - 1 - t, b = r->bottom - 1 - t;
        if (rt <= l || b <= tp) break;
        for (int x = l; x <= rt; x++) for (int pass = 0; pass < 2; pass++) {
            int y = pass ? b : tp;
            if (x >= 0 && y >= 0 && x < (int)fb_width && y < (int)fb_height) ((uint32_t*)((uint8_t*)framebuffer + (size_t)y * fb_pitch))[x] ^= 0x00FFFFFFu;
        }
        for (int y = tp + 1; y < b; y++) for (int pass = 0; pass < 2; pass++) {
            int x = pass ? rt : l;
            if (x >= 0 && y >= 0 && x < (int)fb_width && y < (int)fb_height) ((uint32_t*)((uint8_t*)framebuffer + (size_t)y * fb_pitch))[x] ^= 0x00FFFFFFu;
        }
    }
}

static void lerp_rect(const Rect* a, const Rect* b, int num, int den, Rect* out) {
    out->left   = (short)(a->left   + (b->left   - a->left)   * num / den);
    out->top    = (short)(a->top    + (b->top    - a->top)    * num / den);
    out->right  = (short)(a->right  + (b->right  - a->right)  * num / den);
    out->bottom = (short)(a->bottom + (b->bottom - a->bottom) * num / den);
}

void LaunchAnim_Begin(const Rect* from, const char* name) {
    if (!name || !framebuffer) return;
    GrafPtr keep; GetPort(&keep); QD_SetScreenPort();
    HideCursor();                                  /* the squares are inverted into the screen: no cursor over them */
    UpdateCursorDisplay();                         /* and the arrow already on the screen is taken off it now: ShowCursor later forgets what was under it */

    /* the empty menu bar with the application's name centred on it */
    Rect bar; SetRect(&bar, 0, 0, (short)qd.screenBits.bounds.right, 20);
    ClipRect(&bar);                                /* the screen port's clip may exclude the bar: set it as DrawMenuBar does */
    MenuBar_PaintBackground(&bar);
    TextFont(0); TextSize(12); TextFace(bold); ForeColor(blackColor);
    short w = TextWidth(name, 0, (short)strlen(name));
    MoveTo((short)(((int)qd.screenBits.bounds.right - w) / 2), 14);
    DrawText(name, 0, (short)strlen(name));
    TextFace(0);
    ClipRect(&qd.screenBits.bounds);

    /* zooming squares: a few outlines trailing each other from the icon out to the middle of the screen */
    int W = (int)qd.screenBits.bounds.right, H = (int)qd.screenBits.bounds.bottom;
    Rect start, end;
    if (from) start = *from; else SetRect(&start, (short)(W / 2 - 16), (short)(H / 2 - 16), (short)(W / 2 + 16), (short)(H / 2 + 16));
    SetRect(&end, (short)(W / 2 - 200), (short)(H / 2 - 150), (short)(W / 2 + 200), (short)(H / 2 + 150));
    const int steps = 14, trail = 3;
    Rect shown[16];
    for (int i = 0; i <= steps + trail; i++) {
        if (i <= steps) {                                              /* ease-out: fast at first, slowing into the window */
            int e = i * (2 * steps - i) / steps;
            lerp_rect(&start, &end, e, steps, &shown[i % 16]); xor_frame(&shown[i % 16]);
        }
        if (i - trail >= 0 && i - trail <= steps) xor_frame(&shown[(i - trail) % 16]);          /* erase the oldest */
        hal_framebuffer_present();
        { uint32_t t = TickCount(); while (TickCount() - t < LAUNCH_ZOOM_TICKS_PER_FRAME) SystemTask(); }
    }
    SetPort(keep);

    /* the cursor is a watch until the application has finished loading */
    ShowCursor();
    SetWatchCursor();
    UpdateCursorDisplay();
}

void LaunchAnim_End(void) {
    DrawMenuBar();                                  /* the application's menus (or the Finder's) come back */
    InitCursor();                                   /* the arrow again: loading is done */
    UpdateCursorDisplay();
}
