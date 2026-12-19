/*
 * QDVulkan.h - QuickDraw's pixels on Vulkan (stage 2 of QuickDraw on Vulkan)
 *
 * A 32-bit GWorld's pixels are a Vulkan image (linear B8G8R8A8, the byte order of QuickDraw's 32-bit pixels on this machine), mapped
 * so every existing QuickDraw routine keeps drawing into it directly. The screen (the desktop surface or the firmware framebuffer) is
 * a Vulkan image too, imported in place with VK_EXT_external_memory_host. CopyBits between them - the double-buffering step, a window's
 * offscreen GWorld onto the screen - is then a vkCmdCopyImage (or vkCmdBlitImage when it scales) instead of a CPU loop, which is the
 * part a GPU device takes over. Everything else, and any case this does not cover, stays on the CPU path unchanged.
 */
#ifndef QD_VULKAN_H
#define QD_VULKAN_H

#include "SystemTypes.h"
#include "QuickDraw/QuickDraw.h"

/* Pixels for a 32-bit GWorld as a Vulkan image; NULL when Vulkan is not available (the caller then uses NewPtr as before). */
Ptr QDVK_NewPixels(SInt16 width, SInt16 height, SInt16 *rowBytes);

/* Releases pixels made by QDVK_NewPixels; false when `base` is not one of them (the caller disposes it itself). */
Boolean QDVK_DisposePixels(Ptr base);

/* CopyBits, srcCopy, 32-bit to 32-bit, no mask, rectangles already clipped: done on Vulkan when both pixel maps lie inside Vulkan
 * images (a GWorld, or the screen) and the two are different images. False: not handled, the caller copies on the CPU. */
Boolean QDVK_CopyBits32(const BitMap *srcBits, const BitMap *dstBits, const Rect *srcRect, const Rect *dstRect,
                        SInt16 srcRowBytes, SInt16 dstRowBytes);

typedef struct { SInt32 left, top, right, bottom; } QDVKRect;      /* in pixels from a base address */

/* Rectangles filled with one 32-bit pixel value (solid fills, and the rows of solid ovals, round rectangles and lines): one render
 * pass and one vkCmdClearAttachments when the pixels at `base` (rowBytes apart) lie inside a Vulkan image. The pixel's four bytes
 * land in memory exactly as the CPU path writes them. False: not handled (nothing was drawn, or the caller may redraw on the CPU:
 * every fill here is idempotent). */
Boolean QDVK_FillRects32(Ptr base, SInt16 rowBytes, const QDVKRect *rects, UInt32 count, UInt32 pixel);

/* A rectangle filled with an 8x8 tile of pixels (a QuickDraw pattern, already in phase: tile[j * 8 + i] is the pixel at
 * left + i, top + j): the tile is copied into place and then doubled across and down with vkCmdCopyImage. */
Boolean QDVK_PatternRect32(Ptr base, SInt16 rowBytes, SInt32 left, SInt32 top, SInt32 right, SInt32 bottom, const UInt32 tile[64]);

/* Brushes (stage 5): QuickDraw's pen and fills as a graphics pipeline running the brush shaders (src/QuickDraw/shaders). The transfer
 * mode picks the pipeline's logic op; the pattern and colours are push constants. */
typedef enum { QDVK_COPY, QDVK_XOR, QDVK_OR, QDVK_BIC, QDVK_OP_COUNT } QDVKOp;    /* BIC: destination AND NOT source */
typedef struct {
    UInt32 fg, bg;                  /* pixel values */
    UInt8 pattern[8];               /* used when usePattern: bit set = fg, clear = bg, in phase with QuickDraw coordinates */
    Boolean usePattern, negate;     /* negate: the not- copy modes */
} QDVKBrush;

/* Each rectangle drawn with the brush, in order, one draw per rectangle (so overlapping XOR stamps behave as the CPU loop's do).
 * qdx, qdy: the QuickDraw coordinate of the pixel at `base`, for the pattern's phase. False: not handled. */
