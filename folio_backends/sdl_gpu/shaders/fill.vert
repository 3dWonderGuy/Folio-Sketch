#version 450
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec4 aColor;

layout(set = 1, binding = 0) uniform Canvas {
    vec4 uTransform; // (panX, panY, zoom, unused)
    vec2 uViewport;
};

layout(location = 0) out vec4 vColor;

void main() {
    vec2 ndc = (aPos * uTransform.z + uTransform.xy) / uViewport * 2.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);
    vColor = aColor;
}
