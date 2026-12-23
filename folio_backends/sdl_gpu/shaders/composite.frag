#version 450
layout(set = 2, binding = 0) uniform sampler2D uLayer; // same size as the target

layout(set = 3, binding = 0) uniform Composite {
    float uOpacity;
};

layout(location = 0) out vec4 fragColor;

void main() { fragColor = texelFetch(uLayer, ivec2(gl_FragCoord.xy), 0) * uOpacity; }
