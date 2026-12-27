#include "folio_backends/common/gl_capsule_renderer.hpp"

#include "folio_backends/common/coat_plan.hpp"
#include "folio_backends/common/display_surface_transform.hpp"
#include "folio_backends/common/gl_program.hpp"
#include "folio_backends/common/log.hpp"

#if defined(__ANDROID__)
#include <GLES3/gl3.h>
#elif defined(_WIN32)
#include "folio_backends/common/gl_loader.hpp"
#else
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#endif

#include <algorithm>
#include <cmath>
#include <string>

namespace Folio::Backends {
namespace {

constexpr const char* kPart = "Ink";  // In the log

// -------------------------------------------------------------------------------------------------
// Shaders: small programs that run on the graphics chip
// -------------------------------------------------------------------------------------------------

// Runs for each corner of a capsule's rectangle, and says where on the screen it goes.
// ComputeNdc comes from display_surface_transform.cpp.
constexpr const char* kCapsuleVertexShader = R"(
layout(location = 0) in vec2 aQuadPos;   // The corner: -1 or 1 in both directions
layout(location = 1) in vec2 aPointA;    // The capsule, in mm. See CapsuleInstance.
layout(location = 2) in vec2 aPointB;
layout(location = 3) in vec2 aRadii;
layout(location = 4) in vec4 aColor;
layout(location = 5) in vec4 aColorEnd;
uniform vec4 uTransform;                 // panX, panY, zoom, soft edge in pixels
uniform vec2 uViewport;                  // Pixels
uniform vec2 uThin;                      // Thinnest line in pixels, and how pale it may get
uniform mat4 uSurfaceTransform;
out vec2 vWorldPos;
flat out vec2 vPointA;
flat out vec2 vPointB;
flat out vec2 vRadii;
flat out float vFurther;                 // How much further on, for each mm beside the line
flat out vec4 vColor;
flat out vec4 vColorEnd;
void main() {
    // Along the capsule, and across it
    vec2 delta = aPointB - aPointA;
    float segLen = length(delta);
    vec2 u = (segLen > 1e-5) ? (delta / segLen) : vec2(1.0, 0.0);
    vec2 n = vec2(-u.y, u.x);

    // The rectangle holds the round ends, and a little more for the soft edge
    float zoom = max(uTransform.z, 1e-4);
    float padWorld = max(uTransform.w, 2.0) / zoom;
    // A line thinner than a pixel would hit some pixels and miss others, and look broken. So it is
    // drawn a little wider, and paler instead, but never so pale that it cannot be seen.
    float thinnest = max(0.5 * uThin.x, 1e-3) / zoom;
    vec2 radii = max(aRadii, vec2(thinnest));
    vec2 strength = clamp(aRadii / thinnest, uThin.y, 1.0);
    float maxR = max(radii.x, radii.y) + padWorld;
    vec2 mid = 0.5 * (aPointA + aPointB);
    float halfSpanU = 0.5 * segLen + maxR;
    vec2 worldPos = mid + u * (aQuadPos.x * halfSpanU) + n * (aQuadPos.y * maxR);

    vec2 screenPos = worldPos * zoom + uTransform.xy;
    gl_Position = ComputeNdc(screenPos, uViewport, uSurfaceTransform);
    vWorldPos   = worldPos;
    vPointA     = aPointA;
    vPointB     = aPointB;
    vRadii      = radii;
    // How much thicker it gets for each mm along. At 1 the thick end covers all of the rest.
    float growth = clamp((radii.y - radii.x) / max(segLen, 1e-5), -0.999, 0.999);
    vFurther    = growth / sqrt(1.0 - growth * growth);
    vColor      = aColor * strength.x;  // The color is premultiplied, so this is its opacity too
    vColorEnd   = aColorEnd * strength.y;
}
)";

// Runs for each pixel of the rectangle, and gives it a color
constexpr const char* kCapsuleFragmentShader = R"(
in vec2 vWorldPos;
flat in vec2 vPointA;
flat in vec2 vPointB;
flat in vec2 vRadii;
flat in float vFurther;
flat in vec4 vColor;
flat in vec4 vColorEnd;
uniform vec4 uTransform;                 // panX, panY, zoom, soft edge in pixels
uniform vec2 uGrain;                     // How strong, 0 to 1, and cells to the mm
uniform float uSoftness;                 // How much of the capsule fades out, 0 to 1
out vec4 fragColor;

// A number from 0 to 1 that looks random, but is always the same for the same place
float hash21(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
// The same, going smoothly from one cell to the next
float vnoise(vec2 p) {
    vec2 i = floor(p); vec2 f = fract(p); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash21(i), hash21(i + vec2(1.0, 0.0)), f.x),
               mix(hash21(i + vec2(0.0, 1.0)), hash21(i + vec2(1.0, 1.0)), f.x), f.y);
}

