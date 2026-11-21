#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_input.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/editor_widgets/duct_select.h"
#include "engine/ui/editor_widgets/duct_toolbar.h"
#include "engine/ui/editor_widgets/duct_tooltip.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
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

struct Availability {
    bool space = false;
    bool pivot = false;
    bool grid = false;
    bool angle = false;
    bool vertex = false;
    bool surface = false;
    bool lock = false;
};

constexpr float kDividerAdvance = 8;
constexpr float kToggleWidth = 27;

template <std::size_t N>
[[nodiscard]] auto SelectOptions(const std::array<SceneSnapStepOption, N>& steps)
    -> std::array<editor_widgets::SelectOptionDesc, N> {
    std::array<editor_widgets::SelectOptionDesc, N> options{};
    std::ranges::transform(steps, options.begin(), &SceneSnapStepOption::choice);
    return options;
}

constexpr std::array<Availability, 7> kAvailability{
    Availability{false, false, false, false, false, false, true},
    Availability{true, true, true, false, true, true, true},
    Availability{true, true, false, true, false, false, true},
    Availability{true, true, false, false, false, false, true},
    Availability{true, true, true, true, true, true, true},
    Availability{true, false, true, true, true, true, true},
    Availability{false, false, true, false, true, true, true},
};

[[nodiscard]] constexpr auto OptionIndex(SceneContextOption option) noexcept -> std::size_t {
    return static_cast<std::size_t>(option);
}

[[nodiscard]] auto ToRect(const dgui::Rect& rect) noexcept -> Rect {
    return {.x = rect.min.x,
            .y = rect.min.y,
            .width = rect.max.x - rect.min.x,
            .height = rect.max.y - rect.min.y};
}

[[nodiscard]] auto Min(const Rect& rect) noexcept -> dgui::Vec2 {
    return {.x = rect.x, .y = rect.y};
}

[[nodiscard]] auto Max(const Rect& rect) noexcept -> dgui::Vec2 {
    return {.x = rect.x + rect.width, .y = rect.y + rect.height};
}

[[nodiscard]] auto ToDguiRect(const Rect& rect) noexcept -> dgui::Rect {
    return {.min = Min(rect), .max = Max(rect)};
}

[[nodiscard]] auto TextVerticalCenter(dgui::Canvas& canvas, const ui_theme::FontBinding& font,
                                      const Rect& rect, std::string_view text, dgui::Color color,
                                      float leftInset) -> Result<void> {
    DUCT_TRY_ASSIGN(auto measured, canvas.MeasureText(font, text));
    return canvas.AddText(
        font, {.x = rect.x + leftInset, .y = rect.y + (rect.height - measured.y) * 0.5F}, color,
        text);
}

[[nodiscard]] auto ContextDivider(float x, const Rect& toolbar, const ContextToolbarStyle& style,
                                  float scale) -> editor_widgets::CompactDividerDesc {
    return {.orientation = editor_widgets::CompactDividerOrientation::Vertical,
            .position = x,
            .start = toolbar.y + 5.0F * scale,
            .end = toolbar.y + toolbar.height - 5.0F * scale,
            .baseColor = style.dividerBase};
}

[[nodiscard]] auto ValidateCommon(const dgui::Rect& rect, const ContextToolbarFonts& fonts,
                                  float scale) -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(rect) || !std::isfinite(scale) || scale <= 0.0F ||
        !fonts.body.handle.IsValid() || !std::isfinite(fonts.body.sizePx) ||
        fonts.body.sizePx <= 0.0F || !fonts.annotation.handle.IsValid() ||
        !std::isfinite(fonts.annotation.sizePx) || fonts.annotation.sizePx <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor context toolbar requires valid geometry, scale, and fonts",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto PageModeCatalog(WorkspacePage page)
    -> Result<std::span<const std::string_view>> {
    static constexpr std::array<std::string_view, 2> kMaterialModes{"Graph", "Preview"};
    static constexpr std::array<std::string_view, 2> kAnimationModes{"Dope Sheet", "Curves"};
    static constexpr std::array<std::string_view, 3> kProfilerModes{"CPU", "GPU", "Memory"};
    switch (page) {
    case WorkspacePage::Materials:
        return Result<std::span<const std::string_view>>::Ok(kMaterialModes);
    case WorkspacePage::Animation:
        return Result<std::span<const std::string_view>>::Ok(kAnimationModes);
    case WorkspacePage::Profiler:
        return Result<std::span<const std::string_view>>::Ok(kProfilerModes);
    case WorkspacePage::Scene:
        break;
    }
    return Result<std::span<const std::string_view>>::Err(
        ErrorCode::InvalidData, "Page context toolbar does not accept the Scene page",
        ErrorSubsystem::Editor);
}