Boolean QDVK_BrushRects32(Ptr base, SInt16 rowBytes, SInt32 qdx, SInt32 qdy, const QDVKRect *rects, UInt32 count,
                          const QDVKBrush *brush, QDVKOp op);

/* The compositor (stage 6). A layer is a rectangle of 32-bit pixels placed on a destination (the screen, or any 32-bit pixels):
 * opaque xRGB (QuickDraw's pixels, whose fourth byte means nothing) or premultiplied ARGB, with an opacity for the whole layer.
 * Only damaged rectangles are composited, source-over; an opaque layer at full opacity is a plain copy. */
typedef struct {
    Ptr pixels;                     /* the layer's top-left pixel */
    SInt16 rowBytes;
    SInt32 width, height;
    SInt32 h, v;                    /* where that pixel lies on the destination */
    UInt8 opacity;                  /* 255: opaque */
    Boolean alpha;                  /* the pixels carry premultiplied alpha */
} QDVKLayer;

/* Composites `layer` onto the dstWidth x dstHeight pixels at dstBase within the damage rectangles (destination pixels, at most 256):
 * on Vulkan when both lie in Vulkan images, else on the CPU with the same arithmetic, so the bytes are the same either way.
 * False only for bad arguments. */
Boolean QDVK_Composite(Ptr dstBase, SInt16 dstRowBytes, SInt32 dstWidth, SInt32 dstHeight, const QDVKLayer *layer, const QDVKRect *damage,
                       UInt32 count);

/* Presenting (with the Compositing Extension): what QuickDraw drew on the screen - the main screen's part of the desktop surface - goes
 * to the display, and the outlines go over it there, never into the surface, so taking one away leaves nothing behind. */
typedef enum { kQDVKPathAuto, kQDVKPathCPU, kQDVKPathVulkan } QDVKPath;
typedef struct {
    Ptr surface;                    /* the screen QuickDraw draws into: the main screen's top-left pixel */
    UInt32 surfacePitch;
    Ptr display;                    /* what the monitor shows (a scanout, or the firmware framebuffer) */
    UInt32 displayPitch;
    UInt32 width, height;           /* the main screen */
    QDVKPath path;                  /* Auto, except to compare the two ways */
} QDVKPresent;

/* True when the extension put the surface and the outlines on the display; false without it (the caller copies the surface itself). */
Boolean QDVK_Present(const QDVKPresent *present);

/* An outline over the screen (screen coordinates): shown if it is not, taken away if it is - the way an XOR frame behaves when drawn
 * twice, which is what callers drew before. The extension draws it translucent, at the next present. False: no extension (or no room):
 * the caller draws its XOR frame instead. */
Boolean QDVK_ToggleOutline(const Rect *r);

/* A piece of the top layer - the menu bar, or an open menu - as the Menu Manager keeps it: where it is (bounds, with its drop shadow),
 * its body (the rest of bounds is the shadow, down the right and bottom), and what lies under it (bounds' pixels, underPitch pixels
 * apart: a menu's save-under, or for the menu bar the desktop's own backdrop). Its own pixels are in the screen. */
typedef struct { Rect bounds, body; const UInt32 *under; UInt32 underPitch; } QDVKMenuLayer;

/* The screen as seen from above (screen coordinates), for the extension: each visible window's frame, front to back (for the
 * shadows); the top layer, bottom to top; and what no window shadow may fall on (the menu bar, the control strip). The Window Manager
 * sends it every tick; without the extension it goes nowhere. At most 32 frames, 16 menus and 16 covers. */
void QDVK_SetScene(const Rect *frames, UInt32 frameCount, const QDVKMenuLayer *menus, UInt32 menuCount, const Rect *covers,
                   UInt32 coverCount);

/* Run once at startup: the same QuickDraw drawing (fills, patterns, inversions, ovals, round rectangles, arcs, thick XOR lines, OR,
 * BIC and not-copy lines) into two GWorlds, once on Vulkan and once on the CPU loops, then an opaque and a translucent layer
 * composited over each the same two ways; compared pixel for pixel; logs [VK]. */
void QDVK_SelfTest(void);

#endif /* QD_VULKAN_H */
