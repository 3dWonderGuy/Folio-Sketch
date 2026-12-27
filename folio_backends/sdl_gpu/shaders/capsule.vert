#version 450
// The same as the vertex shader in common/gl_capsule_renderer.cpp, where every step is explained.
// Change both together.
layout(location = 0) in vec2 aQuadPos;
layout(location = 1) in vec2 aPointA;
layout(location = 2) in vec2 aPointB;
layout(location = 3) in vec2 aRadii;
layout(location = 4) in vec4 aColor;
layout(location = 5) in vec4 aColorEnd;

layout(set = 1, binding = 0) uniform Canvas {
    vec4 uTransform; // panX, panY, zoom, soft edge in pixels
    vec2 uViewport;  // Pixels
    vec2 uThin;      // Thinnest line in pixels, and how pale it may get
};

layout(location = 0) out vec2 vWorldPos;
layout(location = 1) flat out vec2 vPointA;
layout(location = 2) flat out vec2 vPointB;
layout(location = 3) flat out vec2 vRadii;
layout(location = 4) flat out vec4 vColor;
layout(location = 5) flat out vec4 vColorEnd;
layout(location = 6) flat out float vFurther;

void main() {
    vec2 delta = aPointB - aPointA;
    float segLen = length(delta);
    vec2 u = (segLen > 1e-5) ? (delta / segLen) : vec2(1.0, 0.0);
    vec2 n = vec2(-u.y, u.x);
    float zoom = max(uTransform.z, 1e-4);
    float padWorld = max(uTransform.w, 2.0) / zoom;
    float thinnest = max(0.5 * uThin.x, 1e-3) / zoom;
    vec2 radii = max(aRadii, vec2(thinnest));
    vec2 strength = clamp(aRadii / thinnest, uThin.y, 1.0);
    float maxR = max(radii.x, radii.y) + padWorld;
    vec2 mid = 0.5 * (aPointA + aPointB);
    vec2 worldPos = mid + u * (aQuadPos.x * (0.5 * segLen + maxR)) + n * (aQuadPos.y * maxR);
    vec2 ndc = (worldPos * zoom + uTransform.xy) / uViewport * 2.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);
    vWorldPos = worldPos;
    vPointA = aPointA;
    vPointB = aPointB;
    vRadii = radii;
    float growth = clamp((radii.y - radii.x) / max(segLen, 1e-5), -0.999, 0.999);
    vFurther = growth / sqrt(1.0 - growth * growth);
    vColor = aColor * strength.x;
    vColorEnd = aColorEnd * strength.y;
}
