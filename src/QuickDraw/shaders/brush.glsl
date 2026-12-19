// The brush every QuickDraw shader shares: what the pen (or a fill) is, as push constants.
// rect:    the rectangle being drawn, in pixels of the target image (left, top, right, bottom)
// target:  the target image's size in pixels
// origin:  QuickDraw coordinate of the image's pixel (0,0): patterns are in phase with QuickDraw coordinates, not image pixels
// pattern: the 8x8 1-bit pattern, rows 0-3 in .x and 4-7 in .y, row n in byte n % 4 (as QuickDraw's Pattern bytes)
// fg, bg:  the two pixel values (the four bytes as they lie in memory)
// flags:   1 = use the pattern (else fg everywhere), 2 = invert the result (the not- transfer modes)
layout(push_constant) uniform Brush {
    ivec4 rect;
    ivec2 target;
    ivec2 origin;
    uvec2 pattern;
    uint fg;
    uint bg;
    uint flags;
} brush;
