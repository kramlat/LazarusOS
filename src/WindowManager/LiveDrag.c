/*
 * LiveDrag.c - moving a window live: the window itself follows the mouse, not an outline
 *
 * Off-screen drawing at work. When a drag starts the window's pixels are copied into an off-screen image; the window is
 * taken out of the way (marked not visible, the desktop and the windows behind it repainted) and the whole screen is
 * copied into a second off-screen image - the backdrop, the screen as it is without this window. A step of the drag is
 * then: put the backdrop back under the window's last place, and copy the window image to its new place. No QuickDraw, no
 * regions, no update events while the mouse moves; the window is real again (moved, visible) only when the button is
 * released, and by then the pixels on the screen are already right.
 *
 * The two images are page-pool memory (MemoryMgr/PhysicalPages), not heap: a screen's worth is more than a heap zone has.
 */
#include "SystemTypes.h"
#include "WindowManager/WindowManager.h"
#include "WindowManager/WindowManagerInternal.h"
#include "QuickDraw/QuickDraw.h"
#include "MemoryMgr/PhysicalPages.h"
#include <string.h>

extern void* framebuffer;
extern uint32_t desk_width, desk_height, fb_pitch;
extern void MemoryPool_Ensure(void);
extern void DrawDesktop(void);
extern void PaintBehind(WindowPtr startWindow, RgnHandle clobberedRgn);
extern void CalcVis(WindowPtr window);
extern QDGlobals qd;
extern void WM_ComposeResizeImage(WindowPtr w, const uint32_t* old, int ow, int oh, uint32_t* out, int nw, int nh);

static struct {
    Boolean   on;
    WindowPtr w;
    uint32_t* back;  uint64_t backPA;  size_t backPages;     /* the screen without the window */
    uint32_t* img;   uint64_t imgPA;   size_t imgPages;      /* the window as it looked */
    int       iw, ih;                                        /* the window image's size */
    Rect      last;                                          /* where the window was last drawn */
    uint32_t* cmp;   uint64_t cmpPA;   size_t cmpPages;      /* a resize composes the window at its new size here */
} L;

static int Stride(void) { return (int)(fb_pitch / 4); }

/* the desktop and the windows behind, painted into a rectangle, and only into it */
typedef void (*DeskHookProc)(RgnHandle rgn);
extern DeskHookProc g_deskHook;                              /* the Finder's desktop painter (sys71_stubs.c) */
static void RepaintBehind(const Rect* r) {
    RgnHandle rgn = NewRgn();
    if (!rgn) return;
    RectRgn(rgn, r);
    if (g_deskHook) g_deskHook(rgn);                         /* the pattern and the desktop's icons, inside the rectangle */
    PaintBehind(FrontWindow(), rgn);                         /* then every window behind this one */
    DisposeRgn(rgn);
}

Boolean LiveDrag_Begin(WindowPtr w) {
    if (L.on || !w || !w->strucRgn || !*w->strucRgn || !framebuffer) return false;
    MemoryPool_Ensure();
    if (!PhysPages_IsReady()) return false;

    Rect f = (*w->strucRgn)->rgnBBox;
    int iw = f.right - f.left, ih = f.bottom - f.top;
    if (iw <= 0 || ih <= 0 || iw > (int)desk_width || ih > (int)desk_height) return false;

    L.backPages = ((size_t)desk_width * desk_height * 4 + 4095) / 4096;
    L.imgPages  = ((size_t)iw * ih * 4 + 4095) / 4096;
    L.backPA = PhysPages_AllocRaw(L.backPages);
    L.imgPA  = L.backPA ? PhysPages_AllocRaw(L.imgPages) : 0;
    if (!L.backPA || !L.imgPA) {
        if (L.backPA) PhysPages_Free(L.backPA, L.backPages);
        memset(&L, 0, sizeof L);
        return false;
    }
    L.back = (uint32_t*)(uintptr_t)L.backPA;                 /* the pool is identity mapped: the address is a pointer */
    L.img  = (uint32_t*)(uintptr_t)L.imgPA;
    L.iw = iw; L.ih = ih;

    /* 1. the window, as it is on the screen now (a part off the screen stays black) */
    uint32_t* fb = (uint32_t*)framebuffer;
    for (int y = 0; y < ih; y++) {
        int sy = f.top + y;
        for (int x = 0; x < iw; x++) {
            int sx = f.left + x;
            L.img[y * iw + x] = (sx >= 0 && sy >= 0 && sx < (int)desk_width && sy < (int)desk_height) ? fb[sy * Stride() + sx] : 0xFF000000u;
        }
    }

    /* 2. the window out of the way: not visible, and what was under it painted back - inside its rectangle only, so
     * everything else on the screen (the menu bar, the Control Strip, the desktop's icons) is untouched */
    w->visible = false;
    RepaintBehind(&f);

    /* 3. the screen as it is now, whole: the backdrop */
    for (uint32_t y = 0; y < desk_height; y++) memcpy(L.back + (size_t)y * desk_width, fb + (size_t)y * Stride(), desk_width * 4);

    L.w = w; L.last = f; L.on = true;
    return true;
}

