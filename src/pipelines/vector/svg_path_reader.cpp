// InkPath::fromSvgPath: reads the text of the "d" attribute of an SVG <path>.
//
// The text is a list of commands, each a letter and its numbers: "M 0,0 L 5,0 Z". A small letter
// counts from where the last command ended, a capital one from the corner of the page. InkPath only
// knows straight lines and cubic curves, so the other curves are turned into cubic ones.

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <string_view>

#include "core/ink_stroke_data.hpp"
#include "pipelines/vector/ink_path.hpp"

namespace Folio {
namespace {

// Takes numbers from the text, one after another. Not std::strtod, which reads "1.5" differently in
// some languages, and not std::from_chars, which some compilers lack for decimals.
class NumberReader {
 private:
  std::string_view m_text;
  size_t m_at = 0;

  [[nodiscard]] bool IsDigit() const { return Peek() >= '0' && Peek() <= '9'; }

  void SkipSpaces() {
    while (Peek() == ' ' || Peek() == '\t' || Peek() == '\n' || Peek() == '\r' || Peek() == '\f') {
      ++m_at;
    }
  }

  // The sign in front of a number, if there is one: -1 or 1
  double ReadSign() {
    if (Peek() != '-' && Peek() != '+') return 1.0;
    return m_text[m_at++] == '-' ? -1.0 : 1.0;
  }

 public:
  explicit NumberReader(std::string_view text) : m_text(text) {}

  // The next character, or 0 at the end
  [[nodiscard]] char Peek() const { return m_at < m_text.size() ? m_text[m_at] : '\0'; }
  [[nodiscard]] bool IsAtEnd() {
    SkipSpaces();
    return m_at >= m_text.size();
  }

  // The next letter, which starts a command. Nothing if something else comes next.
  std::optional<char> ReadLetter() {
    SkipSpaces();
    const char c = Peek();
    if ((c < 'a' || c > 'z') && (c < 'A' || c > 'Z')) return std::nullopt;
    ++m_at;
    return c;
  }

  // True if the numbers go on, so that the command is used once more without its letter
  [[nodiscard]] bool HasMore() {
    SkipSpaces();
    const char c = Peek();
    return IsDigit() || c == '.' || c == '-' || c == '+' || c == ',';
  }

  // Between two numbers: spaces, with at most one comma
  void SkipSeparator() {
    SkipSpaces();
    if (Peek() == ',') ++m_at;
    SkipSpaces();
  }

  std::optional<double> ReadNumber() {
    const double sign = ReadSign();
    double digits = 0.0;
    int exponent = 0;
    bool hasDigits = false;
    for (; IsDigit(); hasDigits = true) digits = digits * 10.0 + (m_text[m_at++] - '0');
    if (Peek() == '.') {
      ++m_at;
      for (; IsDigit(); hasDigits = true, --exponent) {
        digits = digits * 10.0 + (m_text[m_at++] - '0');
      }
    }
    if (!hasDigits) return std::nullopt;

    if (Peek() == 'e' || Peek() == 'E') {
      ++m_at;
      const double exponentSign = ReadSign();
      if (!IsDigit()) return std::nullopt;
      int written = 0;
      while (IsDigit()) written = std::min(written * 10 + (m_text[m_at++] - '0'), 9999);
      exponent += static_cast<int>(exponentSign) * written;
    }
    const double number = sign * digits * std::pow(10.0, exponent);
    // InkPath stores 32-bit numbers. This is far outside any page.
    if (!(std::abs(number) < 1e9)) return std::nullopt;
    return number;
  }

