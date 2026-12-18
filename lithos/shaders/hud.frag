#version 450

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 fragColor;

// Set 2: Embedded bitmap font atlas + white solid texel
layout(set = 2, binding = 0) uniform sampler2D fontAtlas;

void main() {
    float alpha = texture(fontAtlas, vUV).a;
    fragColor = vec4(vColor.rgb, vColor.a * alpha);
}
