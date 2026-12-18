#version 450

layout(location = 0) in vec2 inPos;
layout(location = 1) in vec2 inUV;
layout(location = 2) in vec4 inColor;

layout(location = 0) out vec2 vUV;
layout(location = 1) out vec4 vColor;

// Set 1: Vertex uniform buffer (matches HudUniforms = 16 bytes)
layout(set = 1, binding = 0, std140) uniform HudUniforms {
    vec4 viewSize; // x=viewportW, y=viewportH
} u;

void main() {
    vUV = inUV;
    vColor = inColor;
    vec2 ndc = (inPos / max(u.viewSize.xy, vec2(1.0))) * 2.0 - 1.0;
    ndc.y = -ndc.y; // top-left pixel origin
    gl_Position = vec4(ndc, 0.0, 1.0);
}