void main() {
    // The place on the line in the middle that this pixel belongs to: t is 0 at its start and 1 at
    // its end. If the line gets thicker along the way, that is a little further on than the nearest
    // place. Without this the round ends stick out of the edge, and a sharp point gets bumps.
    vec2 ab = vPointB - vPointA;
    vec2 ap = vWorldPos - vPointA;
    float lenSq = dot(ab, ab);
    float across = abs(ap.x * ab.y - ap.y * ab.x);
    float t = (lenSq > 1e-8) ? clamp((dot(ap, ab) + across * vFurther) / lenSq, 0.0, 1.0) : 0.0;
    vec2 closestPt = vPointA + t * ab;
    float dist = length(vWorldPos - closestPt);

    // How far inside the ink this pixel is, mm. Below 0 is outside.
    float r = mix(vRadii.x, vRadii.y, t);
    float sdfWorld = r - dist;

    // The edge fades over a few pixels. fwidth says how many mm one is here; near the middle of a
    // capsule it can be far off, and then the zoom is used.
    float zoom = max(uTransform.z, 1e-4);
    float fw = fwidth(dist - r);
    float aaWidthWorld = uTransform.w * ((fw > 1e-6 && fw < 4.0 / zoom) ? fw : (1.0 / zoom));
    float edgeAlpha = smoothstep(-0.5 * aaWidthWorld, 0.5 * aaWidthWorld, sdfWorld);
    if (edgeAlpha <= 0.0) {
        discard;
    }

    // The tip of a pencil presses less toward its edge
    if (uSoftness > 0.0) {
        edgeAlpha *= clamp(sdfWorld / max(r * uSoftness, 1e-4), 0.0, 1.0);
    }

    // Paper: coarse and fine roughness together. The pen skips the low places, sooner near its edge.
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
)";

// These two put a layer on the page, at the opacity of the stroke. One triangle that is larger than
// the page covers all of it; its corners follow from their number.
constexpr const char* kLayerVertexShader = R"(
out vec2 vUv;
void main() {
    vUv = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(vUv * 2.0 - 1.0, 0.0, 1.0);
}
)";
constexpr const char* kLayerFragmentShader = R"(
in vec2 vUv;
uniform sampler2D uLayer;
uniform float uOpacity;
out vec4 fragColor;
void main() { fragColor = texture(uLayer, vUv) * uOpacity; }
)";

// Tells OpenGL where the parts of a CapsuleInstance are in the bound buffer, from capsule `first`
// on
void DescribeCapsules(size_t first) {
  const auto describe = [&](GLuint location, GLint count, GLenum type, GLboolean asShare,
                            size_t offset) {
    const size_t start = first * sizeof(CapsuleInstance) + offset;
    glVertexAttribPointer(location, count, type, asShare, sizeof(CapsuleInstance),
                          reinterpret_cast<const void*>(start));
  };
  describe(1, 2, GL_FLOAT, GL_FALSE, offsetof(CapsuleInstance, pointA));
  describe(2, 2, GL_FLOAT, GL_FALSE, offsetof(CapsuleInstance, pointB));
  describe(3, 2, GL_FLOAT, GL_FALSE, offsetof(CapsuleInstance, radii));
  // The bytes 0 to 255 become 0 to 1
  describe(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, offsetof(CapsuleInstance, colorRgba));
  describe(5, 4, GL_UNSIGNED_BYTE, GL_TRUE, offsetof(CapsuleInstance, colorRgbaEnd));
}

}  // namespace

// -------------------------------------------------------------------------------------------------
// Start and stop
// -------------------------------------------------------------------------------------------------

