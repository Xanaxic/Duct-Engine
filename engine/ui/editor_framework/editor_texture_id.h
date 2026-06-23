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
struct EditorTextureId {
    std::uint64_t value = 0;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return value != 0; }
    bool operator==(const EditorTextureId&) const = default;
};

} // namespace duct::editor_framework
