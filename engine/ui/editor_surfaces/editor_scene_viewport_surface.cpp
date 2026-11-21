#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_command_menu.h"
#include "engine/ui/editor_widgets/duct_select.h"
#include "engine/ui/editor_widgets/duct_toolbar.h"
#include "engine/ui/editor_widgets/duct_tooltip.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>

namespace duct::editor::scene_viewport {

namespace {

constexpr float kPanelRounding = 4.0F;
constexpr float kViewControlHeight = 18.0F;
struct ViewControl {
    std::string_view label;
    ui_theme::EditorIconRole icon;
};

constexpr std::array kPassiveControls{
    ViewControl{"Show", ui_theme::EditorIconRole::EditorVisibility},
    ViewControl{"Camera", ui_theme::EditorIconRole::EditorCamera},
};

struct Rect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct DrawContext {
    dgui::Canvas& canvas;
    const Desc& desc;
    DrawResult result;
};

[[nodiscard]] auto IsFiniteNonInverted(const dgui::Rect& rect) noexcept -> bool {
    return dgui::IsFiniteRect(rect) && rect.Width() >= 0.0F && rect.Height() >= 0.0F;
}

[[nodiscard]] auto IsValidFont(const ui_theme::FontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

[[nodiscard]] auto ToRect(const dgui::Rect& rect) noexcept -> Rect {
    return {.x = rect.min.x, .y = rect.min.y, .width = rect.Width(), .height = rect.Height()};
}

[[nodiscard]] auto Min(const Rect& rect) noexcept -> dgui::Vec2 {
    return {.x = rect.x, .y = rect.y};
}

[[nodiscard]] auto Max(const Rect& rect) noexcept -> dgui::Vec2 {
    return {.x = rect.x + rect.width, .y = rect.y + rect.height};
}

[[nodiscard]] auto Scaled(const DrawContext& context, float value) noexcept -> float {
    return value * context.desc.uiScale.Value();
}

[[nodiscard]] auto Intersects(const Rect& a, const Rect& b) noexcept -> bool {
    return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height &&
           b.y < a.y + a.height;
}

[[nodiscard]] auto Contains(const dgui::Rect& outer, const dgui::Rect& inner) noexcept -> bool {
    return inner.min.x >= outer.min.x && inner.min.y >= outer.min.y && inner.max.x <= outer.max.x &&
           inner.max.y <= outer.max.y;
}

[[nodiscard]] auto Measure(DrawContext& context, std::string_view text) -> Result<dgui::Vec2> {
    return context.canvas.MeasureText(context.desc.fonts.body, text);
}

[[nodiscard]] auto Text(DrawContext& context, dgui::Vec2 position, std::string_view text,
                        dgui::Color color) -> Result<void> {
    return context.canvas.AddText(context.desc.fonts.body, position, color, text);
}

[[nodiscard]] auto OverlayText(DrawContext& context, dgui::Vec2 position, std::string_view text,
                               dgui::Color color) -> Result<void> {
    DUCT_TRY(Text(
        context, {.x = position.x + Scaled(context, 1.0F), .y = position.y + Scaled(context, 1.0F)},
        text, dgui::WithAlpha(context.desc.style.shadow, 190)));
    return Text(context, position, text, color);
}

[[nodiscard]] auto LayoutButtonRect(const Rect& viewport, float scale) noexcept -> Rect {
    constexpr float kRightInset = 10.0F;
    constexpr float kWidth = 40.0F;
    return {.x = viewport.x + viewport.width - (kRightInset + kWidth) * scale,
            .y = viewport.y + 8.0F * scale,
            .width = kWidth * scale,
            .height = kViewControlHeight * scale};
}

[[nodiscard]] auto ContainsPointer(const Rect& rect, dgui::Vec2 point) noexcept -> bool {
    return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(rect.x) &&
           std::isfinite(rect.y) && std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0F && rect.height > 0.0F && point.x >= rect.x &&
           point.x < rect.x + rect.width && point.y >= rect.y && point.y < rect.y + rect.height;
}

[[nodiscard]] auto RenderModeLabel(RenderMode mode) noexcept -> std::string_view {
    switch (mode) {
    case RenderMode::Lit:
        return "Lit";
    case RenderMode::Wireframe:
        return "Wireframe";
    case RenderMode::IndirectOff:
        return "Direct Lighting";
    case RenderMode::IndirectOnly:
        return "Indirect Lighting";
    case RenderMode::AOOnly:
        return "Ambient Occlusion";
    }
    return {};
}

[[nodiscard]] auto BuildViewControlsLayout(const Rect& cell, std::string_view viewLabel,
                                           std::string_view renderModeLabel, bool active,
                                           const Fonts& fonts, float scale)
    -> Result<detail::ViewControlsLayout> {
    detail::ViewControlsLayout layout{.count = active ? 4U : 2U};
    const float y = cell.y + 8.0F * scale;
    float x = cell.x + 8.0F * scale;
    for (std::size_t index = 0; index < layout.count; ++index) {
        DUCT_TRY_ASSIGN(auto measured,
                        dgui::MeasureText(fonts.body, index == 0 ? viewLabel
                                                      : index == 1
                                                          ? renderModeLabel
                                                          : kPassiveControls[index - 2].label));
        layout.textSizes[index] = measured;
        const float width = measured.x + (index < 2 ? 19.0F : 24.0F) * scale;
        layout.controls[index] = {.min = {.x = x, .y = y},
                                  .max = {.x = x + width, .y = y + kViewControlHeight * scale}};
        x += width + 4.0F * scale;
    }
    return Result<detail::ViewControlsLayout>::Ok(layout);
}

[[nodiscard]] auto DrawViewControls(DrawContext& context, std::size_t slot,
                                    const detail::ViewControlsLayout& layout) -> Result<void> {
    const auto viewLabel = context.desc.model.cells[slot].viewLabel;
    for (std::size_t index = 0; index < layout.count; ++index) {
        const Rect button = ToRect(layout.controls[index]);
        if (index == 0) {
            const std::array options{
                editor_widgets::SelectOptionDesc{.id = {"Perspective"}, .label = "Perspective"},
                editor_widgets::SelectOptionDesc{.id = {"Top"}, .label = "Top"},
                editor_widgets::SelectOptionDesc{.id = {"Front"}, .label = "Front"},
                editor_widgets::SelectOptionDesc{.id = {"Left"}, .label = "Left"},
                editor_widgets::SelectOptionDesc{.id = {"Right"}, .label = "Right"},
            };
            const std::string id = "editor.scene_viewport.projection." +
                                   std::string(context.desc.model.cells[slot].stableId);
            const std::string popupId = id + ".popup";
            DUCT_TRY_ASSIGN(const bool open, dgui::IsPopupOpen(context.desc.context, popupId));
            const bool disabled =
                !context.desc.interactionEnabled || !context.desc.model.layoutControlEnabled;
            DUCT_TRY_ASSIGN(auto trigger,
                            editor_widgets::ToolbarItem(
                                context.desc.context, context.canvas,
                                {.id = {id},
                                 .rect = {.min = Min(button), .max = Max(button)},
                                 .kind = editor_widgets::ToolbarItemKind::ContextIconDropdown,
                                 .label = viewLabel,
                                 .dropdownRegion = editor_widgets::ContextDropdownRegion::Viewport,
                                 .selected = open,
                                 .disabled = disabled,
                                 .scale = context.desc.uiScale}));
            DUCT_TRY_ASSIGN(auto selected,
                            editor_widgets::SelectPopup(
                                context.desc.context, context.canvas,
                                {.id = {popupId},
                                 .anchor = {.min = Min(button), .max = Max(button)},
                                 .options = options,
                                 .selectedOption = {viewLabel},
                                 .fontRole = ui_theme::FontRole::Body,
                                 .region = editor_widgets::SelectPopupRegion::ViewportText,
                                 .openRequested = trigger.clicked && !open,
                                 .closeRequested = disabled || (trigger.clicked && open),
                                 .interactionEnabled = !disabled}));
            if (selected.committedOption) {
                constexpr std::array projections{Projection::Perspective, Projection::Top,
                                                 Projection::Front, Projection::Left,
                                                 Projection::Right};
                for (std::size_t option = 0; option < options.size(); ++option) {
                    if (selected.committedOption->value == options[option].id.value) {
                        context.result.intents.emplace_back(
                            SetProjectionIntent{slot, projections[option]});
                    }
                }
            }
            continue;
        }
        if (index == 1) {
            const std::array options{
                editor_widgets::SelectOptionDesc{
                    .id = {"Lit"}, .label = "Lit", .sectionLabel = "SHADING"},
                editor_widgets::SelectOptionDesc{.id = {"Wireframe"},
                                                 .label = "Wireframe",
                                                 .disabled =
                                                     !context.desc.model.wireframeAvailable},
                editor_widgets::SelectOptionDesc{.id = {"Direct Lighting"},
                                                 .label = "Direct Lighting",
                                                 .sectionLabel = "LIGHTING"},
                editor_widgets::SelectOptionDesc{.id = {"Indirect Lighting"},
                                                 .label = "Indirect Lighting"},
                editor_widgets::SelectOptionDesc{.id = {"Ambient Occlusion"},
                                                 .label = "Ambient Occlusion"},
            };
            const auto label = RenderModeLabel(context.desc.model.cells[slot].renderMode);
            const std::string id = "editor.scene_viewport.render_mode." +
                                   std::string(context.desc.model.cells[slot].stableId);
            const std::string popupId = id + ".popup";
            DUCT_TRY_ASSIGN(const bool open, dgui::IsPopupOpen(context.desc.context, popupId));
            const bool disabled =
                !context.desc.interactionEnabled || !context.desc.model.layoutControlEnabled;
            DUCT_TRY_ASSIGN(auto trigger,
                            editor_widgets::ToolbarItem(
                                context.desc.context, context.canvas,
                                {.id = {id},
                                 .rect = {.min = Min(button), .max = Max(button)},
                                 .kind = editor_widgets::ToolbarItemKind::ContextIconDropdown,
                                 .label = label,
                                 .dropdownRegion = editor_widgets::ContextDropdownRegion::Viewport,
                                 .selected = open,
                                 .disabled = disabled,
                                 .scale = context.desc.uiScale}));
            DUCT_TRY_ASSIGN(auto selected,
                            editor_widgets::SelectPopup(
                                context.desc.context, context.canvas,
                                {.id = {popupId},
                                 .anchor = {.min = Min(button), .max = Max(button)},
                                 .options = options,
                                 .selectedOption = {label},
                                 .fontRole = ui_theme::FontRole::Body,
                                 .region = editor_widgets::SelectPopupRegion::ViewportText,
                                 .openRequested = trigger.clicked && !open,
                                 .closeRequested = disabled || (trigger.clicked && open),
                                 .interactionEnabled = !disabled}));
            if (selected.committedOption) {
                constexpr std::array modes{RenderMode::Lit, RenderMode::Wireframe,
                                           RenderMode::IndirectOff, RenderMode::IndirectOnly,
                                           RenderMode::AOOnly};
                for (std::size_t option = 0; option < options.size(); ++option) {
                    if (selected.committedOption->value == options[option].id.value) {
                        context.result.intents.emplace_back(
                            SetRenderModeIntent{slot, modes[option]});
                    }
                }
            }
            continue;
        }
        if (index == 2 &&
            (context.desc.model.iconsControlEnabled ||
             context.desc.model.reflectionProbesControlEnabled ||
             context.desc.model.irradianceVolumesControlEnabled ||
             context.desc.model.volumeBoundsControlEnabled ||
             context.desc.model.gridControlEnabled || context.desc.model.boundsControlEnabled)) {
            const std::string id = "editor.scene_viewport.show." +
                                   std::string(context.desc.model.cells[slot].stableId);
            const std::string popupId = id + ".popup";
            DUCT_TRY_ASSIGN(const bool open, dgui::IsPopupOpen(context.desc.context, popupId));
            DUCT_TRY_ASSIGN(auto trigger,
                            editor_widgets::ToolbarItem(
                                context.desc.context, context.canvas,
                                {.id = {id},
                                 .rect = {.min = Min(button), .max = Max(button)},
                                 .kind = editor_widgets::ToolbarItemKind::ContextIconDropdown,
                                 .iconRole = ui_theme::EditorIconRole::EditorVisibility,
                                 .label = "Show",
                                 .dropdownRegion = editor_widgets::ContextDropdownRegion::Viewport,
                                 .selected = open,
                                 .disabled = !context.desc.interactionEnabled,
                                 .scale = context.desc.uiScale}));
            const std::array items{
                editor_widgets::CommandMenuItem{.id = "grid",
                                                .label = "Grid",
                                                .disabled = !context.desc.model.gridControlEnabled,
                                                .checked = context.desc.model.gridVisible[slot]},
                editor_widgets::CommandMenuItem{.id = "icons",
                                                .label = "Icons",
                                                .disabledReason =
                                                    context.desc.model.iconsDisabledReason,
                                                .disabled = !context.desc.model.iconsControlEnabled,
                                                .checked = context.desc.model.iconsVisible[slot]},
                editor_widgets::CommandMenuItem{
                    .id = "reflection_probes",
                    .label = "Reflection Probes",
                    .disabled = !context.desc.model.reflectionProbesControlEnabled,
                    .checked = context.desc.model.reflectionProbesVisible[slot]},
                editor_widgets::CommandMenuItem{
                    .id = "irradiance_volumes",
                    .label = "Irradiance Volumes",
                    .disabled = !context.desc.model.irradianceVolumesControlEnabled,
                    .checked = context.desc.model.irradianceVolumesVisible[slot]},
                editor_widgets::CommandMenuItem{
                    .id = "volume_bounds",
                    .label = "Volume Bounds",
                    .disabledReason = context.desc.model.volumeBoundsDisabledReason,
                    .disabled = !context.desc.model.volumeBoundsControlEnabled,
                    .checked = context.desc.model.volumeBoundsVisible[slot]},
                editor_widgets::CommandMenuItem{
                    .id = "bounds",
                    .label = "Bounds",
                    .disabledReason = context.desc.model.boundsDisabledReason,
                    .disabled = !context.desc.model.boundsControlEnabled,
                    .checked = context.desc.model.boundsVisible[slot]}};
            DUCT_TRY_ASSIGN(auto menu,
                            editor_widgets::CommandMenu(
                                context.desc.context, context.canvas,
                                {.popupId = popupId,
                                 .origin = {button.x, button.y + button.height},
                                 .items = items,
                                 .openRequested = trigger.clicked && !open,
                                 .interactionEnabled = context.desc.interactionEnabled,
                                 .region = editor_widgets::CommandMenuRegion::Viewport}));
            if (menu.activatedId == "grid")
                context.result.intents.emplace_back(
                    SetGridVisibleIntent{slot, !context.desc.model.gridVisible[slot]});
            if (menu.activatedId == "bounds")
                context.result.intents.emplace_back(
                    SetBoundsVisibleIntent{slot, !context.desc.model.boundsVisible[slot]});
            if (menu.activatedId == "volume_bounds")
                context.result.intents.emplace_back(SetVolumeBoundsVisibleIntent{
                    slot, !context.desc.model.volumeBoundsVisible[slot]});
            if (menu.activatedId == "icons")
                context.result.intents.emplace_back(
                    SetIconsVisibleIntent{slot, !context.desc.model.iconsVisible[slot]});
            if (menu.activatedId == "reflection_probes")
                context.result.intents.emplace_back(SetReflectionProbesVisibleIntent{
                    slot, !context.desc.model.reflectionProbesVisible[slot]});
            if (menu.activatedId == "irradiance_volumes")
                context.result.intents.emplace_back(SetIrradianceVolumesVisibleIntent{
                    slot, !context.desc.model.irradianceVolumesVisible[slot]});
            continue;
        }
        const Rect icon{.x = button.x + Scaled(context, 4.0F),
                        .y = button.y + Scaled(context, 3.0F),
                        .width = Scaled(context, 12.0F),
                        .height = Scaled(context, 12.0F)};
        const auto& control = kPassiveControls[index - 2];
        DUCT_TRY(context.canvas.AddIcon(control.icon, Min(icon), Max(icon),
                                        context.desc.style.textSecondary));
        const auto size = layout.textSizes[index];
        DUCT_TRY(Text(context,
                      {.x = button.x + Scaled(context, 20.0F),
                       .y = button.y + (button.height - size.y) * 0.5F},
                      control.label, context.desc.style.textSecondary));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawHud(DrawContext& context, const Rect& cell) -> Result<void> {
    const float hudY = cell.y + cell.height - Scaled(context, 21.0F);
    DUCT_TRY(OverlayText(context, {.x = cell.x + Scaled(context, 10.0F), .y = hudY},
                         context.desc.model.toolLabel, context.desc.style.accentHigh));
    DUCT_TRY(OverlayText(context, {.x = cell.x + Scaled(context, 52.0F), .y = hudY},
                         context.desc.model.coordinateSummary, context.desc.style.textSecondary));

    float statsY = cell.y + cell.height - Scaled(context, 55.0F);
    for (const std::string_view stat : context.desc.model.stats) {
        DUCT_TRY_ASSIGN(auto size, Measure(context, stat));
        DUCT_TRY(OverlayText(
            context, {.x = cell.x + cell.width - size.x - Scaled(context, 10.0F), .y = statsY},
            stat, context.desc.style.textMuted));
        statsY += Scaled(context, 15.0F);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawLayoutControls(DrawContext& context, const Rect& viewport) -> Result<void> {
    const Rect layoutButton = LayoutButtonRect(viewport, context.desc.uiScale.Value());
    constexpr std::array modes{LayoutMode::Single, LayoutMode::TwoColumns, LayoutMode::TwoRows,
                               LayoutMode::Three, LayoutMode::Four};
    constexpr std::array<std::string_view, 5> ids{"Single", "TwoColumns", "TwoRows", "Three",
                                                  "Four"};
    constexpr std::array<std::string_view, 5> labels{"1 View", "2 Views · Columns",
                                                     "2 Views · Rows", "3 Views", "4 Views"};
    constexpr std::array icons{ui_theme::EditorIconRole::ViewportLayoutSingle,
                               ui_theme::EditorIconRole::ViewportLayoutColumns,
                               ui_theme::EditorIconRole::ViewportLayoutRows,
                               ui_theme::EditorIconRole::ViewportLayoutThree,
                               ui_theme::EditorIconRole::ViewportLayoutFour};
    std::array<editor_widgets::SelectOptionDesc, 5> options;
    for (std::size_t index = 0; index < options.size(); ++index) {
        options[index] = {
            .id = {ids[index]},
            .label = labels[index],
            .iconRole = icons[index],
            .iconOnly = true,
        };
    }
    const auto current = static_cast<std::size_t>(std::distance(
        modes.begin(), std::find(modes.begin(), modes.end(), context.desc.model.layoutMode)));
    {
        constexpr std::string_view kPopupId = "editor.scene_viewport.layout.popup";
        constexpr dgui::Id kButtonId{"editor.scene_viewport.layout"};
        DUCT_TRY_ASSIGN(const bool open, dgui::IsPopupOpen(context.desc.context, kPopupId));
        const bool disabled = !context.desc.interactionEnabled ||
                              !context.desc.model.layoutControlEnabled ||
                              !context.desc.model.splitLayoutControlEnabled;
        DUCT_TRY_ASSIGN(auto trigger,
                        editor_widgets::ToolbarItem(
                            context.desc.context, context.canvas,
                            {.id = kButtonId,
                             .rect = {.min = Min(layoutButton), .max = Max(layoutButton)},
                             .kind = editor_widgets::ToolbarItemKind::ContextIconDropdown,
                             .iconRole = ui_theme::EditorIconRole::ViewportLayout,
                             .dropdownRegion = editor_widgets::ContextDropdownRegion::Viewport,
                             .selected = open,
                             .disabled = disabled,
                             .scale = context.desc.uiScale}));
        if (!open && !disabled && !trigger.clicked) {
            DUCT_TRY_ASSIGN(const bool ready,
                            editor_widgets::TooltipReady(context.desc.context, kButtonId,
                                                         trigger.interaction.hovered,
                                                         trigger.interaction.focused));
            if (ready)
                DUCT_TRY(editor_widgets::DrawStandardTooltip(
                    context.desc.context, context.canvas, {.title = "Viewport Layout"},
                    {Min(layoutButton), Max(layoutButton)}, context.desc.layout.viewport,
                    context.desc.uiScale));
        }
        DUCT_TRY_ASSIGN(auto selected,
                        editor_widgets::SelectPopup(
                            context.desc.context, context.canvas,
                            {.id = {kPopupId},
                             .anchor = {.min = Min(layoutButton), .max = Max(layoutButton)},
                             .options = options,
                             .selectedOption = options[current].id,
                             .fontRole = ui_theme::FontRole::Body,
                             .region = editor_widgets::SelectPopupRegion::ViewportLayout,
                             .openRequested = trigger.clicked && !open,
                             .closeRequested = disabled || (trigger.clicked && open),
                             .interactionEnabled = !disabled}));
        if (selected.committedOption) {
            for (std::size_t option = 0; option < options.size(); ++option) {
                if (selected.committedOption->value == options[option].id.value) {
                    context.result.intents.emplace_back(SetLayoutIntent{modes[option]});
                }
            }
        }
    }

    return Result<void>::Ok();
}

} // namespace

auto IsValidLayoutMode(LayoutMode mode) noexcept -> bool {
    return VisibleCellCount(mode) != 0;
}

auto ValidateModel(const Model& model) -> Result<void> {
    if (model.cells.size() != 4 || model.stats.size() != 3 || model.activeCellId.empty() ||
        model.toolLabel.empty() || model.coordinateSummary.empty() ||
        !IsValidLayoutMode(model.layoutMode)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene Viewport model is incomplete or invalid",
                                 ErrorSubsystem::Editor);
    }
    bool activeFound = false;
    for (std::size_t index = 0; index < model.cells.size(); ++index) {
        const auto& cell = model.cells[index];
        if (cell.stableId.empty() || cell.viewLabel.empty() ||
            RenderModeLabel(cell.renderMode).empty()) {
            return Result<void>::Err(ErrorCode::InvalidData, "Scene Viewport cell is incomplete",
                                     ErrorSubsystem::Editor);
        }
        activeFound = activeFound || (index < VisibleCellCount(model.layoutMode) &&
                                      cell.stableId == model.activeCellId);
        for (std::size_t other = index + 1; other < model.cells.size(); ++other) {
            if (cell.stableId == model.cells[other].stableId) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Scene Viewport cell IDs must be unique",
                                         ErrorSubsystem::Editor);
            }
        }
    }
    if (!activeFound ||
        std::ranges::any_of(model.stats, [](std::string_view value) { return value.empty(); })) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene Viewport active cell or stats are invalid",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto ValidateLayout(const Layout& layout) -> Result<void> {
    if (!IsFiniteNonInverted(layout.viewport)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene Viewport layout is outside its viewport domain",
                                 ErrorSubsystem::Editor);
    }
    for (std::size_t index = 0; index < layout.cells.size(); ++index) {
        if (!IsFiniteNonInverted(layout.cells[index]) ||
            !Contains(layout.viewport, layout.cells[index])) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene Viewport cell layout is invalid",
                                     ErrorSubsystem::Editor);
        }
        for (std::size_t other = index + 1; other < layout.cells.size(); ++other) {
            const auto a = ToRect(layout.cells[index]);
            const auto b = ToRect(layout.cells[other]);
            if (Intersects(a, b)) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Scene Viewport cells must not overlap",
                                         ErrorSubsystem::Editor);
            }
        }
    }
    return Result<void>::Ok();
}

