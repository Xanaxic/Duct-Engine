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
#include <variant>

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
    ui_theme::UiFontBinding font{};
    dgui::DguiColor inset = 0;
    dgui::DguiColor search = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor muted = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor overlay = 0;
};

[[nodiscard]] auto Scale(const DuctSearchFieldDesc& desc, float value) noexcept -> float {
    return value * desc.scale;
}

[[nodiscard]] auto RecipeFor(DuctSearchFieldKind kind) noexcept -> SearchRecipe {
    switch (kind) {
    case DuctSearchFieldKind::Hierarchy:
        return {
            .canvasHint = true,
            .iconSize = kHierarchyIconSize,
            .iconOriginX = 5.0F,
            .iconOriginY = 4.0F,
            .inputPadY = kHierarchyPadY,
        };
    case DuctSearchFieldKind::AssetBrowser:
        return {
            .canvasHint = true,
            .focusLine = true,
            .inputPadY = kAssetPadY,
        };
    case DuctSearchFieldKind::WorkTray:
        return {
            .insetInput = true,
            .nativePlaceholder = true,
            .inputPadX = 4.0F,
        };
    case DuctSearchFieldKind::ProjectManager:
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

[[nodiscard]] auto UsesDynamicValue(DuctSearchFieldKind kind) noexcept -> bool {
    return kind != DuctSearchFieldKind::ProjectManager;
}

[[nodiscard]] auto ValidateDesc(const DuctSearchFieldDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctSearchField requires a stable control id",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctSearchField requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind != DuctSearchFieldKind::Hierarchy &&
        desc.kind != DuctSearchFieldKind::AssetBrowser &&
        desc.kind != DuctSearchFieldKind::WorkTray &&
        desc.kind != DuctSearchFieldKind::ProjectManager) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctSearchField kind is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (desc.placeholder.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctSearchField requires a placeholder",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale) || desc.scale <= 0.0F || desc.scale > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctSearchField requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    if (UsesDynamicValue(desc.kind)) {
        if (desc.value == nullptr || desc.buffer != nullptr || desc.bufferSize != 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DuctSearchField requires owned string storage",
                                     ErrorSubsystem::Editor);
        }
    } else if (desc.buffer == nullptr || desc.bufferSize == 0 || desc.value != nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctSearchField requires a writable buffer",
                                 ErrorSubsystem::Editor);
    }
    if (const auto* role = std::get_if<ui_theme::UiFontRole>(&desc.font)) {
        if (static_cast<std::size_t>(*role) >= ui_theme::kUiFontRoleCount) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DuctSearchField font role is out of range",
                                     ErrorSubsystem::Editor);
        }
    } else if (const auto* binding = std::get_if<ui_theme::UiFontBinding>(&desc.font)) {
        if (!binding->handle.IsValid() || !std::isfinite(binding->sizePx) ||
            binding->sizePx <= 0.0F) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DuctSearchField font binding is invalid",
                                     ErrorSubsystem::Editor);
        }
    } else {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctSearchField font source is invalid",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveColor(const ui_theme::UiThemeRuntimeStore& theme,
                                ui_theme::UiColorRole role) -> Result<dgui::DguiColor> {
    DUCT_TRY_ASSIGN(auto color, ui_theme::TryColor(theme, role));
    return Result<dgui::DguiColor>::Ok(dgui::PackColor(color));
}

[[nodiscard]] auto ResolveFont(const dgui::DguiContext& context,
                               const dgui::DguiTextInputFontSource& source)
    -> Result<ui_theme::UiFontBinding> {
    if (const auto* role = std::get_if<ui_theme::UiFontRole>(&source)) {
        return ui_theme::TryFont(*context.Ui()->theme, *role);
    }
    return Result<ui_theme::UiFontBinding>::Ok(*std::get_if<ui_theme::UiFontBinding>(&source));
}

