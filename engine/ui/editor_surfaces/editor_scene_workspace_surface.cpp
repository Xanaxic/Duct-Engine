#include "engine/ui/editor_surfaces/editor_scene_workspace_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_widgets/duct_tool_rail.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>

namespace duct::editor {

namespace {

using editor_widgets::DuctToolRailItemDesc;
using editor_widgets::DuctToolRailTooltipDesc;

constexpr std::array kSceneTools{
    DuctToolRailItemDesc{
        .id = {.value = "scene-tool-select"},
        .iconRole = ui_theme::EditorIconRole::EditorSelect,
        .label = "Select",
        .tooltip = DuctToolRailTooltipDesc{.shortcut = "Q", .hint = "Click or drag to select"}},
    DuctToolRailItemDesc{
        .id = {.value = "scene-tool-move"},
        .iconRole = ui_theme::EditorIconRole::EditorMove,
        .label = "Move",
        .tooltip = DuctToolRailTooltipDesc{.shortcut = "W", .hint = "Drag an axis or plane"}},
    DuctToolRailItemDesc{
        .id = {.value = "scene-tool-rotate"},
        .iconRole = ui_theme::EditorIconRole::EditorRotate,
        .label = "Rotate",
        .tooltip = DuctToolRailTooltipDesc{.shortcut = "E", .hint = "Drag a rotation ring"}},
    DuctToolRailItemDesc{
        .id = {.value = "scene-tool-scale"},
        .iconRole = ui_theme::EditorIconRole::EditorScale,
        .label = "Scale",
        .tooltip =
            DuctToolRailTooltipDesc{.shortcut = "R", .hint = "Drag an axis or center handle"}},
    DuctToolRailItemDesc{
        .id = {.value = "scene-tool-transform"},
        .iconRole = ui_theme::EditorIconRole::EditorTransform,
        .label = "Transform",
        .tooltip = DuctToolRailTooltipDesc{.shortcut = "T",
                                           .hint = "Move, rotate and scale on one gizmo"}},
    DuctToolRailItemDesc{
        .id = {.value = "scene-tool-pivot"},
        .iconRole = ui_theme::EditorIconRole::EditorPivot,
        .label = "Pivot",
        .tooltip = DuctToolRailTooltipDesc{.shortcut = "Insert", .hint = "Edit the object pivot"}},
    DuctToolRailItemDesc{
        .id = {.value = "scene-tool-create"},
        .iconRole = ui_theme::EditorIconRole::EditorCreateGeometry,
        .label = "Create",
        .tooltip =
            DuctToolRailTooltipDesc{.shortcut = "Shift+A", .hint = "Choose an object and place it"},
        .separatorBefore = true},
};
static_assert(kSceneTools.size() == kEditorSceneToolCount);

constexpr std::array<dgui::DguiKey, 6> kSceneToolShortcutKeys{
    dgui::DguiKey::Q, dgui::DguiKey::W, dgui::DguiKey::E,
    dgui::DguiKey::R, dgui::DguiKey::T, dgui::DguiKey::Insert,
};

[[nodiscard]] auto IsValidRect(const dgui::DguiRect& rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y) && rect.max.x > rect.min.x && rect.max.y > rect.min.y;
}

[[nodiscard]] auto ResolveShortcut(const dgui::DguiContext& context,
                                   const EditorSceneWorkspaceDesc& desc)
    -> Result<std::optional<EditorSceneTool>> {
    if (!desc.interactionEnabled || desc.input.textInputActive) {
        return Result<std::optional<EditorSceneTool>>::Ok(std::nullopt);
    }
    for (std::size_t index = 0; index < kSceneToolShortcutKeys.size(); ++index) {
        DUCT_TRY_ASSIGN(auto key, dgui::KeyPressed(context, kSceneToolShortcutKeys[index], false));
        if (key.pressed) {
            return Result<std::optional<EditorSceneTool>>::Ok(EditorSceneToolFromIndex(index));
        }
    }
    if (desc.input.shiftDown) {
        DUCT_TRY_ASSIGN(auto createKey, dgui::KeyPressed(context, dgui::DguiKey::A, false));
        if (createKey.pressed) {
            return Result<std::optional<EditorSceneTool>>::Ok(EditorSceneTool::Create);
        }
    }
    return Result<std::optional<EditorSceneTool>>::Ok(std::nullopt);
}

[[nodiscard]] auto BuildToolRailStyle(const EditorSceneWorkspaceDesc& desc)
    -> editor_widgets::DuctToolRailStyle {
    return {
        .bodyFont = desc.fonts.body,
        .annotationFont = desc.fonts.annotation,
        .surface = desc.style.toolRail.surface,
        .selectedSurface = desc.style.toolRail.selectedSurface,
        .hoverSurface = desc.style.toolRail.hoverSurface,
        .pressedSurface = desc.style.toolRail.pressedSurface,
        .pressedBorder = desc.style.toolRail.pressedBorder,
        .accent = desc.style.toolRail.accent,
        .primaryText = desc.style.toolRail.primaryText,
        .secondaryText = desc.style.toolRail.secondaryText,
        .mutedText = desc.style.toolRail.mutedText,
        .tooltipSurface = desc.style.toolRail.tooltipSurface,
        .tooltipBorder = desc.style.toolRail.tooltipBorder,
        .tooltipShortcut = desc.style.toolRail.tooltipShortcut,
    };
}

template <typename ChildIntent>
auto AppendIntents(EditorSceneWorkspaceResult& result, std::vector<ChildIntent>& intents) -> void {
    for (ChildIntent& intent : intents) {
        result.intents.emplace_back(std::move(intent));
    }
}

} // namespace

