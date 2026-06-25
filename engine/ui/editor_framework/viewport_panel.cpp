#include "engine/ui/editor_framework/viewport_panel.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_framework/editor_services.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace duct::editor_framework {

namespace {
constexpr float kOverlayMargin = 8.0F; // pixels inset for the in-image overlay

constexpr EditorPanelDesc kViewportPanelDesc{
    .stableName = "duct.viewport",
    .displayTitle = "Viewport",
    .defaultDockSlot = EditorDockSlot::Center,
    .openByDefault = true,
};

void ResetViewportContentState(std::uint32_t& width, std::uint32_t& height,
                               editor_widgets::EditorViewportRect& rect, bool& mouseInside) {
    width = 0;
    height = 0;
    rect = {};
    mouseInside = false;
}
} // namespace

auto ViewportPanel::Draw(EditorTextureId viewportTexture, const OverlayDrawFn& overlay)
    -> Result<void> {
    if (!viewportTexture.IsValid()) {
        ResetViewportContentState(contentWidth_, contentHeight_, contentRect_, mouseInside_);
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ViewportPanel::Draw: viewport texture id is invalid");
    }

    // Default to no content this frame; updated below when the window is visible.
    ResetViewportContentState(contentWidth_, contentHeight_, contentRect_, mouseInside_);

    const std::string label = std::string(kViewportPanelDesc.displayTitle) + "###" +
                              std::string(kViewportPanelDesc.stableName);
    if (ImGui::Begin(label.c_str())) {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        // ImGui returns floats; clamp to a sane non-negative integer extent. A
        // collapsed/zero-area region yields 0, which the caller treats as "no
        // resize this frame".
        const auto width = static_cast<std::uint32_t>(std::max(0.0F, std::floor(avail.x)));
        const auto height = static_cast<std::uint32_t>(std::max(0.0F, std::floor(avail.y)));
        contentWidth_ = width;
        contentHeight_ = height;

        if (width > 0 && height > 0) {
            const ImVec2 imageTopLeft = ImGui::GetCursorScreenPos();
            contentRect_ = editor_widgets::EditorViewportRect{
                .x = imageTopLeft.x,
                .y = imageTopLeft.y,
                .width = static_cast<float>(width),
                .height = static_cast<float>(height),
            };
            ImGui::Image(static_cast<ImTextureID>(viewportTexture.Raw()),
                         ImVec2{static_cast<float>(width), static_cast<float>(height)});
            mouseInside_ = ImGui::IsItemHovered();

            // Draw host-supplied camera controls as a top-left overlay inside the
            // image, without disturbing the image layout (cursor is restored).
            if (overlay) {
                const ImVec2 afterImage = ImGui::GetCursorScreenPos();
                ImGui::SetCursorScreenPos(
                    ImVec2{imageTopLeft.x + kOverlayMargin, imageTopLeft.y + kOverlayMargin});
                ImGui::BeginGroup();
                overlay();
                ImGui::EndGroup();
                ImGui::SetCursorScreenPos(afterImage);
                ImGui::Dummy(ImVec2{0.0F, 0.0F});
            }
        }
    }
    ImGui::End();

    return Result<void>::Ok();
}

auto ViewportPanel::Desc() const noexcept -> const EditorPanelDesc& {
    return kViewportPanelDesc;
}

auto ViewportPanel::Draw(EditorPanelContext& ctx) -> Result<void> {
    if (!ctx.viewportTextureAvailable || ctx.viewportTextureRaw == 0) {
        ResetViewportContentState(contentWidth_, contentHeight_, contentRect_, mouseInside_);
        const std::string label = std::string(kViewportPanelDesc.displayTitle) + "###" +
                                  std::string(kViewportPanelDesc.stableName);
        if (ImGui::Begin(label.c_str())) {
            ImGui::TextDisabled("Viewport texture is not available yet.");
        }
        ImGui::End();
        return Result<void>::Ok();
    }
    return Draw(EditorTextureId{ctx.viewportTextureRaw}, ctx.viewportOverlayDraw);
}

} // namespace duct::editor_framework
