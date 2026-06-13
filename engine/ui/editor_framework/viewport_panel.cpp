#include "engine/ui/editor_framework/viewport_panel.h"

#include "engine/core/error/error_code.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace duct::editor_framework {

auto ViewportPanel::Draw(imgui_backend::UiTextureId viewportTexture) -> Result<void> {
    if (!viewportTexture.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ViewportPanel::Draw: viewport texture id is invalid");
    }

    // Default to no content this frame; updated below when the window is visible.
    mouseInside_ = false;

    if (ImGui::Begin("Viewport")) {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        // ImGui returns floats; clamp to a sane non-negative integer extent. A
        // collapsed/zero-area region yields 0, which the caller treats as "no
        // resize this frame".
        const auto width = static_cast<std::uint32_t>(std::max(0.0F, std::floor(avail.x)));
        const auto height = static_cast<std::uint32_t>(std::max(0.0F, std::floor(avail.y)));
        contentWidth_ = width;
        contentHeight_ = height;

        if (width > 0 && height > 0) {
            ImGui::Image(static_cast<ImTextureID>(viewportTexture.Pack()),
                         ImVec2{static_cast<float>(width), static_cast<float>(height)});
            mouseInside_ = ImGui::IsItemHovered();
        }
    }
    ImGui::End();

    return Result<void>::Ok();
}

} // namespace duct::editor_framework
