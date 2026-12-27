// Painter for computers, see painter.hpp. SDL GPU uses what the system offers: Vulkan, Direct3D 12
// or Metal.
//
// It works with lists of commands. A list is written first and then handed in, and the graphics
// chip carries out the lists one after the other while the app goes on.

#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_sdlgpu3.h>
#include <imgui.h>

#include <optional>
#include <utility>

#include "folio_backends/common/log.hpp"
#include "folio_backends/sdl_gpu/sdl_gpu_ink_renderer.hpp"
#include "inspector/painter.hpp"

namespace Inspector {
namespace {

using Folio::Backends::InkBatch;
using Folio::Backends::Log;
using Folio::Backends::LogLevel;

constexpr SDL_GPUTextureFormat kPictureFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

// Ink waits in memory until it is handed in. A very full page goes in parts of about this many
// capsules, so that it never needs much memory at once.
constexpr size_t kMostWaiting = 100000;

// `savesPower` asks for the chip that uses less power, if there are two
SDL_GPUDevice* MakeDevice(bool savesPower) {
  const SDL_PropertiesID wish = SDL_CreateProperties();
  SDL_SetBooleanProperty(wish, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
  SDL_SetBooleanProperty(wish, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_DXIL_BOOLEAN, true);
  SDL_SetBooleanProperty(wish, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_MSL_BOOLEAN, true);
  SDL_SetBooleanProperty(wish, SDL_PROP_GPU_DEVICE_CREATE_PREFERLOWPOWER_BOOLEAN, savesPower);
  SDL_GPUDevice* device = SDL_CreateGPUDeviceWithProperties(wish);
  SDL_DestroyProperties(wish);
  return device;
}

}  // namespace

struct Painter::Parts {
  SDL_Window* window = nullptr;
  SDL_GPUDevice* device = nullptr;
  bool ownsWindow = false;  // The device may show things in the window
  bool hasUi = false;
  Folio::Backends::SdlGpuInkRenderer renderer;

  SDL_GPUTexture* finished = nullptr;
  SDL_GPUTexture* page = nullptr;
  Uint32 width = 0;
  Uint32 height = 0;

  // What was drawn since StartDrawing and is not handed in yet
  struct Piece {
    Folio::Ink ink;
    Look look;
    Folio::FillMesh fill;  // Empty if this is ink
  };
  std::vector<Piece> waiting;
  size_t waitingCapsules = 0;
  std::optional<SDL_FColor> paper;  // Set if the picture has to be cleared first
  SDL_GPUTexture* target = nullptr;
  Folio::Backends::CanvasTransform transform;

  SDL_GPUCommandBuffer* frame = nullptr;  // Between DrawWindow and ShowWindow
  SDL_GPUFence* frameIsDrawn = nullptr;   // Of the last frame