GlCapsuleRenderer::GlCapsuleRenderer() = default;
GlCapsuleRenderer::~GlCapsuleRenderer() { Shutdown(); }

bool GlCapsuleRenderer::Init() {
  if (m_program) return true;

  const std::string version = kShaderVersion;
  m_program = MakeProgram(kPart, version + GetGlslNdcSnippet() + kCapsuleVertexShader,
                          version + kCapsuleFragmentShader);
  m_layerProgram = MakeProgram(kPart, version + kLayerVertexShader, version + kLayerFragmentShader);
  if (!m_program || !m_layerProgram) {
    Shutdown();
    return false;
  }
  m_viewPlace = glGetUniformLocation(m_program, "uTransform");
  m_sizePlace = glGetUniformLocation(m_program, "uViewport");
  m_grainPlace = glGetUniformLocation(m_program, "uGrain");
  m_softnessPlace = glGetUniformLocation(m_program, "uSoftness");
  m_thinPlace = glGetUniformLocation(m_program, "uThin");
  m_surfacePlace = glGetUniformLocation(m_program, "uSurfaceTransform");
  m_layerPicturePlace = glGetUniformLocation(m_layerProgram, "uLayer");
  m_layerOpacityPlace = glGetUniformLocation(m_layerProgram, "uOpacity");

  glGenVertexArrays(1, &m_layout);
  glGenVertexArrays(1, &m_layerLayout);  // Stays empty, but OpenGL wants one
  glGenBuffers(1, &m_rectangle);
  glGenBuffers(1, &m_capsules);
  glBindVertexArray(m_layout);

  // The rectangle: two triangles
  constexpr float kCorners[] = {-1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1};
  glBindBuffer(GL_ARRAY_BUFFER, m_rectangle);
  glBufferData(GL_ARRAY_BUFFER, sizeof(kCorners), kCorners, GL_STATIC_DRAW);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);

  // The capsules: the same values for all corners of a rectangle, then on to the next capsule
  glBindBuffer(GL_ARRAY_BUFFER, m_capsules);
  for (GLuint location = 1; location <= 5; ++location) {
    glEnableVertexAttribArray(location);
    glVertexAttribDivisor(location, 1);
  }
  DescribeCapsules(0);
  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);

  Log(LogLevel::Info, kPart, "ready, with %s on %s",
      reinterpret_cast<const char*>(glGetString(GL_VERSION)),
      reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
  return true;
}

void GlCapsuleRenderer::Shutdown() {
  // Without Init there may be no OpenGL at all
  if (m_layout) {
    glDeleteVertexArrays(1, &m_layout);
    glDeleteVertexArrays(1, &m_layerLayout);
    glDeleteBuffers(1, &m_rectangle);
    glDeleteBuffers(1, &m_capsules);
  }
  if (m_layer) {
    glDeleteFramebuffers(1, &m_layer);
    glDeleteTextures(1, &m_layerPicture);
  }
  if (m_program) glDeleteProgram(m_program);
  if (m_layerProgram) glDeleteProgram(m_layerProgram);
  m_layout = m_layerLayout = m_rectangle = m_capsules = 0;
  m_layer = m_layerPicture = m_program = m_layerProgram = 0;
  m_capacity = 0;
  m_layerWidth = m_layerHeight = 0;
}

// -------------------------------------------------------------------------------------------------
// Drawing
// -------------------------------------------------------------------------------------------------

void GlCapsuleRenderer::Render(std::span<const CapsuleInstance> capsules,
                               std::span<const uint32_t> coatEnds, const CanvasTransform& view,
                               int widthPx, int heightPx, const CapsuleBrush& brush,
                               std::span<const BrushCoatSpec> coats,
                               const float* surfaceTransform) {
  if (!m_program || capsules.empty() || widthPx <= 0 || heightPx <= 0) return;

  Upload(capsules);
  PlanCoats(capsules, coatEnds, coats, brush, m_plan);

  glDisable(GL_CULL_FACE);
  glDisable(GL_DEPTH_TEST);
  glEnable(GL_BLEND);
  const Target target{view, widthPx, heightPx, surfaceTransform};
  for (const CoatDraw& coat : m_plan) {
    if (coat.layered) {
      DrawThroughLayer(target, coat, capsules.subspan(coat.first, coat.count));
    } else {
      glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
      DrawCapsules(target, coat);
    }
  }
  glUseProgram(0);
}