[[nodiscard]] auto PagePresentation(WorkspacePage page)
    -> Result<std::pair<std::string_view, ui_theme::EditorIconRole>> {
    switch (page) {
    case WorkspacePage::Materials:
        return Result<std::pair<std::string_view, ui_theme::EditorIconRole>>::Ok(
            {"MATERIAL EDITOR", ui_theme::EditorIconRole::EditorMaterials});
    case WorkspacePage::Animation:
        return Result<std::pair<std::string_view, ui_theme::EditorIconRole>>::Ok(
            {"ANIMATION", ui_theme::EditorIconRole::EditorAnimation});
    case WorkspacePage::Profiler:
        return Result<std::pair<std::string_view, ui_theme::EditorIconRole>>::Ok(
            {"PROFILER", ui_theme::EditorIconRole::EditorProfiler});
    case WorkspacePage::Scene:
        break;
    }
    return Result<std::pair<std::string_view, ui_theme::EditorIconRole>>::Err(
        ErrorCode::InvalidData, "Page context toolbar does not accept the Scene page",
        ErrorSubsystem::Editor);
}

struct PivotChoice {
    PivotPoint point;
    editor_widgets::SelectOptionDesc option;
};

constexpr std::array<PivotChoice, 3> kPivotChoices{{
    {PivotPoint::Median,
     {.id = {.value = "median"},
      .label = "Median Point",
      .iconRole = ui_theme::EditorIconRole::EditorPivotMedian}},
    {PivotPoint::Active,
     {.id = {.value = "active"},
      .label = "Active Element",
      .iconRole = ui_theme::EditorIconRole::EditorPivotActive}},
    {PivotPoint::Individual,
     {.id = {.value = "individual"},
      .label = "Individual Origins",
      .iconRole = ui_theme::EditorIconRole::EditorPivotIndividual}},
}};

[[nodiscard]] auto DrawContextTooltip(const dgui::Context& context,
                                      const SceneContextToolbarDesc& desc, dgui::Rect anchor,
                                      dgui::Id id, const dgui::InteractionResult& target,
                                      std::string_view title, std::string_view hint = {})
    -> Result<void> {
    if (desc.tooltipCanvas == nullptr || !desc.interactionEnabled) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(const bool hovered, dgui::QueryPointerHover(context, anchor));
    DUCT_TRY_ASSIGN(const bool ready,
                    editor_widgets::TooltipReady(context, id, hovered, target.focused));
    if (!ready)
        return Result<void>::Ok();
    auto& canvas = *desc.tooltipCanvas;
    DUCT_TRY_ASSIGN(auto surface, context.ResolveColor(ui_theme::ColorRole::SurfacePopup));
    DUCT_TRY_ASSIGN(auto border, context.ResolveColor(ui_theme::ColorRole::BorderStrong));
    DUCT_TRY_ASSIGN(auto text, context.ResolveColor(ui_theme::ColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto secondary, context.ResolveColor(ui_theme::ColorRole::TextSecondary));
    const editor_widgets::TooltipStyle style{.bodyFont = desc.fonts.body,
                                             .annotationFont = desc.fonts.annotation,
                                             .surface = dgui::WithAlpha(surface, 248),
                                             .border = dgui::WithAlpha(border, 210),
                                             .title = text,
                                             .hint = secondary};
    const editor_widgets::TooltipMetrics metrics;
    editor_widgets::TooltipDesc tooltip{.title = title, .hint = hint};
    const auto origin = canvas.WindowPosition();
    const auto size = canvas.WindowSize();
    const dgui::Rect bounds{origin, {origin.x + size.x, origin.y + size.y}};
    DUCT_TRY_ASSIGN(tooltip.rect, editor_widgets::PositionTooltip(canvas, tooltip, anchor, bounds,
                                                                  style, metrics, desc.uiScale));
    DUCT_TRY_ASSIGN(auto clip, canvas.BeginClipScope(
                                   {.min = bounds.min, .max = bounds.max, .intersect = false}));
    DUCT_TRY(editor_widgets::Tooltip(canvas, tooltip, style, metrics, desc.uiScale));
    return clip.End();
}

} // namespace

