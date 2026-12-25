/**
 * =========================================================================================
 * @file src/pipelines/capsule/ink_capsule_builder.cpp
 * @brief High-Performance GPU Capsule SDF Instance Streaming Pipeline
 * =========================================================================================
 */

#include "engine/stylus_dynamics.hpp"
#include "pipelines/capsule/ink_capsule.hpp"
#include "engine/brush/brush_modulator.hpp"
#include <algorithm>
#include <iterator>
#include <cmath>
#include <vector>

namespace Folio {

namespace {
constexpr float kTwoPi = 6.28318530717958647692f;

// Spacing along the path that a brush's ribbons need; 0 means the stroke's own points are enough.
// Waves are only as smooth as the points they are evaluated at, and a fast stroke has few.
double BrushStepMm(const Brush& brush, float baseWidth) {
    const double width = std::max(baseWidth, 0.1f);
    double step = 0.0;
    const auto need = [&](double s) { step = step == 0.0 ? s : std::min(step, s); };
    for (const auto& coat : brush.coats) {
        if (coat.emissionMode != CoatEmissionMode::ContinuousRibbon) continue;
        if (coat.nib.shape != NibShape::Round) {
            need(0.25 * width * coat.widthScale / std::max(coat.nib.aspectRatio, 1.0f)); // stamps must overlap
        }
        for (const auto& mod : coat.modulators) {
            if (mod.waveform == ModulatorWaveform::TravelingWaveJelly) {
                need(0.25 * width);
            } else if (mod.source == ModulatorSource::ArcLength) {
                const double period = mod.periodInBrushSizes > 0.0f ? mod.periodInBrushSizes * width
                                    : mod.frequency > 0.0f          ? 1.0 / mod.frequency
                                                                    : 0.0;
                if (period > 0.0) need(period / 16.0);
            }
        }
    }
    return step == 0.0 ? 0.0 : std::max(step, 0.1);
}

std::vector<StrokePoint> Resample(std::span<const StrokePoint> points, double stepMm) {
    constexpr double kMaxPoints = 40000.0;
    double total = 0.0;
    for (size_t i = 1; i < points.size(); ++i) {
        total += std::hypot(points[i].x - points[i - 1].x, points[i].y - points[i - 1].y);
    }
    stepMm = std::max(stepMm, total / kMaxPoints);

    std::vector<StrokePoint> out{ points.front() };
    for (size_t i = 1; i < points.size(); ++i) {
        const StrokePoint &a = points[i - 1], &b = points[i];
        const int parts = std::max(1, static_cast<int>(std::ceil(std::hypot(b.x - a.x, b.y - a.y) / stepMm)));
        for (int k = 1; k <= parts; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(parts);
            StrokePoint p = b;
            p.x = a.x + (b.x - a.x) * t;
            p.y = a.y + (b.y - a.y) * t;
            p.r = a.r + (b.r - a.r) * t;
            p.pressure = a.pressure + (b.pressure - a.pressure) * t;
            p.tiltX = a.tiltX + (b.tiltX - a.tiltX) * t;
            p.tiltY = a.tiltY + (b.tiltY - a.tiltY) * t;
            p.speed = a.speed + (b.speed - a.speed) * t;
            p.timestampSec = a.timestampSec + (b.timestampSec - a.timestampSec) * t;
            out.push_back(p);
        }
    }
    return out;
}
} // namespace

void CapsuleBuilder::BuildPatternedCapsules(std::span<const StrokePoint> points,
                                            uint32_t colorRgba,
                                            StrokePattern pattern,
                                            std::vector<CapsuleInstance>& outInstances,
                                            double nominalRadiusMm) {
    const bool patterned = pattern == StrokePattern::Dashed || pattern == StrokePattern::Dotted ||
                           pattern == StrokePattern::DashDot;
    if (!patterned || points.size() < 2) {
        BuildCapsuleInstances(points, colorRgba, outInstances);
        return;
    }
    outInstances.clear();

    double radius = nominalRadiusMm;
    if (radius <= 0.0) {
        for (const auto& p : points) radius += p.r;
        radius /= static_cast<double>(points.size());
    }

    // The same proportions as the vector outline (ink_generator_patterns.cpp), so exports match.
    // A cycle is an inked length (0 = a dot) followed by the distance to the next inked part.
    struct Part { double ink, advance; };
    Part cycle[2];
    size_t parts = 1;
    if (pattern == StrokePattern::Dotted) {
        cycle[0] = {0.0, std::max(0.6, radius * 4.4)};
    } else if (pattern == StrokePattern::Dashed) {
        const double dash = std::max(1.8, radius * 8.0);
        cycle[0] = {dash, dash + std::max(1.2, radius * 4.5)};
    } else {
        const double dash = std::max(2.0, radius * 9.0), gap = std::max(1.0, radius * 3.5);
        cycle[0] = {dash, dash + gap};
        cycle[1] = {0.0, gap};
        parts = 2;
    }

    const auto emit = [&](double ax, double ay, float ar, double bx, double by, float br) {
        outInstances.push_back(CapsuleInstance{
            CapsuleVec2(static_cast<float>(ax), static_cast<float>(ay)),
            CapsuleVec2(static_cast<float>(bx), static_cast<float>(by)),
            CapsuleVec2(ar, br), colorRgba, colorRgba});
    };

    size_t part = 0;
    double partStart = 0.0; // arc length where the current part begins
    double segStart = 0.0;
    for (size_t i = 0; i + 1 < points.size(); ++i) {
        const StrokePoint &a = points[i], &b = points[i + 1];
        const double length = std::hypot(b.x - a.x, b.y - a.y);
        if (length < 1e-7) continue;
        const double segEnd = segStart + length;
        while (partStart <= segEnd) {
            const double from = std::max(partStart, segStart), to = std::min(partStart + cycle[part].ink, segEnd);
            const double t0 = (from - segStart) / length, t1 = (std::max(from, to) - segStart) / length;
            if (to >= from) {
                const auto radiusAt = [&](double t) { return a.r + static_cast<float>(t) * (b.r - a.r); };
                emit(a.x + t0 * (b.x - a.x), a.y + t0 * (b.y - a.y), radiusAt(t0),
                     a.x + t1 * (b.x - a.x), a.y + t1 * (b.y - a.y), radiusAt(t1));
            }
            if (partStart + cycle[part].ink > segEnd) break; // the dash continues on the next segment
            partStart += cycle[part].advance;
            part = (part + 1) % parts;
        }
        segStart = segEnd;
    }
}

/**
 * Handles 3 distinct operational cases:
 * 1. Single tap dot (N == 1):
 *    Emits a degenerate circle capsule where pointA == pointB and radii = (r0, r0).
 * 2. Full stroke build (fromSegment == 0):
 *    Clears the destination and builds all N - 1 segments from scratch.
 * 3. Incremental live build (fromSegment > 0):
 *    Retains previously built instances and only appends new segments [fromSegment, N - 1)
 *    in O(1) time per digitizer sample.
 */
void CapsuleBuilder::BuildCapsuleInstances(std::span<const StrokePoint> points,
                                           uint32_t colorRgba,
                                           std::vector<CapsuleInstance>& outInstances,
                                           size_t fromSegment) {
    const size_t n = points.size();
    if (n == 0) {
        outInstances.clear();
        return;
    }

    // Case 1: Single-point stationary tap dot
    if (n == 1) {
        outInstances.clear();
        const auto& p0 = points[0];
        const float x0 = static_cast<float>(p0.x);
        const float y0 = static_cast<float>(p0.y);
        const float r0 = p0.r > 0.0f ? p0.r : 0.0f;
        outInstances.push_back(CapsuleInstance{
            CapsuleVec2(x0, y0),
            CapsuleVec2(x0, y0),
            CapsuleVec2(r0, r0),
            colorRgba,
            colorRgba
        });
        return;
    }

    // N >= 2 points make N - 1 segments
    const size_t segCount = n - 1;
    if (fromSegment >= segCount) return;

    // Case 2: Full rebuild (fromSegment == 0) clears outInstances to rebuild from scratch.
    if (fromSegment == 0) {
        outInstances.clear();
    }
    
    // Case 3: Incremental build (fromSegment > 0) preserves slots [0, fromSegment - 1]
    // and only expands the buffer to accommodate the newly added segments.
    outInstances.resize(segCount);

    const StrokePoint* src = points.data();
    CapsuleInstance* dst = outInstances.data();

    // Loops strictly over the newly appended segments [fromSegment, segCount) in O(1) time
    for (size_t i = fromSegment; i < segCount; ++i) {
        const StrokePoint& pA = src[i];
        const StrokePoint& pB = src[i + 1];
        dst[i].pointA.x     = static_cast<float>(pA.x);
        dst[i].pointA.y     = static_cast<float>(pA.y);
        dst[i].pointB.x     = static_cast<float>(pB.x);
        dst[i].pointB.y     = static_cast<float>(pB.y);
        dst[i].radii.x      = pA.r > 0.0f ? pA.r : 0.0f;
        dst[i].radii.y      = pB.r > 0.0f ? pB.r : 0.0f;
        dst[i].colorRgba    = colorRgba;
        dst[i].colorRgbaEnd = colorRgba;
    }
}

void CapsuleBuilder::BuildBrushInstances(
    std::span<const StrokePoint> points,
    ColorRgba baseColor,
    float baseWidth,
    const Brush& brush,
    double currentTimeSec,
    std::vector<CapsuleInstance>& outInstances,
    double strokeEndTimeSec,
    std::vector<uint32_t>* coatEnds,
    const InkingConfig* tiltConfig
) {
    outInstances.clear();
    if (coatEnds) coatEnds->clear();
    if (points.empty()) return;

    // A tapped dot, a brush without coats and a dashed or dotted line have no coats to paint:
    // they are drawn plain, the way the engine draws them while the pen is down.
    const bool broken = brush.pattern != StrokePattern::Solid && brush.pattern != StrokePattern::Custom;
    if (points.size() == 1 || brush.coats.empty() || broken) {
        if (brush.emitsSnow) return; // A cloud leaves no line of its own
        const uint32_t color = PackPremultipliedGpuColor(baseColor);
        if (broken && points.size() > 1) {
            BuildPatternedCapsules(points, color, brush.pattern, outInstances, 0.5 * baseWidth);
        } else {
            BuildCapsuleInstances(points, color, outInstances);
        }
        if (coatEnds) coatEnds->push_back(static_cast<uint32_t>(outInstances.size()));
        return;
    }

    std::vector<StrokePoint> resampled;
    if (const double step = BrushStepMm(brush, baseWidth); step > 0.0) {
        resampled = Resample(points, step);
        points = resampled;
    }

    const size_t N = points.size();

    // Tilt is measured against the caller's settings: without them there is none. As in the
    // engine, the settings or the brush can switch it on.
    InkingConfig tilt = tiltConfig ? *tiltConfig : InkingConfig{};
    tilt.dynamics.useTilt = tiltConfig && (tilt.dynamics.useTilt || brush.useTilt);
    const auto tiltOf = [&tilt](const StrokePoint& p) {
        return StylusDynamics::MeasureTilt(p.tiltX, p.tiltY, tilt).magnitude;
    };

    // 1. Arc length, normal, and telemetry pre-pass
    std::vector<float> arcLengths(N, 0.0f);
    std::vector<float> pIntegrals(N, 0.0f);
    std::vector<float> speeds(N, 0.0f);
    std::vector<float> turnAngles(N, 0.0f);
    std::vector<float> flows(N, 1.0f);
    std::vector<CapsuleVec2> normals(N);
    std::vector<CapsuleVec2> tangents(N);

    float totalLen = 0.0f;
    float curPIntegral = 0.0f;

    for (size_t i = 1; i < N; ++i) {
        float dx = static_cast<float>(points[i].x - points[i - 1].x);
        float dy = static_cast<float>(points[i].y - points[i - 1].y);
        float segLen = std::sqrt(dx * dx + dy * dy);
        totalLen += segLen;
        arcLengths[i] = totalLen;

        float avgP = (points[i].pressure + points[i - 1].pressure) * 0.5f;
        curPIntegral += avgP * segLen;
        pIntegrals[i] = curPIntegral;

        double dt = points[i].timestampSec - points[i - 1].timestampSec;
        float segSpeed = (dt > 1e-5) ? static_cast<float>(segLen / dt) : points[i].speed;
        speeds[i] = (segSpeed > 0.0f) ? segSpeed : points[i].speed;

        if (segLen > 1e-5f) {
            tangents[i - 1] = { dx / segLen, dy / segLen };
            normals[i - 1]  = { -dy / segLen, dx / segLen };
        } else {
            tangents[i - 1] = { 1.0f, 0.0f };
            normals[i - 1]  = { 0.0f, 1.0f };
        }

        if (i >= 2) {
            float dot = tangents[i - 1].x * tangents[i - 2].x + tangents[i - 1].y * tangents[i - 2].y;
            dot = std::clamp(dot, -1.0f, 1.0f);
            turnAngles[i - 1] = std::acos(dot);
        }

        // Flow factor calculation: higher speed -> hydrodynamic thinning
        float maxSpd = 1500.0f;
        float normSpeed = std::clamp(speeds[i] / maxSpd, 0.0f, 1.0f);
        flows[i] = 1.0f - normSpeed * 0.7f;
    }
    tangents[N - 1] = tangents[N - 2];
    normals[N - 1]  = normals[N - 2];
    speeds[0]       = speeds[1];
    flows[0]        = flows[1];
    turnAngles[N - 1] = turnAngles[N - 2];

    const float invTotalLen = (totalLen > 1e-4f) ? (1.0f / totalLen) : 0.0f;
    const float timeSeconds = static_cast<float>(currentTimeSec);
    const float tEnd = (strokeEndTimeSec > 0.0 && currentTimeSec >= strokeEndTimeSec)
        ? static_cast<float>(currentTimeSec - strokeEndTimeSec) : 0.0f;
    auto ageOf = [&](double ts) -> float {
        return (ts > 0.0 && currentTimeSec >= ts) ? static_cast<float>(currentTimeSec - ts) : 10.0f;
    };

    // Estimate capacity: continuous ribbons need (N-1) per coat, particles need approx (totalLen / gap)
    size_t approxCount = 0;
    for (const auto& coat : brush.coats) {
        if (coat.emissionMode == CoatEmissionMode::ContinuousRibbon) {
            approxCount += (N - 1);
        } else {
            float gap = (coat.particleGapRatio > 0.0f) ? (coat.particleGapRatio * baseWidth) : coat.particleGapMm;
            gap = std::max(gap, 0.4f);
            approxCount += static_cast<size_t>(totalLen / gap + 2);
        }
    }
    outInstances.reserve(approxCount);

    auto emit = [&](CapsuleVec2 a, CapsuleVec2 b, float ra, float rb, uint32_t c) {
        CapsuleInstance i{};
        i.pointA = a; i.pointB = b; i.radii = { ra, rb };
        i.colorRgba = c; i.colorRgbaEnd = c;
        outInstances.push_back(i);
    };

    // 2. Synthesize each coat sequentially
    for (const auto& coat : brush.coats) {
        if (coatEnds && &coat != &brush.coats.front()) coatEnds->push_back(static_cast<uint32_t>(outInstances.size()));
        if (coat.emissionMode == CoatEmissionMode::YarnStrandBumps) {
            const float period = std::max(coat.yarnPeriodBrushSizes, 0.5f) * baseWidth;
            const float amp    = coat.yarnAmplitudeRatio * baseWidth;
            const float R0     = baseWidth * 0.5f * coat.widthScale;
            const float step   = std::max((coat.particleGapRatio > 0.0f) ? coat.particleGapRatio * baseWidth : 1.45f * R0, 0.4f);
            size_t seg = 0;
            uint32_t idx = 0;
            for (float s = 0.0f; s <= totalLen + step * 0.5f; s += step, ++idx) {
                const float sc = std::min(s, totalLen);
                while (seg + 2 < N && arcLengths[seg + 1] < sc) ++seg;
                const float sl = arcLengths[seg + 1] - arcLengths[seg];
                const float t = (sl > 1e-5f) ? std::clamp((sc - arcLengths[seg]) / sl, 0.0f, 1.0f) : 0.0f;
                const float px = static_cast<float>(points[seg].x + (points[seg + 1].x - points[seg].x) * t);
                const float py = static_cast<float>(points[seg].y + (points[seg + 1].y - points[seg].y) * t);
                const float pr = points[seg].r + (points[seg + 1].r - points[seg].r) * t;
                const CapsuleVec2 nrm{ normals[seg].x, normals[seg].y };
                const float th = kTwoPi * sc / period;
                const float latA = amp * std::sin(th);
                // The strand moving toward -normal passes OVER; the swap happens at the sway extremes (no overlap there)
                const bool aFront = std::cos(th) < 0.0f;
                for (int o = 0; o < 2; ++o) {
                    const int strand = (o == 0) ? (aFront ? 1 : 0) : (aFront ? 0 : 1);
                    const float lat = (strand == 0) ? latA : -latA;
                    const float jitter = 0.88f + 0.24f * ModulatorEvaluator::Hash1D(idx * 2u + static_cast<uint32_t>(strand), 77u);
                    const float R = ((pr > 0.01f) ? pr : baseWidth * 0.5f) * coat.widthScale * jitter;
                    const float light = ((idx & 1u) ? 0.05f : -0.03f) + ((o == 0) ? -0.10f : 0.0f);
                    float al = 1.0f;
                    ColorRgba col = ModulatorEvaluator::ComputeCoatColor(coat, baseColor, (strand == 1) ? coat.hueOffsetDeg : 0.0f, light, al);
                    CapsuleVec2 pos{ px + nrm.x * lat, py + nrm.y * lat };
                    emit(pos, pos, R, R, PackPremultipliedGpuColor(col, al * coat.opacityScale));
                }
            }
            continue;
        }
        if (coat.emissionMode == CoatEmissionMode::ContinuousRibbon && coat.nib.shape != NibShape::Round) {
            // Flat nib: the same bar stamped along the path. Its width comes from its shape, so it
            // does not depend on how well the direction of travel is known.
            const float aspect = std::max(coat.nib.aspectRatio, 1.0f);
            for (size_t i = 0; i < N; ++i) {
                const auto& pt = points[i];
                const float travel = std::atan2(tangents[i].y, tangents[i].x);
                const PointContext ctx{
                    arcLengths[i], totalLen - arcLengths[i], pt.pressure, pIntegrals[i], speeds[i],
                    tiltOf(pt), travel,
                    arcLengths[i] * invTotalLen,
                    0.0f, timeSeconds, ageOf(pt.timestampSec), tEnd, baseWidth,
                    flows[i], turnAngles[i]
                };
                const EvaluatedMods mod = ModulatorEvaluator::EvaluateCoatModulators(coat, ctx, baseWidth);
                const float width = 2.0f * ((pt.r > 0.01f) ? pt.r : baseWidth * 0.5f) * coat.widthScale * mod.radiusScale;
                const float angle = coat.nib.angleRad + (coat.nib.followPath ? travel : 0.0f);
                const float ux = std::cos(angle), uy = std::sin(angle);
                const float x = static_cast<float>(pt.x) + normals[i].x * mod.lateralOffset + mod.worldOffsetX;
                const float y = static_cast<float>(pt.y) + normals[i].y * mod.lateralOffset + mod.worldOffsetY;
                float alpha = 1.0f;
                const ColorRgba col = ModulatorEvaluator::ComputeCoatColor(coat, baseColor, mod.hueShiftDeg, mod.lightnessShift, alpha);
                const uint32_t packed = PackPremultipliedGpuColor(col, alpha * mod.opacityScale);

                // A capsule in the nib's own frame: u along its long side, v across it
                const auto bar = [&](float u0, float v0, float u1, float v1, float r0, float r1) {
                    emit({ x + ux * u0 - uy * v0, y + uy * u0 + ux * v0 },
                         { x + ux * u1 - uy * v1, y + uy * u1 + ux * v1 }, r0, r1, packed);
                };
                const float longHalf = 0.5f * width, shortHalf = longHalf / aspect;
                if (coat.nib.shape == NibShape::Oval) {
                    // Tapered pieces whose radii follow the ellipse
                    const float at[] = { 0.0f, 0.4f, 0.7f, 0.88f };
                    float u0 = 0.0f, r0 = shortHalf;
                    for (int k = 1; k <= 4; ++k) {
                        const float u1 = k < 4 ? at[k] * longHalf : longHalf - 0.25f * shortHalf;
                        const float r1 = k < 4 ? shortHalf * std::sqrt(1.0f - at[k] * at[k]) : 0.25f * shortHalf;
                        bar(u0, 0.0f, u1, 0.0f, r0, r1);
                        bar(-u0, 0.0f, -u1, 0.0f, r0, r1);
                        u0 = u1;
                        r0 = r1;
                    }
                } else if (coat.nib.shape == NibShape::Square) {
                    // A rectangle with rounded corners: lines side by side, and one across each end
                    const float corner = std::max(coat.nib.roundness, 0.12f) * shortHalf;
                    const float u = longHalf - corner, v = shortHalf - corner;
                    const int lines = v > 1e-4f ? std::min(12, static_cast<int>(std::ceil(v / (0.8f * corner))) + 1) : 1;
                    for (int k = 0; k < lines; ++k) {
                        const float at = lines > 1 ? -v + 2.0f * v * k / (lines - 1) : 0.0f;
                        bar(-u, at, u, at, corner, corner);
                    }
                    bar(-u, -v, -u, v, corner, corner);
                    bar(u, -v, u, v, corner, corner);
                } else { // Chisel (and Custom): a flat blade with rounded ends
                    bar(-(longHalf - shortHalf), 0.0f, longHalf - shortHalf, 0.0f, shortHalf, shortHalf);
                }
            }
        } else if (coat.emissionMode == CoatEmissionMode::ContinuousRibbon) {
            for (size_t i = 0; i < N - 1; ++i) {
                const auto& ptA = points[i];
                const auto& ptB = points[i + 1];

                PointContext ctxA{
                    arcLengths[i], totalLen - arcLengths[i], ptA.pressure, pIntegrals[i], speeds[i],
                    tiltOf(ptA),
                    std::atan2(tangents[i].y, tangents[i].x),
                    arcLengths[i] * invTotalLen,
                    0.0f, timeSeconds, ageOf(ptA.timestampSec), tEnd, baseWidth,
                    flows[i], turnAngles[i]
                };
                PointContext ctxB{
                    arcLengths[i + 1], totalLen - arcLengths[i + 1], ptB.pressure, pIntegrals[i + 1], speeds[i + 1],
                    tiltOf(ptB),
                    std::atan2(tangents[i + 1].y, tangents[i + 1].x),
                    arcLengths[i + 1] * invTotalLen,
                    0.0f, timeSeconds, ageOf(ptB.timestampSec), tEnd, baseWidth,
                    flows[i + 1], turnAngles[i + 1]
                };

                EvaluatedMods modA = ModulatorEvaluator::EvaluateCoatModulators(coat, ctxA, baseWidth);
                EvaluatedMods modB = ModulatorEvaluator::EvaluateCoatModulators(coat, ctxB, baseWidth);

                float rBaseA = (ptA.r > 0.01f) ? ptA.r : (baseWidth * 0.5f);
                float rBaseB = (ptB.r > 0.01f) ? ptB.r : (baseWidth * 0.5f);

                float rA = rBaseA * coat.widthScale * modA.radiusScale;
                float rB = rBaseB * coat.widthScale * modB.radiusScale;

                CapsuleVec2 posA{
                    static_cast<float>(ptA.x) + normals[i].x * modA.lateralOffset + modA.worldOffsetX,
                    static_cast<float>(ptA.y) + normals[i].y * modA.lateralOffset + modA.worldOffsetY
                };
                CapsuleVec2 posB{
                    static_cast<float>(ptB.x) + normals[i + 1].x * modB.lateralOffset + modB.worldOffsetX,
                    static_cast<float>(ptB.y) + normals[i + 1].y * modB.lateralOffset + modB.worldOffsetY
                };

                float alphaA = 1.0f, alphaB = 1.0f;
                ColorRgba colA = ModulatorEvaluator::ComputeCoatColor(coat, baseColor, modA.hueShiftDeg, modA.lightnessShift, alphaA);
                ColorRgba colB = ModulatorEvaluator::ComputeCoatColor(coat, baseColor, modB.hueShiftDeg, modB.lightnessShift, alphaB);

                CapsuleInstance inst{};
                inst.pointA = posA;
                inst.pointB = posB;
                inst.radii = { rA, rB };
                inst.colorRgba    = PackPremultipliedGpuColor(colA, alphaA * modA.opacityScale);
                inst.colorRgbaEnd = PackPremultipliedGpuColor(colB, alphaB * modB.opacityScale);

                outInstances.push_back(inst);
            }
        } else {
            // Particle Stamp Mode
            const float gapBase = (coat.particleGapRatio > 0.0f) ? (coat.particleGapRatio * baseWidth) : coat.particleGapMm;
            const float gap = std::max(gapBase, 0.4f);
            size_t segIdx = 0;
            uint32_t pIdx = 0;

            for (float s = 0.5f * gap; s < totalLen; s += gap, ++pIdx) {
                if (s < coat.startSkipBrushSizes * baseWidth) continue;
                if (totalLen - s < coat.endSkipBrushSizes * baseWidth) continue;
                while (segIdx + 1 < N && arcLengths[segIdx + 1] < s) {
                    ++segIdx;
                }
                if (segIdx + 1 >= N) break;

                float segStartS = arcLengths[segIdx];
                float segEndS   = arcLengths[segIdx + 1];
                float segLen    = segEndS - segStartS;
                float t = (segLen > 1e-5f) ? ((s - segStartS) / segLen) : 0.0f;
                t = std::clamp(t, 0.0f, 1.0f);

                const auto& ptA = points[segIdx];
                const auto& ptB = points[segIdx + 1];

                float px = static_cast<float>(ptA.x + (ptB.x - ptA.x) * t);
                float py = static_cast<float>(ptA.y + (ptB.y - ptA.y) * t);
                float pr = ptA.r + (ptB.r - ptA.r) * t;
                float pp = ptA.pressure + (ptB.pressure - ptA.pressure) * t;
                float pInteg = pIntegrals[segIdx] + (pIntegrals[segIdx + 1] - pIntegrals[segIdx]) * t;

                CapsuleVec2 tan{
                    tangents[segIdx].x + (tangents[segIdx + 1].x - tangents[segIdx].x) * t,
                    tangents[segIdx].y + (tangents[segIdx + 1].y - tangents[segIdx].y) * t
                };
                CapsuleVec2 norm{ -tan.y, tan.x };

                float ptSpeed = speeds[segIdx] + (speeds[segIdx + 1] - speeds[segIdx]) * t;
                float ptFlow  = flows[segIdx] + (flows[segIdx + 1] - flows[segIdx]) * t;

                PointContext ctx{
                    s, totalLen - s, pp, pInteg, ptSpeed, 0.0f,
                    std::atan2(tan.y, tan.x),
                    s * invTotalLen,
                    static_cast<float>(pIdx),
                    timeSeconds,
                    ageOf(ptA.timestampSec + (ptB.timestampSec - ptA.timestampSec) * t),
                    tEnd, baseWidth,
                    ptFlow, turnAngles[segIdx]
                };

                EvaluatedMods mod = ModulatorEvaluator::EvaluateCoatModulators(coat, ctx, baseWidth);

                float rStart = ((pr > 0.01f) ? pr : (baseWidth * 0.5f)) * coat.widthScale * mod.radiusScale;
                float rEnd   = rStart * coat.radiusEndRatio;

                CapsuleVec2 center{
                    px + norm.x * mod.lateralOffset + mod.worldOffsetX,
                    py + norm.y * mod.lateralOffset + mod.worldOffsetY
                };

                CapsuleVec2 dir{ 0.0f, 1.0f };
                switch (coat.particleOrientation) {
                    case ParticleOrientation::FollowTangent:
                        dir = tan;
                        break;
                    case ParticleOrientation::PerpendicularAlternate:
                        dir = (pIdx % 2 == 0) ? norm : CapsuleVec2{ -norm.x, -norm.y };
                        break;
                    case ParticleOrientation::GravityDown:
                        dir = { 0.0f, 1.0f }; // Always down
                        break;
                    case ParticleOrientation::FixedAngle:
                        dir = { 0.7071f, 0.7071f };
                        break;
                    case ParticleOrientation::NormalHangDown:
                        dir = norm;
                        if (dir.y < 0.0f) dir = { -dir.x, -dir.y };
                        break;
                }

                if (coat.particleAngleRad != 0.0f) {
                    float cA = std::cos(coat.particleAngleRad);
                    float sA = std::sin(coat.particleAngleRad);
                    dir = { dir.x * cA - dir.y * sA, dir.x * sA + dir.y * cA };
                }

                float lenBase = (coat.particleLengthRatio > 0.0f) ? (coat.particleLengthRatio * baseWidth) : coat.particleLengthMm;
                float pLen = std::max(lenBase * mod.particleLength, 0.1f);
                CapsuleVec2 startPos = center;
                CapsuleVec2 endPos{ center.x + dir.x * pLen, center.y + dir.y * pLen };

                float alpha = 1.0f;
                ColorRgba col = ModulatorEvaluator::ComputeCoatColor(coat, baseColor, mod.hueShiftDeg, mod.lightnessShift, alpha);
                float finalAlpha = alpha * mod.opacityScale;
                const uint32_t packed = PackPremultipliedGpuColor(col, finalAlpha);

                if (coat.emissionMode == CoatEmissionMode::MusicalNotes) {
                    // Staff coordinates in brush sizes: u along the staff, v up from the middle line.
                    // Staff lines are 0.35 apart, so one pitch step is 0.175.
                    const float bw = baseWidth;
                    auto P = [&](float u, float v) {
                        return CapsuleVec2{ px + tan.x * u * bw - norm.x * v * bw, py + tan.y * u * bw - norm.y * v * bw };
                    };
                    auto line = [&](float u0, float v0, float u1, float v1, float r0, float r1) {
                        emit(P(u0, v0), P(u1, v1), r0 * bw, r1 * bw, packed);
                    };
                    // Smooth curve through {u, v, radius} points (Catmull-Rom)
                    auto curve = [&](const float (*k)[3], int count) {
                        for (int i = 0; i + 1 < count; ++i) {
                            const float* p0 = k[std::max(i - 1, 0)];
                            const float* p1 = k[i];
                            const float* p2 = k[i + 1];
                            const float* p3 = k[std::min(i + 2, count - 1)];
                            auto at = [&](int c, float t) {
                                return 0.5f * (2.0f * p1[c] + (p2[c] - p0[c]) * t +
                                               (2.0f * p0[c] - 5.0f * p1[c] + 4.0f * p2[c] - p3[c]) * t * t +
                                               (3.0f * p1[c] - p0[c] - 3.0f * p2[c] + p3[c]) * t * t * t);
                            };
                            for (int j = 0; j < 6; ++j) {
                                const float t0 = j / 6.0f, t1 = (j + 1) / 6.0f;
                                line(at(0, t0), at(1, t0), at(0, t1), at(1, t1),
                                     p1[2] + (p2[2] - p1[2]) * t0, p1[2] + (p2[2] - p1[2]) * t1);
                            }
                        }
                    };

                    if (pIdx == 0) { // treble clef, curling round the G line (v = -0.35)
                        static const float kClef[][3] = {
                            {0.00f, -0.33f, 0.022f}, {0.13f, -0.44f, 0.035f}, {0.03f, -0.60f, 0.050f},
                            {-0.19f, -0.55f, 0.060f}, {-0.28f, -0.30f, 0.060f}, {-0.16f, -0.02f, 0.045f},
                            {0.06f, 0.25f, 0.030f}, {0.19f, 0.55f, 0.030f}, {0.18f, 0.88f, 0.040f},
                            {0.08f, 1.05f, 0.028f}, {-0.02f, 0.88f, 0.030f}, {-0.02f, 0.55f, 0.045f},
                            {0.06f, 0.05f, 0.042f}, {0.13f, -0.45f, 0.038f}, {0.17f, -0.82f, 0.032f},
                            {0.07f, -1.02f, 0.028f}, {-0.09f, -0.97f, 0.030f}
                        };
                        curve(kClef, static_cast<int>(std::size(kClef)));
                        line(-0.07f, -0.90f, -0.075f, -0.90f, 0.085f, 0.085f);
                    } else if (pIdx >= 2) {
                        enum Kind { Eighth, Quarter, DottedQuarter, Half, Whole };
                        struct Note { int step; Kind kind; bool bar; };
                        // Jingle Bells, in pitch steps above the middle line (E5 = 3)
                        static const Note kTune[] = {
                            {3, Quarter, false}, {3, Quarter, false}, {3, Half, false},
                            {3, Quarter, true},  {3, Quarter, false}, {3, Half, false},
                            {3, Quarter, true},  {5, Quarter, false}, {1, DottedQuarter, false}, {2, Eighth, false},
                            {3, Whole, true}
                        };
                        const Note note = kTune[(pIdx - 2) % std::size(kTune)];
                        const float v = note.step * 0.175f;
                        if (note.bar) line(-0.62f, 0.70f, -0.62f, -0.70f, 0.022f, 0.022f);
                        for (float ledger = 1.05f; ledger <= v + 0.01f; ledger += 0.35f) {
                            line(-0.30f, ledger, 0.30f, ledger, 0.022f, 0.022f);
                        }
                        if (note.kind == Half || note.kind == Whole) { // hollow head: a slanted ring
                            const float rx = note.kind == Whole ? 0.21f : 0.17f;
                            for (int k = 0; k < 20; ++k) {
                                const float a0 = kTwoPi * k / 20, a1 = kTwoPi * (k + 1) / 20;
                                const float x0 = rx * std::cos(a0), y0 = 0.115f * std::sin(a0);
                                const float x1 = rx * std::cos(a1), y1 = 0.115f * std::sin(a1);
                                line(0.94f * x0 - 0.34f * y0, v + 0.34f * x0 + 0.94f * y0,
                                     0.94f * x1 - 0.34f * y1, v + 0.34f * x1 + 0.94f * y1, 0.038f, 0.038f);
                            }
                        } else {
                            line(-0.05f, v - 0.022f, 0.05f, v + 0.022f, 0.14f, 0.14f);
                        }
                        if (note.kind == DottedQuarter) line(0.32f, v + 0.09f, 0.321f, v + 0.09f, 0.05f, 0.05f);
                        if (note.kind != Whole) {
                            const float sgn = v > 0.0f ? -1.0f : 1.0f; // stems point back into the staff
                            const float sx = sgn > 0.0f ? 0.155f : -0.155f;
                            const float top = v + 1.05f * sgn;
                            line(sx, v, sx, top, 0.028f, 0.028f);
                            if (note.kind == Eighth) {
                                const float kFlag[][3] = {
                                    {sx, top, 0.035f}, {sx + 0.08f, top - 0.22f * sgn, 0.050f},
                                    {sx + 0.24f, top - 0.40f * sgn, 0.038f}, {sx + 0.20f, top - 0.68f * sgn, 0.012f}
                                };
                                curve(kFlag, 4);
                            }
                        }
                    }
                    continue;
                }

                if (coat.emissionMode == CoatEmissionMode::PaintDrips) {
                    // Paint pools where the pen lingers: slow parts drip often and long, fast ones hardly
                    size_t from = segIdx, to = segIdx + 1;
                    while (from > 0 && s - arcLengths[from] < 2.0f * baseWidth) --from;
                    while (to + 1 < N && arcLengths[to] - s < 2.0f * baseWidth) ++to;
                    const double took = points[to].timestampSec - points[from].timestampSec;
                    const float speed = took > 1e-4 ? (arcLengths[to] - arcLengths[from]) / static_cast<float>(took) : 0.0f;
                    const float wet = std::clamp(1.15f - speed / 220.0f, 0.12f, 1.0f);
                    auto hash = [pIdx](uint32_t seed) { return ModulatorEvaluator::Hash1D(pIdx, seed); };
                    if (hash(11u) > 0.20f + 0.45f * wet) continue;

                    const float age = ageOf(ptA.timestampSec + (ptB.timestampSec - ptA.timestampSec) * t);
                    const float left = 1.0f - std::clamp(age / (1.0f + 1.2f * hash(23u)), 0.0f, 1.0f);
                    const float grown = 1.0f - left * left * left;
                    const float reach = hash(37u);
                    const float length = baseWidth * (0.25f + 4.5f * reach * reach * wet) * grown;
                    const float w = rStart * (0.55f + 0.5f * hash(41u)); // thickness of this drip
                    const float x = center.x + (hash(53u) - 0.5f) * gap * 0.6f;
                    const float y = center.y + 0.45f * rStart; // lower edge of the stroke
                    const float bead = y + length;
                    emit({ x, y }, { x, y + 0.35f * length }, w, 0.45f * w, packed);
                    emit({ x, y + 0.35f * length }, { x, y + 0.75f * length }, 0.45f * w, 0.36f * w, packed);
                    emit({ x, y + 0.75f * length }, { x, bead }, 0.36f * w, 0.68f * w, packed);
                    float shineAlpha = 1.0f;
                    const ColorRgba shine = ModulatorEvaluator::ComputeCoatColor(coat, baseColor, 0.0f, 0.30f, shineAlpha);
                    const CapsuleVec2 glint{ x - 0.25f * w, bead - 0.15f * w };
                    emit(glint, { glint.x, glint.y - 0.2f * w }, 0.14f * w, 0.10f * w,
                         PackPremultipliedGpuColor(shine, shineAlpha * mod.opacityScale));
                    continue;
                }

                if (coat.triangleFan) {
                    // Flat-based triangle: base along the stroke, apex hanging toward 'dir'
                    const float W = ((pr > 0.01f) ? pr : baseWidth * 0.5f) * coat.widthScale;
                    const float H = std::max(lenBase * mod.particleLength, 0.1f);
                    constexpr int K = 9;
                    const float rr = W / K * 1.15f;
                    const CapsuleVec2 apex{ center.x + dir.x * H, center.y + dir.y * H };
                    for (int k = 0; k < K; ++k) {
                        const float o = -(W - rr) + 2.0f * (W - rr) * (static_cast<float>(k) + 0.5f) / K;
                        CapsuleVec2 b0{ center.x + tan.x * o + dir.x * rr, center.y + tan.y * o + dir.y * rr };
                        emit(b0, apex, rr, rr * 0.12f, packed);
                    }
                    continue;
                }

                CapsuleInstance inst{};
                inst.pointA = startPos;
                inst.pointB = endPos;
                inst.radii = { rStart, rEnd };
                inst.colorRgba = packed;
                inst.colorRgbaEnd = packed;
                outInstances.push_back(inst);
            }
        }
    }
    if (coatEnds) coatEnds->push_back(static_cast<uint32_t>(outInstances.size()));
}

} // namespace Folio
