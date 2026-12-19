// A compositor layer drawn over the target, as push constants.
// rect:    the damaged rectangle being composited, in pixels of the target image (left, top, right, bottom)
// target:  the target image's size in pixels
// offset:  where the layer's pixel (0,0) lies in the target: target pixel p shows layer pixel p - offset
// opacity: the whole layer's opacity, 0..1
// flags:   1 = the layer has real per-pixel alpha (premultiplied ARGB); else it is xRGB and opaque (QuickDraw's 32-bit pixels)
// The pipeline blends source-over with premultiplied alpha: ONE, ONE_MINUS_SRC_ALPHA.
layout(push_constant) uniform Layer {
    ivec4 rect;
    ivec2 target;
    ivec2 offset;
    float opacity;
    uint flags;
} layer;

layout(set = 0, binding = 0) uniform sampler2D pixels;