auto DrawSceneContextToolbar(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                             const SceneContextToolbarDesc& desc) -> Result<ContextToolbarResult> {
    auto valid = ValidateCommon(desc.rect, desc.fonts, desc.uiScale.Value());
    if (valid.IsErr() ||
        static_cast<std::uint8_t>(desc.model.selectedTool) >
            static_cast<std::uint8_t>(SceneTool::Create) ||
        static_cast<std::uint8_t>(desc.model.coordinateSpace) >
            static_cast<std::uint8_t>(CoordinateSpace::Local) ||
        static_cast<std::uint8_t>(desc.model.pivotPoint) >
            static_cast<std::uint8_t>(PivotPoint::Individual) ||
        desc.model.gridSizeIndex >= kSceneGridSizeOptions.size() ||
        desc.model.angleStepIndex >= kSceneAngleStepOptions.size()) {
        if (valid.IsErr()) {
            return Result<ContextToolbarResult>::Err(std::move(valid).TakeError());
        }
        return Result<ContextToolbarResult>::Err(ErrorCode::InvalidData,
                                                 "Editor scene context toolbar model is invalid",
                                                 ErrorSubsystem::Editor);
    }

    ContextToolbarResult result{};
    SceneContextToolbarModel model = desc.model;
    const Rect toolbar = ToRect(desc.rect);
    auto toolbarChrome = editor_widgets::Toolbar(dguiContext, canvas,
                                                 {.id = {.value = "editor.context.scene.toolbar"},
                                                  .rect = desc.rect,
                                                  .kind = editor_widgets::ToolbarKind::Context,
                                                  .scale = desc.uiScale});
    if (toolbarChrome.IsErr()) {
        return Result<ContextToolbarResult>::Err(std::move(toolbarChrome).TakeError());
    }
    const auto scaled = [scale = desc.uiScale.Value()](float value) noexcept {
        return value * scale;
    };
    const Availability availability = kAvailability[static_cast<std::size_t>(model.selectedTool)];
    float x = toolbar.x + scaled(4.0F);
    const float y = toolbar.y + scaled(1.5F);
    bool dividerPending = false;
    auto separate = [&]() { dividerPending = true; };
    auto flushDivider = [&]() -> Result<void> {
        if (!dividerPending) {
            return Result<void>::Ok();
        }
        auto divider = editor_widgets::DrawCompactDivider(
            canvas, ContextDivider(x, toolbar, desc.style, desc.uiScale.Value()));
        if (divider.IsErr()) {
            return divider;
        }
        x += scaled(kDividerAdvance);
        dividerPending = false;
        return Result<void>::Ok();
    };

    const Rect objectTab{x, y, scaled(82.0F), scaled(28.0F)};
    auto object = editor_widgets::ToolbarItem(
        dguiContext, canvas,
        {.id = {.value = "editor.context.scene.object"},
         .rect = ToDguiRect(objectTab),
         .kind = editor_widgets::ToolbarItemKind::ContextObjectMode,
         .iconRole = ui_theme::EditorIconRole::EditorObject,
         .label = "OBJECT",
         .selected = model.objectModeActive,
         .disabled = !desc.interactionEnabled || !model.objectModeEnabled,
         .scale = desc.uiScale});
    if (object.IsErr()) {
        return Result<ContextToolbarResult>::Err(std::move(object).TakeError());
    }
    if (object.Unwrap().clicked) {
        result.intents.emplace_back(ActivateObjectModeIntent{});
    }
    x += scaled(88.0F);
    separate();

    if (availability.space) {
        DUCT_TRY(flushDivider());
        const bool local = model.coordinateSpace == CoordinateSpace::Local;
        const auto rect = ToDguiRect({x, y + scaled(2.0F), scaled(27.0F), scaled(25.0F)});
        DUCT_TRY_ASSIGN(auto item,
                        editor_widgets::ToolbarItem(
                            dguiContext, canvas,
                            {.id = {.value = "editor.context.scene.space"},
                             .rect = rect,
                             .kind = editor_widgets::ToolbarItemKind::ContextToggleIcon,
                             .iconRole = local ? ui_theme::EditorIconRole::EditorLocal
                                               : ui_theme::EditorIconRole::EditorWorld,
                             .selected = local,
                             .disabled = !desc.interactionEnabled || !model.coordinateSpaceEnabled,
                             .scale = desc.uiScale}));
        if (item.clicked) {
            result.intents.emplace_back(SelectCoordinateSpaceIntent{
                local ? CoordinateSpace::World : CoordinateSpace::Local});
        }
        DUCT_TRY(DrawContextTooltip(dguiContext, desc, rect, {"editor.context.scene.space"},
                                    item.interaction, local ? "Local space" : "World space",
                                    local ? "Gizmo uses object axes" : "Gizmo uses world axes"));
        x += scaled(29.0F);
    }

    if (availability.pivot) {
        DUCT_TRY(flushDivider());
        const auto current =
            std::ranges::find(kPivotChoices, model.pivotPoint, &PivotChoice::point);
        std::array<editor_widgets::SelectOptionDesc, kPivotChoices.size()> options{};
        std::ranges::transform(kPivotChoices, options.begin(), &PivotChoice::option);
        const auto rect = ToDguiRect({x, y + scaled(2.0F), scaled(40.0F), scaled(25.0F)});
        constexpr std::string_view kPopupId = "editor.context.scene.pivot.popup";
        DUCT_TRY_ASSIGN(const bool wasOpen, dgui::IsPopupOpen(dguiContext, kPopupId));
        const bool enabled = desc.interactionEnabled && model.pivotPointEnabled;
        DUCT_TRY_ASSIGN(auto item,
                        editor_widgets::ToolbarItem(
                            dguiContext, canvas,
                            {.id = {.value = "editor.context.scene.pivot"},
                             .rect = rect,
                             .kind = editor_widgets::ToolbarItemKind::ContextIconDropdown,
                             .iconRole = *current->option.iconRole,
                             .selected = wasOpen,
                             .disabled = !enabled,
                             .scale = desc.uiScale}));
        if (!wasOpen && !item.clicked) {
            DUCT_TRY(DrawContextTooltip(dguiContext, desc, rect, {"editor.context.scene.pivot"},
                                        item.interaction, current->option.label,
                                        "Choose the transform pivot"));
        }
        DUCT_TRY_ASSIGN(auto popup, editor_widgets::SelectPopup(
                                        dguiContext, canvas,
                                        {.id = {.value = kPopupId},
                                         .anchor = rect,
                                         .options = options,
                                         .selectedOption = current->option.id,
                                         .fontRole = ui_theme::FontRole::Body,
                                         .openRequested = enabled && !wasOpen && item.clicked,
                                         .closeRequested = !enabled || (wasOpen && item.clicked),
                                         .interactionEnabled = enabled}));
        if (popup.committedOption) {
            const auto selected =
                std::ranges::find(kPivotChoices, popup.committedOption->value,
                                  [](const PivotChoice& choice) { return choice.option.id.value; });
            result.intents.emplace_back(SelectPivotPointIntent{selected->point});
        }
        x += scaled(42.0F);
    }
    if (availability.space || availability.pivot) {
        separate();
    }

    auto drawToggleIcon = [&](std::string_view id, ui_theme::EditorIconRole role, bool active,
                              SceneContextOption option,
                              editor_widgets::ToolbarItemIconTone iconTone =
                                  editor_widgets::ToolbarItemIconTone::Default) -> Result<void> {
        const Rect rect{x, y + scaled(2.0F), scaled(kToggleWidth), scaled(25.0F)};
        const bool enabled = model.optionEnabled[OptionIndex(option)];
        std::optional<editor_widgets::ToolbarIconDetail> iconDetail;
        const dgui::Color snapDetailTint =
            dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(156, 205, 221));
        switch (option) {
        case SceneContextOption::AngleSnap:
            iconDetail = editor_widgets::ToolbarIconDetail{
                .role = ui_theme::EditorIconRole::EditorAngleSnapArc, .tint = snapDetailTint};
            break;
        case SceneContextOption::VertexSnap:
            iconDetail = editor_widgets::ToolbarIconDetail{
                .role = ui_theme::EditorIconRole::EditorVertexSnapPoint, .tint = snapDetailTint};
            break;
        case SceneContextOption::SurfaceSnap:
            iconDetail = editor_widgets::ToolbarIconDetail{
                .role = ui_theme::EditorIconRole::EditorSurfaceSnapContact, .tint = snapDetailTint};
            break;
        default:
            break;
        }
        auto item =
            editor_widgets::ToolbarItem(dguiContext, canvas,
                                        {.id = {.value = id},
                                         .rect = ToDguiRect(rect),
                                         .kind = editor_widgets::ToolbarItemKind::ContextToggleIcon,
                                         .iconRole = role,
                                         .iconTone = iconTone,
                                         .iconDetail = iconDetail,
                                         .selected = active,
                                         .disabled = !desc.interactionEnabled || !enabled,
                                         .scale = desc.uiScale});
        if (item.IsErr()) {
            return Result<void>::Err(std::move(item).TakeError());
        }
        if (item.Unwrap().clicked) {
            result.intents.emplace_back(ToggleSceneContextOptionIntent{option});
        }
        constexpr std::array<std::string_view, 5> names{"Grid Snap", "Angle Snap", "Vertex Snap",
                                                        "Surface Snap", "Lock Selection"};
        DUCT_TRY(DrawContextTooltip(dguiContext, desc, ToDguiRect(rect), {id},
                                    item.Unwrap().interaction, names[OptionIndex(option)]));
        return Result<void>::Ok();
    };

    if (availability.grid) {
        const auto options = SelectOptions(kSceneGridSizeOptions);
        DUCT_TRY(flushDivider());
        auto grid = drawToggleIcon("editor.context.scene.grid.snap",
                                   ui_theme::EditorIconRole::EditorGridSnap, model.gridSnap,
                                   SceneContextOption::GridSnap);
        if (grid.IsErr()) {
            return Result<ContextToolbarResult>::Err(std::move(grid).TakeError());
        }
        x += scaled(29.0F);
        const Rect gridValue{x, y + scaled(3.0F), scaled(62.0F), scaled(23.0F)};
        auto gridSelection = editor_widgets::Select(
            dguiContext, canvas,
            {.id = {.value = "editor.context.scene.grid.size"},
             .rect = ToDguiRect(gridValue),
             .options = options,
             .selectedOption = options[model.gridSizeIndex].id,
             .fontRole = ui_theme::FontRole::Body,
             .disabled = !desc.interactionEnabled || !model.gridSizeEnabled});
        if (gridSelection.IsErr()) {
            return Result<ContextToolbarResult>::Err(std::move(gridSelection).TakeError());
        }
        if (gridSelection.Unwrap().committedOption.has_value()) {
            const auto selected =
                std::ranges::find(options, gridSelection.Unwrap().committedOption->value,
                                  [](const auto& option) { return option.id.value; });
            if (selected == options.end()) {
                return Result<ContextToolbarResult>::Err(
                    ErrorCode::InvalidState,
                    "Scene grid size Select committed an unknown option identity",
                    ErrorSubsystem::Editor);
            }
            result.intents.emplace_back(SetGridSizeIntent{
                static_cast<std::size_t>(std::distance(options.begin(), selected))});
        }
        x += scaled(66.0F);
    }

    if (availability.angle) {
        const auto options = SelectOptions(kSceneAngleStepOptions);
        DUCT_TRY(flushDivider());
        auto angle = drawToggleIcon("editor.context.scene.angle.snap",
                                    ui_theme::EditorIconRole::EditorAngleSnap, model.angleSnap,
                                    SceneContextOption::AngleSnap);
        if (angle.IsErr()) {
            return Result<ContextToolbarResult>::Err(std::move(angle).TakeError());
        }
        x += scaled(29.0F);
        const Rect angleValue{x, y + scaled(3.0F), scaled(49.0F), scaled(23.0F)};
        auto angleSelection = editor_widgets::Select(
            dguiContext, canvas,
            {.id = {.value = "editor.context.scene.angle.step"},
             .rect = ToDguiRect(angleValue),
             .options = options,
             .selectedOption = options[model.angleStepIndex].id,
             .fontRole = ui_theme::FontRole::Body,
             .disabled = !desc.interactionEnabled || !model.angleStepEnabled});
        if (angleSelection.IsErr()) {
            return Result<ContextToolbarResult>::Err(std::move(angleSelection).TakeError());
        }
        if (angleSelection.Unwrap().committedOption.has_value()) {
            const auto selected =
                std::ranges::find(options, angleSelection.Unwrap().committedOption->value,
                                  [](const auto& option) { return option.id.value; });
            if (selected == options.end()) {
                return Result<ContextToolbarResult>::Err(
                    ErrorCode::InvalidState,
                    "Scene angle step Select committed an unknown option identity",
                    ErrorSubsystem::Editor);
            }
            result.intents.emplace_back(SetAngleStepIntent{
                static_cast<std::size_t>(std::distance(options.begin(), selected))});
        }
        x += scaled(52.0F);
    }

    if (availability.vertex) {
        DUCT_TRY(flushDivider());
        auto vertex = drawToggleIcon("editor.context.scene.vertex.snap",
                                     ui_theme::EditorIconRole::EditorVertex, model.vertexSnap,
                                     SceneContextOption::VertexSnap);
        if (vertex.IsErr()) {
            return Result<ContextToolbarResult>::Err(std::move(vertex).TakeError());
        }
        x += scaled(30.0F);
    }
    if (availability.surface) {
        DUCT_TRY(flushDivider());
        auto surfaceSnap = drawToggleIcon("editor.context.scene.surface.snap",
                                          ui_theme::EditorIconRole::EditorSurfaceSnap,
                                          model.surfaceSnap, SceneContextOption::SurfaceSnap);
        if (surfaceSnap.IsErr()) {
            return Result<ContextToolbarResult>::Err(std::move(surfaceSnap).TakeError());
        }
        x += scaled(30.0F);
    }
    if (availability.grid || availability.angle || availability.vertex || availability.surface) {
        separate();
    }
    if (availability.lock) {
        DUCT_TRY(flushDivider());
        auto lock = drawToggleIcon("editor.context.scene.lock",
                                   model.lockSelection ? ui_theme::EditorIconRole::EditorLock
                                                       : ui_theme::EditorIconRole::EditorUnlock,
                                   model.lockSelection, SceneContextOption::LockSelection,
                                   editor_widgets::ToolbarItemIconTone::Muted);
        if (lock.IsErr()) {
            return Result<ContextToolbarResult>::Err(std::move(lock).TakeError());
        }
        x += scaled(kToggleWidth + 2.0F);
    }

    const std::string status =
        std::string("OBJECT · ") +
        (model.coordinateSpace == CoordinateSpace::Local ? "LOCAL" : "WORLD");
    auto statusSize = canvas.MeasureText(desc.fonts.annotation, status);
    if (statusSize.IsErr()) {
        return Result<ContextToolbarResult>::Err(std::move(statusSize).TakeError());
    }
    const float statusX = toolbar.x + toolbar.width - statusSize.Unwrap().x - scaled(10.0F);
    const float quickX = x + scaled(kDividerAdvance);
    const float quickEnd = statusX - scaled(kDividerAdvance);
    if (quickX < quickEnd) {
        result.quickPropertiesDivider =
            ContextDivider(x, toolbar, desc.style, desc.uiScale.Value());
        result.quickPropertiesRect =
            ToDguiRect({quickX, toolbar.y, quickEnd - quickX, toolbar.height});
    }
    auto statusText = canvas.AddText(
        desc.fonts.annotation,
        {.x = statusX, .y = toolbar.y + (toolbar.height - statusSize.Unwrap().y) * 0.5F},
        desc.style.textMuted, status);
    if (statusText.IsErr()) {
        return Result<ContextToolbarResult>::Err(std::move(statusText).TakeError());
    }
    return Result<ContextToolbarResult>::Ok(std::move(result));
}

