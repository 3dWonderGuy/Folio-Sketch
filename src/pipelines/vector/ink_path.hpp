#pragma once
// InkPath: an outline made of lines and curves, the form a stroke takes when it leaves the app as
// SVG or PDF or is handed to a 2D drawing library.
//
// It is a list of commands ("move here", "line to there") plus the points they use. InkGenerator
// (ink_generator.hpp) makes these outlines. Nothing here depends on another library.

#include <vector>
#include <cstdint>
#include <cmath>
#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <cstdio>

namespace Folio {

// A point of an outline. 32-bit, because an outline can hold thousands of them.
struct PathPoint {
    float x = 0.0f;
    float y = 0.0f;
};

// A box with its sides along the axes: (x0, y0) is the smallest corner, (x1, y1) the largest
struct BoundingBox2D {
    double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;

    constexpr BoundingBox2D() noexcept = default;
    constexpr BoundingBox2D(double x0_, double y0_, double x1_, double y1_) noexcept
        : x0(x0_), y0(y0_), x1(x1_), y1(y1_) {}

    [[nodiscard]] constexpr double width() const noexcept { return x1 - x0; }
    [[nodiscard]] constexpr double height() const noexcept { return y1 - y0; }
    [[nodiscard]] constexpr bool empty() const noexcept { return x1 <= x0 || y1 <= y0; }
};

// The commands an outline is made of, and how many points each one uses
enum class PathVerb : uint8_t {
    MoveTo = 0, // 1 point: start a new loop here
    LineTo,     // 1 point: straight line to here
    CubicTo,    // 3 points: curve with two control points, then its end
    Close       // No points: join the end to the start of the loop
};

// One outline, which can hold several loops. The box around it is kept up to date while points are
// added.
class InkPath {
public:
    // The points as a plain array, for drawing libraries. Valid until the path changes.
    struct PathView {
        size_t size = 0;
        const PathPoint* vertex_data = nullptr;
    };

    InkPath() = default;

    // Adding to the outline
    void moveTo(double x, double y) {
        m_verbs.push_back(PathVerb::MoveTo);
        m_points.push_back({static_cast<float>(x), static_cast<float>(y)});
        updateBounds(x, y);
    }

    void lineTo(double x, double y) {
        m_verbs.push_back(PathVerb::LineTo);
        m_points.push_back({static_cast<float>(x), static_cast<float>(y)});
        updateBounds(x, y);
    }

    void cubicTo(double cx1, double cy1, double cx2, double cy2, double x, double y) {
        m_verbs.push_back(PathVerb::CubicTo);
        m_points.push_back({static_cast<float>(cx1), static_cast<float>(cy1)});
        m_points.push_back({static_cast<float>(cx2), static_cast<float>(cy2)});
        m_points.push_back({static_cast<float>(x), static_cast<float>(y)});
        updateBounds(cx1, cy1);
        updateBounds(cx2, cy2);
        updateBounds(x, y);
    }

    void close() {
        m_verbs.push_back(PathVerb::Close);
    }

    // The same functions spelled with underscores, which FolioNote and InkGenerator use
    void move_to(double x, double y) { moveTo(x, y); }
    void line_to(double x, double y) { lineTo(x, y); }
    void cubic_to(double cx1, double cy1, double cx2, double cy2, double x, double y) { cubicTo(cx1, cy1, cx2, cy2, x, y); }

    // Ready-made closed loops
    void addCircle(double cx, double cy, double r) {
        if (r <= 0.0) return;
        // Four curves make an almost perfect circle when their control points sit this far along
        // the radius
        const double k = 0.5522847498307936 * r;
        moveTo(cx + r, cy);
        cubicTo(cx + r, cy + k, cx + k, cy + r, cx, cy + r);
        cubicTo(cx - k, cy + r, cx - r, cy + k, cx - r, cy);
        cubicTo(cx - r, cy - k, cx - k, cy - r, cx, cy - r);
        cubicTo(cx + k, cy - r, cx + r, cy - k, cx + r, cy);
        close();
    }

    void add_circle(double cx, double cy, double r) { addCircle(cx, cy, r); }

    void addRect(double x, double y, double w, double h) {
        if (w <= 0.0 || h <= 0.0) return;
        moveTo(x, y);
        lineTo(x + w, y);
        lineTo(x + w, y + h);
        lineTo(x, y + h);
        close();
    }

