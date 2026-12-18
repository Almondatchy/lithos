#version 450

layout(location = 0) out vec2 vScreenUV;

void main() {
    // Fullscreen triangle (3 vertices, no vertex buffer needed)
    vec2 pos = vec2((gl_VertexIndex == 1) ? 3.0 : -1.0,
                    (gl_VertexIndex == 2) ? 3.0 : -1.0);
    vScreenUV = pos * 0.5 + 0.5;
    // Flip Y so UV (0,0) maps to top-left matching screen coords
    vScreenUV.y = 1.0 - vScreenUV.y;
    gl_Position = vec4(pos, 0.0, 1.0);
}