auto DrawPageContextToolbar(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                            const PageContextToolbarDesc& desc) -> Result<ContextToolbarResult> {
    DUCT_TRY(ValidateCommon(desc.rect, desc.fonts, desc.uiScale.Value()));
    auto modes = PageModeCatalog(desc.page);
    if (modes.IsErr()) {
        return Result<ContextToolbarResult>::Err(std::move(modes).TakeError());
    }
    auto presentation = PagePresentation(desc.page);
    if (presentation.IsErr()) {
        return Result<ContextToolbarResult>::Err(std::move(presentation).TakeError());
    }
    if (desc.activeMode >= modes.Unwrap().size()) {
        return Result<ContextToolbarResult>::Err(
            ErrorCode::InvalidData, "Editor page context toolbar active mode is out of range",
            ErrorSubsystem::Editor);
    }

    ContextToolbarResult result{};
    const Rect toolbar = ToRect(desc.rect);
    auto toolbarChrome = editor_widgets::Toolbar(dguiContext, canvas,
                                                 {.id = {.value = "editor.context.page.toolbar"},
                                                  .rect = desc.rect,
                                                  .kind = editor_widgets::ToolbarKind::Context,
                                                  .scale = desc.uiScale});
    if (toolbarChrome.IsErr()) {
        return Result<ContextToolbarResult>::Err(std::move(toolbarChrome).TakeError());
    }
    const auto scaled = [scale = desc.uiScale.Value()](float value) noexcept {
        return value * scale;
    };
    auto icon = canvas.AddIcon(presentation.Unwrap().second,
                               {.x = toolbar.x + scaled(8.0F), .y = toolbar.y + scaled(6.0F)},
                               {.x = toolbar.x + scaled(26.0F), .y = toolbar.y + scaled(24.0F)},
                               0xFFFFFFFFU);
    if (icon.IsErr()) {
        return Result<ContextToolbarResult>::Err(std::move(icon).TakeError());
    }
    auto pageLabel =
        TextVerticalCenter(canvas, desc.fonts.body,
                           {toolbar.x + scaled(31.0F), toolbar.y, scaled(116.0F), toolbar.height},
                           presentation.Unwrap().first, desc.style.text, 0.0F);
    if (pageLabel.IsErr()) {
        return Result<ContextToolbarResult>::Err(std::move(pageLabel).TakeError());
    }
    auto divider = editor_widgets::DrawCompactDivider(
        canvas,
        ContextDivider(toolbar.x + scaled(142.0F), toolbar, desc.style, desc.uiScale.Value()));
    if (divider.IsErr()) {
        return Result<ContextToolbarResult>::Err(std::move(divider).TakeError());
    }

    const std::array<std::string_view, 3> materialIds{"editor.context.materials.mode.graph",
                                                      "editor.context.materials.mode.preview", ""};
    const std::array<std::string_view, 3> animationIds{"editor.context.animation.mode.dope_sheet",
                                                       "editor.context.animation.mode.curves", ""};
    const std::array<std::string_view, 3> profilerIds{"editor.context.profiler.mode.cpu",
                                                      "editor.context.profiler.mode.gpu",
                                                      "editor.context.profiler.mode.memory"};
    const auto& ids = desc.page == WorkspacePage::Materials
                          ? materialIds
                          : (desc.page == WorkspacePage::Animation ? animationIds : profilerIds);
    float x = toolbar.x + scaled(151.0F);
    for (std::size_t index = 0; index < modes.Unwrap().size(); ++index) {
        auto measured = canvas.MeasureText(desc.fonts.body, modes.Unwrap()[index]);
        if (measured.IsErr()) {
            return Result<ContextToolbarResult>::Err(std::move(measured).TakeError());
        }
        const float width = std::max(scaled(70.0F), measured.Unwrap().x + scaled(24.0F));
        auto item = editor_widgets::ToolbarItem(
            dguiContext, canvas,
            {.id = {.value = ids[index]},
             .rect = ToDguiRect({x, toolbar.y + scaled(4.0F), width, scaled(22.0F)}),
             .kind = editor_widgets::ToolbarItemKind::ContextText,
             .label = modes.Unwrap()[index],
             .selected = desc.activeMode == index,
             .disabled = !desc.interactionEnabled,
             .scale = desc.uiScale});
        if (item.IsErr()) {
            return Result<ContextToolbarResult>::Err(std::move(item).TakeError());
        }
        if (item.Unwrap().clicked) {
            result.intents.emplace_back(SelectPageModeIntent{desc.page, index});
        }
        x += width + scaled(4.0F);
    }

    auto statusSize = canvas.MeasureText(desc.fonts.body, desc.status);
    if (statusSize.IsErr()) {
        return Result<ContextToolbarResult>::Err(std::move(statusSize).TakeError());
    }
    auto status =
        canvas.AddText(desc.fonts.annotation,
                       {.x = toolbar.x + toolbar.width - statusSize.Unwrap().x - scaled(10.0F),
                        .y = toolbar.y + (toolbar.height - statusSize.Unwrap().y) * 0.5F},
                       desc.style.textMuted, desc.status);
    if (status.IsErr()) {
        return Result<ContextToolbarResult>::Err(std::move(status).TakeError());
    }
    return Result<ContextToolbarResult>::Ok(std::move(result));
}

} // namespace duct::editor
