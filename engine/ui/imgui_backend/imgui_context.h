#pragma once

// ImGuiContextOwner — sole owner of the Dear ImGui context lifecycle.
//
// Responsibilities (spec §E1):
//   - Create / destroy the ImGui context (exactly one clear owner).
//   - Enable docking (ImGuiConfigFlags_DockingEnable).
//   - Start with multi-viewport disabled; the Required adapter enables it only
//     after installing the full PlatformIO/renderer contract.
//   - Intentionally NOT set ImGuiBackendFlags_RendererHasTextures, so the
//     classic single static font atlas (GetTexDataAsRGBA32 path) remains valid
//     under ImGui 1.92.
//
// This type owns no GPU or platform resources; it only governs the context.

#include "engine/core/error/result.h"

struct ImGuiContext;

namespace duct::imgui_backend {

class ImGuiContextOwner {
  public:
    ImGuiContextOwner() noexcept = default;
    ~ImGuiContextOwner();

    ImGuiContextOwner(const ImGuiContextOwner&) = delete;
    auto operator=(const ImGuiContextOwner&) -> ImGuiContextOwner& = delete;
    ImGuiContextOwner(ImGuiContextOwner&&) = delete;
    auto operator=(ImGuiContextOwner&&) -> ImGuiContextOwner& = delete;

    // Create the context and configure flags.  Fails if already created or if
    // ImGui fails to allocate the context.
    [[nodiscard]] auto Create() -> Result<void>;

    // Destroy the context.  Idempotent.
    void Destroy() noexcept;

    // Begin the native frame without granting hover to an occluded host. Coordinates and
    // active pointer gestures remain available; the caller's configuration is preserved.
    void BeginFrame(bool pointerHoverAllowed);

    [[nodiscard]] auto Get() const noexcept -> ImGuiContext* { return context_; }
    [[nodiscard]] bool IsCreated() const noexcept { return context_ != nullptr; }

  private:
    ImGuiContext* context_ = nullptr;
};

} // namespace duct::imgui_backend
