#version 450
#include "overlay.glsl"

// Two triangles covering overlay.rect, made from the vertex index: no vertex buffer.
void main() {
    int i = gl_VertexIndex;
    int x = (i == 1 || i == 4 || i == 5) ? overlay.rect.z : overlay.rect.x;
    int y = (i == 2 || i == 3 || i == 5) ? overlay.rect.w : overlay.rect.y;
    gl_Position = vec4(2.0 * float(x) / float(overlay.target.x) - 1.0, 2.0 * float(y) / float(overlay.target.y) - 1.0, 0.0, 1.0);
}
