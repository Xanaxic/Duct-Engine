#include "labs/ui_lab/workspace/ui_lab_workspace_surfaces.h"

#include "labs/ui_lab/surfaces/chrome_visual_matrix.h"
#include "labs/ui_lab/surfaces/project_manager_fixture.h"

#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_widgets.h"

#include <imgui.h>

#include <string_view>

namespace duct::ui_lab {

namespace {

[[nodiscard]] auto ToRect(const ImVec2& min, const ImVec2& size) noexcept -> dgui::DguiRect {
    return dgui::DguiRect{
        .min = dgui::DguiVec2{.x = min.x, .y = min.y},
        .max = dgui::DguiVec2{.x = min.x + size.x, .y = min.y + size.y},
    };
}

} // namespace

auto DrawDefaultManagerWorkspaceSurface(UiLabWorkspaceSurfaceContext& context) -> Result<void> {
    return DrawProjectManagerFixtureSurface(context);
}

auto DrawDefaultWorkspaceViewportSlot(UiLabWorkspaceSurfaceContext& context) -> Result<void> {
    const auto& fixture = context.workspace.fixture;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 size{ImGui::GetContentRegionAvail().x, 180.0F};
    ImGui::Dummy(size);
    if (context.dgui != nullptr) {
        const dgui::DguiRect rect = ToRect(pos, size);
        auto surface =
            dgui::DrawSurface(*context.dgui, dgui::DguiSurfaceDesc{
                                                 .rect = rect,
                                                 .surface = dgui::DguiSurfaceRole::AppBg,
                                                 .stroke = dgui::DguiStrokeRole::Accent,
                                                 .radius = context.dgui->style.metrics.radiusSm,
                                             });
        if (surface.IsErr()) {
            return surface;
        }
        const char* label = fixture.viewportTextureAvailable ? "Viewport texture fixture"
                                                             : "Missing viewport texture fixture";
        auto text = dgui::DrawTextClipped(*context.dgui, rect, dgui::DguiTextRole::Muted, label,
                                          dgui::DguiTextAlign::Center);
        if (text.IsErr()) {
            return text;
        }
    } else {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->AddRectFilled(pos, ImVec2{pos.x + size.x, pos.y + size.y},
                                IM_COL32(12, 14, 18, 255), 3.0F);
    }
    return Result<void>::Ok();
}

auto DrawDefaultChromeWorkspaceSurface(UiLabWorkspaceSurfaceContext& context) -> Result<void> {
    return DrawChromeVisualMatrix(context);
}

} // namespace duct::ui_lab
