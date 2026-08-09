#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/editor_widgets/duct_select.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

struct Rect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct Interaction {
    bool hovered = false;
    bool pressed = false;
    bool clicked = false;
};

struct Availability {
    bool space = false;
    bool pivot = false;
    bool grid = false;
    bool angle = false;
    bool vertex = false;
    bool surface = false;
    bool lock = false;
};

constexpr float kFontBody = 11.0F;
constexpr float kFontAnnotation = 10.0F;
constexpr std::array<editor_widgets::DuctSelectOptionDesc, 4> kGridSizeOptions{{
    {.id = {.value = "8-centimeters"}, .label = "8 cm"},
    {.id = {.value = "16-centimeters"}, .label = "16 cm"},
    {.id = {.value = "32-centimeters"}, .label = "32 cm"},
    {.id = {.value = "64-centimeters"}, .label = "64 cm"},
}};
constexpr std::array<editor_widgets::DuctSelectOptionDesc, 7> kAngleStepOptions{{
    {.id = {.value = "1-degree"}, .label = "1°"},
    {.id = {.value = "5-degrees"}, .label = "5°"},
    {.id = {.value = "10-degrees"}, .label = "10°"},
    {.id = {.value = "15-degrees"}, .label = "15°"},
    {.id = {.value = "30-degrees"}, .label = "30°"},
    {.id = {.value = "45-degrees"}, .label = "45°"},
    {.id = {.value = "90-degrees"}, .label = "90°"},
}};
constexpr std::array<Availability, 7> kAvailability{
    Availability{false, false, false, false, false, false, true},
    Availability{true, true, true, false, true, true, true},
    Availability{true, true, false, true, false, false, true},
    Availability{true, true, false, false, false, false, true},
    Availability{true, true, true, true, true, true, true},
    Availability{true, false, true, true, true, true, true},
    Availability{false, false, true, false, true, true, true},
};

[[nodiscard]] constexpr auto OptionIndex(EditorSceneContextOption option) noexcept -> std::size_t {
    return static_cast<std::size_t>(option);
}

[[nodiscard]] auto ToRect(const dgui::DguiRect& rect) noexcept -> Rect {
    return {.x = rect.min.x,
            .y = rect.min.y,
            .width = rect.max.x - rect.min.x,
            .height = rect.max.y - rect.min.y};
}

[[nodiscard]] auto Min(const Rect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x, .y = rect.y};
}

[[nodiscard]] auto Max(const Rect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x + rect.width, .y = rect.y + rect.height};
}

[[nodiscard]] auto ToDguiRect(const Rect& rect) noexcept -> dgui::DguiRect {
    return {.min = Min(rect), .max = Max(rect)};
}

[[nodiscard]] auto WithAlpha(dgui::DguiColor color, std::uint8_t alpha) noexcept
    -> dgui::DguiColor {
    return (color & 0x00FFFFFFU) | (static_cast<dgui::DguiColor>(alpha) << 24U);
}

[[nodiscard]] auto SnapTextPosition(dgui::DguiVec2 position, float framebufferScale) noexcept
    -> dgui::DguiVec2 {
    if (std::isfinite(framebufferScale) && framebufferScale > 0.0F) {
        position.x = std::round(position.x * framebufferScale) / framebufferScale;
        position.y = std::round(position.y * framebufferScale) / framebufferScale;
    }
    return position;
}

[[nodiscard]] auto Measure(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                           std::string_view text, float size, float scale)
    -> Result<dgui::DguiVec2> {
    return canvas.MeasureText(font, size * scale, text);
}

[[nodiscard]] auto Text(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                        dgui::DguiVec2 position, std::string_view text, dgui::DguiColor color,
                        float size, float scale) -> Result<void> {
    return canvas.AddText(font, size * scale, SnapTextPosition(position, canvas.FramebufferScale()),
                          color, text);
}

[[nodiscard]] auto TextCentered(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                                const Rect& rect, std::string_view text, dgui::DguiColor color,
                                float size, float scale) -> Result<void> {
    auto measured = Measure(canvas, font, text, size, scale);
    if (measured.IsErr()) {
        return Result<void>::Err(std::move(measured).TakeError());
    }
    return Text(canvas, font,
                {.x = rect.x + (rect.width - measured.Unwrap().x) * 0.5F,
                 .y = rect.y + (rect.height - measured.Unwrap().y) * 0.5F},
                text, color, size, scale);
}