void GlCapsuleRenderer::SetEdgeStyle(const EdgeStyle& edge) {
  m_edge.softEdgePx = std::clamp(edge.softEdgePx, 0.5f, 4.0f);
  m_edge.thinnestPx = std::clamp(edge.thinnestPx, 0.0f, 3.0f);
  m_edge.palest = std::clamp(edge.palest, 0.0f, 1.0f);
}

void GlCapsuleRenderer::Upload(std::span<const CapsuleInstance> capsules) {
  glBindBuffer(GL_ARRAY_BUFFER, m_capsules);
  if (capsules.size() > m_capacity) {
    // At least twice as large, so that a growing stroke does not need this on every frame
    constexpr size_t kLeast = 4096;
    m_capacity = std::max({kLeast, m_capacity * 2, capsules.size()});
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(m_capacity * sizeof(CapsuleInstance)),
                 nullptr, GL_DYNAMIC_DRAW);
    Log(LogLevel::Info, kPart, "room for %zu capsules, %zu KB", m_capacity,
        m_capacity * sizeof(CapsuleInstance) / 1024);
  }
  glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(capsules.size_bytes()),
                  capsules.data());
  glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void GlCapsuleRenderer::DrawCapsules(const Target& target, const CoatDraw& coat) const {
  glUseProgram(m_program);
  glUniform4f(m_viewPlace, target.view.panX, target.view.panY, target.view.zoom, m_edge.softEdgePx);
  glUniform2f(m_thinPlace, m_edge.thinnestPx, m_edge.palest);
  glUniform2f(m_sizePlace, static_cast<float>(target.widthPx), static_cast<float>(target.heightPx));
  glUniform2f(m_grainPlace, coat.brush.grain, coat.brush.grainScale);
  glUniform1f(m_softnessPlace, coat.brush.softness);
  glUniformMatrix4fv(m_surfacePlace, 1, GL_FALSE,
                     target.surfaceTransform ? target.surfaceTransform : kIdentityMatrix4x4.data());

  // OpenGL ES 3.0 always starts at the first capsule of the buffer, so the start is moved instead
  glBindVertexArray(m_layout);
  glBindBuffer(GL_ARRAY_BUFFER, m_capsules);
  DescribeCapsules(coat.first);
  glDrawArraysInstanced(GL_TRIANGLES, 0, 6, static_cast<GLsizei>(coat.count));
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glBindVertexArray(0);
}

void GlCapsuleRenderer::DrawThroughLayer(const Target& target, const CoatDraw& coat,
                                         std::span<const CapsuleInstance> capsules) {
  GLint page = 0;
  GLint viewport[4] = {};
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &page);
  glGetIntegerv(GL_VIEWPORT, viewport);

  // Only the part with this ink is cleared and copied. That matters: a tablet screen has millions
  // of pixels, and a word covers a small part of them.
  Box box = FindBox(target, capsules, viewport[2], viewport[3]);
  const bool wasLimited = glIsEnabled(GL_SCISSOR_TEST);
  GLint limit[4] = {};
  if (wasLimited) {
    glGetIntegerv(GL_SCISSOR_BOX, limit);  // On the page, so the viewport's corner is taken off
    const int x0 = std::max(box.x, limit[0] - viewport[0]);
    const int y0 = std::max(box.y, limit[1] - viewport[1]);
    const int x1 = std::min(box.x + box.width, limit[0] - viewport[0] + limit[2]);
    const int y1 = std::min(box.y + box.height, limit[1] - viewport[1] + limit[3]);
    box = {x0, y0, x1 - x0, y1 - y0};
  }
  if (box.IsEmpty()) return;  // Not on the screen
  PrepareLayer(viewport[2], viewport[3]);

  // On the layer, a pixel keeps the most solid ink that any capsule gave it. Only a pencil adds up.
  glBindFramebuffer(GL_FRAMEBUFFER, m_layer);
  glViewport(0, 0, viewport[2], viewport[3]);
  glEnable(GL_SCISSOR_TEST);
  glScissor(box.x, box.y, box.width, box.height);
  glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  glBlendEquation(coat.brush.addsUp ? GL_FUNC_ADD : GL_MAX);
  glBlendFunc(GL_ONE, coat.brush.addsUp ? GL_ONE_MINUS_SRC_ALPHA : GL_ONE);
  DrawCapsules(target, coat);
  glBlendEquation(GL_FUNC_ADD);

  // Then the layer goes on the page
  glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(page));
  glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
  glScissor(viewport[0] + box.x, viewport[1] + box.y, box.width, box.height);
  switch (coat.brush.blend) {
    case CoatBlendMode::Multiply:  // Darkens what is below, like a real highlighter
      glBlendFunc(GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA);
      break;
    case CoatBlendMode::Add:  // Brightens it, like light
      glBlendFunc(GL_ONE, GL_ONE);
      break;
    default:  // Covers it
      glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
      break;
  }
  glUseProgram(m_layerProgram);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, m_layerPicture);
  glUniform1i(m_layerPicturePlace, 0);
  glUniform1f(m_layerOpacityPlace, coat.brush.opacity);
  glBindVertexArray(m_layerLayout);
  glDrawArrays(GL_TRIANGLES, 0, 3);

  glBindVertexArray(0);
  glBindTexture(GL_TEXTURE_2D, 0);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  if (wasLimited)
    glScissor(limit[0], limit[1], limit[2], limit[3]);
  else
    glDisable(GL_SCISSOR_TEST);
}