  // 0 or 1. May be written without a space after it: "a1 1 0 0110 10"
  std::optional<double> ReadFlag() {
    if (Peek() != '0' && Peek() != '1') return std::nullopt;
    return m_text[m_at++] - '0';
  }
};

Point2D Mirror(Point2D p, Point2D center) { return {2.0 * center.x - p.x, 2.0 * center.y - p.y}; }

Point2D Mix(Point2D a, Point2D b, double t) {
  return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

// A curve with one control point, as one with two
void AddQuadratic(InkPath& path, Point2D from, Point2D control, Point2D to) {
  const Point2D a = Mix(from, control, 2.0 / 3.0), b = Mix(to, control, 2.0 / 3.0);
  path.cubicTo(a.x, a.y, b.x, b.y, to.x, to.y);
}

// Part of an ellipse from one point to another. Follows the steps in the SVG standard, "Conversion
// from endpoint to center parameterization".
void AddArc(InkPath& path, Point2D from, double rx, double ry, double tiltDeg, bool isLarge,
            bool isClockwise, Point2D to) {
  if (from.x == to.x && from.y == to.y) return;
  rx = std::abs(rx);
  ry = std::abs(ry);
  if (rx < 1e-9 || ry < 1e-9) {
    path.lineTo(to.x, to.y);
    return;
  }

  // Halfway between the ends, along the axes of the ellipse
  const double tilt = tiltDeg * std::numbers::pi / 180.0;
  const double cosine = std::cos(tilt), sine = std::sin(tilt);
  const double halfX = (from.x - to.x) / 2.0, halfY = (from.y - to.y) / 2.0;
  const double x = cosine * halfX + sine * halfY;
  const double y = cosine * halfY - sine * halfX;

  // An ellipse too small to reach both ends grows until it does
  const double reach = (x / rx) * (x / rx) + (y / ry) * (y / ry);
  if (reach > 1.0) {
    rx *= std::sqrt(reach);
    ry *= std::sqrt(reach);
  }

  // The center
  double away = std::sqrt(std::max(0.0, 1.0 / std::min(reach, 1.0) - 1.0));
  if (isLarge == isClockwise) away = -away;
  const double centerX = away * rx * y / ry, centerY = -away * ry * x / rx;
  const Point2D center(cosine * centerX - sine * centerY + (from.x + to.x) / 2.0,
                       sine * centerX + cosine * centerY + (from.y + to.y) / 2.0);

  // From which angle to which
  const double start = std::atan2((y - centerY) / ry, (x - centerX) / rx);
  double turn = std::atan2((-y - centerY) / ry, (-x - centerX) / rx) - start;
  if (isClockwise && turn < 0.0) turn += 2.0 * std::numbers::pi;
  if (!isClockwise && turn > 0.0) turn -= 2.0 * std::numbers::pi;

  // One curve for every quarter of the ellipse is exact enough
  const int parts =
      std::max(1, static_cast<int>(std::ceil(std::abs(turn) / (std::numbers::pi / 2.0) - 1e-9)));
  const double step = turn / parts;
  const double handle = 4.0 / 3.0 * std::tan(step / 4.0);
  const auto place = [&](double unitX, double unitY) {
    return Point2D(center.x + cosine * rx * unitX - sine * ry * unitY,
                   center.y + sine * rx * unitX + cosine * ry * unitY);
  };
  for (int i = 0; i < parts; ++i) {
    const double a = start + step * i, b = a + step;
    const Point2D first =
        place(std::cos(a) - handle * std::sin(a), std::sin(a) + handle * std::cos(a));
    const Point2D second =
        place(std::cos(b) + handle * std::sin(b), std::sin(b) - handle * std::cos(b));
    const Point2D end = i + 1 == parts ? to : place(std::cos(b), std::sin(b));
    path.cubicTo(first.x, first.y, second.x, second.y, end.x, end.y);
  }
}

// How many numbers a command takes, or -1 if there is no such command
int CountNumbers(char capital) {
  switch (capital) {
    case 'Z': return 0;
    case 'H':
    case 'V': return 1;
    case 'M':
    case 'L':
    case 'T': return 2;
    case 'S':
    case 'Q': return 4;
    case 'C': return 6;
    case 'A': return 7;
    default: return -1;
  }
}

}  // namespace

std::optional<InkPath> InkPath::fromSvgPath(std::string_view d) {
  InkPath path;
  NumberReader reader(d);
  Point2D at;       // Where the last command ended
  Point2D start;    // Of this loop
  Point2D control;  // The last control point, which a smooth curve (S or T) goes on from
  char last = 0;    // The last command, as a capital letter

  while (!reader.IsAtEnd()) {
    const std::optional<char> letter = reader.ReadLetter();
    if (!letter) return std::nullopt;
    const bool isRelative = *letter >= 'a';
    char command = isRelative ? static_cast<char>(*letter - 'a' + 'A') : *letter;
    const int count = CountNumbers(command);
    if (count < 0 || (last == 0 && command != 'M')) return std::nullopt;

    if (command == 'Z') {
      path.close();
      at = start;
      last = 'Z';
      continue;
    }

    bool isFirst = true;
    do {
      double n[7] = {};
      for (int i = 0; i < count; ++i) {
        if (!isFirst || i > 0) reader.SkipSeparator();
        if (reader.IsAtEnd()) return std::nullopt;
        const bool isFlag = command == 'A' && (i == 3 || i == 4);
        const auto number = isFlag ? reader.ReadFlag() : reader.ReadNumber();
        if (!number) return std::nullopt;
        n[i] = *number;
      }
      isFirst = false;

      const Point2D origin = isRelative ? at : Point2D();
      const auto point = [&](int i) { return Point2D(origin.x + n[i], origin.y + n[i + 1]); };
      Point2D end = at;
      switch (command) {
        case 'M':
          end = start = point(0);
          path.moveTo(end.x, end.y);
          break;
        case 'L':
          end = point(0);
          path.lineTo(end.x, end.y);
          break;
        case 'H':
          end.x = origin.x + n[0];
          path.lineTo(end.x, end.y);
          break;
        case 'V':
          end.y = origin.y + n[0];
          path.lineTo(end.x, end.y);
          break;
        case 'C':
        case 'S': {
          const bool isSmooth = command == 'S';
          const bool followsCurve = last == 'C' || last == 'S';
          const Point2D first = !isSmooth ? point(0) : followsCurve ? Mirror(control, at) : at;
          control = point(isSmooth ? 0 : 2);
          end = point(isSmooth ? 2 : 4);
          path.cubicTo(first.x, first.y, control.x, control.y, end.x, end.y);
          break;
        }
        case 'Q':
        case 'T': {
          const bool isSmooth = command == 'T';
          const bool followsCurve = last == 'Q' || last == 'T';
          control = !isSmooth ? point(0) : followsCurve ? Mirror(control, at) : at;
          end = point(isSmooth ? 0 : 2);
          AddQuadratic(path, at, control, end);
          break;
        }
        case 'A':
          end = point(5);
          AddArc(path, at, n[0], n[1], n[2], n[3] != 0.0, n[4] != 0.0, end);
          break;
      }
      at = end;
      last = command;
      if (command == 'M') command = 'L';  // More numbers after a move are lines
    } while (reader.HasMore());
  }
  return path;
}

}  // namespace Folio
