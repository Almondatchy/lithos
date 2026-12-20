#version 450

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 fragColor;

// Set 2: Embedded bitmap font atlas + white solid texel
layout(set = 2, binding = 0) uniform sampler2D fontAtlas;

void main() {
    float dist = texture(fontAtlas, vUV).a;
    float edgeW = clamp(fwidth(dist) * 0.72, 0.015, 0.24);
    float alpha = (dist >= 0.995) ? 1.0 : smoothstep(0.5 - edgeW, 0.5 + edgeW, dist);
    fragColor = vec4(vColor.rgb, vColor.a * alpha);
}
