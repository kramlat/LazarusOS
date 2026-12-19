/*
 * QDBrush.h - the push constants of QuickDraw's brush shaders (src/QuickDraw/shaders/brush.glsl), as C sees them
 *
 * A brush is what QuickDraw's pen or a fill draws with: a rectangle in the target image, the pattern in phase with QuickDraw
 * coordinates, two pixel values and how to use them. The member offsets are the ones the shader declares (0, 16, 24, 32, 40, 44, 48).
 * A layer (composite.glsl) is what the compositor draws over the screen: a damaged rectangle, where the layer lies, its opacity.
 */
#ifndef QD_BRUSH_H
#define QD_BRUSH_H

#include <stdint.h>

enum { QDBRUSH_PATTERN = 1u, QDBRUSH_INVERT = 2u };

typedef struct {
    int32_t rect[4];        /* left, top, right, bottom: pixels of the target image */
    int32_t target[2];      /* the target image's width and height */
    int32_t origin[2];      /* QuickDraw coordinate of the image's pixel (0, 0) */
    uint32_t pattern[2];    /* rows 0-3, rows 4-7 of the 1-bit pattern, row n in byte n % 4 */
    uint32_t fg, bg;        /* pixel values: the four bytes as they lie in memory */
    uint32_t flags;         /* QDBRUSH_* */
} QDBrushPush;

_Static_assert(sizeof(QDBrushPush) == 52, "QDBrushPush must match brush.glsl");

enum { QDLAYER_ALPHA = 1u };   /* the layer's pixels carry premultiplied alpha (else xRGB, opaque) */

typedef struct {
    int32_t rect[4];        /* the damaged rectangle being composited: pixels of the target image */
    int32_t target[2];      /* the target image's width and height */
    int32_t offset[2];      /* target pixel p shows layer pixel p - offset */
    float opacity;          /* the whole layer's, 0..1 */
    uint32_t flags;         /* QDLAYER_* */
} QDLayerPush;

_Static_assert(sizeof(QDLayerPush) == 40, "QDLayerPush must match composite.glsl");

#endif /* QD_BRUSH_H */