auto Draw(dgui::Canvas& canvas, const Desc& desc) -> Result<DrawResult> {
    DUCT_TRY_ASSIGN(auto geometry,
                    detail::PrepareSurface(desc.layout, desc.model, desc.fonts, desc.uiScale));
    return detail::DrawPreparedSurface(canvas, desc, geometry);
}

auto detail::DrawPreparedSurface(dgui::Canvas& canvas, const Desc& desc,
                                 const SurfaceGeometry& geometry) -> Result<DrawResult> {
    DrawContext context{.canvas = canvas, .desc = desc, .result = {}};
    const Rect viewport = ToRect(desc.layout.viewport);
    if (viewport.width <= 0.0F || viewport.height <= 0.0F) {
        return Result<DrawResult>::Ok({});
    }
    DUCT_TRY_ASSIGN(auto clip, canvas.BeginClipScope({.min = desc.layout.viewport.min,
                                                      .max = desc.layout.viewport.max}));
    DUCT_TRY(canvas.AddRectFilled(Min(viewport), Max(viewport), desc.style.canvas,
                                  Scaled(context, kPanelRounding)));

    const bool multiple = VisibleCellCount(desc.model.layoutMode) > 1;
    const std::size_t cellCount = VisibleCellCount(desc.model.layoutMode);
    const auto active =
        std::find_if(desc.model.cells.begin(), desc.model.cells.end(),
                     [&](const auto& cell) { return cell.stableId == desc.model.activeCellId; });
    const std::size_t activeIndex =
        static_cast<std::size_t>(std::distance(desc.model.cells.begin(), active));
    const dgui::Color cellBorder = dgui::WithAlpha(desc.style.borderStrong, 110);

    for (std::size_t index = 0; index < cellCount; ++index) {
        const Rect cell = ToRect(multiple ? desc.layout.cells[index] : desc.layout.viewport);
        const bool selected = index == activeIndex;
        DUCT_TRY(canvas.AddRect(
            Min(cell), Max(cell), selected && multiple ? desc.style.accent : cellBorder,
            multiple ? 0.0F : Scaled(context, kPanelRounding), Scaled(context, 1.0F)));
        DUCT_TRY(DrawViewControls(context, index, geometry.viewControls[index]));
        if (selected)
            DUCT_TRY(DrawHud(context, cell));
    }

    if (desc.model.splitLayoutControlEnabled)
        DUCT_TRY(DrawLayoutControls(context, viewport));
    DUCT_TRY(clip.End());
    return Result<DrawResult>::Ok(std::move(context.result));
}