  ~Parts();
  SDL_GPUTexture* MakePicture() const;
  void DeletePictures();
  void HandIn();
};

Painter::Parts::~Parts() {
  if (!device) return;
  SDL_WaitForGPUIdle(device);
  if (hasUi) {
    ImGui_ImplSDLGPU3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
  }
  if (frameIsDrawn) SDL_ReleaseGPUFence(device, frameIsDrawn);
  DeletePictures();
  renderer.Shutdown();
  if (ownsWindow) SDL_ReleaseWindowFromGPUDevice(device, window);
  SDL_DestroyGPUDevice(device);
}

SDL_GPUTexture* Painter::Parts::MakePicture() const {
  SDL_GPUTextureCreateInfo info{};
  info.type = SDL_GPU_TEXTURETYPE_2D;
  info.format = kPictureFormat;
  info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
  info.width = width;
  info.height = height;
  info.layer_count_or_depth = 1;
  info.num_levels = 1;
  SDL_GPUTexture* picture = SDL_CreateGPUTexture(device, &info);
  if (!picture) Log(LogLevel::Error, "Painter", "No memory for the page: %s", SDL_GetError());
  return picture;
}

void Painter::Parts::DeletePictures() {
  for (SDL_GPUTexture** picture : {&finished, &page}) {
    if (*picture) SDL_ReleaseGPUTexture(device, *picture);
    *picture = nullptr;
  }
}

void Painter::Parts::HandIn() {
  if (!target || (waiting.empty() && !paper)) return;
  std::vector<InkBatch> batches;
  batches.reserve(waiting.size());
  for (const Piece& piece : waiting) {
    InkBatch& batch = batches.emplace_back();
    if (!piece.fill.indices.empty()) {
      batch.fill = &piece.fill;
      continue;
    }
    batch.capsules = piece.ink.capsules;
    batch.coatEnds = piece.ink.coatEnds;
    batch.coats = piece.look.coats;
    batch.brush = piece.look.ForRenderer();
  }
  if (SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(device)) {
    renderer.Render(commands, target, width, height, transform, batches, paper ? &*paper : nullptr);
    SDL_SubmitGPUCommandBuffer(commands);
  }
  waiting.clear();
  waitingCapsules = 0;
  paper.reset();
}

SDL_WindowFlags Painter::PrepareWindow() { return 0; }

Painter::Painter() : m_parts(std::make_unique<Parts>()) {}

Painter::~Painter() = default;

bool Painter::Start(SDL_Window* window) {
  Parts& p = *m_parts;
  p.window = window;
  // In a computer with two chips, the fast one cannot always show something in this window
  for (const bool savesPower : {false, true}) {
    p.device = MakeDevice(savesPower);
    if (!p.device) return false;
    p.ownsWindow = SDL_ClaimWindowForGPUDevice(p.device, window);
    if (p.ownsWindow) break;
    Log(LogLevel::Warning, "Painter", "%s cannot be used: %s", GetChipName(), SDL_GetError());
    SDL_DestroyGPUDevice(p.device);
    p.device = nullptr;
  }
  if (!p.device || !p.renderer.Init(p.device, kPictureFormat)) return false;
  // With one frame at a time, what is shown is never older than it has to be
  SDL_SetGPUAllowedFramesInFlight(p.device, 1);
  Log(LogLevel::Info, "Painter", "Draws with %s on %s", SDL_GetGPUDeviceDriver(p.device),
      GetChipName());

  ImGui_ImplSDL3_InitForSDLGPU(window);
  ImGui_ImplSDLGPU3_InitInfo info;
  info.Device = p.device;
  info.ColorTargetFormat = SDL_GetGPUSwapchainTextureFormat(p.device, window);
  ImGui_ImplSDLGPU3_Init(&info);
  p.hasUi = true;
  return true;
}

const char* Painter::GetChipName() const {
  return SDL_GetStringProperty(SDL_GetGPUDeviceProperties(m_parts->device),
                               SDL_PROP_GPU_DEVICE_NAME_STRING, "unknown");
}

// -------------------------------------------------------------------------------------------------
// The pictures
// -------------------------------------------------------------------------------------------------

void Painter::MakePictures(int width, int height) {
  Parts& p = *m_parts;
  p.DeletePictures();
  p.width = static_cast<Uint32>(width);
  p.height = static_cast<Uint32>(height);
  p.finished = p.MakePicture();
  p.page = p.MakePicture();
}

void Painter::StartDrawing(Picture picture, const Folio::Backends::CanvasTransform& transform) {
  m_parts->target = picture == Picture::Finished ? m_parts->finished : m_parts->page;
  m_parts->transform = transform;
}

void Painter::Clear(Folio::ColorRgba color) {
  m_parts->paper = SDL_FColor{color.r / 255.0f, color.g / 255.0f, color.b / 255.0f, 1.0f};
}

void Painter::DrawInk(Folio::Ink ink, const Look& look) {
  Parts& p = *m_parts;
  if (ink.capsules.empty()) return;
  p.waitingCapsules += ink.capsules.size();
  p.waiting.push_back({std::move(ink), look, {}});
  if (p.waitingCapsules < kMostWaiting) return;
  p.HandIn();
  // Only when this part is drawn can its memory be used again for the next
  SDL_WaitForGPUIdle(p.device);
}

void Painter::DrawFill(Folio::FillMesh mesh) {
  if (!mesh.indices.empty()) m_parts->waiting.push_back({{}, {}, std::move(mesh)});
}

void Painter::FinishDrawing() {
  m_parts->HandIn();
  m_parts->target = nullptr;
}

void Painter::CopyToPage(const SDL_Rect& part) {
  Parts& p = *m_parts;
  if (part.w <= 0 || part.h <= 0 || !p.finished || !p.page) return;
  SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(p.device);
  if (!commands) return;
  SDL_GPUTextureLocation from{};
  from.texture = p.finished;
  from.x = static_cast<Uint32>(part.x);
  from.y = static_cast<Uint32>(part.y);
  SDL_GPUTextureLocation to = from;
  to.texture = p.page;
  SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(commands);
  SDL_CopyGPUTextureToTexture(pass, &from, &to, static_cast<Uint32>(part.w),
                              static_cast<Uint32>(part.h), 1, false);
  SDL_EndGPUCopyPass(pass);
  SDL_SubmitGPUCommandBuffer(commands);
}

void Painter::SetEdgeStyle(const Folio::Backends::EdgeStyle& edge) {
  m_parts->renderer.SetEdgeStyle(edge);
}

const Folio::Backends::EdgeStyle& Painter::GetEdgeStyle() const {
  return m_parts->renderer.GetEdgeStyle();
}

// -------------------------------------------------------------------------------------------------
// The window
// -------------------------------------------------------------------------------------------------

void Painter::StartFrame() {
  ImGui_ImplSDLGPU3_NewFrame();
  ImGui_ImplSDL3_NewFrame();
}

void Painter::AddPageTo(ImDrawList& list, float width, float height) const {
  if (!m_parts->page) return;
  list.AddImage(reinterpret_cast<ImTextureID>(m_parts->page), {0.0f, 0.0f}, {width, height});
}

void Painter::DrawWindow() {
  Parts& p = *m_parts;
  p.frame = SDL_AcquireGPUCommandBuffer(p.device);
  if (!p.frame) return;
  SDL_GPUTexture* display = nullptr;
  if (!SDL_WaitAndAcquireGPUSwapchainTexture(p.frame, p.window, &display, nullptr, nullptr)) {
    SDL_CancelGPUCommandBuffer(p.frame);
    p.frame = nullptr;
    return;
  }
  // The UI library also hands over new letters here, so it is told even if nothing can be shown
  ImDrawData* ui = ImGui::GetDrawData();
  ImGui_ImplSDLGPU3_PrepareDrawData(ui, p.frame);
  if (!display) return;  // The window is minimized

  SDL_GPUColorTargetInfo info{};
  info.texture = display;
  info.load_op = SDL_GPU_LOADOP_CLEAR;
  info.store_op = SDL_GPU_STOREOP_STORE;
  SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(p.frame, &info, 1, nullptr);
  ImGui_ImplSDLGPU3_RenderDrawData(ui, p.frame, pass);
  SDL_EndGPURenderPass(pass);
}

void Painter::ShowWindow() {
  Parts& p = *m_parts;
  if (!p.frame) return;
  if (p.frameIsDrawn) SDL_ReleaseGPUFence(p.device, p.frameIsDrawn);
  p.frameIsDrawn = SDL_SubmitGPUCommandBufferAndAcquireFence(p.frame);
  p.frame = nullptr;
  // Wait now rather than in the next frame. That one then starts with the newest pen samples.
  SDL_WaitForGPUSwapchain(p.device, p.window);
}

void Painter::WaitUntilDrawn() {
  if (m_parts->frameIsDrawn) SDL_WaitForGPUFences(m_parts->device, true, &m_parts->frameIsDrawn, 1);
}

Folio::Backends::GlCapsuleRenderer* Painter::GetFrontRenderer() { return nullptr; }

}  // namespace Inspector
