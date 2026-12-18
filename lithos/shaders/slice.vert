#version 450

layout(location = 0) out vec2 vLocalUV;

// Set 1: Vertex uniform buffer (rect in NDC)
layout(set = 1, binding = 0, std140) uniform SliceRect {
    vec4 rect;     // x, y, w, h in pixels
    vec4 viewport; // x=viewW, y=viewH
} v;

void main() {
    vec2 corners[6] = vec2[6](
        vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0),
        vec2(0.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 1.0)
    );
    vec2 c = corners[gl_VertexIndex];
    vLocalUV = c;
    vec2 px = v.rect.xy + c * v.rect.zw;
    vec2 ndc = (px / max(v.viewport.xy, vec2(1.0))) * 2.0 - 1.0;
    ndc.y = -ndc.y; // top-left pixel origin
    gl_Position = vec4(ndc, 0.0, 1.0);
}
