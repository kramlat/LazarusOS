/*
 * WindowLayers.c - a window's offscreen buffer as its retained layer
 *
 * A window draws into its offscreen GWorld always, not only during an update: its port points there from NewWindow on, and its
 * content-local buffer keeps everything the window drew, whatever covers it on the screen. What it draws reaches the screen three ways:
 *
 *   - EndUpdate puts the update on the screen (what of it is visible), as before (WM_BackingEndUpdate);
 *   - WM_FlushWindows, every tick, puts on the screen what a window drew outside an update. It compares the buffer with its snapshot
 *     (the buffer as it was last put on the screen), so every way of drawing is caught, and only what changed is copied - nothing that
 *     the screen port drew over the window (a menu, the control strip) is painted over unless the window really drew there;
 *   - when a window is uncovered or moved, PaintOne puts back what the buffer holds (WM_BackingPaint) instead of asking the
 *     application to draw it all again. Only the part the buffer has never held (outside backingValid) becomes an update.
 *
 * Coordinates: regions passed in are global, like the window's own; backingValid is content-local (the buffer's own pixels), so it
 * does not move with the window.
 */
#include "SystemTypes.h"
#include "rom/rom_main.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDraw/QuickDrawInternal.h"
#include "QuickDraw/ColorQuickDraw.h"
#include "QuickDraw/QDVulkan.h"
#include "QuickDraw/Regions.h"
#include "WindowManager/WindowManager.h"
#include "WindowManager/WindowManagerInternal.h"
#include "MemoryMgr/MemoryManager.h"
#include "TimeManager/TimeBase.h"
#include "main.h"
#include "MenuManager/MenuManagerCore.h"
#include "QuickDraw/QuickDrawPlatform.h"
#include "ControlPanels/ControlStrip.h"
#include <string.h>

static PixMapPtr backing_pixels(WindowPtr w) {
    if (!w || !w->offscreenGWorld) return NULL;
    PixMapHandle pm = GetGWorldPixMap(w->offscreenGWorld);
    if (!pm || !*pm || !(*pm)->baseAddr || (*pm)->pixelSize != 32) return NULL;
    return *pm;
}

static uint32_t buffer_bytes(PixMapPtr pm) {
    return (uint32_t)(pm->rowBytes & 0x3FFF) * (uint32_t)(pm->bounds.bottom - pm->bounds.top);
}

void WM_AttachBacking(WindowPtr w) {
    if (!w) return;
    PixMapPtr pm = backing_pixels(w);
    if (!pm) {                                                  /* no buffer: the window draws straight on the screen */
        w->port.portBits.baseAddr = (Ptr)framebuffer;
        w->port.portBits.rowBytes = (SInt16)(fb_pitch | 0x8000);
        return;
    }
    w->port.portBits.baseAddr = pm->baseAddr;
    w->port.portBits.rowBytes = (SInt16)(pm->rowBytes & 0x3FFF);
    w->backingValid = NewRgn();
    w->backingSnapshot = NewPtr(buffer_bytes(pm));
    if (w->backingSnapshot) memcpy(w->backingSnapshot, pm->baseAddr, buffer_bytes(pm));
}

void WM_DetachBacking(WindowPtr w) {
    if (!w) return;
    if (w->backingValid) DisposeRgn(w->backingValid);
    if (w->backingSnapshot) DisposePtr(w->backingSnapshot);
    w->backingValid = NULL;
    w->backingSnapshot = NULL;
    w->port.portBits.baseAddr = (Ptr)framebuffer;
    w->port.portBits.rowBytes = (SInt16)(fb_pitch | 0x8000);
}

Boolean WM_HasBacking(WindowPtr w) {
    return backing_pixels(w) && w->backingValid && w->port.portBits.baseAddr == backing_pixels(w)->baseAddr;
}

/* `global` in the buffer's own pixels: the content's top-left is portBits.bounds' (the content's global rectangle). */
static void to_local(WindowPtr w, RgnHandle global, RgnHandle local) {
    CopyRgn(global, local);
    OffsetRgn(local, (SInt16)-w->port.portBits.bounds.left, (SInt16)-w->port.portBits.bounds.top);
}

static void to_global(WindowPtr w, RgnHandle local, RgnHandle global) {
    CopyRgn(local, global);
    OffsetRgn(global, w->port.portBits.bounds.left, w->port.portBits.bounds.top);
}

