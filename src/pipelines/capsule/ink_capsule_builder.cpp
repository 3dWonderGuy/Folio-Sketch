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

// Spacing along the path that a brush's lines need; 0 means the stroke's own points are enough.
// Waves are only as smooth as the points they are evaluated at, and a fast stroke has few.
double BrushStepMm(const Brush& brush, float baseWidth) {
    const double width = std::max(baseWidth, 0.1f);
    double step = 0.0;
    const auto need = [&](double s) { step = step == 0.0 ? s : std::min(step, s); };
    for (const auto& coat : brush.coats) {
        if (coat.paintMethod != PaintMethod::Line) continue;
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

// The shape for stamp number `index`: through the list once, then round again from stampRepeatFrom.
const StampShape& StampAt(const BrushCoatSpec& coat, size_t index) {
    const size_t count = coat.stamps.size();
    if (index < count) return coat.stamps[index];
    const size_t from = static_cast<size_t>(std::clamp(coat.stampRepeatFrom, 0, static_cast<int>(count) - 1));
    return coat.stamps[from + (index - count) % (count - from)];
}

// The value at `t`, 0 to 1, between b and c on a smooth curve through a, b, c and d (Catmull-Rom).
float CurveThrough(float a, float b, float c, float d, float t) {
    return 0.5f * (2.0f * b + (c - a) * t + (2.0f * a - 5.0f * b + 4.0f * c - d) * t * t +
                   (3.0f * b - a - 3.0f * c + d) * t * t * t);
}

// A stamp of a coat that is woven with another: where its pieces start, and how high it lies.
struct WovenStamp {
    size_t begin = 0;
    float depth = 0.0f;
};
using WovenStrand = std::vector<WovenStamp>;

// Puts the pieces of neighbouring coats in a new order, so that they cross over and under each
// other: the first stamp of every strand, lowest first, then the second of every strand, and so on.
// The strands are the last thing in `pieces`. Empties `strands`.
void WeaveStrands(std::vector<WovenStrand>& strands, std::vector<CapsuleInstance>& pieces) {
    struct Range { size_t begin, end; float depth; };

    // Walk backwards to find where each stamp ends: where the next one starts
    std::vector<std::vector<Range>> ranges(strands.size());
    size_t end = pieces.size();
    size_t longest = 0;
    for (size_t s = strands.size(); s-- > 0;) {
        ranges[s].resize(strands[s].size());
        longest = std::max(longest, strands[s].size());
        for (size_t i = strands[s].size(); i-- > 0;) {
            ranges[s][i] = { strands[s][i].begin, end, strands[s][i].depth };
            end = strands[s][i].begin;
        }
    }

    std::vector<CapsuleInstance> ordered;
    ordered.reserve(pieces.size() - end);
    std::vector<Range> level; // The stamps that lie at the same place
    for (size_t i = 0; i < longest; ++i) {
        level.clear();
        for (const auto& strand : ranges) {
            if (i < strand.size()) level.push_back(strand[i]);
        }
        std::stable_sort(level.begin(), level.end(), [](const Range& a, const Range& b) { return a.depth < b.depth; });
        for (const Range& r : level) ordered.insert(ordered.end(), pieces.begin() + r.begin, pieces.begin() + r.end);
    }
    std::copy(ordered.begin(), ordered.end(), pieces.begin() + end);
    strands.clear();
}

// Draws one stamp at `center` with its x axis along `dir`. `scale` turns the shape's x and y into
// mm, and `radiusScale` its thickness.
void EmitStamp(const StampShape& shape, CapsuleVec2 center, CapsuleVec2 dir, CapsuleVec2 scale,
               float radiusScale, uint32_t color, std::vector<CapsuleInstance>& out) {
    constexpr int kPartsPerCurve = 6; // Straight pieces between two points of a curved path

    // From the shape's own axes to the page
    const auto place = [&](float x, float y) {
        const float along = x * scale.x, across = y * scale.y;
        return CapsuleVec2{ center.x + dir.x * along - dir.y * across, center.y + dir.y * along + dir.x * across };
    };
    const auto line = [&](const StampPoint& a, const StampPoint& b) {
        CapsuleInstance piece{};
        piece.pointA = place(a.x, a.y);
        piece.pointB = place(b.x, b.y);
        piece.radii = { a.radius * radiusScale, b.radius * radiusScale };
        piece.colorRgba = color;
        piece.colorRgbaEnd = color;
        out.push_back(piece);
    };

    for (const StampPath& path : shape.paths) {
        const std::vector<StampPoint>& points = path.points;
        // A single point is a dot
        if (points.size() == 1) line(points[0], points[0]);

        for (size_t i = 0; i + 1 < points.size(); ++i) {
            const StampPoint& from = points[i];
            const StampPoint& to = points[i + 1];
            if (!path.curved) {
                line(from, to);
                continue;
            }
            // The points on either side decide how the curve bends; the ends use themselves
            const StampPoint& before = points[i > 0 ? i - 1 : 0];
            const StampPoint& after = points[std::min(i + 2, points.size() - 1)];
            StampPoint last = from;
            for (int k = 1; k <= kPartsPerCurve; ++k) {
                const float t = static_cast<float>(k) / kPartsPerCurve;
                const StampPoint next{ CurveThrough(before.x, from.x, to.x, after.x, t),
                                       CurveThrough(before.y, from.y, to.y, after.y, t),
                                       from.radius + (to.radius - from.radius) * t };
                line(last, next);
                last = next;
            }
        }
    }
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
    std::vector<float> speeds(N, 0.0f);
    std::vector<float> flows(N, 1.0f);
    std::vector<CapsuleVec2> normals(N);
    std::vector<CapsuleVec2> tangents(N);

    float totalLen = 0.0f;

    for (size_t i = 1; i < N; ++i) {
        float dx = static_cast<float>(points[i].x - points[i - 1].x);
        float dy = static_cast<float>(points[i].y - points[i - 1].y);
        float segLen = std::sqrt(dx * dx + dy * dy);
        totalLen += segLen;
        arcLengths[i] = totalLen;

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

        // Flow factor calculation: higher speed -> hydrodynamic thinning
        float maxSpd = 1500.0f;
        float normSpeed = std::clamp(speeds[i] / maxSpd, 0.0f, 1.0f);
        flows[i] = 1.0f - normSpeed * 0.7f;
    }
    tangents[N - 1] = tangents[N - 2];
    normals[N - 1]  = normals[N - 2];
    speeds[0]       = speeds[1];
    flows[0]        = flows[1];

    const float invTotalLen = (totalLen > 1e-4f) ? (1.0f / totalLen) : 0.0f;
    const float timeSeconds = static_cast<float>(currentTimeSec);
    const float tEnd = (strokeEndTimeSec > 0.0 && currentTimeSec >= strokeEndTimeSec)
        ? static_cast<float>(currentTimeSec - strokeEndTimeSec) : 0.0f;
    auto ageOf = [&](double ts) -> float {
        return (ts > 0.0 && currentTimeSec >= ts) ? static_cast<float>(currentTimeSec - ts) : 10.0f;
    };

    // Estimate capacity: lines need (N-1) per coat, stamps need approx (totalLen / gap)
    size_t approxCount = 0;
    for (const auto& coat : brush.coats) {
        if (coat.paintMethod == PaintMethod::Line) {
            approxCount += (N - 1);
        } else {
            float gap = (coat.stampGapRatio > 0.0f) ? (coat.stampGapRatio * baseWidth) : coat.stampGapMm;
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

    // True if coat `i` and the one after it cross over and under each other
    const auto weavesWithNext = [&brush](size_t i) {
        return i + 1 < brush.coats.size() && brush.coats[i].weaveWithNext &&
               brush.coats[i].paintMethod == PaintMethod::Stamps && brush.coats[i + 1].paintMethod == PaintMethod::Stamps;
    };
    std::vector<WovenStrand> strands; // The woven coats collected so far

    // 2. Synthesize each coat sequentially
    for (size_t coatIndex = 0; coatIndex < brush.coats.size(); ++coatIndex) {
        const BrushCoatSpec& coat = brush.coats[coatIndex];
        // The previous coat ends here. If it was the last of a weave, put the strands in order first.
        if (coatIndex > 0) {
            if (!strands.empty() && !weavesWithNext(coatIndex - 1)) WeaveStrands(strands, outInstances);
            if (coatEnds) coatEnds->push_back(static_cast<uint32_t>(outInstances.size()));
        }
        const bool woven = weavesWithNext(coatIndex) || (coatIndex > 0 && weavesWithNext(coatIndex - 1));
        if (woven) strands.emplace_back();
        if (coat.paintMethod == PaintMethod::Line && coat.nib.shape != NibShape::Round) {
            // Flat nib: the same bar stamped along the path. Its width comes from its shape, so it
            // does not depend on how well the direction of travel is known.
            const float aspect = std::max(coat.nib.aspectRatio, 1.0f);
            for (size_t i = 0; i < N; ++i) {
                const auto& pt = points[i];
                const float travel = std::atan2(tangents[i].y, tangents[i].x);
                const PointContext ctx{
                    arcLengths[i], totalLen - arcLengths[i], pt.pressure, speeds[i],
                    tiltOf(pt), travel,
                    arcLengths[i] * invTotalLen,
                    0.0f, timeSeconds, ageOf(pt.timestampSec), tEnd, baseWidth,
                    flows[i]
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
        } else if (coat.paintMethod == PaintMethod::Line) {
            for (size_t i = 0; i < N - 1; ++i) {
                const auto& ptA = points[i];
                const auto& ptB = points[i + 1];

                PointContext ctxA{
                    arcLengths[i], totalLen - arcLengths[i], ptA.pressure, speeds[i],
                    tiltOf(ptA),
                    std::atan2(tangents[i].y, tangents[i].x),
                    arcLengths[i] * invTotalLen,
                    0.0f, timeSeconds, ageOf(ptA.timestampSec), tEnd, baseWidth,
                    flows[i]
                };
                PointContext ctxB{
                    arcLengths[i + 1], totalLen - arcLengths[i + 1], ptB.pressure, speeds[i + 1],
                    tiltOf(ptB),
                    std::atan2(tangents[i + 1].y, tangents[i + 1].x),
                    arcLengths[i + 1] * invTotalLen,
                    0.0f, timeSeconds, ageOf(ptB.timestampSec), tEnd, baseWidth,
                    flows[i + 1]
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
            // Separate stamps
            const float gapBase = (coat.stampGapRatio > 0.0f) ? (coat.stampGapRatio * baseWidth) : coat.stampGapMm;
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

                CapsuleVec2 tan{
                    tangents[segIdx].x + (tangents[segIdx + 1].x - tangents[segIdx].x) * t,
                    tangents[segIdx].y + (tangents[segIdx + 1].y - tangents[segIdx].y) * t
                };
                CapsuleVec2 norm{ -tan.y, tan.x };

                float ptSpeed = speeds[segIdx] + (speeds[segIdx + 1] - speeds[segIdx]) * t;
                float ptFlow  = flows[segIdx] + (flows[segIdx + 1] - flows[segIdx]) * t;

                PointContext ctx{
                    s, totalLen - s, pp, ptSpeed, 0.0f,
                    std::atan2(tan.y, tan.x),
                    s * invTotalLen,
                    static_cast<float>(pIdx),
                    timeSeconds,
                    ageOf(ptA.timestampSec + (ptB.timestampSec - ptA.timestampSec) * t),
                    tEnd, baseWidth,
                    ptFlow
                };

                EvaluatedMods mod = ModulatorEvaluator::EvaluateCoatModulators(coat, ctx, baseWidth);
                if (woven) strands.back().push_back({ outInstances.size(), mod.depth });

                float rStart = ((pr > 0.01f) ? pr : (baseWidth * 0.5f)) * coat.widthScale * mod.radiusScale;
                float rEnd   = rStart * coat.radiusEndRatio;

                CapsuleVec2 center{
                    px + norm.x * mod.lateralOffset + mod.worldOffsetX,
                    py + norm.y * mod.lateralOffset + mod.worldOffsetY
                };

                CapsuleVec2 dir{ 0.0f, 1.0f };
                switch (coat.stampDirection) {
                    case StampDirection::FollowTangent:
                        dir = tan;
                        break;
                    case StampDirection::PerpendicularAlternate:
                        dir = (pIdx % 2 == 0) ? norm : CapsuleVec2{ -norm.x, -norm.y };
                        break;
                    case StampDirection::GravityDown:
                        dir = { 0.0f, 1.0f }; // Always down
                        break;
                    case StampDirection::FixedAngle:
                        dir = { 0.7071f, 0.7071f };
                        break;
                    case StampDirection::NormalHangDown:
                        dir = norm;
                        if (dir.y < 0.0f) dir = { -dir.x, -dir.y };
                        break;
                }

                if (coat.stampAngleRad != 0.0f) {
                    float cA = std::cos(coat.stampAngleRad);
                    float sA = std::sin(coat.stampAngleRad);
                    dir = { dir.x * cA - dir.y * sA, dir.x * sA + dir.y * cA };
                }

                float lenBase = (coat.stampLengthRatio > 0.0f) ? (coat.stampLengthRatio * baseWidth) : coat.stampLengthMm;
                float pLen = std::max(lenBase * mod.stampLength, 0.1f);
                CapsuleVec2 startPos = center;
                CapsuleVec2 endPos{ center.x + dir.x * pLen, center.y + dir.y * pLen };

                float alpha = 1.0f;
                ColorRgba col = ModulatorEvaluator::ComputeCoatColor(coat, baseColor, mod.hueShiftDeg, mod.lightnessShift, alpha);
                float finalAlpha = alpha * mod.opacityScale;
                const uint32_t packed = PackPremultipliedGpuColor(col, finalAlpha);

                if (!coat.stamps.empty()) {
                    // One line width here, in mm; the shape's points are multiples of it
                    const float unit = 2.0f * rStart;
                    EmitStamp(StampAt(coat, pIdx), center, dir, { unit * mod.stampLength, unit }, unit, packed, outInstances);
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
    if (!strands.empty()) WeaveStrands(strands, outInstances);
    if (coatEnds) {
        coatEnds->push_back(static_cast<uint32_t>(outInstances.size()));
        // Woven coats are mixed together, so the first of them takes all the pieces
        for (size_t i = coatEnds->size() - 1; i-- > 0;) {
            if (weavesWithNext(i)) (*coatEnds)[i] = (*coatEnds)[i + 1];
        }
    }
}

} // namespace Folio
