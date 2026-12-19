#version 450
#include "composite.glsl"

layout(location = 0) out vec4 color;

// The layer's pixel under this fragment, premultiplied and scaled by the layer's opacity; the blend puts it over the target.
void main() {
    vec4 t = texelFetch(pixels, ivec2(gl_FragCoord.xy) - layer.offset, 0);
    if ((layer.flags & 1u) == 0u) t.a = 1.0;
    color = t * layer.opacity;
}
