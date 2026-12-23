#version 450
// The same capsule quad as the OpenGL renderer
layout(location = 0) in vec2 aQuadPos;
layout(location = 1) in vec2 aPointA;
layout(location = 2) in vec2 aPointB;
layout(location = 3) in vec2 aRadii;
layout(location = 4) in vec4 aColor;
layout(location = 5) in vec4 aColorEnd;

layout(set = 1, binding = 0) uniform Canvas {
    vec4 uTransform; // (panX, panY, zoom, unused)
    vec2 uViewport;
};

layout(location = 0) out vec2 vWorldPos;
layout(location = 1) flat out vec2 vPointA;
layout(location = 2) flat out vec2 vPointB;
layout(location = 3) flat out vec2 vRadii;
layout(location = 4) flat out vec4 vColor;
layout(location = 5) flat out vec4 vColorEnd;

void main() {
    vec2 delta = aPointB - aPointA;
    float segLen = length(delta);
    vec2 u = (segLen > 1e-5) ? (delta / segLen) : vec2(1.0, 0.0);
    vec2 n = vec2(-u.y, u.x);
    float zoom = max(uTransform.z, 1e-4);
    float maxR = max(aRadii.x, aRadii.y) + 2.0 / zoom;
    vec2 mid = 0.5 * (aPointA + aPointB);
    vec2 worldPos = mid + u * (aQuadPos.x * (0.5 * segLen + maxR)) + n * (aQuadPos.y * maxR);
    vec2 ndc = (worldPos * zoom + uTransform.xy) / uViewport * 2.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);
    vWorldPos = worldPos;
    vPointA = aPointA;
    vPointB = aPointB;
    vRadii = aRadii;
    vColor = aColor;
    vColorEnd = aColorEnd;
}
