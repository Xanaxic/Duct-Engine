#pragma once

#include <cstdint>

namespace duct::editor_framework {

/// Editor-frame opaque texture handle.
///
/// EditorTextureId is a transient per-frame identifier that represents a texture
/// registered with the ImGui backend.  It is converted from
/// imgui_backend::UiTextureId at the editor_app / imgui_backend boundary and
/// carries no backend-specific type information into editor_framework.
///
/// Lifecycle contract:
/// - Valid only within the current ImGui frame.
/// - Must not be persisted (no layout/session/document serialization).
/// - Must not be compared across backend instances.
/// - Must not be used as a stable resource identity.
/// - Arithmetic on the value is forbidden.
class EditorTextureId {
  public:
    EditorTextureId() = default;
    explicit constexpr EditorTextureId(std::uint64_t raw) noexcept : value_(raw) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }

    /// Raw value for passing to ImGui::Image as ImTextureID.  Exposed only at
    /// the framework drawing seam; callers must not perform arithmetic on it.
    [[nodiscard]] constexpr auto Raw() const noexcept -> std::uint64_t { return value_; }

    bool operator==(const EditorTextureId&) const = default;

  private:
    std::uint64_t value_ = 0;
};

} // namespace duct::editor_framework