[[nodiscard]] auto ResolveStyle(const dgui::DguiContext& context, const DuctSearchFieldDesc& desc)
    -> Result<ResolvedSearchStyle> {
    DUCT_TRY(detail::ValidateContext(context, "DuctSearchField"));
    if (context.Ui()->theme == nullptr || context.Ui()->theme->Current() == nullptr) {
        return Result<ResolvedSearchStyle>::Err(ErrorCode::InvalidData,
                                                "DuctSearchField requires an active theme",
                                                ErrorSubsystem::Editor);
    }
    const SearchRecipe recipe = RecipeFor(desc.kind);
    DUCT_TRY(detail::ValidateIconRole(context, recipe.icon, "DuctSearchField"));
    DUCT_TRY_ASSIGN(auto font, ResolveFont(context, desc.font));
    DUCT_TRY_ASSIGN(auto inset,
                    ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::SurfaceInset));
    DUCT_TRY_ASSIGN(auto search,
                    ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::SurfaceSearch));
    DUCT_TRY_ASSIGN(auto border, ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::Border));
    DUCT_TRY_ASSIGN(auto text,
                    ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto muted,
                    ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::TextDisabled));
    DUCT_TRY_ASSIGN(auto accent, ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::Accent));
    DUCT_TRY_ASSIGN(auto overlay,
                    ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::OverlayTransparent));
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

[[nodiscard]] auto DrawChrome(dgui::DguiCanvas& canvas, const DuctSearchFieldDesc& desc,
                              const SearchRecipe& recipe, const ResolvedSearchStyle& style)
    -> Result<void> {
    const float rounding = Scale(desc, recipe.rounding);
    const auto fill = recipe.filledChrome ? style.search : style.inset;
    DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, fill, rounding));
    const auto stroke =
        recipe.filledChrome ? style.border : dgui::WithAlpha(style.border, kBorderAlpha);
    return canvas.AddRect(desc.rect.min, desc.rect.max, stroke, rounding, desc.scale);
}

[[nodiscard]] auto IconRect(const DuctSearchFieldDesc& desc, const SearchRecipe& recipe) noexcept
    -> dgui::DguiRect {
    const float iconSize = Scale(desc, recipe.iconSize);
    const dgui::DguiVec2 min{
        .x = desc.rect.min.x + Scale(desc, recipe.iconOriginX),
        .y = recipe.iconVerticallyCentered
                 ? desc.rect.min.y + (desc.rect.Height() - iconSize) * 0.5F
                 : desc.rect.min.y + Scale(desc, recipe.iconOriginY),
    };
    return {.min = min, .max = {.x = min.x + iconSize, .y = min.y + iconSize}};
}

[[nodiscard]] auto InputRect(const DuctSearchFieldDesc& desc, const SearchRecipe& recipe) noexcept
    -> dgui::DguiRect {
    if (recipe.insetInput) {
        return {.min = {.x = desc.rect.min.x + Scale(desc, 22.0F),
                        .y = desc.rect.min.y + Scale(desc, 1.0F)},
                .max = {.x = desc.rect.min.x + desc.rect.Width() - Scale(desc, 25.0F),
                        .y = desc.rect.max.y - Scale(desc, 2.0F)}};
    }
    if (recipe.filledChrome) {
        return {.min = {.x = desc.rect.min.x + Scale(desc, 42.0F), .y = desc.rect.min.y},
                .max = desc.rect.max};
    }
    return desc.rect;
}

[[nodiscard]] auto InputPadding(const DuctSearchFieldDesc& desc, const SearchRecipe& recipe,
                                const ResolvedSearchStyle& style, dgui::DguiRect input) noexcept
    -> dgui::DguiVec2 {
    if (recipe.filledChrome) {
        return {.x = 0.0F, .y = std::max(0.0F, (desc.rect.Height() - style.font.sizePx) * 0.5F)};
    }
    if (recipe.insetInput) {
        return {.x = Scale(desc, recipe.inputPadX),
                .y = std::max(0.0F, std::floor((input.Height() - Scale(desc, kHintSize)) * 0.5F))};
    }
    return {.x = Scale(desc, recipe.inputPadX), .y = Scale(desc, recipe.inputPadY)};
}

[[nodiscard]] auto ValueEmpty(const DuctSearchFieldDesc& desc) noexcept -> bool {
    if (desc.value != nullptr) {
        return desc.value->empty();
    }
    return desc.buffer == nullptr || desc.buffer[0] == '\0';
}

