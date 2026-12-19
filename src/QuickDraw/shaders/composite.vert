#version 450
#include "composite.glsl"

// Two triangles covering layer.rect, made from the vertex index: no vertex buffer.
void main() {
    int i = gl_VertexIndex;
    int x = (i == 1 || i == 4 || i == 5) ? layer.rect.z : layer.rect.x;
    int y = (i == 2 || i == 3 || i == 5) ? layer.rect.w : layer.rect.y;
    gl_Position = vec4(2.0 * float(x) / float(layer.target.x) - 1.0, 2.0 * float(y) / float(layer.target.y) - 1.0, 0.0, 1.0);
}