auto EditorSceneWorkspaceToolLabel(EditorSceneTool tool) -> Result<std::string_view> {
    const std::size_t index = EditorSceneToolIndex(tool);
    if (index >= kSceneTools.size()) {
        return Result<std::string_view>::Err(ErrorCode::InvalidData,
                                             "Scene Workspace tool is outside its domain",
                                             ErrorSubsystem::Editor);
    }
    return Result<std::string_view>::Ok(kSceneTools[index].label);
}

auto ValidateEditorSceneWorkspace(const EditorSceneWorkspaceDesc& desc) -> Result<void> {
    if (!IsValidEditorSceneTool(desc.model.selectedTool) ||
        !IsValidRect(desc.layout.contextToolbar) || !IsValidRect(desc.layout.toolRail) ||
        (desc.model.contextDeckOpen && !IsValidRect(desc.layout.contextDeck)) ||
        !IsValidRect(desc.layout.hierarchy) || !IsValidRect(desc.layout.inspector) ||
        !std::isfinite(desc.layout.contextDeckHeaderHeight) ||
        desc.layout.contextDeckHeaderHeight <= 0.0F || !std::isfinite(desc.uiScale) ||
        desc.uiScale <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene Workspace requires valid geometry, scale, and tool state",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateEditorSceneViewportLayout(desc.layout.viewport));
    DUCT_TRY(ValidateEditorSceneViewportModel(desc.model.viewport));
    DUCT_TRY(ValidateEditorSceneHierarchyModel(desc.model.hierarchy));
    DUCT_TRY(ValidateEditorInspectorModel(desc.model.inspector));
    for (std::size_t index = 0; index < desc.model.contextDecks.size(); ++index) {
        DUCT_TRY(ValidateEditorSceneContextDeckModel(desc.model.contextDecks[index]));
        DUCT_TRY_ASSIGN(auto tool, EditorSceneContextDeckTool(desc.model.contextDecks[index]));
        if (EditorSceneToolIndex(tool) != index) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Scene Workspace requires one Context Deck model for every Scene tool",
                ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

auto DrawEditorSceneWorkspace(dgui::DguiCanvas& canvas, dgui::DguiCanvas& foregroundCanvas,
                              const dgui::DguiContext& dguiContext,
                              const EditorSceneWorkspaceDesc& desc)
    -> Result<EditorSceneWorkspaceResult> {
    DUCT_TRY(ValidateEditorSceneWorkspace(desc));
    EditorSceneWorkspaceResult result;

    auto toolbarModel = desc.model.contextToolbar;
    toolbarModel.selectedTool = desc.model.selectedTool;
    DUCT_TRY_ASSIGN(auto toolbar, DrawEditorSceneContextToolbar(
                                      canvas, {.rect = desc.layout.contextToolbar,
                                               .model = toolbarModel,
                                               .fonts = {.body = desc.fonts.body,
                                                         .annotation = desc.fonts.annotation},
                                               .style = desc.style.contextToolbar,
                                               .uiScale = desc.uiScale,
                                               .interactionEnabled = desc.interactionEnabled}));
    AppendIntents(result, toolbar.intents);

    EditorSceneTool effectiveTool = desc.model.selectedTool;
    DUCT_TRY_ASSIGN(auto shortcut, ResolveShortcut(dguiContext, desc));
    if (shortcut.has_value() && *shortcut != effectiveTool) {
        effectiveTool = *shortcut;
        result.intents.emplace_back(EditorSelectSceneToolIntent{effectiveTool});
    }

    DUCT_TRY_ASSIGN(
        auto rail,
        editor_widgets::DuctToolRail(
            dguiContext, canvas, foregroundCanvas,
            {.id = {.value = "scene-tool-rail"},
             .rect = desc.layout.toolRail,
             .items = kSceneTools,
             .selectedIndex = EditorSceneToolIndex(effectiveTool),
             .auxiliary =
                 editor_widgets::DuctToolRailAuxiliaryDesc{
                     .id = {.value = "toggle-context-deck"},
                     .inactiveIconRole = ui_theme::EditorIconRole::EditorContextDeckCollapsed,
                     .activeIconRole = ui_theme::EditorIconRole::EditorContextDeck,
                     .active = desc.model.contextDeckOpen},
             .interactionEnabled = desc.interactionEnabled,
             .scale = desc.uiScale,
             .style = BuildToolRailStyle(desc)}));
    if (rail.activatedIndex.has_value()) {
        const auto activated = EditorSceneToolFromIndex(*rail.activatedIndex);
        if (!activated.has_value()) {
            return Result<EditorSceneWorkspaceResult>::Err(
                ErrorCode::InvalidState, "Scene Workspace tool rail returned an invalid index",
                ErrorSubsystem::Editor);
        }
        if (*activated != effectiveTool) {
            effectiveTool = *activated;
            result.intents.emplace_back(EditorSelectSceneToolIntent{effectiveTool});
        }
    }
    if (rail.auxiliaryPressed) {
        result.intents.emplace_back(
            EditorSetSceneContextDeckOpenIntent{!desc.model.contextDeckOpen});
    }

    const std::size_t toolIndex = EditorSceneToolIndex(effectiveTool);
    if (desc.model.contextDeckOpen) {
        const auto& tool = kSceneTools[toolIndex];
        DUCT_TRY_ASSIGN(auto deck,
                        DrawEditorSceneContextDeck(
                            canvas, {.rect = desc.layout.contextDeck,
                                     .headerHeight = desc.layout.contextDeckHeaderHeight,
                                     .title = tool.label,
                                     .shortcut = tool.tooltip.has_value() ? tool.tooltip->shortcut
                                                                          : std::string_view{},
                                     .model = desc.model.contextDecks[toolIndex],
                                     .fonts = {.panelTitle = desc.fonts.panelTitle,
                                               .sectionTitle = desc.fonts.deckSectionTitle,
                                               .body = desc.fonts.body,
                                               .annotation = desc.fonts.annotation},
                                     .style = desc.style.contextDeck,
                                     .input = desc.input,
                                     .uiScale = desc.uiScale,
                                     .interactionEnabled = desc.interactionEnabled}));
        AppendIntents(result, deck.intents);
    }

    DUCT_TRY_ASSIGN(auto viewport, DrawEditorSceneViewport(
                                       canvas, {.layout = desc.layout.viewport,
                                                .model = desc.model.viewport,
                                                .fonts = {.body = desc.fonts.body},
                                                .style = desc.style.viewport,
                                                .uiScale = desc.uiScale,
                                                .interactionEnabled = desc.interactionEnabled}));
    AppendIntents(result, viewport.intents);

    DUCT_TRY_ASSIGN(auto hierarchy,
                    DrawEditorSceneHierarchy(
                        canvas, dguiContext,
                        {.rect = desc.layout.hierarchy,
                         .model = desc.model.hierarchy,
                         .fonts = {.body = desc.fonts.body, .annotation = desc.fonts.annotation},
                         .style = desc.style.hierarchy,
                         .input = desc.input,
                         .uiScale = desc.uiScale,
                         .interactionEnabled = desc.interactionEnabled}));
    AppendIntents(result, hierarchy.intents);

    DUCT_TRY_ASSIGN(auto inspector,
                    DrawEditorInspector(canvas, {.rect = desc.layout.inspector,
                                                 .model = desc.model.inspector,
                                                 .fonts = {.body = desc.fonts.body,
                                                           .panelTitle = desc.fonts.panelTitle},
                                                 .style = desc.style.inspector,
                                                 .input = desc.input,
                                                 .uiScale = desc.uiScale,
                                                 .interactionEnabled = desc.interactionEnabled}));
    AppendIntents(result, inspector.intents);
    return Result<EditorSceneWorkspaceResult>::Ok(std::move(result));
}

} // namespace duct::editor
