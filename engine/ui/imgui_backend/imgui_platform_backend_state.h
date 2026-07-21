#pragma once

// Shared per-ImGui-context platform state. BackendPlatformUserData points to
// this object in both single-window and multi-viewport modes, so IME state is
// never hidden behind a second owner or a callback-only allocation.

#include <cstdint>

namespace duct::imgui_backend::detail {

struct ImGuiImeRequestState {
    bool wantVisible = false;
    bool wantTextInput = false;
    float inputPosX = 0.0F;
    float inputPosY = 0.0F;
    float inputLineHeight = 0.0F;
    std::uint32_t viewportId = 0;
};

struct ImGuiPlatformBackendUserData {
    ImGuiImeRequestState ime{};
    void* viewportOwner = nullptr;
};

} // namespace duct::imgui_backend::detail
