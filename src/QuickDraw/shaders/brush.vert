#version 450
#include "brush.glsl"

// Two triangles covering brush.rect, made from the vertex index: no vertex buffer.
void main() {
    int i = gl_VertexIndex;
    int x = (i == 1 || i == 4 || i == 5) ? brush.rect.z : brush.rect.x;
    int y = (i == 2 || i == 3 || i == 5) ? brush.rect.w : brush.rect.y;
    gl_Position = vec4(2.0 * float(x) / float(brush.target.x) - 1.0, 2.0 * float(y) / float(brush.target.y) - 1.0, 0.0, 1.0);
}