/* Each rectangle of the content-local `local`, cut to the buffer, as rows of pixels: fn(row start offset, byte count). */
static void for_rows(PixMapPtr pm, RgnHandle local, void (*fn)(PixMapPtr, Ptr, uint32_t, uint32_t), Ptr arg) {
    SInt16 n = WM_RegionRectCount(local);
    uint32_t rb = (uint32_t)(pm->rowBytes & 0x3FFF);
    for (SInt16 i = 0; i < n; i++) {
        Rect r, c;
        WM_RegionGetRect(local, i, &r);
        if (!SectRect(&r, &pm->bounds, &c)) continue;
        for (SInt16 y = c.top; y < c.bottom; y++) fn(pm, arg, (uint32_t)y * rb + (uint32_t)c.left * 4u, (uint32_t)(c.right - c.left) * 4u);
    }
}

static void row_white(PixMapPtr pm, [[maybe_unused]] Ptr arg, uint32_t off, uint32_t len) { memset((uint8_t*)pm->baseAddr + off, 0xFF, len); }
/* A frameless window (kWindowRefConFrameless) has no background of its own: what its program does not draw is this colour, and the
 * pixels of it are left out when the buffer goes on the screen, so the desktop shows through. */
static uint32_t frameless_key(void) { return pack_color(255, 0, 255) & 0x00FFFFFFu; }
static void row_key(PixMapPtr pm, [[maybe_unused]] Ptr arg, uint32_t off, uint32_t len) {
    uint32_t key = frameless_key(); uint32_t* p = (uint32_t*)((uint8_t*)pm->baseAddr + off);
    for (uint32_t i = 0; i < len / 4u; i++) p[i] = key;
}
static void row_sync(PixMapPtr pm, Ptr snapshot, uint32_t off, uint32_t len) { memcpy((uint8_t*)snapshot + off, (uint8_t*)pm->baseAddr + off, len); }

/* The global `damage` (already limited to what is visible) of the window's buffer onto the screen. */
static void put_on_screen(WindowPtr w, PixMapPtr pm, RgnHandle damage) {
    const Rect* at = &w->port.portBits.bounds;
    SInt16 n = WM_RegionRectCount(damage);
    QDVKRect bands[128];
    UInt32 nb = 0;
    for (SInt16 i = 0; i < n && nb < 128; i++) {
        Rect r, c;
        WM_RegionGetRect(damage, i, &r);
        if (SectRect(&r, at, &c)) bands[nb++] = (QDVKRect){ c.left, c.top, c.right, c.bottom };
    }
    QDVKLayer layer = { pm->baseAddr, (SInt16)(pm->rowBytes & 0x3FFF), pm->bounds.right - pm->bounds.left, pm->bounds.bottom - pm->bounds.top,
                        at->left, at->top, 255, false };
    if (w->refCon == kWindowRefConFrameless) {                         /* the desktop under each band, then the pixels that are not the key colour over it */
        uint32_t key = frameless_key(), rb = (uint32_t)(pm->rowBytes & 0x3FFF);
        for (UInt32 i = 0; i < nb; i++) {
            SInt32 bw = bands[i].right - bands[i].left, bh = bands[i].bottom - bands[i].top;
            if (bw <= 0 || bh <= 0) continue;
            UInt32* under = (UInt32*)NewPtr((Size)bw * (Size)bh * 4);
            Rect rr = { (SInt16)bands[i].top, (SInt16)bands[i].left, (SInt16)bands[i].bottom, (SInt16)bands[i].right };
            Boolean have = under && QDPlatform_DesktopBackdrop(&rr, under, (UInt32)bw);
            for (SInt32 y = bands[i].top; y < bands[i].bottom; y++) {
                if (y < 0 || y >= (SInt32)desk_height) continue;
                const uint32_t* src = (const uint32_t*)((const uint8_t*)pm->baseAddr + (uint32_t)(y - at->top) * rb);
                uint32_t* dst = (uint32_t*)((uint8_t*)framebuffer + (uint32_t)y * fb_pitch);
                for (SInt32 x = bands[i].left; x < bands[i].right && x < (SInt32)desk_width; x++) {
                    if (x < 0) continue;
                    uint32_t px = src[x - at->left];
                    uint32_t rgb = px & 0x00FFFFFFu;
                    if (rgb == pack_color(255, 1, 255) && have) {              /* the outline: the system's orange, translucent, over what is behind */
                        uint32_t u = under[(size_t)(y - bands[i].top) * (size_t)bw + (size_t)(x - bands[i].left)];
                        uint32_t o = pack_color(kFramelessOutlineR, kFramelessOutlineG, kFramelessOutlineB);
                        uint32_t out = 0;
                        for (int sh = 0; sh < 24; sh += 8) {
                            uint32_t a = (o >> sh) & 0xFF, b = (u >> sh) & 0xFF;
                            out |= ((a * kFramelessOutlineAlpha + b * (255 - kFramelessOutlineAlpha)) / 255) << sh;
                        }
                        dst[x] = out | (u & 0xFF000000u);
                    }
                    else if (rgb == pack_color(255, 2, 255) && have) {         /* the halo: black, translucent */
                        uint32_t u = under[(size_t)(y - bands[i].top) * (size_t)bw + (size_t)(x - bands[i].left)];
                        uint32_t out = 0;
                        for (int sh = 0; sh < 24; sh += 8) out |= ((((u >> sh) & 0xFF) * (255 - kFramelessHaloAlpha)) / 255) << sh;
                        dst[x] = out | (u & 0xFF000000u);
                    }
                    else if (rgb != key) dst[x] = px;
                    else if (have) dst[x] = under[(size_t)(y - bands[i].top) * (size_t)bw + (size_t)(x - bands[i].left)];
                }
            }
            if (under) DisposePtr((Ptr)under);
        }
        return;
    }
    if (nb) QDVK_Composite((Ptr)framebuffer, (SInt16)fb_pitch, (SInt32)desk_width, (SInt32)desk_height, &layer, bands, nb);
}

