#include "labs/ui_lab/windows/toolbar_gallery_window.h"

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

void ApplyWindowPlacement(const UiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{900.0F, 296.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{360.0F, 220.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{360.0F, 220.0F}, ImGuiCond_FirstUseEver);
}

void CaptureToolbarDiagnostic(UiLabAppState& state, const Result<DuctToolbarResult>& result) {
    if (result.IsOk()) {
        return;
    }
    if (state.diagnostics.toolbar.empty()) {
        state.diagnostics.toolbar = std::string(result.GetMessage());
    }
    ImGui::TextUnformatted(std::string(result.GetMessage()).c_str());
}

} // namespace

void DrawToolbarGalleryWindow(UiLabAppState& state, const ui_runtime::UiDrawContext& ui) {
    if (!state.windows.toolbarGallery) {
        return;
    }

    ApplyWindowPlacement(state);
    if (!ImGui::Begin("Toolbar Gallery", &state.windows.toolbarGallery)) {
        ImGui::End();
        return;
    }

    state.diagnostics.toolbar.clear();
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

    CaptureToolbarDiagnostic(
        state, editor_widgets::DuctToolbar(ui, state.toolbar,
                                           editor_widgets::DuctToolbarDesc{.items = kTools}));

    ImGui::Spacing();
    ImGui::Text("Active: %s", editor_widgets::ToolbarToolName(state.toolbar.activeTool));

    ImGui::Spacing();
    ImGui::TextUnformatted("Disabled Action");
    constexpr std::array<DuctToolbarItemDesc, 1> kDisabledTools{{
        DuctToolbarItemDesc{
            .tool = DuctToolbarTool::Scale,
            .label = "Disabled Scale",
            .flags = DuctToolbarItemFlags::Disabled,
        },
    }};
    CaptureToolbarDiagnostic(state, editor_widgets::DuctToolbar(ui, state.toolbar,
                                                                editor_widgets::DuctToolbarDesc{
                                                                    .items = kDisabledTools,
                                                                }));

    ImGui::End();
}

} // namespace duct::ui_lab
