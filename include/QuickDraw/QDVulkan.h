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

/* A rectangle filled with one 32-bit pixel value (PaintRect/FillRect/EraseRect with a solid pattern): a render pass and
 * vkCmdClearAttachments when the pixels at `base` (rowBytes apart; rectangle in pixels from base) lie inside a Vulkan image.
 * The pixel's four bytes land in memory exactly as the CPU path would write them. False: not handled. */
Boolean QDVK_FillRect32(Ptr base, SInt16 rowBytes, SInt32 left, SInt32 top, SInt32 right, SInt32 bottom, UInt32 pixel);

#endif /* QD_VULKAN_H */
