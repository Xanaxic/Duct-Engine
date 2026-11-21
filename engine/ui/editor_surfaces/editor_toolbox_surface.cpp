#include "engine/ui/editor_surfaces/editor_toolbox_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_tool_rail.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

using editor_widgets::ToolRailItemDesc;
using editor_widgets::ToolRailTooltipDesc;

constexpr std::array kSceneTools{
    ToolRailItemDesc{.id = {.value = "scene-tool-select"},
                     .iconRole = ui_theme::EditorIconRole::EditorSelect,
                     .label = "Select",
                     .tooltip = ToolRailTooltipDesc{.hint = "Click or drag to select"}},
    ToolRailItemDesc{.id = {.value = "scene-tool-move"},
                     .iconRole = ui_theme::EditorIconRole::EditorMove,
                     .label = "Move",
                     .tooltip = ToolRailTooltipDesc{.hint = "Drag an axis or plane"}},
    ToolRailItemDesc{.id = {.value = "scene-tool-rotate"},
                     .iconRole = ui_theme::EditorIconRole::EditorRotate,
                     .label = "Rotate",
                     .tooltip = ToolRailTooltipDesc{.hint = "Drag a rotation ring"}},
    ToolRailItemDesc{.id = {.value = "scene-tool-scale"},
                     .iconRole = ui_theme::EditorIconRole::EditorScale,
                     .label = "Scale",
                     .tooltip = ToolRailTooltipDesc{.hint = "Drag an axis or center handle"}},
    ToolRailItemDesc{.id = {.value = "scene-tool-transform"},
                     .iconRole = ui_theme::EditorIconRole::EditorTransform,
                     .label = "Transform",
                     .tooltip = ToolRailTooltipDesc{.hint = "Move, rotate and scale on one gizmo"}},
    ToolRailItemDesc{.id = {.value = "scene-tool-pivot"},
                     .iconRole = ui_theme::EditorIconRole::EditorPivot,
                     .label = "Pivot",
                     .tooltip = ToolRailTooltipDesc{.hint = "Edit the object pivot"}},
    ToolRailItemDesc{.id = {.value = "scene-tool-create"},
                     .iconRole = ui_theme::EditorIconRole::EditorCreateGeometry,
                     .label = "Create",
                     .tooltip = ToolRailTooltipDesc{.hint = "Choose an object and place it"},
                     .separatorBefore = true},
};
static_assert(kSceneTools.size() == kSceneToolCount);

[[nodiscard]] auto BuildToolRailStyle(const ToolboxSurfaceDesc& desc)
    -> editor_widgets::ToolRailStyle {
    return {
        .bodyFont = desc.fonts.body,
        .annotationFont = desc.fonts.annotation,
        .surface = desc.style.toolRail.surface,
        .selectedSurface = desc.style.toolRail.selectedSurface,
        .accent = desc.style.toolRail.accent,
        .primaryText = desc.style.toolRail.primaryText,
        .secondaryText = desc.style.toolRail.secondaryText,
        .mutedText = desc.style.toolRail.mutedText,
        .tooltipSurface = desc.style.toolRail.tooltipSurface,
        .tooltipBorder = desc.style.toolRail.tooltipBorder,
        .tooltipShortcut = desc.style.toolRail.tooltipShortcut,
    };
}

[[nodiscard]] auto ToolRailColumnWidth(const ToolboxSurfaceDesc& desc) noexcept -> float {
    return desc.metrics.toolRailWidth * desc.uiScale.Value();
}

[[nodiscard]] auto CenteredToolRailMetrics(const ToolboxSurfaceDesc& desc) noexcept
    -> editor_widgets::ToolRailMetrics {
    editor_widgets::ToolRailMetrics metrics{};
    const float innerPack = metrics.sideInset * 2.0F + metrics.buttonSize;
    const float centeredOffset = std::max(0.0F, (desc.metrics.toolRailWidth - innerPack) * 0.5F);
    metrics.sideInset += centeredOffset;
    metrics.dividerStartInset += centeredOffset;
    metrics.dividerEndInset += centeredOffset;
    return metrics;
}

} // namespace

auto ToolboxToolLabel(SceneTool tool) -> Result<std::string_view> {
    const std::size_t index = SceneToolIndex(tool);
    if (index >= kSceneTools.size()) {
        return Result<std::string_view>::Err(
            ErrorCode::InvalidData, "Toolbox tool is outside its domain", ErrorSubsystem::Editor);
    }
    return Result<std::string_view>::Ok(kSceneTools[index].label);
}

auto ToolboxToolRailRect(const ToolboxSurfaceDesc& desc) noexcept -> dgui::Rect {
    const float width = std::min(desc.contentRect.Width(), ToolRailColumnWidth(desc));
    return {
        .min = desc.contentRect.min,
        .max = {.x = desc.contentRect.min.x + std::max(0.0F, width), .y = desc.contentRect.max.y},
    };
}

auto ToolboxContextDeckRect(const ToolboxSurfaceDesc& desc) noexcept -> dgui::Rect {
    return {.min = {.x = desc.contentRect.min.x +
                         (desc.metrics.toolRailWidth + desc.metrics.paneGap) * desc.uiScale.Value(),
                    .y = desc.contentRect.min.y},
            .max = desc.contentRect.max};
}

