#include "engine/ui/editor_surfaces/editor_toolbox_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_widgets/duct_tool_rail.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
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
           std::isfinite(rect.max.y) && rect.max.x >= rect.min.x && rect.max.y >= rect.min.y;
}

[[nodiscard]] auto ResolveShortcut(const dgui::DguiContext& context,
                                   const EditorToolboxSurfaceDesc& desc)
    -> Result<std::optional<EditorSceneTool>> {
    if (!desc.interactionEnabled || desc.input.textInputActive) {
        return Result<std::optional<EditorSceneTool>>::Ok(std::nullopt);
    }
    for (std::size_t index = 0; index < kSceneToolShortcutKeys.size(); ++index) {
        DUCT_TRY_ASSIGN(auto key, dgui::KeyPressed(context, kSceneToolShortcutKeys[index], false));
        if (key.pressed && desc.model.toolEnabled[index]) {
            return Result<std::optional<EditorSceneTool>>::Ok(EditorSceneToolFromIndex(index));
        }
    }
    if (desc.input.shiftDown) {
        DUCT_TRY_ASSIGN(auto createKey, dgui::KeyPressed(context, dgui::DguiKey::A, false));
        if (createKey.pressed &&
            desc.model.toolEnabled[EditorSceneToolIndex(EditorSceneTool::Create)]) {
            return Result<std::optional<EditorSceneTool>>::Ok(EditorSceneTool::Create);
        }
    }
    return Result<std::optional<EditorSceneTool>>::Ok(std::nullopt);
}

[[nodiscard]] auto BuildToolRailStyle(const EditorToolboxSurfaceDesc& desc)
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

[[nodiscard]] auto ToolRailRect(const EditorToolboxSurfaceDesc& desc) noexcept -> dgui::DguiRect {
    if (!desc.model.contextDeckOpen) {
        return desc.contentRect;
    }
    return {
        .min = desc.contentRect.min,
        .max = {.x = std::min(desc.contentRect.max.x,
                              desc.contentRect.min.x + desc.metrics.toolRailWidth * desc.uiScale),
                .y = desc.contentRect.max.y}};
}

[[nodiscard]] auto ToolRailMetrics(const EditorToolboxSurfaceDesc& desc,
                                   const dgui::DguiRect& railRect) noexcept
    -> editor_widgets::DuctToolRailMetrics {
    editor_widgets::DuctToolRailMetrics metrics{};
    if (desc.model.contextDeckOpen) {
        return metrics;
    }

    const float logicalWidth = railRect.Width() / desc.uiScale;
    const float centeredOffset = std::max(0.0F, (logicalWidth - desc.metrics.toolRailWidth) * 0.5F);
    metrics.sideInset += centeredOffset;
    metrics.dividerStartInset += centeredOffset;
    metrics.dividerEndInset += centeredOffset;
    return metrics;
}

[[nodiscard]] auto ContextDeckRect(const EditorToolboxSurfaceDesc& desc) noexcept
    -> dgui::DguiRect {
    return {.min = {.x = desc.contentRect.min.x +
                         (desc.metrics.toolRailWidth + desc.metrics.paneGap) * desc.uiScale,
                    .y = desc.contentRect.min.y},
            .max = desc.contentRect.max};
}

} // namespace

auto EditorToolboxToolLabel(EditorSceneTool tool) -> Result<std::string_view> {
    const std::size_t index = EditorSceneToolIndex(tool);
    if (index >= kSceneTools.size()) {
        return Result<std::string_view>::Err(
            ErrorCode::InvalidData, "Toolbox tool is outside its domain", ErrorSubsystem::Editor);
    }
    return Result<std::string_view>::Ok(kSceneTools[index].label);
}