/* BeginUpdate: the area about to be drawn (global; NULL: all the content) is erased to white in the buffer. The rest keeps what it has. */
void WM_BackingBeginUpdate(WindowPtr w, RgnHandle area) {
    PixMapPtr pm = backing_pixels(w);
    if (!pm) return;
    RgnHandle local = NewRgn();
    if (!local) return;
    if (area) to_local(w, area, local);
    else RectRgn(local, &pm->bounds);
    for_rows(pm, local, w->refCon == kWindowRefConFrameless ? row_key : row_white, NULL);
    DisposeRgn(local);
}

/* EndUpdate: what was drawn (global; NULL: all the content) goes on the screen where the window is visible, and the buffer now holds
 * it - it joins backingValid, and the snapshot takes it so the flush does not copy it again. */
void WM_BackingEndUpdate(WindowPtr w, RgnHandle area) {
    PixMapPtr pm = backing_pixels(w);
    if (!pm) return;
    RgnHandle drawn = NewRgn(), local = NewRgn();
    if (!drawn || !local) { if (drawn) DisposeRgn(drawn); if (local) DisposeRgn(local); return; }
    if (area) CopyRgn(area, drawn);
    else CopyRgn(w->contRgn, drawn);

    CalcVis(w);
    RgnHandle shown = NewRgn();
    if (shown) {
        if (w->visRgn && *w->visRgn) SectRgn(drawn, w->visRgn, shown);
        else CopyRgn(drawn, shown);
        put_on_screen(w, pm, shown);
        DisposeRgn(shown);
    }

    to_local(w, drawn, local);
    if (w->backingValid) UnionRgn(w->backingValid, local, w->backingValid);
    if (w->backingSnapshot) for_rows(pm, local, row_sync, w->backingSnapshot);
    DisposeRgn(local);
    DisposeRgn(drawn);
}

/* PaintOne: the window's content within `area` (global) is due on the screen again. What the buffer holds is put back where the
 * window is visible; the rest - which the buffer has never held - goes into `invalid` (global) for the caller to erase and turn into
 * an update. False: the window has no retained buffer (the caller does it all the old way). */
Boolean WM_BackingPaint(WindowPtr w, RgnHandle area, RgnHandle invalid) {
    PixMapPtr pm = backing_pixels(w);
    if (!pm || !w->backingValid || !area || !invalid) return false;
    RgnHandle valid = NewRgn(), shown = NewRgn();
    if (!valid || !shown) { if (valid) DisposeRgn(valid); if (shown) DisposeRgn(shown); return false; }
    to_global(w, w->backingValid, valid);
    DiffRgn(area, valid, invalid);
    SectRgn(area, valid, shown);
    CalcVis(w);
    if (w->visRgn && *w->visRgn) SectRgn(shown, w->visRgn, shown);
    if (!EmptyRgn(shown)) put_on_screen(w, pm, shown);
    DisposeRgn(shown);
    DisposeRgn(valid);
    return true;
}

/* What one window drew since its snapshot: the rectangle around every pixel that differs, copied into the snapshot and put on the
 * screen where the window is visible. */
