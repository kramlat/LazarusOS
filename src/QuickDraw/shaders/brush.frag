#version 450
#include "brush.glsl"

layout(location = 0) out vec4 color;

// The pixel QuickDraw's CPU code would compute (QDPlatform_SelectPatternColor), written so that the colour attachment
// (B8G8R8A8) ends up holding the value's four bytes exactly: byte 0 is blue, 1 green, 2 red, 3 alpha.
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy) + brush.origin;
    uint px = brush.fg;
    if ((brush.flags & 1u) != 0u) {
        uint row = ((p.y & 4) != 0) ? brush.pattern.y : brush.pattern.x;
        uint bits = (row >> (uint(p.y & 3) * 8u)) & 0xFFu;
        px = (((bits >> uint(7 - (p.x & 7))) & 1u) != 0u) ? brush.fg : brush.bg;
    }
    if ((brush.flags & 2u) != 0u) px = ~px;
    color = vec4(float((px >> 16) & 0xFFu), float((px >> 8) & 0xFFu), float(px & 0xFFu), float(px >> 24)) / 255.0;
}
