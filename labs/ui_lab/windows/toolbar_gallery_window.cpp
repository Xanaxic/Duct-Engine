#include "labs/ui_lab/windows/toolbar_gallery_window.h"

#include "engine/ui/editor_widgets/duct_toolbar.h"

#include <imgui.h>

#include <array>
#include <string>

namespace duct::ui_lab {

namespace {

using duct::editor_widgets::DuctToolbarItemDesc;
using duct::editor_widgets::DuctToolbarItemFlags;
using duct::editor_widgets::DuctToolbarItemId;
using duct::editor_widgets::DuctToolbarResult;

constexpr DuctToolbarItemId kSelectTool{.value = 1U};
constexpr DuctToolbarItemId kTranslateTool{.value = 2U};
constexpr DuctToolbarItemId kRotateTool{.value = 3U};
constexpr DuctToolbarItemId kScaleTool{.value = 4U};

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

void EnsureDefaultToolbarSelection(UiLabAppState& state) {
    if (!editor_widgets::IsValid(state.toolbar.activeItemId)) {
        state.toolbar.activeItemId = kSelectTool;
    }
}

[[nodiscard]] auto ToolbarItemLabel(DuctToolbarItemId itemId) noexcept -> const char* {
    if (itemId == kSelectTool) {
        return "Select";
    }
    if (itemId == kTranslateTool) {
        return "Translate";
    }
    if (itemId == kRotateTool) {
        return "Rotate";
    }
    if (itemId == kScaleTool) {
        return "Scale";
    }
    return "None";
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
    EnsureDefaultToolbarSelection(state);
    constexpr std::array<DuctToolbarItemDesc, 4> kTools{{
        DuctToolbarItemDesc{
            .itemId = kSelectTool,
            .label = "Select",
        },
        DuctToolbarItemDesc{
            .itemId = kTranslateTool,
            .label = "Translate",
        },
        DuctToolbarItemDesc{
            .itemId = kRotateTool,
            .label = "Rotate",
        },
        DuctToolbarItemDesc{
            .itemId = kScaleTool,
            .label = "Scale",
        },
    }};

    CaptureToolbarDiagnostic(
        state, editor_widgets::DuctToolbar(ui, state.toolbar,
                                           editor_widgets::DuctToolbarDesc{.items = kTools}));

    ImGui::Spacing();
    ImGui::Text("Active: %s", ToolbarItemLabel(state.toolbar.activeItemId));

    ImGui::Spacing();
    ImGui::TextUnformatted("Disabled Action");
    constexpr std::array<DuctToolbarItemDesc, 1> kDisabledTools{{
        DuctToolbarItemDesc{
            .itemId = kScaleTool,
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