static void flush_one(WindowPtr w, PixMapPtr pm) {
    uint32_t rb = (uint32_t)(pm->rowBytes & 0x3FFF);
    int32_t width = pm->bounds.right - pm->bounds.left, height = pm->bounds.bottom - pm->bounds.top;
    int32_t top = -1, bottom = -1, left = width, right = -1;
    const uint8_t* buf = (const uint8_t*)pm->baseAddr;
    const uint8_t* snap = (const uint8_t*)w->backingSnapshot;
    for (int32_t y = 0; y < height; y++) {
        const uint32_t* a = (const uint32_t*)(buf + (uint32_t)y * rb);
        const uint32_t* b = (const uint32_t*)(snap + (uint32_t)y * rb);
        if (memcmp(a, b, (size_t)width * 4u) == 0) continue;
        int32_t l = 0, r = width - 1;
        while (a[l] == b[l]) l++;
        while (a[r] == b[r]) r--;
        if (top < 0) top = y;
        bottom = y;
        if (l < left) left = l;
        if (r > right) right = r;
    }
    if (top < 0) return;
    for (int32_t y = top; y <= bottom; y++)
        memcpy((uint8_t*)w->backingSnapshot + (uint32_t)y * rb + (uint32_t)left * 4u, buf + (uint32_t)y * rb + (uint32_t)left * 4u,
               (size_t)(right - left + 1) * 4u);
    RgnHandle d = NewRgn();
    if (!d) return;
    SetRectRgn(d, (SInt16)(w->port.portBits.bounds.left + left), (SInt16)(w->port.portBits.bounds.top + top),
               (SInt16)(w->port.portBits.bounds.left + right + 1), (SInt16)(w->port.portBits.bounds.top + bottom + 1));
    CalcVis(w);
    if (w->visRgn && *w->visRgn) SectRgn(d, w->visRgn, d);
    if (!EmptyRgn(d)) put_on_screen(w, pm, d);
    DisposeRgn(d);
}

/* The menu bar's backdrop: the desktop under it (wallpaper or colour pattern), which a translucent menu bar shows through. Drawn
 * afresh every tick into a buffer kept for the bar's size - it is one strip of the screen. */
static UInt32* bar_backdrop(const Rect* bar) {
    static UInt32* buf;
    static UInt32 cap;
    UInt32 need = (UInt32)(bar->right - bar->left) * (UInt32)(bar->bottom - bar->top);
    if (need > cap) {
        if (buf) DisposePtr((Ptr)buf);
        buf = (UInt32*)NewPtr((Size)need * 4);
        cap = buf ? need : 0;
    }
    if (!buf || !QDPlatform_DesktopBackdrop(bar, buf, (UInt32)(bar->right - bar->left))) return NULL;
    return buf;
}

/* The screen as the compositor sees it from above (QDVK_SetScene): every visible window's frame, front to back - not a pop-up window's
 * tab, which is mostly desktop - for the shadows; the top layer, bottom to top: the menu bar (over the desktop's backdrop) and the
 * open menus (over their save-unders); and what no window shadow falls on, the menu bar and the control strip. Returns how many menus
 * are open. */
static UInt32 publish_scene(WindowManagerState* wm) {
    Rect frames[32], covers[2];
    QDVKMenuLayer menus[16];
    UInt32 nf = 0, nm = 0, nc = 0;
    for (WindowPtr w = wm->windowList; w && nf < 32; w = w->nextWindow) {
        if (!w->visible || !w->strucRgn || !*w->strucRgn || w->refCon == 0x54414254 /* 'TABT' */ || w->refCon == kWindowRefConFrameless) continue;
        frames[nf++] = (*w->strucRgn)->rgnBBox;
    }
    Rect bar;
    if (Menu_BarRect(&bar)) {
        covers[nc++] = bar;
        const UInt32* under = bar_backdrop(&bar);
        if (under) menus[nm++] = (QDVKMenuLayer){ bar, bar, under, (UInt32)(bar.right - bar.left) };
    }
    MenuLayer open[15];
    SInt16 no = Menu_OpenMenus(open, 15);
    for (SInt16 i = 0; i < no; i++) menus[nm++] = (QDVKMenuLayer){ open[i].bounds, open[i].body, open[i].under, (UInt32)(open[i].bounds.right - open[i].bounds.left) };
    if (ControlStrip_GetRect(&covers[nc])) nc++;
    QDVK_SetScene(frames, nf, menus, nm, covers, nc);
    return (UInt32)no;
}

/* Once a tick at most (the display asks before it presents): every visible window whose port was current since the last time. */
void WM_FlushWindows(void) {
    static Boolean busy;
    static UInt32 lastTick;
    WindowManagerState* wm = GetWindowManagerState();
    if (busy || !wm || !wm->windowList) return;
    UInt32 now = TickCount();
    if (now == lastTick) return;
    busy = true;
    lastTick = now;
    if (publish_scene(wm)) { busy = false; return; }                    /* a menu is open over the windows: they wait until it closes */
    GrafPtr touched[16];
    SInt16 nt = QD_TakeTouchedPorts(touched, 16);
    for (WindowPtr w = wm->windowList; w; w = w->nextWindow) {
        if (!w->visible || !w->backingSnapshot || !WM_HasBacking(w)) continue;
        Boolean hit = nt < 0;
        for (SInt16 i = 0; i < nt && !hit; i++) hit = touched[i] == &w->port;
        if (hit) flush_one(w, backing_pixels(w));
    }
    busy = false;
}