auto ValidateToolbox(const ToolboxSurfaceDesc& desc) -> Result<void> {
    if (!dgui::IsFiniteRect(desc.contentRect) || desc.contentRect.Width() < 0.0F ||
        desc.contentRect.Height() < 0.0F || !IsValidSceneTool(desc.model.selectedTool) ||
        !std::isfinite(desc.uiScale.Value()) || desc.uiScale.Value() <= 0.0F ||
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
        DUCT_TRY(ValidateSceneContextDeckModel(desc.model.contextDecks[index]));
        DUCT_TRY_ASSIGN(auto tool, SceneContextDeckTool(desc.model.contextDecks[index]));
        if (SceneToolIndex(tool) != index) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Toolbox requires one Context Deck model per Scene tool",
                                     ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

auto DrawToolbox(dgui::Canvas& canvas, dgui::Canvas& foregroundCanvas,
                 const dgui::Context& dguiContext, const ToolboxSurfaceDesc& desc)
    -> Result<ToolboxSurfaceResult> {
    DUCT_TRY(ValidateToolbox(desc));
    auto sceneTools = kSceneTools;
    for (std::size_t index = 0; index < sceneTools.size(); ++index) {
        sceneTools[index].tooltip->shortcut = desc.model.toolShortcuts[index];
    }
    ToolboxSurfaceResult result{
        .intents = {},
        .nextToolRailScrollOffset = desc.toolRailScrollOffset,
        .contextDeckTool = std::nullopt,
    };
    if (desc.contentRect.Width() <= 0.0F || desc.contentRect.Height() <= 0.0F) {
        return Result<ToolboxSurfaceResult>::Ok(std::move(result));
    }

    SceneTool effectiveTool = desc.model.selectedTool;

    const dgui::Rect railRect = ToolboxToolRailRect(desc);
    const editor_widgets::ToolRailDesc railDesc{
        .id = {.value = "scene-tool-rail"},
        .rect = railRect,
        .items = sceneTools,
        .itemEnabled = desc.model.toolEnabled,
        .selectedIndex = SceneToolIndex(effectiveTool),
        .auxiliary =
            editor_widgets::ToolRailAuxiliaryDesc{
                .id = {.value = "toggle-context-deck"},
                .inactiveIconRole = ui_theme::EditorIconRole::EditorContextDeckCollapsed,
                .activeIconRole = ui_theme::EditorIconRole::EditorContextDeck,
                .active = desc.model.contextDeckOpen,
                .tooltip = desc.model.contextDeckOpen ? "Hide Tool Options" : "Show Tool Options"},
        .interactionEnabled = desc.interactionEnabled,
        .scrollOffset = desc.toolRailScrollOffset,
        .scale = desc.uiScale,
        .metrics = CenteredToolRailMetrics(desc),
        .style = BuildToolRailStyle(desc),
    };
    DUCT_TRY_ASSIGN(auto rail,
                    editor_widgets::ToolRail(dguiContext, canvas, foregroundCanvas, railDesc));
    result.nextToolRailScrollOffset = rail.nextScrollOffset;
    if (rail.activatedIndex.has_value()) {
        const auto activated = SceneToolFromIndex(*rail.activatedIndex);
        if (!activated.has_value()) {
            return Result<ToolboxSurfaceResult>::Err(ErrorCode::InvalidState,
                                                     "Toolbox tool rail returned an invalid index",
                                                     ErrorSubsystem::Editor);
        }
        if (desc.model.toolEnabled[*rail.activatedIndex] && *activated != effectiveTool) {
            effectiveTool = *activated;
            result.intents.emplace_back(SelectToolboxToolIntent{effectiveTool});
        }
    }
    if (rail.auxiliaryPressed) {
        result.intents.emplace_back(SetToolboxContextDeckOpenIntent{!desc.model.contextDeckOpen});
    }

    const dgui::Rect contextDeckRect = ToolboxContextDeckRect(desc);
    const bool contextDeckMaterialized =
        contextDeckRect.Width() >= desc.metrics.minimumContextDeckWidth * desc.uiScale.Value();
    if (desc.model.contextDeckOpen && contextDeckMaterialized) {
        const std::size_t toolIndex = SceneToolIndex(effectiveTool);
        result.contextDeckTool = effectiveTool;
        const auto& tool = sceneTools[toolIndex];
        const bool deckChromeInteraction = desc.interactionEnabled;
        const bool deckContentInteraction =
            desc.interactionEnabled && desc.model.contextDeckControlsEnabled;
        DUCT_TRY_ASSIGN(
            auto deck,
            DrawSceneContextDeck(
                canvas, dguiContext,
                {.rect = contextDeckRect,
                 .headerHeight = desc.metrics.contextDeckHeaderHeight * desc.uiScale.Value(),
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
                 .chromeInteractionEnabled = deckChromeInteraction,
                 .interactionEnabled = deckContentInteraction,
                 .resetInteractionEnabled = desc.interactionEnabled}));
        for (auto& intent : deck.intents) {
            result.intents.emplace_back(std::move(intent));
        }
    }
    return Result<ToolboxSurfaceResult>::Ok(std::move(result));
}

} // namespace duct::editor
