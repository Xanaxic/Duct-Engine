#include "engine/ui/editor_widgets/duct_search_field.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace duct::editor_widgets {

namespace {

constexpr float kInsetRounding = 2.0F;
constexpr float kManagerRounding = 4.0F;
constexpr std::uint8_t kBorderAlpha = 96;
constexpr float kHintSize = 11.0F;
constexpr float kHintInset = 24.0F;
constexpr float kHierarchyPadY = (22.0F - kHintSize) * 0.5F;
constexpr float kAssetPadY = (24.0F - kHintSize) * 0.5F;
constexpr float kHierarchyIconSize = 14.0F;
constexpr float kCompactIconSize = 12.0F;
constexpr float kManagerIconSize = 24.0F;

struct SearchRecipe {
    bool filledChrome = false;
    bool canvasHint = false;
    bool focusLine = false;
    bool insetInput = false;
    bool nativePlaceholder = false;
    bool iconVerticallyCentered = false;
    float rounding = kInsetRounding;
    float iconSize = kCompactIconSize;
    float iconOriginX = 6.0F;
    float iconOriginY = 6.0F;
    float inputPadX = kHintInset;
    float inputPadY = kHierarchyPadY;
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorSearch;
};

struct ResolvedSearchStyle {
    ui_theme::FontBinding font{};
    dgui::Color inset = 0;
    dgui::Color search = 0;
    dgui::Color border = 0;
    dgui::Color text = 0;
    dgui::Color muted = 0;
    dgui::Color accent = 0;
    dgui::Color overlay = 0;
};

[[nodiscard]] auto Scale(const SearchFieldDesc& desc, float value) noexcept -> float {
    return value * desc.scale.Value();
}

[[nodiscard]] auto RecipeFor(SearchFieldKind kind) noexcept -> SearchRecipe {
    switch (kind) {
    case SearchFieldKind::Hierarchy:
        return {
            .canvasHint = true,
            .iconSize = kHierarchyIconSize,
            .iconOriginX = 5.0F,
            .iconOriginY = 4.0F,
            .inputPadY = kHierarchyPadY,
        };
    case SearchFieldKind::AssetBrowser:
        return {
            .canvasHint = true,
            .focusLine = true,
            .inputPadY = kAssetPadY,
        };
    case SearchFieldKind::WorkTray:
        return {
            .insetInput = true,
            .nativePlaceholder = true,
            .inputPadX = 4.0F,
        };
    case SearchFieldKind::ModalHeader:
        return {.filledChrome = true,
                .nativePlaceholder = true,
                .iconVerticallyCentered = true,
                .rounding = 4.0F};
    case SearchFieldKind::ProjectManager:
        return {
            .filledChrome = true,
            .nativePlaceholder = true,
            .iconVerticallyCentered = true,
            .rounding = kManagerRounding,
            .iconSize = kManagerIconSize,
            .iconOriginX = 12.0F,
            .icon = ui_theme::EditorIconRole::ProjectManagerSearch,
        };
    }
    return {};
}

[[nodiscard]] auto UsesStringValue(SearchFieldKind kind) noexcept -> bool {
    return kind != SearchFieldKind::ProjectManager;
}

[[nodiscard]] auto ValidateDesc(const SearchFieldDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "SearchField requires a stable control id",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SearchField requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind != SearchFieldKind::Hierarchy && desc.kind != SearchFieldKind::AssetBrowser &&
        desc.kind != SearchFieldKind::WorkTray && desc.kind != SearchFieldKind::ProjectManager &&
        desc.kind != SearchFieldKind::ModalHeader) {
        return Result<void>::Err(ErrorCode::InvalidData, "SearchField kind is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (desc.placeholder.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "SearchField requires a placeholder",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale.Value()) || desc.scale.Value() <= 0.0F ||
        desc.scale.Value() > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SearchField requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    if (UsesStringValue(desc.kind)) {
        if (desc.value == nullptr || desc.buffer != nullptr || desc.bufferSize != 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "SearchField requires owned string storage",
                                     ErrorSubsystem::Editor);
        }
    } else if (desc.buffer == nullptr || desc.bufferSize == 0 || desc.value != nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "SearchField requires a writable buffer",
                                 ErrorSubsystem::Editor);
    }
    if (static_cast<std::size_t>(desc.font) >= ui_theme::kFontRoleCount) {
        return Result<void>::Err(ErrorCode::InvalidData, "SearchField font role is out of range",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveColor(const dgui::Context& context, ui_theme::ColorRole role)
    -> Result<dgui::Color> {
    return context.ResolveColor(role);
}

[[nodiscard]] auto ResolveStyle(const dgui::Context& context, const SearchFieldDesc& desc)
    -> Result<ResolvedSearchStyle> {
    DUCT_TRY(detail::ValidateContext(context, "SearchField"));
    const SearchRecipe recipe = RecipeFor(desc.kind);
    DUCT_TRY(detail::ValidateIconRole(context, recipe.icon, "SearchField"));
    DUCT_TRY_ASSIGN(auto font, context.ResolveFont(desc.font));
    DUCT_TRY_ASSIGN(auto inset, ResolveColor(context, ui_theme::ColorRole::SurfaceInset));
    DUCT_TRY_ASSIGN(auto search, ResolveColor(context, ui_theme::ColorRole::SurfaceSearch));
    DUCT_TRY_ASSIGN(auto border, ResolveColor(context, ui_theme::ColorRole::Border));
    DUCT_TRY_ASSIGN(auto text, ResolveColor(context, ui_theme::ColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto muted, ResolveColor(context, ui_theme::ColorRole::TextDisabled));
    DUCT_TRY_ASSIGN(auto accent, ResolveColor(context, ui_theme::ColorRole::Accent));
    DUCT_TRY_ASSIGN(auto overlay, ResolveColor(context, ui_theme::ColorRole::OverlayTransparent));
    return Result<ResolvedSearchStyle>::Ok({
        .font = font,
        .inset = inset,
        .search = search,
        .border = border,
        .text = text,
        .muted = muted,
        .accent = accent,
        .overlay = overlay,
    });
}

[[nodiscard]] auto DrawChrome(dgui::Canvas& canvas, const SearchFieldDesc& desc,
                              const SearchRecipe& recipe, const ResolvedSearchStyle& style)
    -> Result<void> {
    const float rounding = Scale(desc, recipe.rounding);
    const auto fill = recipe.filledChrome ? style.search : style.inset;
    DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, fill, rounding));
    const auto stroke =
        recipe.filledChrome ? style.border : dgui::WithAlpha(style.border, kBorderAlpha);
    return canvas.AddRect(desc.rect.min, desc.rect.max, stroke, rounding,
                          desc.kind == SearchFieldKind::ModalHeader ? 1.0F : desc.scale.Value());
}

[[nodiscard]] auto IconRect(const SearchFieldDesc& desc, const SearchRecipe& recipe) noexcept
    -> dgui::Rect {
    const float iconSize = Scale(desc, recipe.iconSize);
    const dgui::Vec2 min{
        .x = desc.rect.min.x + Scale(desc, recipe.iconOriginX),
        .y = recipe.iconVerticallyCentered
                 ? desc.rect.min.y + (desc.rect.Height() - iconSize) * 0.5F
                 : desc.rect.min.y + Scale(desc, recipe.iconOriginY),
    };
    return {.min = min, .max = {.x = min.x + iconSize, .y = min.y + iconSize}};
}

[[nodiscard]] auto InputRect(const SearchFieldDesc& desc, const SearchRecipe& recipe) noexcept
    -> dgui::Rect {
    if (recipe.insetInput) {
        return {.min = {.x = desc.rect.min.x + Scale(desc, 22.0F),
                        .y = desc.rect.min.y + Scale(desc, 1.0F)},
                .max = {.x = desc.rect.min.x + desc.rect.Width() - Scale(desc, 25.0F),
                        .y = desc.rect.max.y - Scale(desc, 2.0F)}};
    }
    if (recipe.filledChrome) {
        return {.min = {.x = desc.rect.min.x + Scale(desc, desc.kind == SearchFieldKind::ModalHeader
                                                               ? kHintInset
                                                               : 42.0F),
                        .y = desc.rect.min.y},
                .max = desc.rect.max};
    }
    return desc.rect;
}

[[nodiscard]] auto InputPadding(const SearchFieldDesc& desc, const SearchRecipe& recipe,
                                const ResolvedSearchStyle& style, dgui::Rect input) noexcept
    -> dgui::Vec2 {
    if (recipe.filledChrome) {
        return {.x = 0.0F, .y = std::max(0.0F, (desc.rect.Height() - style.font.sizePx) * 0.5F)};
    }
    if (recipe.insetInput) {
        return {.x = Scale(desc, recipe.inputPadX),
                .y = std::max(0.0F, std::floor((input.Height() - style.font.sizePx) * 0.5F))};
    }
    return {.x = Scale(desc, recipe.inputPadX), .y = Scale(desc, recipe.inputPadY)};
}

[[nodiscard]] auto ValueEmpty(const SearchFieldDesc& desc) noexcept -> bool {
    if (desc.value != nullptr) {
        return desc.value->empty();
    }
    return desc.buffer == nullptr || desc.buffer[0] == '\0';
}

[[nodiscard]] auto DrawHint(dgui::Canvas& canvas, const SearchFieldDesc& desc,
                            const ResolvedSearchStyle& style) -> Result<void> {
    DUCT_TRY_ASSIGN(auto measured, canvas.MeasureText(style.font, desc.placeholder));
    return canvas.AddText(style.font,
                          {.x = desc.rect.min.x + Scale(desc, kHintInset),
                           .y = desc.rect.min.y + (desc.rect.Height() - measured.y) * 0.5F},
                          style.muted, desc.placeholder);
}

[[nodiscard]] auto DrawFocusLine(dgui::Canvas& canvas, const SearchFieldDesc& desc,
                                 dgui::Color accent) -> Result<void> {
    const float y =
        std::floor((desc.rect.max.y - Scale(desc, 2.0F)) / desc.scale.Value()) * desc.scale.Value();
    return canvas.AddLine({.x = desc.rect.min.x + Scale(desc, 3.0F), .y = y},
                          {.x = desc.rect.max.x - Scale(desc, 3.0F), .y = y}, accent,
                          desc.scale.Value());
}

} // namespace

auto SearchField(const dgui::Context& context, dgui::Canvas& canvas, const SearchFieldDesc& desc)
    -> Result<SearchFieldResult> {
    DUCT_TRY(ValidateDesc(desc));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<SearchFieldResult>::Err(
            ErrorCode::InvalidData, "SearchField requires a canvas from the active DGUI frame",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto style, ResolveStyle(context, desc));
    const SearchRecipe recipe = RecipeFor(desc.kind);
    DUCT_TRY(DrawChrome(canvas, desc, recipe, style));

    const dgui::Rect icon = IconRect(desc, recipe);
    if (recipe.filledChrome) {
        DUCT_TRY(canvas.AddIcon(recipe.icon, icon.min, icon.max, style.muted));
    }

    auto input = InputRect(desc, recipe);
    input.max.x -= desc.trailingWidth;
    const auto padding = InputPadding(desc, recipe, style, input);
    DUCT_TRY(dgui::SetCursorScreenPosition(context, input.min));
    DUCT_TRY_ASSIGN(
        auto inputStyle,
        dgui::StyleScope::Begin(context, {.preset = dgui::StylePreset::TransparentInput,
                                          .padding = padding,
                                          .firstColor = recipe.filledChrome ? style.overlay : 0,
                                          .secondColor = recipe.insetInput ? style.text : 0,
                                          .thirdColor = recipe.insetInput ? style.muted : 0}));
    const float width = desc.kind == SearchFieldKind::ProjectManager
                            ? desc.rect.Width() - Scale(desc, 50.0F)
                            : input.Width();
    const std::string_view nativePlaceholder =
        recipe.nativePlaceholder ? desc.placeholder : std::string_view{};
    Result<dgui::TextInputResult> drawn =
        UsesStringValue(desc.kind) ? dgui::TextInput(context, {.id = desc.id,
                                                               .placeholder = nativePlaceholder,
                                                               .value = desc.value,
                                                               .font = desc.font,
                                                               .width = width,
                                                               .focus = desc.focus})
                                   : dgui::TextInput(context, {.id = desc.id,
                                                               .placeholder = nativePlaceholder,
                                                               .buffer = desc.buffer,
                                                               .bufferSize = desc.bufferSize,
                                                               .font = desc.font,
                                                               .width = width});
    if (drawn.IsErr()) {
        return Result<SearchFieldResult>::Err(std::move(drawn).TakeError());
    }
    DUCT_TRY(inputStyle.End());
    const auto interaction = drawn.Unwrap();
    if (recipe.canvasHint && ValueEmpty(desc) && !interaction.focused) {
        DUCT_TRY(DrawHint(canvas, desc, style));
    }
    if (!recipe.filledChrome) {
        DUCT_TRY(canvas.AddIcon(recipe.icon, icon.min, icon.max, style.muted));
    }
    if (desc.kind == SearchFieldKind::ModalHeader && interaction.focused)
        DUCT_TRY(canvas.AddRect(desc.rect.min, desc.rect.max, style.accent,
                                Scale(desc, recipe.rounding), 1.0F));
    if (recipe.focusLine && interaction.focused) {
        DUCT_TRY(DrawFocusLine(canvas, desc, style.accent));
    }
    return Result<SearchFieldResult>::Ok({.input = interaction});
}

} // namespace duct::editor_widgets