    void add_rect(double x, double y, double w, double h) { addRect(x, y, w, h); }

    // Appends all loops of another outline
    void addPath(const InkPath& other) {
        if (other.empty()) return;
        m_verbs.insert(m_verbs.end(), other.m_verbs.begin(), other.m_verbs.end());
        m_points.insert(m_points.end(), other.m_points.begin(), other.m_points.end());
        if (other.m_hasBounds) {
            updateBounds(other.m_bounds.x0, other.m_bounds.y0);
            updateBounds(other.m_bounds.x1, other.m_bounds.y1);
        }
    }

    void add_path(const InkPath& other) { addPath(other); }

    // Empties the outline but keeps its memory, so it can be refilled cheaply
    void clear() noexcept {
        m_verbs.clear();
        m_points.clear();
        m_bounds = BoundingBox2D{};
        m_hasBounds = false;
    }

    [[nodiscard]] bool empty() const noexcept { return m_verbs.empty(); }
    [[nodiscard]] bool is_empty() const noexcept { return empty(); }

    // The raw commands and points. The references are valid until the path changes or is destroyed.
    [[nodiscard]] const std::vector<PathVerb>& verbs() const noexcept { return m_verbs; }
    [[nodiscard]] const std::vector<PathPoint>& points() const noexcept { return m_points; }

    [[nodiscard]] PathView view() const noexcept {
        return PathView{m_points.size(), m_points.data()};
    }

    // The box around all points. Control points of curves count too, so it can be slightly larger
    // than what is drawn.
    [[nodiscard]] const BoundingBox2D& bounds() const noexcept { return m_bounds; }
    // The same, returning false when the path has no points. `out` may be null.
    bool get_bounding_box(BoundingBox2D* out) const noexcept {
        if (out) *out = m_bounds;
        return m_hasBounds;
    }

    // Reads the text of the "d" attribute of an SVG <path>, with all its commands. Arcs become
    // curves. One unit in the text is one unit here. Nothing if the text is not a valid path.
    [[nodiscard]] static std::optional<InkPath> fromSvgPath(std::string_view d);

    // The outline as text for the "d" attribute of an SVG <path>, with two decimals
    [[nodiscard]] std::string toSvgPath() const {
        std::string s;
        s.reserve(m_verbs.size() * 24);
        char buf[128];
        size_t ptIdx = 0;

        for (PathVerb verb : m_verbs) {
            switch (verb) {
                case PathVerb::MoveTo:
                    if (ptIdx < m_points.size()) {
                        snprintf(buf, sizeof(buf), "M%.2f,%.2f ", m_points[ptIdx].x, m_points[ptIdx].y);
                        s += buf;
                        ptIdx++;
                    }
                    break;
                case PathVerb::LineTo:
                    if (ptIdx < m_points.size()) {
                        snprintf(buf, sizeof(buf), "L%.2f,%.2f ", m_points[ptIdx].x, m_points[ptIdx].y);
                        s += buf;
                        ptIdx++;
                    }
                    break;
                case PathVerb::CubicTo:
                    if (ptIdx + 2 < m_points.size()) {
                        snprintf(buf, sizeof(buf), "C%.2f,%.2f %.2f,%.2f %.2f,%.2f ",
                                 m_points[ptIdx].x, m_points[ptIdx].y,
                                 m_points[ptIdx + 1].x, m_points[ptIdx + 1].y,
                                 m_points[ptIdx + 2].x, m_points[ptIdx + 2].y);
                        s += buf;
                        ptIdx += 3;
                    }
                    break;
                case PathVerb::Close:
                    s += "Z ";
                    break;
            }
        }
        return s;
    }

private:
    // Grows the box to include a point
    void updateBounds(double x, double y) {
        if (!m_hasBounds) {
            m_bounds = BoundingBox2D{x, y, x, y};
            m_hasBounds = true;
        } else {
            m_bounds.x0 = std::min(m_bounds.x0, x);
            m_bounds.y0 = std::min(m_bounds.y0, y);
            m_bounds.x1 = std::max(m_bounds.x1, x);
            m_bounds.y1 = std::max(m_bounds.y1, y);
        }
    }

    std::vector<PathVerb> m_verbs;
    std::vector<PathPoint> m_points; // The points of all commands, one after another
    BoundingBox2D m_bounds{};
    bool m_hasBounds = false; // False until the first point, when m_bounds means nothing
};

} // namespace Folio
