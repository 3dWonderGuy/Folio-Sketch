#version 450
// The same stamp quad as the OpenGL raster renderer
layout(location = 0) in vec2 aQuadPos;
layout(location = 1) in vec2 aCenter;
layout(location = 2) in vec2 aRadiusAngle; // (radius, angleRad)
layout(location = 3) in vec4 aColor;
layout(location = 4) in vec3 aBrushAttrs;  // (hardness, grainDepth, smudgePull)

layout(set = 1, binding = 0) uniform Canvas {
    vec4 uTransform; // (panX, panY, zoom, unused)
    vec2 uViewport;
};
layout(set = 1, binding = 1) uniform Tip {
    vec4 uBrushParams; // (tipShape, aspectRatio, wetEdge, 0)
};

layout(location = 0) out vec2 vWorldPos;
layout(location = 1) out vec2 vLocalUv;
layout(location = 2) flat out vec4 vColor;
layout(location = 3) flat out vec3 vAttrs;
layout(location = 4) flat out float vRadius;

void main() {
    float zoom = max(uTransform.z, 1e-4);
    float padWorld = 1.5 / zoom;
    float rx = max(aRadiusAngle.x, 0.01);
    float ry = rx * clamp(uBrushParams.y, 0.1, 1.0);
    vec2 localPos = aQuadPos * vec2(rx + padWorld, ry + padWorld);
    vLocalUv = localPos / vec2(rx, ry);
    float c = cos(aRadiusAngle.y);
    float s = sin(aRadiusAngle.y);
    vec2 worldPos = aCenter + vec2(localPos.x * c - localPos.y * s, localPos.x * s + localPos.y * c);
    vec2 ndc = (worldPos * zoom + uTransform.xy) / uViewport * 2.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);
    vWorldPos = worldPos;
    vColor = aColor;
    vAttrs = aBrushAttrs;
    vRadius = rx;
}