auto detail::PrepareSurface(const Layout& layout, const Model& model, const Fonts& fonts,
                            ui_runtime::LayoutScale uiScale) -> Result<SurfaceGeometry> {
    DUCT_TRY(ValidateModel(model));
    DUCT_TRY(ValidateLayout(layout));
    SurfaceGeometry result{};
    const float scale = uiScale.Value();
    if (!std::isfinite(scale) || scale <= 0.0F || !IsValidFont(fonts.body)) {
        return Result<SurfaceGeometry>::Err(ErrorCode::InvalidData,
                                            "Viewport chrome requires a valid scale and body font",
                                            ErrorSubsystem::Editor);
    }
    const Rect viewport = ToRect(layout.viewport);
    if (viewport.width <= 0.0F || viewport.height <= 0.0F) {
        return Result<SurfaceGeometry>::Ok(result);
    }

    if (model.splitLayoutControlEnabled) {
        const auto button = LayoutButtonRect(viewport, scale);
        result.chromeRects[0] = {.min = Min(button), .max = Max(button)};
    }

    const std::size_t cellCount = VisibleCellCount(model.layoutMode);
    for (std::size_t index = 0; index < cellCount; ++index) {
        const Rect cell = ToRect(cellCount == 1 ? layout.viewport : layout.cells[index]);
        DUCT_TRY_ASSIGN(result.viewControls[index],
                        BuildViewControlsLayout(cell, model.cells[index].viewLabel,
                                                RenderModeLabel(model.cells[index].renderMode),
                                                model.cells[index].stableId == model.activeCellId,
                                                fonts, scale));
        const auto& controls = result.viewControls[index];
        result.chromeRects[1 + index] = {.min = controls.controls[0].min,
                                         .max = controls.controls[controls.count - 1].max};
    }
    return Result<SurfaceGeometry>::Ok(result);
}

auto BuildChromeRects(const Layout& layout, const Model& model, const Fonts& fonts,
                      ui_runtime::LayoutScale uiScale) -> Result<ChromeRects> {
    DUCT_TRY_ASSIGN(auto geometry, detail::PrepareSurface(layout, model, fonts, uiScale));
    return Result<ChromeRects>::Ok(geometry.chromeRects);
}

auto ChromeContainsPointer(const ChromeRects& rects, dgui::Vec2 pointer) noexcept -> bool {
    return std::any_of(rects.begin(), rects.end(),
                       [&](const auto& rect) { return ContainsPointer(ToRect(rect), pointer); });
}

} // namespace duct::editor::scene_viewport
