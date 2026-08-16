#include "engine/ui/editor_widgets/duct_scrollbar.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace duct::editor_widgets {

namespace {

constexpr float kGutterTrackThumbInset = 2.0F;
constexpr float kGutterTrackMinimumThumbHeight = 24.0F;
constexpr float kInspectorTrackHorizontalInset = 3.0F;
constexpr float kInspectorTrackVerticalInset = 4.0F;
constexpr float kInspectorTrackWidth = 6.0F;
constexpr float kInspectorMinimumThumbHeight = 28.0F;
constexpr float kHierarchyTrackHorizontalInset = 2.0F;
constexpr float kHierarchyTrackVerticalInset = 4.0F;
constexpr float kHierarchyTrackWidth = 6.0F;
constexpr float kHierarchyMinimumThumbHeight = 28.0F;
constexpr float kScrollbarRounding = 3.0F;
constexpr std::uint8_t kGutterTrackDividerAlpha = 150;
constexpr std::uint8_t kInspectorTrackAlpha = 150;
constexpr std::uint8_t kInspectorGrabAlpha = 200;
constexpr std::uint8_t kInspectorGrabHoveredAlpha = 220;
constexpr std::uint8_t kHierarchyTrackAlpha = 150;
constexpr std::uint8_t kHierarchyGrabAlpha = 180;
constexpr std::uint8_t kHierarchyGrabHoveredAlpha = 220;

struct ScrollbarColors {
    dgui::DguiColor background = 0;
    dgui::DguiColor divider = 0;
    dgui::DguiColor grab = 0;
    dgui::DguiColor grabHovered = 0;
};

[[nodiscard]] auto Scale(const DuctScrollbarDesc& desc, float value) noexcept -> float {
    return value * desc.scale;
}

[[nodiscard]] auto ValidateDesc(const DuctScrollbarDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctScrollbar requires a stable control id",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect) || !std::isfinite(desc.contentHeight) ||
        desc.contentHeight < 0.0F || !std::isfinite(desc.offset) || desc.offset < 0.0F ||
        !std::isfinite(desc.dragDeltaY)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctScrollbar requires a finite non-negative scroll domain",
                                 ErrorSubsystem::Editor);
    }
    switch (desc.kind) {
    case DuctScrollbarKind::WorkTray:
    case DuctScrollbarKind::Inspector:
    case DuctScrollbarKind::Hierarchy:
    case DuctScrollbarKind::AssetBrowser:
        break;
    default:
        return Result<void>::Err(ErrorCode::InvalidData, "DuctScrollbar kind is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale) || desc.scale <= 0.0F || desc.scale > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctScrollbar requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveColor(const ui_theme::UiThemeRuntimeStore& theme,
                                ui_theme::UiColorRole role) -> Result<dgui::DguiColor> {
    DUCT_TRY_ASSIGN(auto color, ui_theme::TryColor(theme, role));
    return Result<dgui::DguiColor>::Ok(dgui::PackColor(color));
}

[[nodiscard]] auto ResolveColors(const ui_theme::UiThemeRuntimeStore& theme, DuctScrollbarKind kind)
    -> Result<ScrollbarColors> {
    ScrollbarColors colors{};
    switch (kind) {
    case DuctScrollbarKind::WorkTray:
    case DuctScrollbarKind::AssetBrowser: {
        DUCT_TRY_ASSIGN(colors.background,
                        ResolveColor(theme, ui_theme::UiColorRole::SurfaceInset));
        DUCT_TRY_ASSIGN(colors.divider, ResolveColor(theme, ui_theme::UiColorRole::Divider));
        DUCT_TRY_ASSIGN(colors.grab, ResolveColor(theme, ui_theme::UiColorRole::Border));
        DUCT_TRY_ASSIGN(colors.grabHovered,
                        ResolveColor(theme, ui_theme::UiColorRole::BorderStrong));
        return Result<ScrollbarColors>::Ok(colors);
    }
    case DuctScrollbarKind::Inspector: {
        DUCT_TRY_ASSIGN(colors.background,
                        ResolveColor(theme, ui_theme::UiColorRole::ScrollbarBackground));
        DUCT_TRY_ASSIGN(colors.grab, ResolveColor(theme, ui_theme::UiColorRole::ScrollbarGrab));
        DUCT_TRY_ASSIGN(colors.grabHovered,
                        ResolveColor(theme, ui_theme::UiColorRole::ScrollbarGrabHovered));
        return Result<ScrollbarColors>::Ok(colors);
    }
    case DuctScrollbarKind::Hierarchy: {
        DUCT_TRY_ASSIGN(colors.background,
                        ResolveColor(theme, ui_theme::UiColorRole::SurfaceInset));
        DUCT_TRY_ASSIGN(colors.grab, ResolveColor(theme, ui_theme::UiColorRole::TextDisabled));
        colors.grabHovered = colors.grab;
        return Result<ScrollbarColors>::Ok(colors);
    }
    }
    return Result<ScrollbarColors>::Err(
        ErrorCode::InvalidData, "DuctScrollbar kind is out of range", ErrorSubsystem::Editor);
}

} // namespace