void GlCapsuleRenderer::PrepareLayer(int width, int height) {
  if (m_layer && m_layerWidth == width && m_layerHeight == height) return;
  if (!m_layer) {
    glGenFramebuffers(1, &m_layer);
    glGenTextures(1, &m_layerPicture);
  }
  glBindTexture(GL_TEXTURE_2D, m_layerPicture);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  // It is never stretched
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glBindFramebuffer(GL_FRAMEBUFFER, m_layer);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_layerPicture, 0);
  m_layerWidth = width;
  m_layerHeight = height;
  Log(LogLevel::Info, kPart, "layer: %d x %d pixels, %.1f MB", width, height,
      width * 4.0 * height / (1024.0 * 1024.0));
}

// Where the capsules are in a framebuffer of this size
GlCapsuleRenderer::Box GlCapsuleRenderer::FindBox(const Target& target,
                                                  std::span<const CapsuleInstance> capsules,
                                                  int widthPx, int heightPx) const {
  float left = capsules.front().pointA.x, right = left;
  float top = capsules.front().pointA.y, bottom = top;
  for (const CapsuleInstance& c : capsules) {
    const float radius = std::max(c.radii.x, c.radii.y);
    left = std::min({left, c.pointA.x - radius, c.pointB.x - radius});
    right = std::max({right, c.pointA.x + radius, c.pointB.x + radius});
    top = std::min({top, c.pointA.y - radius, c.pointB.y - radius});
    bottom = std::max({bottom, c.pointA.y + radius, c.pointB.y + radius});
  }

  // In the window. Never far outside it, where the numbers could get too large for an int.
  const float edge = m_edge.GetMarginPx();
  const CanvasTransform& view = target.view;
  const auto toPixel = [](float mm, float zoom, float pan, float margin, int size) {
    return std::clamp(mm * zoom + pan + margin, -1.0f, static_cast<float>(size) + 1.0f);
  };
  LogicalRect inWindow;
  inWindow.valid = true;
  inWindow.x =
      static_cast<int>(std::floor(toPixel(left, view.zoom, view.panX, -edge, target.widthPx)));
  inWindow.y =
      static_cast<int>(std::floor(toPixel(top, view.zoom, view.panY, -edge, target.heightPx)));
  inWindow.w =
      static_cast<int>(std::ceil(toPixel(right, view.zoom, view.panX, edge, target.widthPx))) -
      inWindow.x;
  inWindow.h =
      static_cast<int>(std::ceil(toPixel(bottom, view.zoom, view.panY, edge, target.heightPx))) -
      inWindow.y;

  // On a turned screen it is somewhere else
  const PhysicalScissorRect box = CalculatePhysicalScissor(
      inWindow, target.widthPx, target.heightPx, target.surfaceTransform, widthPx, heightPx);
  if (!box.enabled) return {};
  return {box.x, box.y, box.w, box.h};
}

}  // namespace Folio::Backends
