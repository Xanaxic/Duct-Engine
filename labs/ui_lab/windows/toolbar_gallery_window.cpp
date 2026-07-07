#include "labs/ui_lab/windows/toolbar_gallery_window.h"

#include "engine/ui/editor_widgets/duct_toolbar.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"

#include <imgui.h>

#include <array>
#include <string>

namespace duct::ui_lab {

namespace {

using duct::editor_widgets::DuctToolbarItemDesc;
using duct::editor_widgets::DuctToolbarItemFlags;
using duct::editor_widgets::DuctToolbarItemId;
using duct::editor_widgets::DuctToolbarResult;
using duct::editor_widgets::DuctToolbarState;

constexpr DuctToolbarItemId kSelectTool{.value = 1U};
constexpr DuctToolbarItemId kTranslateTool{.value = 2U};
constexpr DuctToolbarItemId kRotateTool{.value = 3U};
constexpr DuctToolbarItemId kScaleTool{.value = 4U};

void ApplyWindowPlacement(const UiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{900.0F, 296.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{430.0F, 360.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{430.0F, 360.0F}, ImGuiCond_FirstUseEver);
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
    if (!ImGui::Begin("Toolbar Matrix", &state.windows.toolbarGallery)) {
        ImGui::End();
        return;
    }

    state.diagnostics.toolbar.clear();
    EnsureDefaultToolbarSelection(state);
    constexpr std::array<DuctToolbarItemDesc, 4> kTools{{
        DuctToolbarItemDesc{
            .itemId = kSelectTool,
            .label = "Select",
            .visual = editor_widgets::DuctToolbarItemVisual::IconAndText,
            .iconRole = imgui_theme::EditorIconRole::DuctLogo,
        },
        DuctToolbarItemDesc{
            .itemId = kTranslateTool,
            .label = "Translate",
            .visual = editor_widgets::DuctToolbarItemVisual::IconAndText,
            .iconRole = imgui_theme::EditorIconRole::DuctLogo,
        },
        DuctToolbarItemDesc{
            .itemId = kRotateTool,
            .label = "Rotate",
            .visual = editor_widgets::DuctToolbarItemVisual::IconAndText,
            .iconRole = imgui_theme::EditorIconRole::DuctLogo,
        },
        DuctToolbarItemDesc{
            .itemId = kScaleTool,
            .label = "Scale",
            .visual = editor_widgets::DuctToolbarItemVisual::IconAndText,
            .iconRole = imgui_theme::EditorIconRole::DuctLogo,
        },
    }};

    ImGui::TextUnformatted("Horizontal icon + text");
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
            .visual = editor_widgets::DuctToolbarItemVisual::IconAndText,
            .iconRole = imgui_theme::EditorIconRole::DuctLogo,
        },
    }};
    CaptureToolbarDiagnostic(state, editor_widgets::DuctToolbar(ui, state.toolbar,
                                                                editor_widgets::DuctToolbarDesc{
                                                                    .items = kDisabledTools,
                                                                }));

    const auto disabledActivation = editor_widgets::ActivateToolbarItem(
        state.toolbar, DuctToolbarItemDesc{
                           .itemId = kScaleTool,
                           .label = "Disabled command",
                           .flags = DuctToolbarItemFlags::Disabled,
                       });
    std::string commandError;
    if (disabledActivation.IsErr()) {
        commandError =
            "Disabled command probe rejected: " + std::string(disabledActivation.GetMessage());
        if (state.diagnostics.toolbar.empty()) {
            state.diagnostics.toolbar = commandError;
        }
        ImGui::TextUnformatted(commandError.c_str());
    } else if (state.diagnostics.toolbar.empty()) {
        state.diagnostics.toolbar = "Disabled command probe unexpectedly activated";
    }

    ImGui::Spacing();
    ImGui::TextUnformatted("Vertical icon-only");
    DuctToolbarState verticalState{.activeItemId = kTranslateTool};
    constexpr std::array<DuctToolbarItemDesc, 3> kIconOnlyTools{{
        DuctToolbarItemDesc{
            .itemId = kSelectTool,
            .label = "Select",
            .visual = editor_widgets::DuctToolbarItemVisual::Icon,
            .iconRole = imgui_theme::EditorIconRole::DuctLogo,
        },
        DuctToolbarItemDesc{
            .itemId = kTranslateTool,
            .label = "Translate",
            .visual = editor_widgets::DuctToolbarItemVisual::Icon,
            .iconRole = imgui_theme::EditorIconRole::DuctLogo,
        },
        DuctToolbarItemDesc{
            .itemId = kRotateTool,
            .label = "Rotate disabled",
            .flags = DuctToolbarItemFlags::Disabled,
            .visual = editor_widgets::DuctToolbarItemVisual::Icon,
            .iconRole = imgui_theme::EditorIconRole::DuctLogo,
        },
    }};
    CaptureToolbarDiagnostic(state, editor_widgets::DuctToolbar(ui, verticalState,
                                                                editor_widgets::DuctToolbarDesc{
                                                                    .items = kIconOnlyTools,
                                                                    .horizontal = false,
                                                                }));

    if (!state.diagnostics.toolbar.empty() && state.diagnostics.toolbar != commandError) {
        SetUiLabCertification(state, UiLabCertificationMatrix::Toolbar,
                              UiLabCertificationState::Error, state.diagnostics.toolbar);
    } else {
        SetUiLabCertification(
            state, UiLabCertificationMatrix::Toolbar, UiLabCertificationState::Warn,
            !commandError.empty() ? commandError : "Manual visual inspection required");
    }

    ImGui::End();
}

} // namespace duct::ui_lab
