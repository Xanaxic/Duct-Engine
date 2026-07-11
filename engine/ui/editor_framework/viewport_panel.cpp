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
                               editor_widgets::EditorViewportRect& rect, bool& mouseInside) {
    width = 0;
    height = 0;
    rect = {};
    mouseInside = false;
}
} // namespace

auto ViewportPanel::Draw(ui_runtime::UiTextureHandle viewportTexture) -> Result<void> {
    if (!viewportTexture.IsValid()) {
        ResetViewportContentState(contentWidth_, contentHeight_, contentRect_, mouseInside_);
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ViewportPanel::Draw: viewport texture id is invalid");
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             "ViewportPanel::Draw requires an EditorPanelContext DGUI frame");
}

auto ViewportPanel::Desc() const noexcept -> const EditorPanelDesc& {
    return kViewportPanelDesc;
}

auto ViewportPanel::Draw(EditorPanelContext& ctx) -> Result<void> {
    if (!ctx.viewportTextureAvailable || !ctx.viewportTexture.IsValid()) {
        ResetViewportContentState(contentWidth_, contentHeight_, contentRect_, mouseInside_);
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ViewportPanel::Draw: viewport texture is not available");
    }
    if (ctx.services == nullptr || ctx.services->dguiFrame == nullptr ||
        ctx.services->theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ViewportPanel::Draw: DGUI/editor services are required");
    }

    ResetViewportContentState(contentWidth_, contentHeight_, contentRect_, mouseInside_);
    auto windowResult = dgui::DguiWindowScope::Begin(
        *ctx.services->dguiFrame,
        dgui::DguiWindowDesc{.stableId = kViewportPanelDesc.stableName.data(),
                             .title = kViewportPanelDesc.displayTitle.data()});
    if (windowResult.IsErr()) {
        return Result<void>::Err(windowResult.GetError(), std::string(windowResult.GetMessage()));
    }
    auto window = std::move(windowResult).Unwrap();
    if (window.IsVisible()) {
        const dgui::DguiContext& dguiContext = ctx.services->dguiFrame->Context();
        auto available = dgui::ContentRegionAvailable(dguiContext);
        auto cursor = dgui::CursorScreenPosition(dguiContext);
        if (available.IsErr() || cursor.IsErr()) {
            const auto& error = available.IsErr() ? available : cursor;
            return Result<void>::Err(error.GetError(), std::string(error.GetMessage()));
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
            dguiContext,
            dgui::DguiSurfaceDesc{
                .rect =
                    dgui::DguiRect{.min = dgui::DguiVec2{.x = contentRect_.x, .y = contentRect_.y},
                                   .max =
                                       dgui::DguiVec2{.x = contentRect_.x + contentRect_.width,
                                                      .y = contentRect_.y + contentRect_.height}},
                .surface = dgui::DguiSurfaceRole::AppBg});
        if (surface.IsErr())
            return surface;
        auto canvas = dgui::DguiCanvas::Create(*ctx.services->dguiFrame);
        if (canvas.IsErr()) {
            return Result<void>::Err(canvas.GetError(), std::string(canvas.GetMessage()));
        }
        canvas.Unwrap()
            .AddImage(ctx.viewportTexture, dgui::DguiVec2{.x = contentRect_.x, .y = contentRect_.y},
                      dgui::DguiVec2{.x = contentRect_.x + contentRect_.width,
                                     .y = contentRect_.y + contentRect_.height},
                      dgui::DguiUvRect{}, 0xFFFFFFFFU)
            .Unwrap();
        auto dummy = dgui::Dummy(dguiContext,
                                 dgui::DguiVec2{.x = contentRect_.width, .y = contentRect_.height});
        if (dummy.IsErr())
            return dummy;
    }
    return window.End();
}

} // namespace duct::editor_framework