[[nodiscard]] auto DrawHint(dgui::DguiCanvas& canvas, const DuctSearchFieldDesc& desc,
                            const ResolvedSearchStyle& style) -> Result<void> {
    const float size = Scale(desc, kHintSize);
    DUCT_TRY_ASSIGN(auto measured, canvas.MeasureText(style.font, size, desc.placeholder));
    return canvas.AddText(style.font, size,
                          {.x = desc.rect.min.x + Scale(desc, kHintInset),
                           .y = desc.rect.min.y + (desc.rect.Height() - measured.y) * 0.5F},
                          style.muted, desc.placeholder);
}

[[nodiscard]] auto DrawFocusLine(dgui::DguiCanvas& canvas, const DuctSearchFieldDesc& desc,
                                 dgui::DguiColor accent) -> Result<void> {
    const float y = std::floor((desc.rect.max.y - Scale(desc, 2.0F)) / desc.scale) * desc.scale;
    return canvas.AddLine({.x = desc.rect.min.x + Scale(desc, 3.0F), .y = y},
                          {.x = desc.rect.max.x - Scale(desc, 3.0F), .y = y}, accent, desc.scale);
}

} // namespace

auto DuctSearchField(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                     const DuctSearchFieldDesc& desc) -> Result<DuctSearchFieldResult> {
    DUCT_TRY(ValidateDesc(desc));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<DuctSearchFieldResult>::Err(
            ErrorCode::InvalidData, "DuctSearchField requires a canvas from the active DGUI frame",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto style, ResolveStyle(context, desc));
    const SearchRecipe recipe = RecipeFor(desc.kind);
    DUCT_TRY(DrawChrome(canvas, desc, recipe, style));

    const dgui::DguiRect icon = IconRect(desc, recipe);
    if (recipe.filledChrome) {
        DUCT_TRY(canvas.AddIcon(recipe.icon, icon.min, icon.max, style.muted));
    }

    const dgui::DguiRect input = InputRect(desc, recipe);
    const auto padding = InputPadding(desc, recipe, style, input);
    DUCT_TRY(dgui::SetCursorScreenPosition(context, input.min));
    DUCT_TRY_ASSIGN(
        auto inputStyle,
        dgui::DguiStyleScope::Begin(context, {.preset = dgui::DguiStylePreset::TransparentInput,
                                              .padding = padding,
                                              .firstColor = recipe.filledChrome ? style.overlay : 0,
                                              .secondColor = recipe.insetInput ? style.text : 0,
                                              .thirdColor = recipe.insetInput ? style.muted : 0}));
    const float width =
        recipe.filledChrome ? desc.rect.Width() - Scale(desc, 50.0F) : input.Width();
    const std::string_view nativePlaceholder =
        recipe.nativePlaceholder ? desc.placeholder : std::string_view{};
    Result<dgui::DguiTextInputResult> drawn =
        UsesDynamicValue(desc.kind) ? dgui::TextInput(context, {.id = desc.id,
                                                                .placeholder = nativePlaceholder,
                                                                .value = desc.value,
                                                                .font = desc.font,
                                                                .width = width})
                                    : dgui::TextInput(context, {.id = desc.id,
                                                                .placeholder = nativePlaceholder,
                                                                .buffer = desc.buffer,
                                                                .bufferSize = desc.bufferSize,
                                                                .font = desc.font,
                                                                .width = width});
    if (drawn.IsErr()) {
        return Result<DuctSearchFieldResult>::Err(std::move(drawn).TakeError());
    }
    DUCT_TRY(inputStyle.End());
    const auto interaction = drawn.Unwrap();
    if (recipe.canvasHint && ValueEmpty(desc) && !interaction.focused) {
        DUCT_TRY(DrawHint(canvas, desc, style));
    }
    if (!recipe.filledChrome) {
        DUCT_TRY(canvas.AddIcon(recipe.icon, icon.min, icon.max, style.muted));
    }
    if (recipe.focusLine && interaction.focused) {
        DUCT_TRY(DrawFocusLine(canvas, desc, style.accent));
    }
    return Result<DuctSearchFieldResult>::Ok({.input = interaction});
}

} // namespace duct::editor_widgets