[[nodiscard]] auto TextVerticalCenter(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                                      const Rect& rect, std::string_view text,
                                      dgui::DguiColor color, float leftInset, float size,
                                      float scale) -> Result<void> {
    auto measured = Measure(canvas, font, text, size, scale);
    if (measured.IsErr()) {
        return Result<void>::Err(std::move(measured).TakeError());
    }
    return Text(canvas, font,
                {.x = rect.x + leftInset, .y = rect.y + (rect.height - measured.Unwrap().y) * 0.5F},
                text, color, size, scale);
}

[[nodiscard]] auto Fill(dgui::DguiCanvas& canvas, const Rect& rect, dgui::DguiColor color,
                        float rounding = 0.0F) -> Result<void> {
    return canvas.AddRectFilled(Min(rect), Max(rect), color, rounding);
}

[[nodiscard]] auto Stroke(dgui::DguiCanvas& canvas, const Rect& rect, dgui::DguiColor color,
                          float rounding, float thickness) -> Result<void> {
    return canvas.AddRect(Min(rect), Max(rect), color, rounding, thickness);
}

[[nodiscard]] auto HorizontalLine(dgui::DguiCanvas& canvas, float x0, float x1, float y,
                                  dgui::DguiColor color, float thickness, float scale)
    -> Result<void> {
    const float snappedY = std::floor(y / scale) * scale;
    return canvas.AddLine({x0, snappedY}, {x1, snappedY}, color, thickness);
}

[[nodiscard]] auto Hit(dgui::DguiCanvas& canvas, std::string_view id, const Rect& rect,
                       bool interactionEnabled) -> Result<Interaction> {
    auto hit = canvas.HitTarget(
        {.id = {.value = id}, .rect = ToDguiRect(rect), .disabled = !interactionEnabled});
    if (hit.IsErr()) {
        return Result<Interaction>::Err(std::move(hit).TakeError());
    }
    return Result<Interaction>::Ok({.hovered = hit.Unwrap().hovered,
                                    .pressed = hit.Unwrap().active,
                                    .clicked = hit.Unwrap().pressed});
}

[[nodiscard]] auto DrawInsetSurface(dgui::DguiCanvas& canvas, const Rect& rect,
                                    const EditorContextToolbarStyle& style, float scale)
    -> Result<void> {
    auto fill = Fill(canvas, rect, style.inset, 2.0F * scale);
    if (fill.IsErr()) {
        return fill;
    }
    return Stroke(canvas, rect, WithAlpha(style.border, 96), 2.0F * scale, 1.0F * scale);
}

