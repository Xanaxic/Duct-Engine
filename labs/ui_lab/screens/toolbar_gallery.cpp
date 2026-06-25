#include "labs/ui_lab/screens/toolbar_gallery.h"

#include "engine/ui/editor_widgets/duct_toolbar.h"

#include <imgui.h>

#include <array>
#include <string>

namespace duct::ui_lab {

namespace {

using duct::editor_widgets::DuctToolbarItemDesc;
using duct::editor_widgets::DuctToolbarItemFlags;
using duct::editor_widgets::DuctToolbarResult;
using duct::editor_widgets::DuctToolbarTool;

void DrawToolbarDiagnostic(UiLabAppState& state, const Result<DuctToolbarResult>& result) {
    if (result.IsOk()) {
        return;
    }
    state.lastToolbarError = std::string(result.GetMessage());
}

} // namespace

void DrawToolbarGallery(UiLabAppState& state, const ui_runtime::UiDrawContext& ui) {
    state.lastToolbarError.clear();

    ImGui::TextUnformatted("Toolbar Gallery");
    ImGui::Separator();

    constexpr std::array<DuctToolbarItemDesc, 4> kTools{{
        DuctToolbarItemDesc{
            .tool = DuctToolbarTool::Select,
            .label = "Select",
        },
        DuctToolbarItemDesc{
            .tool = DuctToolbarTool::Translate,
            .label = "Translate",
        },
        DuctToolbarItemDesc{
            .tool = DuctToolbarTool::Rotate,
            .label = "Rotate",
        },
        DuctToolbarItemDesc{
            .tool = DuctToolbarTool::Scale,
            .label = "Scale",
        },
    }};

    DrawToolbarDiagnostic(state, editor_widgets::DuctToolbar(ui, state.toolbar,
                                                             editor_widgets::DuctToolbarDesc{
                                                                 .items = kTools,
                                                             }));

    ImGui::Spacing();
    ImGui::Text("Active: %s", editor_widgets::ToolbarToolName(state.toolbar.activeTool));

    ImGui::Spacing();
    constexpr std::array<DuctToolbarItemDesc, 1> kDisabledTools{{
        DuctToolbarItemDesc{
            .tool = DuctToolbarTool::Scale,
            .label = "Disabled Scale",
            .flags = DuctToolbarItemFlags::Disabled,
        },
    }};
    DrawToolbarDiagnostic(state, editor_widgets::DuctToolbar(ui, state.toolbar,
                                                             editor_widgets::DuctToolbarDesc{
                                                                 .items = kDisabledTools,
                                                             }));

    if (!state.lastToolbarError.empty()) {
        ImGui::Spacing();
        ImGui::TextUnformatted("Toolbar diagnostic:");
        ImGui::TextUnformatted(state.lastToolbarError.c_str());
    }
}

} // namespace duct::ui_lab