auto ValidateEditorToolbox(const EditorToolboxSurfaceDesc& desc) -> Result<void> {
    if (!IsValidRect(desc.contentRect) || !IsValidEditorSceneTool(desc.model.selectedTool) ||
        !desc.model.toolEnabled[EditorSceneToolIndex(desc.model.selectedTool)] ||
        !std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F ||
        !std::isfinite(desc.metrics.toolRailWidth) || desc.metrics.toolRailWidth <= 0.0F ||
        !std::isfinite(desc.metrics.paneGap) || desc.metrics.paneGap < 0.0F ||
        !std::isfinite(desc.metrics.minimumContextDeckWidth) ||
        desc.metrics.minimumContextDeckWidth <= 0.0F ||
        !std::isfinite(desc.metrics.contextDeckHeaderHeight) ||
        desc.metrics.contextDeckHeaderHeight <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Toolbox pane requires valid geometry, scale, and tool state",
                                 ErrorSubsystem::Editor);
    }
    for (std::size_t index = 0; index < desc.model.contextDecks.size(); ++index) {
        DUCT_TRY(ValidateEditorSceneContextDeckModel(desc.model.contextDecks[index]));
        DUCT_TRY_ASSIGN(auto tool, EditorSceneContextDeckTool(desc.model.contextDecks[index]));
        if (EditorSceneToolIndex(tool) != index) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Toolbox requires one Context Deck model per Scene tool",
                                     ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

auto DrawEditorToolbox(dgui::DguiCanvas& canvas, dgui::DguiCanvas& foregroundCanvas,
                       const dgui::DguiContext& dguiContext, const EditorToolboxSurfaceDesc& desc)
    -> Result<EditorToolboxSurfaceResult> {
    DUCT_TRY(ValidateEditorToolbox(desc));
    EditorToolboxSurfaceResult result{
        .intents = {},
        .nextToolRailScrollOffset = desc.toolRailScrollOffset,
    };
    if (desc.contentRect.Width() <= 0.0F || desc.contentRect.Height() <= 0.0F) {
        return Result<EditorToolboxSurfaceResult>::Ok(std::move(result));
    }

    EditorSceneTool effectiveTool = desc.model.selectedTool;
    DUCT_TRY_ASSIGN(auto shortcut, ResolveShortcut(dguiContext, desc));
    if (shortcut.has_value() && *shortcut != effectiveTool) {
        effectiveTool = *shortcut;
        result.intents.emplace_back(EditorSelectToolboxToolIntent{effectiveTool});
    }

    const dgui::DguiRect railRect = ToolRailRect(desc);
    const editor_widgets::DuctToolRailDesc railDesc{
        .id = {.value = "scene-tool-rail"},
        .rect = railRect,
        .items = kSceneTools,
        .itemEnabled = desc.model.toolEnabled,
        .selectedIndex = EditorSceneToolIndex(effectiveTool),
        .auxiliary =
            editor_widgets::DuctToolRailAuxiliaryDesc{
                .id = {.value = "toggle-context-deck"},
                .inactiveIconRole = ui_theme::EditorIconRole::EditorContextDeckCollapsed,
                .activeIconRole = ui_theme::EditorIconRole::EditorContextDeck,
                .active = desc.model.contextDeckOpen},
        .interactionEnabled = desc.interactionEnabled,
        .scrollOffset = desc.toolRailScrollOffset,
        .scale = desc.uiScale,
        .metrics = ToolRailMetrics(desc, railRect),
        .style = BuildToolRailStyle(desc),
    };
    DUCT_TRY_ASSIGN(auto rail,
                    editor_widgets::DuctToolRail(dguiContext, canvas, foregroundCanvas, railDesc));
    result.nextToolRailScrollOffset = rail.nextScrollOffset;
    if (rail.activatedIndex.has_value()) {
        const auto activated = EditorSceneToolFromIndex(*rail.activatedIndex);
        if (!activated.has_value()) {
            return Result<EditorToolboxSurfaceResult>::Err(
                ErrorCode::InvalidState, "Toolbox tool rail returned an invalid index",
                ErrorSubsystem::Editor);
        }
        if (desc.model.toolEnabled[*rail.activatedIndex] && *activated != effectiveTool) {
            effectiveTool = *activated;
            result.intents.emplace_back(EditorSelectToolboxToolIntent{effectiveTool});
        }
    }
    if (rail.auxiliaryPressed) {
        result.intents.emplace_back(
            EditorSetToolboxContextDeckOpenIntent{!desc.model.contextDeckOpen});
    }

    const dgui::DguiRect contextDeckRect = ContextDeckRect(desc);
    const bool contextDeckMaterialized =
        contextDeckRect.Width() >= desc.metrics.minimumContextDeckWidth * desc.uiScale;
    if (desc.model.contextDeckOpen && contextDeckMaterialized) {
        const std::size_t toolIndex = EditorSceneToolIndex(effectiveTool);
        const auto& tool = kSceneTools[toolIndex];
        DUCT_TRY_ASSIGN(
            auto deck,
            DrawEditorSceneContextDeck(
                canvas, dguiContext,
                {.rect = contextDeckRect,
                 .headerHeight = desc.metrics.contextDeckHeaderHeight * desc.uiScale,
                 .title = tool.label,
                 .shortcut = tool.tooltip.has_value() ? tool.tooltip->shortcut : std::string_view{},
                 .model = desc.model.contextDecks[toolIndex],
                 .fonts = {.panelTitle = desc.fonts.panelTitle,
                           .sectionTitle = desc.fonts.deckSectionTitle,
                           .body = desc.fonts.body,
                           .annotation = desc.fonts.annotation},
                 .style = desc.style.contextDeck,
                 .input = desc.input,
                 .uiScale = desc.uiScale,
                 .chromeInteractionEnabled = desc.interactionEnabled,
                 .interactionEnabled =
                     desc.interactionEnabled && desc.model.contextDeckControlsEnabled}));
        for (auto& intent : deck.intents) {
            result.intents.emplace_back(std::move(intent));
        }
    }
    return Result<EditorToolboxSurfaceResult>::Ok(std::move(result));
}

} // namespace duct::editor