auto DuctScrollbar(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                   const DuctScrollbarDesc& desc) -> Result<DuctScrollbarResult> {
    DUCT_TRY(ValidateDesc(desc));
    DUCT_TRY(detail::ValidateContext(context, "DuctScrollbar"));
    if (context.Ui()->theme == nullptr || context.Ui()->theme->Current() == nullptr) {
        return Result<DuctScrollbarResult>::Err(ErrorCode::InvalidData,
                                                "DuctScrollbar requires an active theme",
                                                ErrorSubsystem::Editor);
    }
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<DuctScrollbarResult>::Err(
            ErrorCode::InvalidData, "DuctScrollbar requires a canvas from the active DGUI frame",
            ErrorSubsystem::Editor);
    }

    const float viewportHeight = desc.rect.Height();
    const float maximumOffset = std::max(0.0F, desc.contentHeight - viewportHeight);
    const float clampedOffset = std::clamp(desc.offset, 0.0F, maximumOffset);
    if (maximumOffset <= 0.0F) {
        return Result<DuctScrollbarResult>::Ok({.offset = clampedOffset});
    }

    DUCT_TRY_ASSIGN(const auto colors, ResolveColors(*context.Ui()->theme, desc.kind));
    dgui::DguiRect track = desc.rect;
    float minimumThumbHeight = Scale(desc, kGutterTrackMinimumThumbHeight);
    if (desc.kind == DuctScrollbarKind::WorkTray || desc.kind == DuctScrollbarKind::AssetBrowser) {
        DUCT_TRY(canvas.AddRectFilled(track.min, track.max, colors.background));
        DUCT_TRY(canvas.AddLine(track.min, {.x = track.min.x, .y = track.max.y},
                                dgui::WithAlpha(colors.divider, kGutterTrackDividerAlpha),
                                desc.scale));
    } else if (desc.kind == DuctScrollbarKind::Inspector) {
        track = {
            .min = {.x = desc.rect.min.x + Scale(desc, kInspectorTrackHorizontalInset),
                    .y = desc.rect.min.y + Scale(desc, kInspectorTrackVerticalInset)},
            .max = {.x = desc.rect.min.x +
                         Scale(desc, kInspectorTrackHorizontalInset + kInspectorTrackWidth),
                    .y = desc.rect.max.y - Scale(desc, kInspectorTrackVerticalInset)},
        };
        minimumThumbHeight = Scale(desc, kInspectorMinimumThumbHeight);
        if (!dgui::IsFiniteNonEmptyRect(track)) {
            return Result<DuctScrollbarResult>::Ok({.offset = clampedOffset});
        }
        DUCT_TRY(canvas.AddRectFilled(track.min, track.max,
                                      dgui::WithAlpha(colors.background, kInspectorTrackAlpha),
                                      Scale(desc, kScrollbarRounding)));
    } else {
        track = {
            .min = {.x = desc.rect.min.x + Scale(desc, kHierarchyTrackHorizontalInset),
                    .y = desc.rect.min.y + Scale(desc, kHierarchyTrackVerticalInset)},
            .max = {.x = desc.rect.min.x +
                         Scale(desc, kHierarchyTrackHorizontalInset + kHierarchyTrackWidth),
                    .y = desc.rect.max.y - Scale(desc, kHierarchyTrackVerticalInset)},
        };
        minimumThumbHeight = Scale(desc, kHierarchyMinimumThumbHeight);
        if (!dgui::IsFiniteNonEmptyRect(track)) {
            return Result<DuctScrollbarResult>::Ok({.offset = clampedOffset});
        }
        DUCT_TRY(canvas.AddRectFilled(track.min, track.max,
                                      dgui::WithAlpha(colors.background, kHierarchyTrackAlpha),
                                      Scale(desc, kScrollbarRounding)));
    }

    const float trackHeight = track.Height();
    const float thumbHeight =
        std::min(trackHeight,
                 std::max(minimumThumbHeight, trackHeight * viewportHeight / desc.contentHeight));
    const float travel = std::max(0.0F, trackHeight - thumbHeight);
    const float thumbOffset = travel * clampedOffset / maximumOffset;
    const float horizontalInset =
        desc.kind == DuctScrollbarKind::WorkTray || desc.kind == DuctScrollbarKind::AssetBrowser
            ? Scale(desc, kGutterTrackThumbInset)
            : 0.0F;
    const dgui::DguiRect thumb{
        .min = {.x = track.min.x + horizontalInset, .y = track.min.y + thumbOffset},
        .max = {.x = track.max.x - horizontalInset, .y = track.min.y + thumbOffset + thumbHeight},
    };
    if (!dgui::IsFiniteNonEmptyRect(thumb)) {
        return Result<DuctScrollbarResult>::Ok({.offset = clampedOffset});
    }

    DUCT_TRY_ASSIGN(
        auto interaction,
        canvas.HitTarget({.id = desc.id, .rect = thumb, .disabled = !desc.interactionEnabled}));
    float nextOffset = clampedOffset;
    if (interaction.active && travel > 0.0F) {
        nextOffset = std::clamp(clampedOffset + desc.dragDeltaY * maximumOffset / travel, 0.0F,
                                maximumOffset);
    }
    const bool offsetChanged = nextOffset != clampedOffset;
    auto grab = interaction.hovered ? colors.grabHovered : colors.grab;
    if (desc.kind == DuctScrollbarKind::Inspector) {
        grab = dgui::WithAlpha(grab, interaction.hovered ? kInspectorGrabHoveredAlpha
                                                         : kInspectorGrabAlpha);
    } else if (desc.kind == DuctScrollbarKind::Hierarchy) {
        grab = dgui::WithAlpha(grab, interaction.hovered ? kHierarchyGrabHoveredAlpha
                                                         : kHierarchyGrabAlpha);
    }
    DUCT_TRY(canvas.AddRectFilled(thumb.min, thumb.max, grab, Scale(desc, kScrollbarRounding)));
    return Result<DuctScrollbarResult>::Ok({
        .interaction = interaction,
        .offset = nextOffset,
        .visible = true,
        .offsetChanged = offsetChanged,
    });
}

} // namespace duct::editor_widgets
