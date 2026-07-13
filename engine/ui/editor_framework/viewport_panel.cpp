#include "engine/ui/editor_framework/viewport_panel.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_framework/editor_services.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace duct::editor_framework {

namespace {
constexpr EditorPanelDesc kViewportPanelDesc{
    .stableName = "duct.viewport",
    .displayTitle = "Viewport",
    .defaultDockSlot = EditorDockSlot::Center,
    .openByDefault = true,
};

void ResetViewportContentState(std::uint32_t& width, std::uint32_t& height,
                               editor_widgets::EditorViewportRect& rect,
                               dgui::DguiViewportImageResult& interaction) {
    width = 0;
    height = 0;
    rect = {};
    interaction = {};
}

[[nodiscard]] auto ToDguiRect(const editor_widgets::EditorViewportRect& rect) noexcept
    -> dgui::DguiRect {
    return dgui::DguiRect{
        .min = dgui::DguiVec2{.x = rect.x, .y = rect.y},
        .max = dgui::DguiVec2{.x = rect.x + rect.width, .y = rect.y + rect.height},
    };
}
} // namespace

auto ViewportPanel::Desc() const noexcept -> const EditorPanelDesc& {
    return kViewportPanelDesc;
}

auto ViewportPanel::Draw(EditorPanelContext& ctx) -> Result<void> {
    if (ctx.services == nullptr || ctx.services->dguiFrame == nullptr ||
        ctx.services->theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ViewportPanel::Draw: DGUI/editor services are required",
                                 duct::ErrorSubsystem::Editor);
    }

    ResetViewportContentState(contentWidth_, contentHeight_, contentRect_, imageInteraction_);
    if (ctx.viewportTextureAvailable && !ctx.viewportTexture.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ViewportPanel::Draw: viewport texture handle is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    auto windowResult = dgui::DguiWindowScope::Begin(
        *ctx.services->dguiFrame,
        dgui::DguiWindowDesc{.stableId = kViewportPanelDesc.stableName.data(),
                             .title = kViewportPanelDesc.displayTitle.data(),
                             .open = ctx.panelOpen});
    if (windowResult.IsErr()) {
        return Result<void>::Err(std::move(windowResult).TakeError());
    }
    auto window = std::move(windowResult).Unwrap();
    if (window.IsVisible()) {
        const dgui::DguiContext& dguiContext = ctx.services->dguiFrame->Context();
        if (!ctx.viewportTextureAvailable) {
            auto unavailable = dgui::TextDisabled(dguiContext, "Viewport output is unavailable.");
            if (unavailable.IsErr()) {
                return unavailable;
            }
            return window.End();
        }
        auto available = dgui::ContentRegionAvailable(dguiContext);
        auto cursor = dgui::CursorScreenPosition(dguiContext);
        if (available.IsErr() || cursor.IsErr()) {
            auto& error = available.IsErr() ? available : cursor;
            return Result<void>::Err(std::move(error).TakeError());
        }
        contentWidth_ =
            static_cast<std::uint32_t>(std::max(0.0F, std::floor(available.Unwrap().x)));
        contentHeight_ =
            static_cast<std::uint32_t>(std::max(0.0F, std::floor(available.Unwrap().y)));
        contentRect_ = editor_widgets::EditorViewportRect{
            .x = cursor.Unwrap().x,
            .y = cursor.Unwrap().y,
            .width = static_cast<float>(contentWidth_),
            .height = static_cast<float>(contentHeight_),
        };
        auto surface = dgui::DrawSurface(
            dguiContext, dgui::DguiSurfaceDesc{.rect = ToDguiRect(contentRect_),
                                               .surface = dgui::DguiSurfaceRole::AppBg});
        if (surface.IsErr())
            return surface;
        auto canvas = dgui::DguiCanvas::Create(*ctx.services->dguiFrame);
        if (canvas.IsErr()) {
            return Result<void>::Err(std::move(canvas).TakeError());
        }
        auto image = canvas.Unwrap().ViewportImage(dgui::DguiViewportImageDesc{
            .id = dgui::DguiId{.value = "duct.editor.viewport.image"},
            .texture = ctx.viewportTexture,
            .rect = ToDguiRect(contentRect_),
        });
        if (image.IsErr()) {
            return Result<void>::Err(std::move(image).TakeError());
        }
        imageInteraction_ = image.Unwrap();
    }
    return window.End();
}

} // namespace duct::editor_framework
