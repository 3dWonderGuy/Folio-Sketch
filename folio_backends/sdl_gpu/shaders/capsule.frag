#version 450
// The same as the fragment shader in common/gl_capsule_renderer.cpp, where every step is explained.
// Change both together.
layout(location = 0) in vec2 vWorldPos;
layout(location = 1) flat in vec2 vPointA;
layout(location = 2) flat in vec2 vPointB;
layout(location = 3) flat in vec2 vRadii;
layout(location = 4) flat in vec4 vColor;
layout(location = 5) flat in vec4 vColorEnd;
layout(location = 6) flat in float vFurther;

layout(set = 3, binding = 0) uniform Brush {
    vec4 uTransform; // panX, panY, zoom, soft edge in pixels
    vec2 uGrain;     // How strong, 0 to 1, and cells to the mm
    float uSoftness; // How much of the capsule fades out, 0 to 1
};

layout(location = 0) out vec4 fragColor;

float hash21(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
float vnoise(vec2 p) {
    vec2 i = floor(p); vec2 f = fract(p); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash21(i), hash21(i + vec2(1.0, 0.0)), f.x),
               mix(hash21(i + vec2(0.0, 1.0)), hash21(i + vec2(1.0, 1.0)), f.x), f.y);
}
void main() {
    vec2 ab = vPointB - vPointA;
    vec2 ap = vWorldPos - vPointA;
    float lenSq = dot(ab, ab);
    float across = abs(ap.x * ab.y - ap.y * ab.x);
    float t = (lenSq > 1e-8) ? clamp((dot(ap, ab) + across * vFurther) / lenSq, 0.0, 1.0) : 0.0;
    vec2 closestPt = vPointA + t * ab;
    float dist = length(vWorldPos - closestPt);
    float r = mix(vRadii.x, vRadii.y, t);
    float sdfWorld = r - dist;
    float zoom = max(uTransform.z, 1e-4);
    float fw = fwidth(dist - r);
    float aaWidthWorld = uTransform.w * ((fw > 1e-6 && fw < 4.0 / zoom) ? fw : (1.0 / zoom));
    float edgeAlpha = smoothstep(-0.5 * aaWidthWorld, 0.5 * aaWidthWorld, sdfWorld);
    if (edgeAlpha <= 0.0) {
        discard;
    }
    if (uSoftness > 0.0) {
        edgeAlpha *= clamp(sdfWorld / max(r * uSoftness, 1e-4), 0.0, 1.0);
    }
    float tooth = 1.0;
    if (uGrain.x > 0.0) {
        vec2 gp = vWorldPos * uGrain.y;
        float n1 = vnoise(gp * 1.1);
        float n2 = vnoise(gp * 3.1 + vec2(17.3, 9.2));
        float n3 = hash21(floor(gp * 6.5));
        float fiber = 0.45 * n1 + 0.35 * n2 + 0.20 * n3;
        float edgeRatio = clamp(dist / max(r, 1e-4), 0.0, 1.0);
        float edgeRough = fiber - 0.28 * (edgeRatio * edgeRatio);
        float grainMask = smoothstep(0.22, 0.68, edgeRough);
        tooth = mix(1.0, grainMask, uGrain.x);
    }
    vec4 segCol = mix(vColor, vColorEnd, t);
    fragColor = segCol * (edgeAlpha * tooth);
}