static void RestoreBackdrop(const Rect* r) {
    uint32_t* fb = (uint32_t*)framebuffer;
    int x0 = r->left < 0 ? 0 : r->left, x1 = r->right > (int)desk_width ? (int)desk_width : r->right;
    int y0 = r->top < 0 ? 0 : r->top,  y1 = r->bottom > (int)desk_height ? (int)desk_height : r->bottom;
    if (x1 <= x0) return;
    for (int y = y0; y < y1; y++) memcpy(fb + (size_t)y * Stride() + x0, L.back + (size_t)y * desk_width + x0, (size_t)(x1 - x0) * 4);
}

/* One step: the backdrop back under the last place, the window image at the new one. */
void LiveDrag_Move(short left, short top) {
    if (!L.on) return;
    RestoreBackdrop(&L.last);
    uint32_t* fb = (uint32_t*)framebuffer;
    for (int y = 0; y < L.ih; y++) {
        int sy = top + y;
        if (sy < 0 || sy >= (int)desk_height) continue;
        int x0 = left < 0 ? -left : 0;
        int x1 = (left + L.iw > (int)desk_width) ? (int)desk_width - left : L.iw;
        if (x1 <= x0) continue;
        memcpy(fb + (size_t)sy * Stride() + left + x0, L.img + (size_t)y * L.iw + x0, (size_t)(x1 - x0) * 4);
    }
    L.last.left = left; L.last.top = top; L.last.right = left + L.iw; L.last.bottom = top + L.ih;
}

/* The button is up: the window is real again, at its new place. The pixels are already right, so nothing is repainted. */
void LiveDrag_End(WindowPtr w, short left, short top) {
    if (!L.on) return;
    L.on = false;
    w->visible = true;
    MoveWindow(w, left, top, false);
    for (WindowPtr p = FrontWindow(); p; p = (WindowPtr)((WindowRecord*)p)->nextWindow) if (p->visible) CalcVis(p);   /* every visible region follows */
    PhysPages_Free(L.backPA, L.backPages);
    PhysPages_Free(L.imgPA, L.imgPages);
    memset(&L, 0, sizeof L);
}

/* ---- live resize: the same backdrop, and the window composed at each new size ---------------------------------------- */

/* One step: the window at the content/frame size (nw x nh) with its top-left where it was, drawn over the backdrop. */
void LiveDrag_Resize(short nw, short nh) {
    if (!L.on) return;
    if (!L.cmp) {
        L.cmpPages = ((size_t)desk_width * desk_height * 4 + 4095) / 4096;
        L.cmpPA = PhysPages_AllocRaw(L.cmpPages);
        if (!L.cmpPA) return;
        L.cmp = (uint32_t*)(uintptr_t)L.cmpPA;
    }
    if (nw > (int)desk_width) nw = (short)desk_width;
    if (nh > (int)desk_height) nh = (short)desk_height;
    int left = L.last.left, top = L.last.top;
    WM_ComposeResizeImage(L.w, L.img, L.iw, L.ih, L.cmp, nw, nh);
    RestoreBackdrop(&L.last);
    uint32_t* fb = (uint32_t*)framebuffer;
    for (int y = 0; y < nh; y++) {
        int sy = top + y;
        if (sy < 0 || sy >= (int)desk_height) continue;
        int x1 = (left + nw > (int)desk_width) ? (int)desk_width - left : nw;
        if (x1 <= 0) continue;
        memcpy(fb + (size_t)sy * Stride() + left, L.cmp + (size_t)y * nw, (size_t)x1 * 4);
    }
    L.last.right = left + nw; L.last.bottom = top + nh;
}

/* The button is up: the window is real again (the caller resizes it for real next). */
void LiveDrag_EndResize(WindowPtr w) {
    if (!L.on) return;
    L.on = false;
    w->visible = true;
    if (L.cmp) PhysPages_Free(L.cmpPA, L.cmpPages);
    PhysPages_Free(L.backPA, L.backPages);
    PhysPages_Free(L.imgPA, L.imgPages);
    memset(&L, 0, sizeof L);
}
