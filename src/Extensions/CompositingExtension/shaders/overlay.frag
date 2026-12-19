#version 450
#include "overlay.glsl"

layout(location = 0) out vec4 color;

// The overlay's colour, already premultiplied; the blend puts it over the display.
void main() {
    color = overlay.color;
}
