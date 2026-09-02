#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>

namespace duct::editor {

namespace {

constexpr float kBodySize = 11.0F;
constexpr float kPanelRounding = 4.0F;

struct Rect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct DrawContext {
    dgui::DguiCanvas& canvas;
    const EditorSceneViewportDesc& desc;
    EditorSceneViewportResult result;
};

[[nodiscard]] auto IsFiniteNonInverted(const dgui::DguiRect& rect) noexcept -> bool {
    return dgui::IsFiniteRect(rect) && rect.Width() >= 0.0F && rect.Height() >= 0.0F;
}

[[nodiscard]] auto IsValidFont(const ui_theme::UiFontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

[[nodiscard]] auto ToRect(const dgui::DguiRect& rect) noexcept -> Rect {
    return {.x = rect.min.x, .y = rect.min.y, .width = rect.Width(), .height = rect.Height()};
}

[[nodiscard]] auto Min(const Rect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x, .y = rect.y};
}

[[nodiscard]] auto Max(const Rect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x + rect.width, .y = rect.y + rect.height};
}

[[nodiscard]] auto Scaled(const DrawContext& context, float value) noexcept -> float {
    return value * context.desc.uiScale.Value();
}

[[nodiscard]] auto Intersects(const Rect& a, const Rect& b) noexcept -> bool {
    return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height &&
           b.y < a.y + a.height;
}

[[nodiscard]] auto Contains(const dgui::DguiRect& outer, const dgui::DguiRect& inner) noexcept
    -> bool {
    return inner.min.x >= outer.min.x && inner.min.y >= outer.min.y && inner.max.x <= outer.max.x &&
           inner.max.y <= outer.max.y;
}

[[nodiscard]] auto Measure(DrawContext& context, std::string_view text) -> Result<dgui::DguiVec2> {
    return context.canvas.MeasureText(context.desc.fonts.body, Scaled(context, kBodySize), text);
}

[[nodiscard]] auto Text(DrawContext& context, dgui::DguiVec2 position, std::string_view text,
                        dgui::DguiColor color) -> Result<void> {
    return context.canvas.AddText(context.desc.fonts.body, Scaled(context, kBodySize), position,
                                  color, text);
}

[[nodiscard]] auto OverlayText(DrawContext& context, dgui::DguiVec2 position, std::string_view text,
                               dgui::DguiColor color) -> Result<void> {
    DUCT_TRY(Text(
        context, {.x = position.x + Scaled(context, 1.0F), .y = position.y + Scaled(context, 1.0F)},
        text, dgui::WithAlpha(context.desc.style.shadow, 190)));
    return Text(context, position, text, color);
}

[[nodiscard]] auto OverlayIcon(DrawContext& context, ui_theme::EditorIconRole role,
                               const Rect& rect, dgui::DguiColor tint) -> Result<void> {
    DUCT_TRY(context.canvas.AddIcon(
        role, {.x = rect.x + Scaled(context, 1.0F), .y = rect.y + Scaled(context, 1.0F)},
        {.x = rect.x + rect.width + Scaled(context, 1.0F),
         .y = rect.y + rect.height + Scaled(context, 1.0F)},
        dgui::WithAlpha(context.desc.style.shadow, 170)));
    return context.canvas.AddIcon(role, Min(rect), Max(rect), tint);
}

[[nodiscard]] auto Hit(DrawContext& context, std::string_view id, const Rect& rect,
                       bool disabled = false) -> Result<dgui::DguiHitTargetResult> {
    if (!context.desc.interactionEnabled) {
        return Result<dgui::DguiHitTargetResult>::Ok({});
    }
    return context.canvas.HitTarget(
        {.id = {.value = id}, .rect = {.min = Min(rect), .max = Max(rect)}, .disabled = disabled});
}

[[nodiscard]] auto TransportRect(const Rect& viewport, float scale) noexcept -> Rect {
    return {.x = viewport.x + viewport.width * 0.5F - 33.0F * scale,
            .y = viewport.y + 6.0F * scale,
            .width = 67.0F * scale,
            .height = 21.0F * scale};
}

[[nodiscard]] auto TransportRect(const DrawContext& context, const Rect& viewport) noexcept
    -> Rect {
    return TransportRect(viewport, context.desc.uiScale.Value());
}

[[nodiscard]] auto LayoutButtonRect(const Rect& viewport, float scale) noexcept -> Rect {
    return {.x = viewport.x + viewport.width - 96.0F * scale,
            .y = viewport.y + 8.0F * scale,
            .width = 56.0F * scale,
            .height = 18.0F * scale};
}

[[nodiscard]] auto TransportButtonRect(const Rect& group, float scale, std::size_t index) noexcept
    -> Rect {
    return {.x = group.x + static_cast<float>(index) * 23.0F * scale,
            .y = group.y,
            .width = 21.0F * scale,
            .height = 21.0F * scale};
}

[[nodiscard]] auto ContainsPointer(const Rect& rect, dgui::DguiVec2 point) noexcept -> bool {
    return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(rect.x) &&
           std::isfinite(rect.y) && std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0F && rect.height > 0.0F && point.x >= rect.x &&
           point.x < rect.x + rect.width && point.y >= rect.y && point.y < rect.y + rect.height;
}

[[nodiscard]] auto DrawViewControls(DrawContext& context, const Rect& cell,
                                    std::string_view viewLabel, bool active, const Rect& reserved)
    -> Result<void> {
    struct ViewControl {
        std::string_view label;
        ui_theme::EditorIconRole icon;
        float width = 0.0F;
    };
    const std::array controls{
        ViewControl{viewLabel, ui_theme::EditorIconRole::EditorView, 76.0F},
        ViewControl{"Lit", ui_theme::EditorIconRole::EditorShading, 40.0F},
        ViewControl{"Show", ui_theme::EditorIconRole::EditorVisibility, 46.0F},
        ViewControl{"Camera", ui_theme::EditorIconRole::EditorCamera, 56.0F},
    };
    const std::size_t count = active ? controls.size() : 2U;
    float x = cell.x + Scaled(context, 9.0F);
    float y = cell.y + Scaled(context, 8.0F);
    float rowWidth = 0.0F;
    for (std::size_t index = 0; index < count; ++index) {
        rowWidth += Scaled(context, controls[index].width);
    }
    if (Intersects({.x = x, .y = y, .width = rowWidth, .height = Scaled(context, 18.0F)},
                   reserved)) {
        y = reserved.y + reserved.height + Scaled(context, 6.0F);
    }

    for (std::size_t index = 0; index < count; ++index) {
        const Rect button{.x = x,
                          .y = y,
                          .width = Scaled(context, controls[index].width),
                          .height = Scaled(context, 18.0F)};
        DUCT_TRY(OverlayIcon(context, controls[index].icon,
                             {.x = button.x,
                              .y = button.y + Scaled(context, 3.0F),
                              .width = Scaled(context, 12.0F),
                              .height = Scaled(context, 12.0F)},
                             context.desc.style.textSecondary));
        DUCT_TRY_ASSIGN(auto size, Measure(context, controls[index].label));
        DUCT_TRY(OverlayText(context,
                             {.x = button.x + Scaled(context, 16.0F),
                              .y = button.y + (button.height - size.y) * 0.5F},
                             controls[index].label, context.desc.style.textSecondary));
        x += button.width;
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
    const bool quad = context.desc.model.layoutMode == EditorSceneViewportLayoutMode::Quad;
    const Rect layoutButton = LayoutButtonRect(viewport, context.desc.uiScale.Value());
    DUCT_TRY_ASSIGN(auto layoutInteraction,
                    Hit(context, "editor.scene_viewport.layout", layoutButton,
                        !context.desc.model.layoutControlEnabled));
    if (layoutInteraction.pressed) {
        context.result.intents.emplace_back(
            EditorSetSceneViewportLayoutIntent{.mode = quad ? EditorSceneViewportLayoutMode::Single
                                                            : EditorSceneViewportLayoutMode::Quad});
    }
    DUCT_TRY(OverlayIcon(context, ui_theme::EditorIconRole::EditorViewportLayout,
                         {.x = layoutButton.x,
                          .y = layoutButton.y + Scaled(context, 3.0F),
                          .width = Scaled(context, 12.0F),
                          .height = Scaled(context, 12.0F)},
                         !context.desc.model.layoutControlEnabled ? context.desc.style.textMuted
                         : layoutInteraction.hovered ? context.desc.style.text
                                                     : context.desc.style.textSecondary));
    const std::string_view label = quad ? "Quad" : "Single";
    DUCT_TRY_ASSIGN(auto labelSize, Measure(context, label));
    DUCT_TRY(OverlayText(context,
                         {.x = layoutButton.x + Scaled(context, 16.0F),
                          .y = layoutButton.y + (Scaled(context, 18.0F) - labelSize.y) * 0.5F},
                         label,
                         !context.desc.model.layoutControlEnabled ? context.desc.style.textMuted
                         : layoutInteraction.hovered ? context.desc.style.text
                                                     : context.desc.style.textSecondary));

    const Rect panelButton{
        .x = viewport.x + viewport.width - Scaled(context, 30.0F),
        .y = viewport.y + Scaled(context, 8.0F),
        .width = Scaled(context, 18.0F),
        .height = Scaled(context, 18.0F),
    };
    return OverlayIcon(context, ui_theme::EditorIconRole::EditorPanel,
                       {.x = panelButton.x,
                        .y = panelButton.y + Scaled(context, 2.0F),
                        .width = Scaled(context, 14.0F),
                        .height = Scaled(context, 14.0F)},
                       context.desc.style.textSecondary);
}

[[nodiscard]] auto DrawTransport(DrawContext& context, const Rect& viewport) -> Result<void> {
    const Rect group = TransportRect(context, viewport);
    constexpr std::array roles{ui_theme::EditorIconRole::EditorPlay,
                               ui_theme::EditorIconRole::EditorPause,
                               ui_theme::EditorIconRole::EditorStop};
    const std::array tints{context.desc.style.success, context.desc.style.warning,
                           context.desc.style.error};
    constexpr std::array actions{EditorSceneViewportTransportAction::Play,
                                 EditorSceneViewportTransportAction::Pause,
                                 EditorSceneViewportTransportAction::Stop};
    constexpr std::array<std::string_view, 3> ids{
        "editor.scene_viewport.transport.play",
        "editor.scene_viewport.transport.pause",
        "editor.scene_viewport.transport.stop",
    };
    for (std::size_t index = 0; index < roles.size(); ++index) {
        const Rect button = TransportButtonRect(group, context.desc.uiScale.Value(), index);
        const bool disabledPause = index == 1 && context.desc.model.transport ==
                                                     EditorSceneViewportTransportState::Stopped;
        const bool disabled = disabledPause || !context.desc.model.transportControlsEnabled;
        DUCT_TRY_ASSIGN(auto interaction, Hit(context, ids[index], button, disabled));
        if (interaction.pressed) {
            context.result.intents.emplace_back(
                EditorRequestSceneViewportTransportIntent{.action = actions[index]});
        }
        const bool active = (index == 0 && context.desc.model.transport ==
                                               EditorSceneViewportTransportState::Playing) ||
                            (index == 1 && context.desc.model.transport ==
                                               EditorSceneViewportTransportState::Paused);
        dgui::DguiColor tint = tints[index];
        if (disabled) {
            tint = context.desc.style.textMuted;
        } else if (!active && !interaction.hovered) {
            tint = dgui::WithAlpha(tint, 205);
        }
        DUCT_TRY(OverlayIcon(context, roles[index],
                             {.x = button.x + Scaled(context, 3.0F),
                              .y = button.y + Scaled(context, 3.0F),
                              .width = Scaled(context, 15.0F),
                              .height = Scaled(context, 15.0F)},
                             tint));
    }
    return Result<void>::Ok();
}

} // namespace

auto IsValidEditorSceneViewportLayoutMode(EditorSceneViewportLayoutMode mode) noexcept -> bool {
    return mode == EditorSceneViewportLayoutMode::Single ||
           mode == EditorSceneViewportLayoutMode::Quad;
}

auto IsValidEditorSceneViewportTransportState(EditorSceneViewportTransportState state) noexcept
    -> bool {
    return state == EditorSceneViewportTransportState::Stopped ||
           state == EditorSceneViewportTransportState::Playing ||
           state == EditorSceneViewportTransportState::Paused;
}

auto ValidateEditorSceneViewportModel(const EditorSceneViewportModel& model) -> Result<void> {
    if (model.cells.size() != 4 || model.stats.size() != 3 || model.activeCellId.empty() ||
        model.toolLabel.empty() || model.coordinateSummary.empty() ||
        !IsValidEditorSceneViewportLayoutMode(model.layoutMode) ||
        !IsValidEditorSceneViewportTransportState(model.transport)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene Viewport model is incomplete or invalid",
                                 ErrorSubsystem::Editor);
    }
    bool activeFound = false;
    for (std::size_t index = 0; index < model.cells.size(); ++index) {
        const auto& cell = model.cells[index];
        if (cell.stableId.empty() || cell.viewLabel.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData, "Scene Viewport cell is incomplete",
                                     ErrorSubsystem::Editor);
        }
        activeFound = activeFound || cell.stableId == model.activeCellId;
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

auto ValidateEditorSceneViewportLayout(const EditorSceneViewportLayout& layout) -> Result<void> {
    if (!IsFiniteNonInverted(layout.viewport) || !std::isfinite(layout.occludedBottom) ||
        layout.occludedBottom < layout.viewport.min.y ||
        layout.occludedBottom > layout.viewport.max.y) {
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

auto DrawEditorSceneViewport(dgui::DguiCanvas& canvas, const EditorSceneViewportDesc& desc)
    -> Result<EditorSceneViewportResult> {
    DUCT_TRY(ValidateEditorSceneViewportModel(desc.model));
    DUCT_TRY(ValidateEditorSceneViewportLayout(desc.layout));
    if (!std::isfinite(desc.uiScale.Value()) || desc.uiScale.Value() <= 0.0F ||
        !IsValidFont(desc.fonts.body)) {
        return Result<EditorSceneViewportResult>::Err(
            ErrorCode::InvalidData, "Scene Viewport requires a valid scale and body font",
            ErrorSubsystem::Editor);
    }

    DrawContext context{.canvas = canvas, .desc = desc, .result = {}};
    const Rect viewport = ToRect(desc.layout.viewport);
    if (viewport.width <= 0.0F || viewport.height <= 0.0F) {
        return Result<EditorSceneViewportResult>::Ok({});
    }
    DUCT_TRY_ASSIGN(auto clip, canvas.BeginClipScope({.min = desc.layout.viewport.min,
                                                      .max = desc.layout.viewport.max}));
    DUCT_TRY(canvas.AddRectFilled(Min(viewport), Max(viewport), desc.style.canvas,
                                  Scaled(context, kPanelRounding)));

    const bool quad = desc.model.layoutMode == EditorSceneViewportLayoutMode::Quad;
    const std::size_t cellCount = quad ? desc.model.cells.size() : 1U;
    const auto active =
        std::find_if(desc.model.cells.begin(), desc.model.cells.end(),
                     [&](const auto& cell) { return cell.stableId == desc.model.activeCellId; });
    const std::size_t activeIndex =
        quad ? static_cast<std::size_t>(std::distance(desc.model.cells.begin(), active)) : 0U;
    const dgui::DguiColor cellBorder = dgui::WithAlpha(desc.style.borderStrong, 110);
    const Rect transport = TransportRect(context, viewport);

    for (std::size_t index = 0; index < cellCount; ++index) {
        const Rect cell = quad ? ToRect(desc.layout.cells[index]) : viewport;
        const bool selected = index == activeIndex;
        if (quad) {
            const float hitBottom = std::min(cell.y + cell.height, desc.layout.occludedBottom);
            if (hitBottom > cell.y) {
                const std::string id =
                    "editor.scene_viewport.cell." + std::string(desc.model.cells[index].stableId);
                DUCT_TRY_ASSIGN(auto interaction, Hit(context, id,
                                                      {.x = cell.x,
                                                       .y = cell.y,
                                                       .width = cell.width,
                                                       .height = hitBottom - cell.y},
                                                      !desc.model.layoutControlEnabled));
                if (interaction.pressed) {
                    context.result.intents.emplace_back(EditorSelectSceneViewportCellIntent{
                        .stableId = std::string(desc.model.cells[index].stableId)});
                }
            }
        }
        DUCT_TRY(
            canvas.AddRect(Min(cell), Max(cell), selected && quad ? desc.style.accent : cellBorder,
                           quad ? 0.0F : Scaled(context, kPanelRounding), Scaled(context, 1.0F)));
        DUCT_TRY(DrawViewControls(context, cell, desc.model.cells[index].viewLabel, selected,
                                  transport));
        if (selected) {
            DUCT_TRY(DrawHud(context, cell));
        }
    }

    DUCT_TRY(DrawTransport(context, viewport));
    DUCT_TRY(DrawLayoutControls(context, viewport));
    DUCT_TRY(clip.End());
    return Result<EditorSceneViewportResult>::Ok(std::move(context.result));
}

auto EditorSceneViewportChromeContainsPointer(const EditorSceneViewportLayout& layout,
                                              const EditorSceneViewportModel& model,
                                              ui_runtime::UiLayoutScale uiScale,
                                              dgui::DguiVec2 pointer) noexcept -> bool {
    const float scale = uiScale.Value();
    if (!std::isfinite(scale) || scale <= 0.0F) {
        return false;
    }
    const Rect viewport = ToRect(layout.viewport);
    if (viewport.width <= 0.0F || viewport.height <= 0.0F) {
        return false;
    }

    const Rect group = TransportRect(viewport, scale);
    for (std::size_t index = 0; index < 3; ++index) {
        if (ContainsPointer(TransportButtonRect(group, scale, index), pointer)) {
            return true;
        }
    }
    if (ContainsPointer(LayoutButtonRect(viewport, scale), pointer)) {
        return true;
    }

    if (model.layoutMode != EditorSceneViewportLayoutMode::Quad || !model.layoutControlEnabled) {
        return false;
    }
    const std::size_t cellCount = std::min(model.cells.size(), layout.cells.size());
    for (std::size_t index = 0; index < cellCount; ++index) {
        const Rect cell = ToRect(layout.cells[index]);
        const float hitBottom = std::min(cell.y + cell.height, layout.occludedBottom);
        if (hitBottom <= cell.y) {
            continue;
        }
        if (ContainsPointer(
                Rect{.x = cell.x, .y = cell.y, .width = cell.width, .height = hitBottom - cell.y},
                pointer)) {
            return true;
        }
    }
    return false;
}

} // namespace duct::editor