[[nodiscard]] auto DrawButtonBackground(dgui::DguiCanvas& canvas, const Rect& rect,
                                        const Interaction& interaction, bool active,
                                        const EditorContextToolbarStyle& style, float scale)
    -> Result<void> {
    if (interaction.pressed) {
        auto inset = DrawInsetSurface(canvas, rect, style, scale);
        if (inset.IsErr()) {
            return inset;
        }
        if (active) {
            return HorizontalLine(canvas, rect.x + 3.0F * scale, rect.x + rect.width - 3.0F * scale,
                                  rect.y + rect.height - 2.0F * scale, style.accent, 2.0F * scale,
                                  scale);
        }
    } else if (active) {
        auto fill = Fill(canvas, rect, style.surfaceSelected, 1.5F * scale);
        if (fill.IsErr()) {
            return fill;
        }
        return HorizontalLine(canvas, rect.x + 3.0F * scale, rect.x + rect.width - 3.0F * scale,
                              rect.y + rect.height - 2.0F * scale, style.accent, 2.0F * scale,
                              scale);
    } else if (interaction.hovered) {
        return Fill(canvas, rect, style.raisedHover, 1.5F * scale);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawTextButton(dgui::DguiCanvas& canvas, std::string_view id, const Rect& rect,
                                  std::string_view label, bool active,
                                  const EditorContextToolbarFonts& fonts,
                                  const EditorContextToolbarStyle& style, float scale,
                                  bool interactionEnabled, bool capabilityEnabled = true)
    -> Result<bool> {
    auto interaction = Hit(canvas, id, rect, interactionEnabled && capabilityEnabled);
    if (interaction.IsErr()) {
        return Result<bool>::Err(std::move(interaction).TakeError());
    }
    auto background =
        DrawButtonBackground(canvas, rect, interaction.Unwrap(), active, style, scale);
    if (background.IsErr()) {
        return Result<bool>::Err(std::move(background).TakeError());
    }
    const dgui::DguiColor labelColor =
        active ? style.text : (capabilityEnabled ? style.textSecondary : style.textMuted);
    auto labelDrawn = TextCentered(canvas, fonts.body, rect, label, labelColor, kFontBody, scale);
    if (labelDrawn.IsErr()) {
        return Result<bool>::Err(std::move(labelDrawn).TakeError());
    }
    return Result<bool>::Ok(interaction.Unwrap().clicked);
}

[[nodiscard]] auto DrawDivider(dgui::DguiCanvas& canvas, float x, const Rect& toolbar,
                               const EditorContextToolbarStyle& style, float scale)
    -> Result<void> {
    return editor_widgets::DrawDuctCompactDivider(
        canvas, {.orientation = editor_widgets::DuctCompactDividerOrientation::Vertical,
                 .position = x,
                 .start = toolbar.y + 5.0F * scale,
                 .end = toolbar.y + toolbar.height - 5.0F * scale,
                 .baseColor = style.dividerBase});
}

[[nodiscard]] auto ValidateCommon(const dgui::DguiRect& rect,
                                  const EditorContextToolbarFonts& fonts, float scale)
    -> Result<void> {
    if (!std::isfinite(rect.min.x) || !std::isfinite(rect.min.y) || !std::isfinite(rect.max.x) ||
        !std::isfinite(rect.max.y) || rect.max.x <= rect.min.x || rect.max.y <= rect.min.y ||
        !std::isfinite(scale) || scale <= 0.0F || !fonts.body.handle.IsValid() ||
        !std::isfinite(fonts.body.sizePx) || fonts.body.sizePx <= 0.0F ||
        !fonts.annotation.handle.IsValid() || !std::isfinite(fonts.annotation.sizePx) ||
        fonts.annotation.sizePx <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor context toolbar requires valid geometry, scale, and fonts",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto PageModeCatalog(EditorWorkspacePage page)
    -> Result<std::span<const std::string_view>> {
    static constexpr std::array<std::string_view, 2> kMaterialModes{"Graph", "Preview"};
    static constexpr std::array<std::string_view, 2> kAnimationModes{"Dope Sheet", "Curves"};
    static constexpr std::array<std::string_view, 3> kProfilerModes{"CPU", "GPU", "Memory"};
    switch (page) {
    case EditorWorkspacePage::Materials:
        return Result<std::span<const std::string_view>>::Ok(kMaterialModes);
    case EditorWorkspacePage::Animation:
        return Result<std::span<const std::string_view>>::Ok(kAnimationModes);
    case EditorWorkspacePage::Profiler:
        return Result<std::span<const std::string_view>>::Ok(kProfilerModes);
    case EditorWorkspacePage::Scene:
        break;
    }
    return Result<std::span<const std::string_view>>::Err(
        ErrorCode::InvalidData, "Page context toolbar does not accept the Scene page",
        ErrorSubsystem::Editor);
}

[[nodiscard]] auto PagePresentation(EditorWorkspacePage page)
    -> Result<std::pair<std::string_view, ui_theme::EditorIconRole>> {
    switch (page) {
    case EditorWorkspacePage::Materials:
        return Result<std::pair<std::string_view, ui_theme::EditorIconRole>>::Ok(
            {"MATERIAL EDITOR", ui_theme::EditorIconRole::EditorMaterials});
    case EditorWorkspacePage::Animation:
        return Result<std::pair<std::string_view, ui_theme::EditorIconRole>>::Ok(
            {"ANIMATION", ui_theme::EditorIconRole::EditorAnimation});
    case EditorWorkspacePage::Profiler:
        return Result<std::pair<std::string_view, ui_theme::EditorIconRole>>::Ok(
            {"PROFILER", ui_theme::EditorIconRole::EditorProfiler});
    case EditorWorkspacePage::Scene:
        break;
    }
    return Result<std::pair<std::string_view, ui_theme::EditorIconRole>>::Err(
        ErrorCode::InvalidData, "Page context toolbar does not accept the Scene page",
        ErrorSubsystem::Editor);
}

} // namespace

auto DrawEditorSceneContextToolbar(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                                   const EditorSceneContextToolbarDesc& desc)
    -> Result<EditorContextToolbarResult> {
    auto valid = ValidateCommon(desc.rect, desc.fonts, desc.uiScale);
    if (valid.IsErr() ||
        static_cast<std::uint8_t>(desc.model.selectedTool) >
            static_cast<std::uint8_t>(EditorSceneTool::Create) ||
        desc.model.gridSizeIndex >= kGridSizeOptions.size() ||
        desc.model.angleStepIndex >= kAngleStepOptions.size()) {
        if (valid.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(valid).TakeError());
        }
        return Result<EditorContextToolbarResult>::Err(
            ErrorCode::InvalidData, "Editor scene context toolbar model is invalid",
            ErrorSubsystem::Editor);
    }

    EditorContextToolbarResult result{};
    EditorSceneContextToolbarModel model = desc.model;
    const Rect toolbar = ToRect(desc.rect);
    auto surface = Fill(canvas, toolbar, desc.style.background);
    if (surface.IsErr()) {
        return Result<EditorContextToolbarResult>::Err(std::move(surface).TakeError());
    }
    const auto scaled = [scale = desc.uiScale](float value) noexcept { return value * scale; };
    const Availability availability = kAvailability[static_cast<std::size_t>(model.selectedTool)];
    float x = toolbar.x + scaled(4.0F);
    const float y = toolbar.y + scaled(1.5F);
    bool dividerPending = false;
    auto separate = [&]() { dividerPending = true; };
    auto flushDivider = [&]() -> Result<void> {
        if (!dividerPending) {
            return Result<void>::Ok();
        }
        auto divider = DrawDivider(canvas, x, toolbar, desc.style, desc.uiScale);
        if (divider.IsErr()) {
            return divider;
        }
        x += scaled(8.0F);
        dividerPending = false;
        return Result<void>::Ok();
    };

    const Rect objectTab{x, y, scaled(82.0F), scaled(28.0F)};
    auto objectInteraction = Hit(canvas, "editor.context.scene.object", objectTab,
                                 desc.interactionEnabled && model.objectModeEnabled);
    if (objectInteraction.IsErr()) {
        return Result<EditorContextToolbarResult>::Err(std::move(objectInteraction).TakeError());
    }
    if (desc.model.objectModeActive) {
        auto fill = Fill(canvas, objectTab, desc.style.surfaceSelected, scaled(1.5F));
        if (fill.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(fill).TakeError());
        }
    } else if (objectInteraction.Unwrap().hovered) {
        auto fill = Fill(canvas, objectTab, desc.style.raisedHover, scaled(1.5F));
        if (fill.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(fill).TakeError());
        }
    }
    auto objectSize = Measure(canvas, desc.fonts.body, "OBJECT", kFontBody, desc.uiScale);
    if (objectSize.IsErr()) {
        return Result<EditorContextToolbarResult>::Err(std::move(objectSize).TakeError());
    }
    const float objectContentWidth = scaled(15.0F + 6.0F) + objectSize.Unwrap().x;
    const float objectStartX = objectTab.x + (objectTab.width - objectContentWidth) * 0.5F;
    auto objectIcon = canvas.AddIcon(
        ui_theme::EditorIconRole::EditorObject,
        {.x = objectStartX, .y = objectTab.y + (objectTab.height - scaled(15.0F)) * 0.5F},
        {.x = objectStartX + scaled(15.0F),
         .y = objectTab.y + (objectTab.height + scaled(15.0F)) * 0.5F},
        desc.model.objectModeActive
            ? desc.style.text
            : (!model.objectModeEnabled ? WithAlpha(desc.style.textMuted, 96) : 0xFFFFFFFFU));
    if (objectIcon.IsErr()) {
        return Result<EditorContextToolbarResult>::Err(std::move(objectIcon).TakeError());
    }
    auto objectLabel =
        Text(canvas, desc.fonts.body,
             {.x = objectStartX + scaled(21.0F),
              .y = objectTab.y + (objectTab.height - objectSize.Unwrap().y) * 0.5F},
             "OBJECT",
             desc.model.objectModeActive
                 ? desc.style.text
                 : (model.objectModeEnabled ? desc.style.textSecondary : desc.style.textMuted),
             kFontBody, desc.uiScale);
    if (objectLabel.IsErr()) {
        return Result<EditorContextToolbarResult>::Err(std::move(objectLabel).TakeError());
    }
    if (objectInteraction.Unwrap().clicked) {
        result.intents.emplace_back(EditorActivateObjectModeIntent{});
    }
    x += scaled(88.0F);
    separate();

    if (availability.space) {
        auto divider = flushDivider();
        if (divider.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(divider).TakeError());
        }
        auto inset = DrawInsetSurface(canvas, {x, y + scaled(3.0F), scaled(91.0F), scaled(22.0F)},
                                      desc.style, desc.uiScale);
        if (inset.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(inset).TakeError());
        }
        auto world = DrawTextButton(
            canvas, "editor.context.scene.space.world",
            {x + scaled(1.0F), y + scaled(4.0F), scaled(43.0F), scaled(20.0F)}, "World",
            model.coordinateSpace == EditorCoordinateSpace::World, desc.fonts, desc.style,
            desc.uiScale, desc.interactionEnabled, model.coordinateSpaceEnabled);
        if (world.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(world).TakeError());
        }
        if (world.Unwrap()) {
            model.coordinateSpace = EditorCoordinateSpace::World;
            result.intents.emplace_back(
                EditorSelectCoordinateSpaceIntent{EditorCoordinateSpace::World});
        }
        auto local = DrawTextButton(
            canvas, "editor.context.scene.space.local",
            {x + scaled(45.0F), y + scaled(4.0F), scaled(45.0F), scaled(20.0F)}, "Local",
            model.coordinateSpace == EditorCoordinateSpace::Local, desc.fonts, desc.style,
            desc.uiScale, desc.interactionEnabled, model.coordinateSpaceEnabled);
        if (local.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(local).TakeError());
        }
        if (local.Unwrap()) {
            model.coordinateSpace = EditorCoordinateSpace::Local;
            result.intents.emplace_back(
                EditorSelectCoordinateSpaceIntent{EditorCoordinateSpace::Local});
        }
        x += scaled(97.0F);
    }

    if (availability.pivot) {
        auto divider = flushDivider();
        if (divider.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(divider).TakeError());
        }
        auto inset = DrawInsetSurface(canvas, {x, y + scaled(3.0F), scaled(97.0F), scaled(22.0F)},
                                      desc.style, desc.uiScale);
        if (inset.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(inset).TakeError());
        }
        const Rect pivotButton{x + scaled(1.0F), y + scaled(4.0F), scaled(47.0F), scaled(20.0F)};
        auto pivotInteraction = Hit(canvas, "editor.context.scene.pivot.pivot", pivotButton,
                                    desc.interactionEnabled && model.pivotModeEnabled);
        if (pivotInteraction.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(pivotInteraction).TakeError());
        }
        auto pivotBackground = DrawButtonBackground(canvas, pivotButton, pivotInteraction.Unwrap(),
                                                    model.pivotMode == EditorPivotMode::Pivot,
                                                    desc.style, desc.uiScale);
        if (pivotBackground.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(pivotBackground).TakeError());
        }
        auto pivotIcon = canvas.AddIcon(
            ui_theme::EditorIconRole::EditorPivot,
            {.x = pivotButton.x + scaled(5.0F), .y = pivotButton.y + scaled(3.0F)},
            {.x = pivotButton.x + scaled(19.0F), .y = pivotButton.y + scaled(17.0F)},
            model.pivotMode == EditorPivotMode::Pivot
                ? desc.style.text
                : (model.pivotModeEnabled ? desc.style.textSecondary : desc.style.textMuted));
        if (pivotIcon.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(pivotIcon).TakeError());
        }
        auto pivotLabel = TextVerticalCenter(
            canvas, desc.fonts.body, pivotButton, "Pivot",
            model.pivotMode == EditorPivotMode::Pivot
                ? desc.style.text
                : (model.pivotModeEnabled ? desc.style.textSecondary : desc.style.textMuted),
            scaled(22.0F), kFontBody, desc.uiScale);
        if (pivotLabel.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(pivotLabel).TakeError());
        }
        if (pivotInteraction.Unwrap().clicked) {
            model.pivotMode = EditorPivotMode::Pivot;
            result.intents.emplace_back(EditorSelectPivotModeIntent{EditorPivotMode::Pivot});
        }
        auto center = DrawTextButton(
            canvas, "editor.context.scene.pivot.center",
            {x + scaled(49.0F), y + scaled(4.0F), scaled(47.0F), scaled(20.0F)}, "Center",
            model.pivotMode == EditorPivotMode::Center, desc.fonts, desc.style, desc.uiScale,
            desc.interactionEnabled, model.pivotModeEnabled);
        if (center.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(center).TakeError());
        }
        if (center.Unwrap()) {
            model.pivotMode = EditorPivotMode::Center;
            result.intents.emplace_back(EditorSelectPivotModeIntent{EditorPivotMode::Center});
        }
        x += scaled(105.0F);
    }
    if (availability.space || availability.pivot) {
        separate();
    }

    auto drawToggleIcon = [&](std::string_view id, ui_theme::EditorIconRole role, bool active,
                              EditorSceneContextOption option,
                              dgui::DguiColor restingTint = 0U) -> Result<void> {
        const Rect rect{x, y + scaled(2.0F), scaled(27.0F), scaled(25.0F)};
        const bool enabled = model.optionEnabled[OptionIndex(option)];
        auto interaction = Hit(canvas, id, rect, desc.interactionEnabled && enabled);
        if (interaction.IsErr()) {
            return Result<void>::Err(std::move(interaction).TakeError());
        }
        auto background = DrawButtonBackground(canvas, rect, interaction.Unwrap(), active,
                                               desc.style, desc.uiScale);
        if (background.IsErr()) {
            return background;
        }
        const dgui::DguiColor resolvedRestingTint = !enabled ? WithAlpha(desc.style.textMuted, 72)
                                                    : restingTint == 0U ? desc.style.textSecondary
                                                                        : restingTint;
        auto icon = canvas.AddIcon(role, {.x = rect.x + scaled(4.5F), .y = rect.y + scaled(3.5F)},
                                   {.x = rect.x + scaled(22.5F), .y = rect.y + scaled(21.5F)},
                                   active ? desc.style.text : resolvedRestingTint);
        if (icon.IsErr()) {
            return icon;
        }
        if (interaction.Unwrap().clicked) {
            result.intents.emplace_back(EditorToggleSceneContextOptionIntent{option});
        }
        return Result<void>::Ok();
    };

    if (availability.grid) {
        auto divider = flushDivider();
        if (divider.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(divider).TakeError());
        }
        auto grid = drawToggleIcon("editor.context.scene.grid.snap",
                                   ui_theme::EditorIconRole::EditorGridSnap, model.gridSnap,
                                   EditorSceneContextOption::GridSnap);
        if (grid.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(grid).TakeError());
        }
        x += scaled(29.0F);
        const Rect gridValue{x, y + scaled(3.0F), scaled(62.0F), scaled(23.0F)};
        auto gridSelection = editor_widgets::DuctSelect(
            dguiContext, canvas,
            {.id = {.value = "editor.context.scene.grid.size"},
             .rect = ToDguiRect(gridValue),
             .options = kGridSizeOptions,
             .selectedOption = kGridSizeOptions[model.gridSizeIndex].id,
             .fontRole = ui_theme::UiFontRole::Body,
             .disabled = !desc.interactionEnabled || !model.gridSizeEnabled});
        if (gridSelection.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(gridSelection).TakeError());
        }
        if (gridSelection.Unwrap().committedOption.has_value()) {
            const auto selected =
                std::ranges::find(kGridSizeOptions, gridSelection.Unwrap().committedOption->value,
                                  [](const auto& option) { return option.id.value; });
            if (selected == kGridSizeOptions.end()) {
                return Result<EditorContextToolbarResult>::Err(
                    ErrorCode::InvalidState,
                    "Scene grid size Select committed an unknown option identity",
                    ErrorSubsystem::Editor);
            }
            result.intents.emplace_back(EditorSetGridSizeIntent{
                static_cast<std::size_t>(std::distance(kGridSizeOptions.begin(), selected))});
        }
        x += scaled(66.0F);
    }

    if (availability.angle) {
        auto divider = flushDivider();
        if (divider.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(divider).TakeError());
        }
        auto angle = drawToggleIcon("editor.context.scene.angle.snap",
                                    ui_theme::EditorIconRole::EditorAngleSnap, model.angleSnap,
                                    EditorSceneContextOption::AngleSnap);
        if (angle.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(angle).TakeError());
        }
        x += scaled(29.0F);
        const Rect angleValue{x, y + scaled(3.0F), scaled(49.0F), scaled(23.0F)};
        auto angleSelection = editor_widgets::DuctSelect(
            dguiContext, canvas,
            {.id = {.value = "editor.context.scene.angle.step"},
             .rect = ToDguiRect(angleValue),
             .options = kAngleStepOptions,
             .selectedOption = kAngleStepOptions[model.angleStepIndex].id,
             .fontRole = ui_theme::UiFontRole::Body,
             .disabled = !desc.interactionEnabled || !model.angleStepEnabled});
        if (angleSelection.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(angleSelection).TakeError());
        }
        if (angleSelection.Unwrap().committedOption.has_value()) {
            const auto selected =
                std::ranges::find(kAngleStepOptions, angleSelection.Unwrap().committedOption->value,
                                  [](const auto& option) { return option.id.value; });
            if (selected == kAngleStepOptions.end()) {
                return Result<EditorContextToolbarResult>::Err(
                    ErrorCode::InvalidState,
                    "Scene angle step Select committed an unknown option identity",
                    ErrorSubsystem::Editor);
            }
            result.intents.emplace_back(EditorSetAngleStepIntent{
                static_cast<std::size_t>(std::distance(kAngleStepOptions.begin(), selected))});
        }
        x += scaled(52.0F);
    }

    if (availability.vertex) {
        auto divider = flushDivider();
        if (divider.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(divider).TakeError());
        }
        auto vertex = drawToggleIcon("editor.context.scene.vertex.snap",
                                     ui_theme::EditorIconRole::EditorVertex, model.vertexSnap,
                                     EditorSceneContextOption::VertexSnap);
        if (vertex.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(vertex).TakeError());
        }
        x += scaled(30.0F);
    }
    if (availability.surface) {
        auto divider = flushDivider();
        if (divider.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(divider).TakeError());
        }
        auto surfaceSnap = drawToggleIcon("editor.context.scene.surface.snap",
                                          ui_theme::EditorIconRole::EditorSurfaceSnap,
                                          model.surfaceSnap, EditorSceneContextOption::SurfaceSnap);
        if (surfaceSnap.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(surfaceSnap).TakeError());
        }
        x += scaled(30.0F);
    }
    if (availability.grid || availability.angle || availability.vertex || availability.surface) {
        separate();
    }
    if (availability.lock) {
        auto divider = flushDivider();
        if (divider.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(divider).TakeError());
        }
        auto lock = drawToggleIcon("editor.context.scene.lock",
                                   model.lockSelection ? ui_theme::EditorIconRole::EditorLock
                                                       : ui_theme::EditorIconRole::EditorUnlock,
                                   model.lockSelection, EditorSceneContextOption::LockSelection,
                                   WithAlpha(desc.style.textMuted, 96));
        if (lock.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(lock).TakeError());
        }
    }

    const std::string status =
        std::string("OBJECT · ") +
        (model.coordinateSpace == EditorCoordinateSpace::Local ? "LOCAL" : "WORLD");
    auto statusSize = Measure(canvas, desc.fonts.body, status, kFontBody, desc.uiScale);
    if (statusSize.IsErr()) {
        return Result<EditorContextToolbarResult>::Err(std::move(statusSize).TakeError());
    }
    auto statusText = Text(canvas, desc.fonts.annotation,
                           {.x = toolbar.x + toolbar.width - statusSize.Unwrap().x - scaled(10.0F),
                            .y = toolbar.y + (toolbar.height - statusSize.Unwrap().y) * 0.5F},
                           status, desc.style.textMuted, kFontAnnotation, desc.uiScale);
    if (statusText.IsErr()) {
        return Result<EditorContextToolbarResult>::Err(std::move(statusText).TakeError());
    }
    return Result<EditorContextToolbarResult>::Ok(std::move(result));
}

