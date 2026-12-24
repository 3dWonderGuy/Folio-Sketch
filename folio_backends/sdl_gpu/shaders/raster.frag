#version 450
layout(location = 0) in vec2 vWorldPos;
layout(location = 1) in vec2 vLocalUv;
layout(location = 2) flat in vec4 vColor;
layout(location = 3) flat in vec3 vAttrs; // (hardness, grainDepth, smudgePull)
layout(location = 4) flat in float vRadius;

layout(set = 3, binding = 0) uniform Stamp {
    vec4 uBrushParams;    // (tipShape, aspectRatio, wetEdge, 0)
    vec4 uMaterialParams; // (pattern, toothDepth, toothScaleMm, absorbency)
};

layout(location = 0) out vec4 fragColor;

float hash21(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float vnoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash21(i), hash21(i + vec2(1.0, 0.0)), f.x),
               mix(hash21(i + vec2(0.0, 1.0)), hash21(i + vec2(1.0, 1.0)), f.x), f.y);
}

// Evaluates world-space procedural surface tooth height H in [0.0, 1.0]
float EvaluateMaterialHeight(vec2 worldPos, int pattern, float scaleMm) {
    vec2 gp = worldPos / max(scaleMm, 0.05);
    if (pattern == 0) { // SmoothPaper
        return mix(0.88, 1.0, vnoise(gp * 2.5));
    } else if (pattern == 1) { // ColdPressPaper
        float n1 = vnoise(gp * 1.4);
        float n2 = vnoise(gp * 3.1 + vec2(7.2, 13.7));
        float n3 = vnoise(gp * 6.5 + vec2(21.1, 4.3));
        return 0.50 * n1 + 0.35 * n2 + 0.15 * n3;
    } else if (pattern == 2) { // RoughPastelTooth
        float n1 = vnoise(gp * vec2(1.8, 3.8));
        float n2 = vnoise(gp * 5.2 + vec2(11.3, 2.9));
        float grit = hash21(floor(gp * 4.0));
        return 0.45 * n1 + 0.35 * n2 + 0.20 * grit;
    } else if (pattern == 3) { // WovenCanvas
        float wx = 0.5 + 0.5 * sin(gp.x * 6.2831853);
        float wy = 0.5 + 0.5 * sin(gp.y * 6.2831853);
        float weave = 0.5 * (wx + wy);
        float micro = vnoise(gp * 4.0);
        return 0.72 * weave + 0.28 * micro;
    } else { // ConcreteWall
        float n1 = vnoise(gp * 1.2);
        float pits = hash21(floor(gp * 4.5));
        return 0.55 * n1 + 0.45 * pits;
    }
}

// Evaluates procedural stamp tip silhouette alpha in [0.0, 1.0]
float EvaluateTipMask(vec2 uv, int tipShape, float hardness) {
    float r = length(uv);
    if (tipShape == 2) { // FlatBristle
        vec2 d = abs(uv) - vec2(0.88, 0.85);
        float boxDist = length(max(d, 0.0)) + min(max(d.x, d.y), 0.0);
        float feather = mix(0.28, 0.06, hardness);
        float shape = 1.0 - smoothstep(-feather, 0.12, boxDist);
        // Bristle strand grooves running along the X stroke axis
        float strandWave = 0.5 + 0.5 * sin(uv.y * 28.0 + sin(uv.y * 11.0) * 1.7);
        float microGap = 0.45 + 0.55 * smoothstep(0.18, 0.85, strandWave);
        // Individual bristle tips taper slightly near the front/back edges
        float tipTaper = 1.0 - 0.35 * smoothstep(0.55, 1.0, abs(uv.x)) * (1.0 - strandWave);
        return shape * microGap * tipTaper;
    }
    if (r >= 1.0) return 0.0;
    float inner = mix(0.0, 0.90, hardness);
    float baseRadial = 1.0 - smoothstep(inner, 1.0, r);
    if (tipShape == 3) { // ChalkSpeckle
        float speck = 0.55 * vnoise(uv * 8.5 + vec2(3.1, 7.4)) + 0.45 * hash21(floor(vWorldPos * 10.0));
        return baseRadial * smoothstep(0.22, 0.72, speck);
    } else if (tipShape == 4) { // CharcoalGrain
        float edgeNoise = vnoise(uv * 5.0 + vec2(1.7, 9.3));
        float erodedR = r + 0.25 * (edgeNoise - 0.5);
        float roughMask = 1.0 - smoothstep(mix(0.15, 0.82, hardness), 1.0, erodedR);
        float coreGrit = vnoise(vWorldPos * 3.5);
        return roughMask * mix(0.55, 1.0, coreGrit);
    }
    // RoundSoft (0), RoundHard (1), CustomMask fallback (5)
    return baseRadial;
}

void main() {
    int tipShape = int(uBrushParams.x + 0.5);
    float tipAlpha = EvaluateTipMask(vLocalUv, tipShape, vAttrs.x);
    if (tipAlpha <= 0.002) {
        discard;
    }

    float tooth = 1.0;
    float grainStrength = clamp(max(vAttrs.y, uMaterialParams.y), 0.0, 1.0);
    if (grainStrength > 0.001) {
        int pattern = int(uMaterialParams.x + 0.5);
        float H = EvaluateMaterialHeight(vWorldPos, pattern, uMaterialParams.z);
        float threshold = mix(0.08, 0.62, grainStrength);
        float peakMask = smoothstep(threshold - 0.22, threshold + 0.22, H);
        tooth = mix(1.0, peakMask, grainStrength);
    }

    // Watercolor wet-edge pigment pooling modulated by substrate absorbency
    float wetEdge = clamp(uBrushParams.z, 0.0, 1.0);
    float wetScale = 1.0;
    if (wetEdge > 0.001) {
        float radial = clamp(length(vLocalUv), 0.0, 1.0);
        float rimPool = smoothstep(0.45, 0.92, radial) * (1.0 - smoothstep(0.92, 1.0, radial));
        float absorbBoost = mix(0.65, 1.35, clamp(uMaterialParams.w, 0.0, 1.0));
        wetScale = mix(1.0, 0.52 + 1.15 * rimPool * absorbBoost, wetEdge);
    }
    float coverage = tipAlpha * tooth * wetScale;
    if (coverage <= 0.002) {
        discard;
    }
    fragColor = vColor * coverage;
}
