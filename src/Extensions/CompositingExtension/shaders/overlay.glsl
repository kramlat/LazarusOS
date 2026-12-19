// An overlay rectangle drawn over the display, as push constants: a solid premultiplied colour (an outline's border or fill).
// rect:   the rectangle, in pixels of the target image (left, top, right, bottom)
// target: the target image's size in pixels
// color:  premultiplied RGBA, 0..1
// The pipeline blends source-over with premultiplied alpha: ONE, ONE_MINUS_SRC_ALPHA.
layout(push_constant) uniform Overlay {
    ivec4 rect;
    ivec2 target;
    ivec2 reserved;
    vec4 color;
} overlay;