auto DrawEditorPageContextToolbar(dgui::DguiCanvas& canvas,
                                  const EditorPageContextToolbarDesc& desc)
    -> Result<EditorContextToolbarResult> {
    auto valid = ValidateCommon(desc.rect, desc.fonts, desc.uiScale);
    if (valid.IsErr()) {
        return Result<EditorContextToolbarResult>::Err(std::move(valid).TakeError());
    }
    auto modes = PageModeCatalog(desc.page);
    if (modes.IsErr()) {
        return Result<EditorContextToolbarResult>::Err(std::move(modes).TakeError());
    }
    auto presentation = PagePresentation(desc.page);
    if (presentation.IsErr()) {
        return Result<EditorContextToolbarResult>::Err(std::move(presentation).TakeError());
    }
    if (desc.activeMode >= modes.Unwrap().size()) {
        return Result<EditorContextToolbarResult>::Err(
            ErrorCode::InvalidData, "Editor page context toolbar active mode is out of range",
            ErrorSubsystem::Editor);
    }

    EditorContextToolbarResult result{};
    const Rect toolbar = ToRect(desc.rect);
    auto surface = Fill(canvas, toolbar, desc.style.background);
    if (surface.IsErr()) {
        return Result<EditorContextToolbarResult>::Err(std::move(surface).TakeError());
    }
    const auto scaled = [scale = desc.uiScale](float value) noexcept { return value * scale; };
    auto icon = canvas.AddIcon(presentation.Unwrap().second,
                               {.x = toolbar.x + scaled(8.0F), .y = toolbar.y + scaled(6.0F)},
                               {.x = toolbar.x + scaled(26.0F), .y = toolbar.y + scaled(24.0F)},
                               0xFFFFFFFFU);
    if (icon.IsErr()) {
        return Result<EditorContextToolbarResult>::Err(std::move(icon).TakeError());
    }
    auto pageLabel = TextVerticalCenter(
        canvas, desc.fonts.body,
        {toolbar.x + scaled(31.0F), toolbar.y, scaled(116.0F), toolbar.height},
        presentation.Unwrap().first, desc.style.text, 0.0F, kFontBody, desc.uiScale);
    if (pageLabel.IsErr()) {
        return Result<EditorContextToolbarResult>::Err(std::move(pageLabel).TakeError());
    }
    auto divider =
        DrawDivider(canvas, toolbar.x + scaled(142.0F), toolbar, desc.style, desc.uiScale);
    if (divider.IsErr()) {
        return Result<EditorContextToolbarResult>::Err(std::move(divider).TakeError());
    }

    const std::array<std::string_view, 3> materialIds{"editor.context.materials.mode.graph",
                                                      "editor.context.materials.mode.preview", ""};
    const std::array<std::string_view, 3> animationIds{"editor.context.animation.mode.dope_sheet",
                                                       "editor.context.animation.mode.curves", ""};
    const std::array<std::string_view, 3> profilerIds{"editor.context.profiler.mode.cpu",
                                                      "editor.context.profiler.mode.gpu",
                                                      "editor.context.profiler.mode.memory"};
    const auto& ids =
        desc.page == EditorWorkspacePage::Materials
            ? materialIds
            : (desc.page == EditorWorkspacePage::Animation ? animationIds : profilerIds);
    float x = toolbar.x + scaled(151.0F);
    for (std::size_t index = 0; index < modes.Unwrap().size(); ++index) {
        auto measured =
            Measure(canvas, desc.fonts.body, modes.Unwrap()[index], kFontBody, desc.uiScale);
        if (measured.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(measured).TakeError());
        }
        const float width = std::max(scaled(70.0F), measured.Unwrap().x + scaled(24.0F));
        auto selected =
            DrawTextButton(canvas, ids[index], {x, toolbar.y + scaled(4.0F), width, scaled(22.0F)},
                           modes.Unwrap()[index], desc.activeMode == index, desc.fonts, desc.style,
                           desc.uiScale, desc.interactionEnabled);
        if (selected.IsErr()) {
            return Result<EditorContextToolbarResult>::Err(std::move(selected).TakeError());
        }
        if (selected.Unwrap()) {
            result.intents.emplace_back(EditorSelectPageModeIntent{desc.page, index});
        }
        x += width + scaled(4.0F);
    }

    auto statusSize = Measure(canvas, desc.fonts.body, desc.status, kFontBody, desc.uiScale);
    if (statusSize.IsErr()) {
        return Result<EditorContextToolbarResult>::Err(std::move(statusSize).TakeError());
    }
    auto status = Text(canvas, desc.fonts.annotation,
                       {.x = toolbar.x + toolbar.width - statusSize.Unwrap().x - scaled(10.0F),
                        .y = toolbar.y + (toolbar.height - statusSize.Unwrap().y) * 0.5F},
                       desc.status, desc.style.textMuted, kFontAnnotation, desc.uiScale);
    if (status.IsErr()) {
        return Result<EditorContextToolbarResult>::Err(std::move(status).TakeError());
    }
    return Result<EditorContextToolbarResult>::Ok(std::move(result));
}

} // namespace duct::editor
