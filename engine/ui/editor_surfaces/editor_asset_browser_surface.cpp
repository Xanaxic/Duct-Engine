#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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
    bool active = false;
    bool clicked = false;
};

struct DrawContext {
    dgui::DguiCanvas& canvas;
    const dgui::DguiContext& dguiContext;
    const EditorAssetBrowserDesc& desc;
    EditorAssetBrowserResult result;
    float scale = 1.0F;
};

constexpr float kToolbarHeight = 29.0F;
constexpr float kFontBody = 11.0F;
constexpr float kFontAnnotation = 10.0F;
constexpr float kScrollbarWidth = 11.0F;

[[nodiscard]] auto Min(const Rect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x, .y = rect.y};
}

[[nodiscard]] auto Max(const Rect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x + rect.width, .y = rect.y + rect.height};
}

[[nodiscard]] auto ToRect(const dgui::DguiRect& rect) noexcept -> Rect {
    return {.x = rect.min.x, .y = rect.min.y, .width = rect.Width(), .height = rect.Height()};
}

[[nodiscard]] auto ToDguiRect(const Rect& rect) noexcept -> dgui::DguiRect {
    return {.min = Min(rect), .max = Max(rect)};
}

[[nodiscard]] auto WithAlpha(dgui::DguiColor color, std::uint8_t alpha) noexcept
    -> dgui::DguiColor {
    return (color & 0x00FFFFFFU) | (static_cast<dgui::DguiColor>(alpha) << 24U);
}

[[nodiscard]] auto Scaled(const DrawContext& context, float value) noexcept -> float {
    return value * context.scale;
}

[[nodiscard]] auto ScaledPointAlong(const DrawContext& context, float origin, float extent,
                                    float fraction) noexcept -> float {
    return Scaled(context, origin / context.scale + (extent / context.scale) * fraction);
}

[[nodiscard]] auto Contains(const Rect& rect, dgui::DguiVec2 point) noexcept -> bool {
    return point.x >= rect.x && point.x < rect.x + rect.width && point.y >= rect.y &&
           point.y < rect.y + rect.height;
}

[[nodiscard]] auto Fill(DrawContext& context, const Rect& rect, dgui::DguiColor color,
                        float rounding = 0.0F) -> Result<void> {
    return context.canvas.AddRectFilled(Min(rect), Max(rect), color, rounding);
}

[[nodiscard]] auto Stroke(DrawContext& context, const Rect& rect, dgui::DguiColor color,
                          float rounding = 0.0F, float thickness = 1.0F) -> Result<void> {
    return context.canvas.AddRect(Min(rect), Max(rect), color, rounding, thickness);
}

[[nodiscard]] auto HorizontalLine(DrawContext& context, float x0, float x1, float y,
                                  dgui::DguiColor color, float thickness = 1.0F) -> Result<void> {
    const float alignedY = std::floor(y / context.scale) * context.scale;
    return context.canvas.AddLine({.x = x0, .y = alignedY}, {.x = x1, .y = alignedY}, color,
                                  Scaled(context, thickness));
}

[[nodiscard]] auto VerticalLine(DrawContext& context, float x, float y0, float y1,
                                dgui::DguiColor color, float thickness = 1.0F) -> Result<void> {
    const float alignedX = std::floor(x / context.scale) * context.scale;
    return context.canvas.AddLine({.x = alignedX, .y = y0}, {.x = alignedX, .y = y1}, color,
                                  Scaled(context, thickness));
}

[[nodiscard]] auto Measure(DrawContext& context, const ui_theme::UiFontBinding& font,
                           std::string_view text, float size) -> Result<dgui::DguiVec2> {
    return context.canvas.MeasureText(font, Scaled(context, size), text);
}

[[nodiscard]] auto Text(DrawContext& context, const ui_theme::UiFontBinding& font,
                        dgui::DguiVec2 position, std::string_view text, dgui::DguiColor color,
                        float size) -> Result<void> {
    const float framebufferScale = context.canvas.FramebufferScale();
    if (std::isfinite(framebufferScale) && framebufferScale > 0.0F) {
        position.x = std::round(position.x * framebufferScale) / framebufferScale;
        position.y = std::round(position.y * framebufferScale) / framebufferScale;
    }
    return context.canvas.AddText(font, Scaled(context, size), position, color, text);
}

[[nodiscard]] auto TextVerticalCenter(DrawContext& context, const ui_theme::UiFontBinding& font,
                                      const Rect& rect, std::string_view text,
                                      dgui::DguiColor color, float leftInset, float size)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto measured, Measure(context, font, text, size));
    return Text(
        context, font,
        {.x = rect.x + Scaled(context, leftInset), .y = rect.y + (rect.height - measured.y) * 0.5F},
        text, color, size);
}

[[nodiscard]] auto TextCentered(DrawContext& context, const ui_theme::UiFontBinding& font,
                                const Rect& rect, std::string_view text, dgui::DguiColor color,
                                float size) -> Result<void> {
    DUCT_TRY_ASSIGN(auto measured, Measure(context, font, text, size));
    return Text(context, font,
                {.x = rect.x + (rect.width - measured.x) * 0.5F,
                 .y = rect.y + (rect.height - measured.y) * 0.5F},
                text, color, size);
}

[[nodiscard]] auto Hit(DrawContext& context, std::string_view id, const Rect& rect,
                       bool disabled = false) -> Result<Interaction> {
    if (!context.desc.interactionEnabled || disabled) {
        return Result<Interaction>::Ok({});
    }
    DUCT_TRY_ASSIGN(auto hit,
                    context.canvas.HitTarget({.id = {.value = id}, .rect = ToDguiRect(rect)}));
    return Result<Interaction>::Ok(
        {.hovered = hit.hovered, .active = hit.active, .clicked = hit.pressed});
}

[[nodiscard]] auto Icon(DrawContext& context, ui_theme::EditorIconRole role, const Rect& rect,
                        dgui::DguiColor tint) -> Result<void> {
    return context.canvas.AddIcon(role, Min(rect), Max(rect), tint);
}

[[nodiscard]] auto IsValidFont(const ui_theme::UiFontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

[[nodiscard]] auto IsFinitePoint(dgui::DguiVec2 point) noexcept -> bool {
    return std::isfinite(point.x) && std::isfinite(point.y);
}

[[nodiscard]] auto CurrentFolderIndex(const EditorAssetBrowserModel& model) -> Result<std::size_t> {
    const auto found = std::find_if(model.folders.begin(), model.folders.end(), [&](const auto& f) {
        return f.stableId == model.currentFolderId;
    });
    if (found == model.folders.end()) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        "Asset browser current folder is missing",
                                        ErrorSubsystem::Editor);
    }
    return Result<std::size_t>::Ok(
        static_cast<std::size_t>(std::distance(model.folders.begin(), found)));
}

[[nodiscard]] auto DrawInsetSurface(DrawContext& context, const Rect& rect) -> Result<void> {
    DUCT_TRY(Fill(context, rect, context.desc.style.inset, Scaled(context, 2.0F)));
    return Stroke(context, rect, WithAlpha(context.desc.style.border, 96), Scaled(context, 2.0F),
                  Scaled(context, 1.0F));
}

[[nodiscard]] auto DrawRecessedDivider(DrawContext& context, float x, float y0, float y1)
    -> Result<void> {
    constexpr std::array kSrgbProfile{-2, -8, 6, 2};
    for (std::size_t index = 0; index < kSrgbProfile.size(); ++index) {
        const float bandX = std::floor(x) + static_cast<float>(index) - 1.0F;
        const auto tone =
            dgui::MakeSrgbDeltaOverlay(context.desc.style.raised, kSrgbProfile[index]);
        DUCT_TRY(
            Fill(context, {bandX, std::floor(y0), 1.0F, std::ceil(y1) - std::floor(y0)}, tone));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawCommandButton(DrawContext& context, std::string_view id, const Rect& rect,
                                     ui_theme::EditorIconRole role, std::string_view label,
                                     bool persistentSurface, bool enabled = true) -> Result<bool> {
    DUCT_TRY_ASSIGN(auto interaction, Hit(context, id, rect, !enabled));
    if (persistentSurface) {
        const auto fill = interaction.active ? context.desc.style.surfaceSelected
                                             : (interaction.hovered ? context.desc.style.raisedHover
                                                                    : context.desc.style.raised);
        DUCT_TRY(Fill(context, rect, fill, Scaled(context, 2.0F)));
    } else if (interaction.hovered || interaction.active) {
        DUCT_TRY(Fill(context, rect,
                      interaction.active ? context.desc.style.surfaceSelected
                                         : context.desc.style.raisedHover,
                      Scaled(context, 1.5F)));
    }
    const float iconSize =
        Scaled(context, role == ui_theme::EditorIconRole::EditorAssetAdd ? 17.0F : 15.0F);
    DUCT_TRY(Icon(context, role,
                  {rect.x + Scaled(context, 7.0F), rect.y + (rect.height - iconSize) * 0.5F,
                   iconSize, iconSize},
                  !enabled ? WithAlpha(context.desc.style.textMuted, 96)
                           : (role == ui_theme::EditorIconRole::EditorAssetAdd
                                  ? context.desc.style.accentHigh
                                  : (interaction.hovered ? context.desc.style.text
                                                         : context.desc.style.textSecondary))));
    DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, rect, label,
                                !enabled ? WithAlpha(context.desc.style.textMuted, 96)
                                         : (interaction.hovered ? context.desc.style.text
                                                                : context.desc.style.textSecondary),
                                27.0F, kFontBody));
    return Result<bool>::Ok(interaction.clicked);
}

[[nodiscard]] auto DrawNavigationButton(DrawContext& context, std::string_view id, const Rect& rect,
                                        ui_theme::EditorIconRole role, bool enabled)
    -> Result<bool> {
    DUCT_TRY_ASSIGN(auto interaction, Hit(context, id, rect, !enabled));
    if (enabled && (interaction.hovered || interaction.active)) {
        DUCT_TRY(Fill(context, rect,
                      interaction.active ? context.desc.style.surfaceSelected
                                         : context.desc.style.raisedHover,
                      Scaled(context, 1.5F)));
    }
    const float iconSize = Scaled(context, 14.0F);
    DUCT_TRY(Icon(
        context, role,
        {rect.x + (rect.width - iconSize) * 0.5F, rect.y + (rect.height - iconSize) * 0.5F,
         iconSize, iconSize},
        enabled ? (interaction.hovered ? context.desc.style.text : context.desc.style.textSecondary)
                : context.desc.style.textMuted));
    return Result<bool>::Ok(enabled && interaction.clicked);
}

[[nodiscard]] auto DrawLabeledControl(DrawContext& context, std::string_view id, const Rect& rect,
                                      std::string_view label, bool active = false,
                                      bool dropDown = false) -> Result<bool> {
    DUCT_TRY_ASSIGN(auto interaction, Hit(context, id, rect));
    const auto fill = active ? context.desc.style.surfaceSelected
                             : (interaction.hovered ? context.desc.style.raisedHover
                                                    : context.desc.style.control);
    DUCT_TRY(Fill(context, rect, fill, Scaled(context, 2.0F)));
    DUCT_TRY(Stroke(context, rect, WithAlpha(context.desc.style.border, 72), Scaled(context, 2.0F),
                    context.scale));
    if (active) {
        DUCT_TRY(HorizontalLine(
            context, rect.x + Scaled(context, 3.0F), rect.x + rect.width - Scaled(context, 3.0F),
            rect.y + rect.height - Scaled(context, 2.0F), context.desc.style.accent, 2.0F));
    }
    const auto textColor =
        active || interaction.hovered ? context.desc.style.text : context.desc.style.textSecondary;
    if (dropDown) {
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, rect, label, textColor, 7.0F,
                                    kFontBody));
        DUCT_TRY(
            Icon(context, ui_theme::EditorIconRole::EditorChevronDown,
                 {rect.x + rect.width - Scaled(context, 15.0F), rect.y + Scaled(context, 7.0F),
                  Scaled(context, 10.0F), Scaled(context, 10.0F)},
                 interaction.hovered ? context.desc.style.text : context.desc.style.textMuted));
    } else {
        DUCT_TRY(TextCentered(context, context.desc.fonts.body, rect, label, textColor, kFontBody));
    }
    return Result<bool>::Ok(interaction.clicked);
}

[[nodiscard]] auto DrawIconToggle(DrawContext& context, std::string_view id, const Rect& rect,
                                  ui_theme::EditorIconRole role, bool active, bool enabled = true)
    -> Result<bool> {
    DUCT_TRY_ASSIGN(auto interaction, Hit(context, id, rect, !enabled));
    const auto fill = active ? context.desc.style.surfaceSelected
                             : (interaction.hovered ? context.desc.style.raisedHover
                                                    : context.desc.style.control);
    if (active || interaction.hovered || interaction.active) {
        DUCT_TRY(Fill(context, rect, fill, Scaled(context, 2.0F)));
    }
    if (active) {
        DUCT_TRY(HorizontalLine(
            context, rect.x + Scaled(context, 3.0F), rect.x + rect.width - Scaled(context, 3.0F),
            rect.y + rect.height - Scaled(context, 2.0F), context.desc.style.accent, 2.0F));
    }
    DUCT_TRY(Icon(context, role,
                  {rect.x + Scaled(context, 6.0F), rect.y + Scaled(context, 6.0F),
                   rect.width - Scaled(context, 12.0F), rect.height - Scaled(context, 12.0F)},
                  !enabled ? WithAlpha(context.desc.style.textMuted, 96)
                           : (active || interaction.hovered ? context.desc.style.text
                                                            : context.desc.style.textSecondary)));
    return Result<bool>::Ok(interaction.clicked);
}

[[nodiscard]] auto DrawThumbnailSlider(DrawContext& context, const Rect& rect) -> Result<void> {
    DUCT_TRY_ASSIGN(auto interaction, Hit(context, "editor.asset_browser.thumbnail_size", rect));
    const float trackX0 = rect.x + Scaled(context, 10.0F);
    const float trackX1 = rect.x + rect.width - Scaled(context, 10.0F);
    const float trackY = rect.y + rect.height * 0.5F;
    const auto value = static_cast<std::size_t>(context.desc.model.thumbnailSize);
    const float fraction = static_cast<float>(value) / 2.0F;
    const float thumbX = trackX0 + (trackX1 - trackX0) * fraction;
    DUCT_TRY(HorizontalLine(context, trackX0, trackX1, trackY,
                            WithAlpha(context.desc.style.borderStrong, 190), 2.0F));
    DUCT_TRY(HorizontalLine(context, trackX0, thumbX, trackY, context.desc.style.accent, 2.0F));
    DUCT_TRY(context.canvas.AddCircleFilled(
        {.x = thumbX, .y = trackY}, Scaled(context, interaction.hovered ? 4.0F : 3.5F),
        interaction.active ? context.desc.style.accentHigh : context.desc.style.accent, 16));
    if (interaction.clicked || interaction.active) {
        const float mouseFraction = std::clamp((context.desc.input.pointerPosition.x - trackX0) /
                                                   std::max(context.scale, trackX1 - trackX0),
                                               0.0F, 1.0F);
        const auto next = static_cast<EditorAssetBrowserThumbnailSize>(
            static_cast<std::size_t>(std::lround(mouseFraction * 2.0F)));
        if (next != context.desc.model.thumbnailSize) {
            context.result.intents.emplace_back(
                EditorSetAssetBrowserThumbnailSizeIntent{.thumbnailSize = next});
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawVerticalScrollbar(DrawContext& context, std::string_view id,
                                         const Rect& gutter, float viewportHeight,
                                         float contentHeight, float currentOffset, bool source)
    -> Result<void> {
    DUCT_TRY(Fill(context, gutter, context.desc.style.inset));
    DUCT_TRY(VerticalLine(context, gutter.x, gutter.y, gutter.y + gutter.height,
                          WithAlpha(context.desc.style.divider, 150)));
    const float maxScroll = std::max(0.0F, contentHeight - viewportHeight);
    if (maxScroll <= 0.0F) {
        return Result<void>::Ok();
    }
    const float offset = std::clamp(currentOffset, 0.0F, maxScroll);
    const float thumbHeight =
        std::max(Scaled(context, 24.0F),
                 gutter.height * viewportHeight / std::max(contentHeight, context.scale));
    const float travel = std::max(0.0F, gutter.height - thumbHeight);
    const float thumbY = gutter.y + travel * (offset / maxScroll);
    const Rect thumb{gutter.x + Scaled(context, 2.0F), thumbY, gutter.width - Scaled(context, 4.0F),
                     thumbHeight};
    const std::string thumbId = std::string(id) + ".thumb";
    DUCT_TRY_ASSIGN(auto interaction, Hit(context, thumbId, thumb));
    if (interaction.active && travel > 0.0F) {
        const float next = std::clamp(
            offset + context.desc.input.pointerDelta.y * maxScroll / travel, 0.0F, maxScroll);
        if (source) {
            context.result.intents.emplace_back(
                EditorSetAssetBrowserSourceScrollIntent{.offset = next / context.scale});
        } else {
            context.result.intents.emplace_back(
                EditorSetAssetBrowserContentScrollIntent{.offset = next / context.scale});
        }
    }
    return Fill(context, thumb,
                interaction.hovered ? context.desc.style.borderStrong : context.desc.style.border,
                Scaled(context, 3.0F));
}

[[nodiscard]] auto DrawSearch(DrawContext& context, const Rect& search) -> Result<void> {
    DUCT_TRY(DrawInsetSurface(context, search));
    DUCT_TRY(dgui::SetCursorScreenPosition(context.dguiContext, Min(search)));
    DUCT_TRY_ASSIGN(
        auto inputStyle,
        dgui::DguiStyleScope::Begin(context.dguiContext,
                                    {.preset = dgui::DguiStylePreset::TransparentInput,
                                     .padding = {.x = Scaled(context, 24.0F),
                                                 .y = Scaled(context, (24.0F - kFontBody) * 0.5F)},
                                     .firstColor = 0}));
    std::string searchValue{context.desc.model.search};
    auto input =
        dgui::TextInput(context.dguiContext, {.id = {.value = "editor.asset_browser.search"},
                                              .value = &searchValue,
                                              .font = context.desc.fonts.body,
                                              .width = search.width});
    if (input.IsErr()) {
        return Result<void>::Err(std::move(input).TakeError());
    }
    DUCT_TRY(inputStyle.End());
    if (context.desc.interactionEnabled && input.Unwrap().edited &&
        searchValue != context.desc.model.search) {
        context.result.intents.emplace_back(
            EditorSetAssetBrowserSearchIntent{.search = std::move(searchValue)});
    }
    if (context.desc.model.search.empty() && !input.Unwrap().focused) {
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, search, "Search assets...",
                                    context.desc.style.textMuted, 24.0F, kFontBody));
    }
    DUCT_TRY(Icon(context, ui_theme::EditorIconRole::EditorSearch,
                  {search.x + Scaled(context, 6.0F), search.y + Scaled(context, 6.0F),
                   Scaled(context, 12.0F), Scaled(context, 12.0F)},
                  context.desc.style.textMuted));
    if (input.Unwrap().focused) {
        DUCT_TRY(HorizontalLine(context, search.x + Scaled(context, 3.0F),
                                search.x + search.width - Scaled(context, 3.0F),
                                search.y + search.height - Scaled(context, 2.0F),
                                context.desc.style.accent));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawToolbar(DrawContext& context, const Rect& toolbar) -> Result<void> {
    DUCT_TRY(Fill(context, toolbar, context.desc.style.raised));
    DUCT_TRY_ASSIGN(auto controls,
                    ComputeEditorAssetBrowserToolbarLayout(
                        ToDguiRect(toolbar),
                        context.desc.model.filter != EditorAssetBrowserFilter::All, context.scale));
    const float buttonHeight = Scaled(context, 24.0F);
    const float y = toolbar.y + Scaled(context, 3.0F);
    float x = toolbar.x + Scaled(context, 6.0F);
    const bool addOpen = context.desc.uiState.openMenu == EditorAssetBrowserMenu::Add;
    const bool addEnabled = context.desc.capabilities.createFolder ||
                            context.desc.capabilities.createMaterial ||
                            context.desc.capabilities.createPrefab;
    Result<bool> add =
        controls.compact
            ? DrawIconToggle(context, "editor.asset_browser.add",
                             {x, y, Scaled(context, 28.0F), buttonHeight},
                             ui_theme::EditorIconRole::EditorAssetAdd, addOpen, addEnabled)
            : DrawCommandButton(context, "editor.asset_browser.add",
                                {x, y, Scaled(context, 57.0F), buttonHeight},
                                ui_theme::EditorIconRole::EditorAssetAdd, "Add", true, addEnabled);
    if (add.IsErr()) {
        return Result<void>::Err(std::move(add).TakeError());
    }
    if (add.Unwrap()) {
        context.result.intents.emplace_back(EditorSetAssetBrowserOpenMenuIntent{
            .menu = addOpen ? EditorAssetBrowserMenu::None : EditorAssetBrowserMenu::Add});
    }
    x += Scaled(context, controls.compact ? 32.0F : 61.0F);
    Result<bool> import =
        controls.compact ? DrawIconToggle(context, "editor.asset_browser.import",
                                          {x, y, Scaled(context, 28.0F), buttonHeight},
                                          ui_theme::EditorIconRole::EditorAssetImport, false,
                                          context.desc.capabilities.importAssets)
                         : DrawCommandButton(context, "editor.asset_browser.import",
                                             {x, y, Scaled(context, 68.0F), buttonHeight},
                                             ui_theme::EditorIconRole::EditorAssetImport, "Import",
                                             false, context.desc.capabilities.importAssets);
    if (import.IsErr()) {
        return Result<void>::Err(std::move(import).TakeError());
    }
    if (import.Unwrap()) {
        context.result.intents.emplace_back(
            EditorRequestAssetBrowserActionIntent{.action = EditorAssetBrowserAction::Import});
        context.result.intents.emplace_back(
            EditorSetAssetBrowserOpenMenuIntent{.menu = EditorAssetBrowserMenu::None});
    }
    x += Scaled(context, controls.compact ? 36.0F : 77.0F);
    DUCT_TRY(DrawRecessedDivider(context, x, y + Scaled(context, 3.0F),
                                 y + buttonHeight - Scaled(context, 3.0F)));
    x += Scaled(context, 8.0F);

    DUCT_TRY_ASSIGN(auto back, DrawNavigationButton(context, "editor.asset_browser.back",
                                                    {x, y, Scaled(context, 24.0F), buttonHeight},
                                                    ui_theme::EditorIconRole::EditorHistoryBack,
                                                    context.desc.model.canNavigateBack));
    if (back) {
        context.result.intents.emplace_back(EditorNavigateAssetBrowserBackIntent{});
    }
    x += Scaled(context, 26.0F);
    DUCT_TRY_ASSIGN(auto forward,
                    DrawNavigationButton(context, "editor.asset_browser.forward",
                                         {x, y, Scaled(context, 24.0F), buttonHeight},
                                         ui_theme::EditorIconRole::EditorHistoryForward,
                                         context.desc.model.canNavigateForward));
    if (forward) {
        context.result.intents.emplace_back(EditorNavigateAssetBrowserForwardIntent{});
    }
    x += Scaled(context, 26.0F);
    DUCT_TRY_ASSIGN(auto currentFolder, CurrentFolderIndex(context.desc.model));
    const auto parent = context.desc.model.folders[currentFolder].parentIndex;
    const bool canNavigateUp = parent != kEditorAssetBrowserNoFolder;
    DUCT_TRY_ASSIGN(auto up,
                    DrawNavigationButton(context, "editor.asset_browser.up",
                                         {x, y, Scaled(context, 24.0F), buttonHeight},
                                         ui_theme::EditorIconRole::EditorFolderUp, canNavigateUp));
    if (up && canNavigateUp) {
        context.result.intents.emplace_back(EditorNavigateAssetBrowserFolderIntent{
            .stableId = std::string(context.desc.model.folders[parent].stableId)});
    }
    x += Scaled(context, 32.0F);

    if (!controls.compact) {
        std::vector<std::size_t> breadcrumb;
        for (std::size_t folder = currentFolder; folder != kEditorAssetBrowserNoFolder;
             folder = context.desc.model.folders[folder].parentIndex) {
            breadcrumb.push_back(folder);
        }
        for (auto iterator = breadcrumb.rbegin(); iterator != breadcrumb.rend(); ++iterator) {
            const auto folder = *iterator;
            const auto label = context.desc.model.folders[folder].label;
            DUCT_TRY_ASSIGN(auto labelSize,
                            Measure(context, context.desc.fonts.body, label, kFontBody));
            const Rect segment{x, y, labelSize.x + Scaled(context, 8.0F), buttonHeight};
            const std::string id = "editor.asset_browser.breadcrumb." +
                                   std::string(context.desc.model.folders[folder].stableId);
            DUCT_TRY_ASSIGN(auto interaction, Hit(context, id, segment));
            if (interaction.clicked) {
                context.result.intents.emplace_back(EditorNavigateAssetBrowserFolderIntent{
                    .stableId = std::string(context.desc.model.folders[folder].stableId)});
            }
            DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, segment, label,
                                        folder == currentFolder ? context.desc.style.text
                                                                : context.desc.style.textSecondary,
                                        4.0F, kFontBody));
            x += segment.width;
            if (iterator + 1 != breadcrumb.rend()) {
                DUCT_TRY(Icon(
                    context, ui_theme::EditorIconRole::EditorBreadcrumbRight,
                    {x, y + Scaled(context, 7.0F), Scaled(context, 10.0F), Scaled(context, 10.0F)},
                    context.desc.style.textMuted));
                x += Scaled(context, 12.0F);
            }
        }
    }

    DUCT_TRY(DrawSearch(context, ToRect(controls.search)));
    constexpr std::array<std::string_view, 5> kFilterLabels{"Filter", "Mesh", "Prefab", "Material",
                                                            "Texture"};
    const bool filterActive = context.desc.model.filter != EditorAssetBrowserFilter::All;
    Result<bool> filter =
        controls.compact
            ? DrawIconToggle(context, "editor.asset_browser.filter", ToRect(controls.filter),
                             ui_theme::EditorIconRole::EditorAssetFilter, filterActive)
            : DrawLabeledControl(context, "editor.asset_browser.filter", ToRect(controls.filter),
                                 kFilterLabels[static_cast<std::size_t>(context.desc.model.filter)],
                                 filterActive, true);
    if (filter.IsErr()) {
        return Result<void>::Err(std::move(filter).TakeError());
    }
    if (filter.Unwrap()) {
        context.result.intents.emplace_back(EditorSetAssetBrowserOpenMenuIntent{
            .menu = context.desc.uiState.openMenu == EditorAssetBrowserMenu::Filter
                        ? EditorAssetBrowserMenu::None
                        : EditorAssetBrowserMenu::Filter});
    }
    if (filterActive && controls.filterClear.Width() > 0.0F) {
        DUCT_TRY_ASSIGN(auto clear, DrawLabeledControl(context, "editor.asset_browser.filter_clear",
                                                       ToRect(controls.filterClear), "x", true));
        if (clear) {
            context.result.intents.emplace_back(
                EditorSetAssetBrowserFilterIntent{.filter = EditorAssetBrowserFilter::All});
            context.result.intents.emplace_back(
                EditorSetAssetBrowserOpenMenuIntent{.menu = EditorAssetBrowserMenu::None});
        }
    }
    const std::string_view sortLabel =
        context.desc.model.sort == EditorAssetBrowserSort::Name ? "Sort: Name" : "Sort: Type";
    DUCT_TRY_ASSIGN(auto sort, DrawLabeledControl(context, "editor.asset_browser.sort",
                                                  ToRect(controls.sort), sortLabel, false, true));
    if (sort) {
        context.result.intents.emplace_back(EditorSetAssetBrowserOpenMenuIntent{
            .menu = context.desc.uiState.openMenu == EditorAssetBrowserMenu::Sort
                        ? EditorAssetBrowserMenu::None
                        : EditorAssetBrowserMenu::Sort});
    }
    DUCT_TRY_ASSIGN(
        auto grid, DrawIconToggle(context, "editor.asset_browser.grid", ToRect(controls.grid),
                                  ui_theme::EditorIconRole::EditorAssetTile,
                                  context.desc.model.viewMode == EditorAssetBrowserViewMode::Grid));
    if (grid && context.desc.model.viewMode != EditorAssetBrowserViewMode::Grid) {
        context.result.intents.emplace_back(
            EditorSetAssetBrowserViewModeIntent{.viewMode = EditorAssetBrowserViewMode::Grid});
    }
    DUCT_TRY_ASSIGN(
        auto list, DrawIconToggle(context, "editor.asset_browser.list", ToRect(controls.list),
                                  ui_theme::EditorIconRole::EditorAssetList,
                                  context.desc.model.viewMode == EditorAssetBrowserViewMode::List));
    if (list && context.desc.model.viewMode != EditorAssetBrowserViewMode::List) {
        context.result.intents.emplace_back(
            EditorSetAssetBrowserViewModeIntent{.viewMode = EditorAssetBrowserViewMode::List});
    }
    return DrawThumbnailSlider(context, ToRect(controls.size));
}

[[nodiscard]] auto DrawSourceTree(DrawContext& context, const Rect& tree,
                                  std::span<const std::size_t> visibleFolders) -> Result<void> {
    DUCT_TRY(Fill(context, tree, context.desc.style.browser));
    const Rect header{tree.x, tree.y, tree.width, Scaled(context, 25.0F)};
    DUCT_TRY_ASSIGN(auto headerInteraction,
                    Hit(context, "editor.asset_browser.sources.toggle", header));
    if (headerInteraction.clicked) {
        context.result.intents.emplace_back(EditorSetAssetBrowserSourcesOpenIntent{.open = false});
    }
    DUCT_TRY(Text(context, context.desc.fonts.annotation,
                  {.x = tree.x + Scaled(context, 9.0F), .y = tree.y + Scaled(context, 8.0F)},
                  "SOURCES", context.desc.style.textMuted, kFontAnnotation));
    DUCT_TRY(Icon(context, ui_theme::EditorIconRole::EditorChevronLeft,
                  {tree.x + tree.width - Scaled(context, 19.0F), tree.y + Scaled(context, 7.0F),
                   Scaled(context, 11.0F), Scaled(context, 11.0F)},
                  context.desc.style.textSecondary));

    const Rect viewport{tree.x, tree.y + Scaled(context, 25.0F), tree.width,
                        std::max(0.0F, tree.height - Scaled(context, 25.0F))};
    DUCT_TRY_ASSIGN(auto layout,
                    ComputeEditorAssetBrowserSourceLayout(tree.width, viewport.height,
                                                          visibleFolders.size(), context.scale));
    const float requestedScroll = context.desc.uiState.sourceScroll * context.scale;
    float scroll = std::clamp(requestedScroll, 0.0F, layout.maxScroll);
    if (context.desc.interactionEnabled && scroll != requestedScroll) {
        context.result.intents.emplace_back(
            EditorSetAssetBrowserSourceScrollIntent{.offset = scroll / context.scale});
    }
    if (context.desc.interactionEnabled && Contains(viewport, context.desc.input.pointerPosition) &&
        context.desc.input.scrollDelta.y != 0.0F) {
        const float next =
            std::clamp(scroll - context.desc.input.scrollDelta.y * Scaled(context, 28.0F), 0.0F,
                       layout.maxScroll);
        if (next != scroll) {
            context.result.intents.emplace_back(
                EditorSetAssetBrowserSourceScrollIntent{.offset = next / context.scale});
            scroll = next;
        }
    }

    DUCT_TRY_ASSIGN(auto clip,
                    context.canvas.BeginClipScope({.min = Min(viewport), .max = Max(viewport)}));
    const bool popupOpen = context.desc.uiState.openMenu != EditorAssetBrowserMenu::None;
    for (std::size_t visibleIndex = 0; visibleIndex < visibleFolders.size(); ++visibleIndex) {
        const std::size_t folderIndex = visibleFolders[visibleIndex];
        const auto& folder = context.desc.model.folders[folderIndex];
        const float rowY =
            viewport.y + static_cast<float>(visibleIndex) * Scaled(context, 29.0F) - scroll;
        const Rect row{tree.x + Scaled(context, 3.0F), rowY,
                       layout.rowWidth - Scaled(context, 6.0F), Scaled(context, 28.0F)};
        if (row.y + row.height < viewport.y || row.y > viewport.y + viewport.height) {
            continue;
        }
        const std::string rowId = "editor.asset_browser.source." + std::string(folder.stableId);
        DUCT_TRY_ASSIGN(auto interaction, Hit(context, rowId, row, popupOpen));
        const bool selected = folder.stableId == context.desc.model.currentFolderId;
        if (selected) {
            DUCT_TRY(Fill(context, row, context.desc.style.surfaceSelected, Scaled(context, 1.5F)));
            DUCT_TRY(Fill(context,
                          {row.x, row.y + Scaled(context, 2.0F), Scaled(context, 2.0F),
                           row.height - Scaled(context, 4.0F)},
                          context.desc.style.accent, context.scale));
        } else if (interaction.hovered) {
            DUCT_TRY(Fill(context, row, context.desc.style.raisedHover, Scaled(context, 1.5F)));
        }
        const float indent = Scaled(context, 7.0F + static_cast<float>(folder.depth) * 15.0F);
        bool chevronClicked = false;
        if (folder.expandable) {
            const Rect chevron{row.x + indent, row.y + Scaled(context, 8.5F),
                               Scaled(context, 11.0F), Scaled(context, 11.0F)};
            const std::string chevronId =
                "editor.asset_browser.source.chevron." + std::string(folder.stableId);
            DUCT_TRY_ASSIGN(auto chevronInteraction, Hit(context, chevronId, chevron, popupOpen));
            chevronClicked = chevronInteraction.clicked;
            if (chevronClicked) {
                context.result.intents.emplace_back(EditorSetAssetBrowserFolderExpandedIntent{
                    .stableId = std::string(folder.stableId), .expanded = !folder.expanded});
            }
            DUCT_TRY(Icon(context,
                          folder.expanded ? ui_theme::EditorIconRole::EditorChevronDown
                                          : ui_theme::EditorIconRole::EditorChevronRight,
                          chevron, context.desc.style.textMuted));
        }
        if (interaction.clicked && !chevronClicked) {
            context.result.intents.emplace_back(
                EditorNavigateAssetBrowserFolderIntent{.stableId = std::string(folder.stableId)});
        }
        DUCT_TRY(Icon(context, ui_theme::EditorIconRole::EditorAssetFolder,
                      {row.x + indent + Scaled(context, 16.0F), row.y + Scaled(context, 2.0F),
                       Scaled(context, 24.0F), Scaled(context, 24.0F)},
                      context.desc.style.folder));
        DUCT_TRY(TextVerticalCenter(
            context, context.desc.fonts.body, row, folder.label,
            selected ? context.desc.style.text : context.desc.style.textSecondary,
            7.0F + static_cast<float>(folder.depth) * 15.0F + 45.0F, kFontBody));
    }
    DUCT_TRY(clip.End());
    if (layout.scrollbarVisible) {
        DUCT_TRY(
            DrawVerticalScrollbar(context, "editor.asset_browser.source_scroll",
                                  {tree.x + tree.width - Scaled(context, kScrollbarWidth + 1.0F),
                                   viewport.y, Scaled(context, kScrollbarWidth), viewport.height},
                                  viewport.height, layout.contentHeight, scroll, true));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawAssetPreview(DrawContext& context, const Rect& preview,
                                    const EditorAssetBrowserAssetModel& asset) -> Result<void> {
    DUCT_TRY(context.canvas.AddRectFilled(
        Min(preview),
        {.x = ScaledPointAlong(context, preview.x, preview.width, 1.0F),
         .y = ScaledPointAlong(context, preview.y, preview.height, 1.0F)},
        context.desc.style.thumbnail, Scaled(context, 3.0F)));
    const dgui::DguiVec2 center{.x = ScaledPointAlong(context, preview.x, preview.width, 0.5F),
                                .y = ScaledPointAlong(context, preview.y, preview.height, 0.5F)};
    switch (asset.preview) {
    case EditorAssetBrowserPreviewKind::Material:
        DUCT_TRY(context.canvas.AddCircleFilled(center, Scaled(context, 22.0F),
                                                context.desc.style.materialBase, 32));
        DUCT_TRY(context.canvas.AddCircleFilled(
            {.x = center.x - Scaled(context, 3.0F), .y = center.y - Scaled(context, 4.0F)},
            Scaled(context, 16.0F), context.desc.style.materialMid, 32));
        return context.canvas.AddCircleFilled(
            {.x = center.x - Scaled(context, 7.0F), .y = center.y - Scaled(context, 8.0F)},
            Scaled(context, 6.0F), context.desc.style.materialHighlight, 24);
    case EditorAssetBrowserPreviewKind::Texture: {
        const auto bright = asset.label == "T_Emissive_Orange" ? context.desc.style.accent
                                                               : context.desc.style.textureNeutral;
        DUCT_TRY(
            Fill(context,
                 {preview.x + preview.width * 0.42F, preview.y + context.scale,
                  preview.width * 0.58F - context.scale, preview.height - Scaled(context, 2.0F)},
                 WithAlpha(bright, 190), Scaled(context, 2.0F)));
        for (int line = 1; line < 4; ++line) {
            const float lineX = preview.x + preview.width * static_cast<float>(line) / 4.0F;
            DUCT_TRY(VerticalLine(context, lineX, preview.y + Scaled(context, 3.0F),
                                  preview.y + preview.height - Scaled(context, 3.0F),
                                  WithAlpha(context.desc.style.borderStrong, 80)));
        }
        return Result<void>::Ok();
    }
    case EditorAssetBrowserPreviewKind::Mesh:
    case EditorAssetBrowserPreviewKind::Prefab: {
        const auto strip = asset.preview == EditorAssetBrowserPreviewKind::Mesh
                               ? context.desc.style.meshStrip
                               : context.desc.style.prefabStrip;
        DUCT_TRY(Fill(context,
                      {preview.x, preview.y + preview.height - Scaled(context, 3.0F), preview.width,
                       Scaled(context, 3.0F)},
                      strip));
        return Icon(context, asset.icon,
                    {center.x - Scaled(context, 16.0F), center.y - Scaled(context, 18.0F),
                     Scaled(context, 32.0F), Scaled(context, 32.0F)},
                    0xFFFFFFFFU);
    }
    case EditorAssetBrowserPreviewKind::Generic:
        return Icon(context, asset.icon,
                    {center.x - Scaled(context, 16.0F), center.y - Scaled(context, 18.0F),
                     Scaled(context, 32.0F), Scaled(context, 32.0F)},
                    context.desc.style.textSecondary);
    }
    return Result<void>::Err(ErrorCode::InvalidData, "Asset preview kind is invalid",
                             ErrorSubsystem::Editor);
}

[[nodiscard]] auto DrawContentHeader(DrawContext& context, const Rect& content,
                                     std::size_t assetCount) -> Result<float> {
    const bool list = context.desc.model.viewMode == EditorAssetBrowserViewMode::List;
    const float headerHeight = Scaled(context, list ? 50.0F : 25.0F);
    const Rect header{content.x, content.y, content.width, headerHeight};
    DUCT_TRY(Fill(context, header, context.desc.style.browser));
    float countLabelOffset = 9.0F;
    if (!context.desc.uiState.sourcesOpen) {
        const Rect expand{header.x + Scaled(context, 4.0F), header.y + Scaled(context, 3.0F),
                          Scaled(context, 19.0F), Scaled(context, 19.0F)};
        DUCT_TRY_ASSIGN(auto interaction,
                        Hit(context, "editor.asset_browser.sources.expand", expand));
        if (interaction.hovered) {
            DUCT_TRY(Fill(context, expand, context.desc.style.raisedHover, Scaled(context, 2.0F)));
        }
        DUCT_TRY(Icon(context, ui_theme::EditorIconRole::EditorChevronRight,
                      {expand.x + Scaled(context, 4.0F), expand.y + Scaled(context, 4.0F),
                       Scaled(context, 11.0F), Scaled(context, 11.0F)},
                      context.desc.style.textSecondary));
        if (interaction.clicked) {
            context.result.intents.emplace_back(
                EditorSetAssetBrowserSourcesOpenIntent{.open = true});
        }
        DUCT_TRY(VerticalLine(context, header.x + Scaled(context, 28.0F),
                              header.y + Scaled(context, 4.0F),
                              header.y + header.height - Scaled(context, 4.0F),
                              WithAlpha(context.desc.style.divider, 128)));
        countLabelOffset = 36.0F;
    }
    DUCT_TRY_ASSIGN(auto currentFolder, CurrentFolderIndex(context.desc.model));
    const std::string countLabel = std::string(context.desc.model.folders[currentFolder].label) +
                                   " · " + std::to_string(assetCount) + " assets";
    DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, header, countLabel,
                                context.desc.style.textSecondary, countLabelOffset, kFontBody));
    if (!list) {
        const std::string_view rightLabel = context.desc.model.sort == EditorAssetBrowserSort::Name
                                                ? "Sort: Name · Group: None"
                                                : "Sort: Type · Group: None";
        DUCT_TRY_ASSIGN(auto measured,
                        Measure(context, context.desc.fonts.body, rightLabel, kFontBody));
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, header, rightLabel,
                                    context.desc.style.textMuted,
                                    (header.width - measured.x) / context.scale - 9.0F, kFontBody));
    } else {
        const Rect columns{header.x, header.y + Scaled(context, 25.0F), header.width,
                           Scaled(context, 25.0F)};
        DUCT_TRY(HorizontalLine(context, columns.x, columns.x + columns.width, columns.y,
                                WithAlpha(context.desc.style.divider, 96)));
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.annotation,
                                    {columns.x, columns.y, columns.width * 0.48F, columns.height},
                                    "Name", context.desc.style.textMuted, 9.0F, kFontAnnotation));
        DUCT_TRY(TextVerticalCenter(
            context, context.desc.fonts.annotation,
            {columns.x + columns.width * 0.48F, columns.y, columns.width * 0.18F, columns.height},
            "Type", context.desc.style.textMuted, 0.0F, kFontAnnotation));
        DUCT_TRY(TextVerticalCenter(
            context, context.desc.fonts.annotation,
            {columns.x + columns.width * 0.66F, columns.y, columns.width * 0.12F, columns.height},
            "Size", context.desc.style.textMuted, 0.0F, kFontAnnotation));
        DUCT_TRY(TextVerticalCenter(
            context, context.desc.fonts.annotation,
            {columns.x + columns.width * 0.78F, columns.y, columns.width * 0.22F, columns.height},
            "Modified", context.desc.style.textMuted, 0.0F, kFontAnnotation));
    }
    return Result<float>::Ok(headerHeight);
}

[[nodiscard]] auto DrawContent(DrawContext& context, const Rect& content,
                               std::span<const std::size_t> assets) -> Result<void> {
    DUCT_TRY(Fill(context, content, context.desc.style.canvas));
    DUCT_TRY_ASSIGN(auto headerHeight, DrawContentHeader(context, content, assets.size()));
    const Rect viewport{content.x, content.y + headerHeight, content.width,
                        std::max(0.0F, content.height - headerHeight)};
    DUCT_TRY_ASSIGN(auto layout,
                    ComputeEditorAssetBrowserContentLayout(
                        viewport.width, viewport.height, assets.size(), context.desc.model.viewMode,
                        context.desc.model.thumbnailSize, context.scale));
    const float requestedScroll = context.desc.uiState.contentScroll * context.scale;
    float scroll = std::clamp(requestedScroll, 0.0F, layout.maxScroll);
    if (context.desc.interactionEnabled && scroll != requestedScroll) {
        context.result.intents.emplace_back(
            EditorSetAssetBrowserContentScrollIntent{.offset = scroll / context.scale});
    }
    if (context.desc.interactionEnabled && Contains(viewport, context.desc.input.pointerPosition) &&
        context.desc.input.scrollDelta.y != 0.0F) {
        const float next =
            std::clamp(scroll - context.desc.input.scrollDelta.y * Scaled(context, 36.0F), 0.0F,
                       layout.maxScroll);
        if (next != scroll) {
            context.result.intents.emplace_back(
                EditorSetAssetBrowserContentScrollIntent{.offset = next / context.scale});
            scroll = next;
        }
    }

    const Rect itemViewport{viewport.x, viewport.y, layout.contentWidth, viewport.height};
    DUCT_TRY_ASSIGN(auto clip, context.canvas.BeginClipScope(
                                   {.min = Min(itemViewport), .max = Max(itemViewport)}));
    const bool popupOpen = context.desc.uiState.openMenu != EditorAssetBrowserMenu::None;
    if (context.desc.model.viewMode == EditorAssetBrowserViewMode::Grid) {
        const float gap = Scaled(context, 10.0F);
        for (std::size_t visibleIndex = 0; visibleIndex < assets.size(); ++visibleIndex) {
            const std::size_t column = visibleIndex % layout.columns;
            const std::size_t rowIndex = visibleIndex / layout.columns;
            const Rect card{
                itemViewport.x + Scaled(context, 10.0F) +
                    static_cast<float>(column) * (layout.itemWidth + gap),
                itemViewport.y + Scaled(context, 10.0F) +
                    static_cast<float>(rowIndex) * (layout.itemHeight + gap) - scroll,
                layout.itemWidth,
                layout.itemHeight,
            };
            if (card.y + card.height < itemViewport.y ||
                card.y > itemViewport.y + itemViewport.height) {
                continue;
            }
            const auto& asset = context.desc.model.assets[assets[visibleIndex]];
            const std::string cardId =
                "editor.asset_browser.asset.card." + std::string(asset.stableId);
            DUCT_TRY_ASSIGN(auto interaction, Hit(context, cardId, card, popupOpen));
            if (interaction.clicked) {
                context.result.intents.emplace_back(
                    EditorSelectAssetBrowserAssetIntent{.stableId = std::string(asset.stableId)});
            }
            const bool selected = asset.stableId == context.desc.model.selectedAssetId;
            DUCT_TRY(Fill(context, card,
                          selected ? context.desc.style.surfaceSelected
                                   : (interaction.hovered ? context.desc.style.raisedHover
                                                          : context.desc.style.raised),
                          Scaled(context, 4.0F)));
            if (selected) {
                DUCT_TRY(Stroke(context, card, context.desc.style.accent, Scaled(context, 4.0F),
                                Scaled(context, 1.5F)));
            }
            const float previewHeight =
                std::max(Scaled(context, 38.0F), card.height - Scaled(context, 38.0F));
            DUCT_TRY(
                DrawAssetPreview(context,
                                 {card.x + Scaled(context, 4.0F), card.y + Scaled(context, 4.0F),
                                  card.width - Scaled(context, 8.0F), previewHeight},
                                 asset));
            DUCT_TRY(Text(context, context.desc.fonts.body,
                          {.x = card.x + Scaled(context, 5.0F),
                           .y = card.y + previewHeight + Scaled(context, 7.0F)},
                          asset.label,
                          selected ? context.desc.style.text : context.desc.style.textSecondary,
                          kFontBody));
            DUCT_TRY(Text(context, context.desc.fonts.annotation,
                          {.x = card.x + Scaled(context, 5.0F),
                           .y = card.y + previewHeight + Scaled(context, 22.0F)},
                          asset.type, context.desc.style.textMuted, kFontAnnotation));
        }
    } else {
        for (std::size_t visibleIndex = 0; visibleIndex < assets.size(); ++visibleIndex) {
            const Rect row{itemViewport.x,
                           itemViewport.y + static_cast<float>(visibleIndex) * layout.itemHeight -
                               scroll,
                           itemViewport.width, layout.itemHeight};
            if (row.y + row.height < itemViewport.y ||
                row.y > itemViewport.y + itemViewport.height) {
                continue;
            }
            const auto& asset = context.desc.model.assets[assets[visibleIndex]];
            const std::string rowId =
                "editor.asset_browser.asset.row." + std::string(asset.stableId);
            DUCT_TRY_ASSIGN(auto interaction, Hit(context, rowId, row, popupOpen));
            if (interaction.clicked) {
                context.result.intents.emplace_back(
                    EditorSelectAssetBrowserAssetIntent{.stableId = std::string(asset.stableId)});
            }
            const bool selected = asset.stableId == context.desc.model.selectedAssetId;
            if (selected) {
                DUCT_TRY(Fill(context, row, context.desc.style.surfaceSelected));
                DUCT_TRY(Fill(context,
                              {row.x, row.y + Scaled(context, 2.0F), Scaled(context, 2.0F),
                               row.height - Scaled(context, 4.0F)},
                              context.desc.style.accent));
            } else if (interaction.hovered) {
                DUCT_TRY(Fill(context, row, context.desc.style.raisedHover));
            }
            DUCT_TRY(Icon(context, asset.icon,
                          {row.x + Scaled(context, 8.0F), row.y + Scaled(context, 4.0F),
                           Scaled(context, 16.0F), Scaled(context, 16.0F)},
                          selected ? context.desc.style.text : 0xFFFFFFFFU));
            DUCT_TRY(TextVerticalCenter(
                context, context.desc.fonts.body, {row.x, row.y, row.width * 0.48F, row.height},
                asset.label, selected ? context.desc.style.text : context.desc.style.textSecondary,
                31.0F, kFontBody));
            DUCT_TRY(TextVerticalCenter(
                context, context.desc.fonts.body,
                {row.x + row.width * 0.48F, row.y, row.width * 0.18F, row.height}, asset.type,
                context.desc.style.textSecondary, 0.0F, kFontBody));
            DUCT_TRY(TextVerticalCenter(
                context, context.desc.fonts.body,
                {row.x + row.width * 0.66F, row.y, row.width * 0.12F, row.height}, asset.size,
                context.desc.style.textMuted, 0.0F, kFontBody));
            DUCT_TRY(TextVerticalCenter(
                context, context.desc.fonts.body,
                {row.x + row.width * 0.78F, row.y, row.width * 0.22F, row.height}, asset.modified,
                context.desc.style.textMuted, 0.0F, kFontBody));
            DUCT_TRY(HorizontalLine(context, row.x, row.x + row.width,
                                    row.y + row.height - context.scale,
                                    WithAlpha(context.desc.style.divider, 80)));
        }
    }
    DUCT_TRY(clip.End());
    if (layout.scrollbarVisible) {
        const float scrollbarWidth =
            std::max(context.scale, viewport.width - layout.contentWidth - context.scale);
        DUCT_TRY(DrawVerticalScrollbar(
            context, "editor.asset_browser.content_scroll",
            {viewport.x + layout.contentWidth, viewport.y, scrollbarWidth, viewport.height},
            viewport.height, layout.contentHeight, scroll, false));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawFilterMenu(DrawContext& context, const Rect& toolbar) -> Result<void> {
    DUCT_TRY_ASSIGN(auto controls,
                    ComputeEditorAssetBrowserToolbarLayout(
                        ToDguiRect(toolbar),
                        context.desc.model.filter != EditorAssetBrowserFilter::All, context.scale));
    constexpr std::array<std::string_view, 5> kLabels{"All assets", "Static Mesh", "Prefab",
                                                      "Material", "Texture"};
    const float itemHeight = Scaled(context, 23.0F);
    const Rect filterControl = ToRect(controls.filter);
    const Rect menu{filterControl.x, toolbar.y + toolbar.height + Scaled(context, 2.0F),
                    Scaled(context, 120.0F),
                    Scaled(context, 6.0F) + itemHeight * static_cast<float>(kLabels.size())};
    DUCT_TRY(Fill(context, menu, context.desc.style.popup, Scaled(context, 2.0F)));
    DUCT_TRY(Stroke(context, menu, context.desc.style.borderStrong, Scaled(context, 2.0F),
                    context.scale));
    for (std::size_t index = 0; index < kLabels.size(); ++index) {
        const Rect item{menu.x + Scaled(context, 3.0F),
                        menu.y + Scaled(context, 3.0F) + static_cast<float>(index) * itemHeight,
                        menu.width - Scaled(context, 6.0F), itemHeight};
        const std::string id = "editor.asset_browser.filter_menu." + std::to_string(index);
        DUCT_TRY_ASSIGN(auto interaction, Hit(context, id, item));
        const bool selected = static_cast<std::size_t>(context.desc.model.filter) == index;
        if (selected || interaction.hovered) {
            DUCT_TRY(
                Fill(context, item,
                     selected ? context.desc.style.surfaceSelected : context.desc.style.raisedHover,
                     context.scale));
        }
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, item, kLabels[index],
                                    selected ? context.desc.style.text
                                             : context.desc.style.textSecondary,
                                    7.0F, kFontBody));
        if (interaction.clicked) {
            context.result.intents.emplace_back(EditorSetAssetBrowserFilterIntent{
                .filter = static_cast<EditorAssetBrowserFilter>(index)});
            context.result.intents.emplace_back(
                EditorSetAssetBrowserOpenMenuIntent{.menu = EditorAssetBrowserMenu::None});
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawSortMenu(DrawContext& context, const Rect& toolbar) -> Result<void> {
    DUCT_TRY_ASSIGN(auto controls,
                    ComputeEditorAssetBrowserToolbarLayout(
                        ToDguiRect(toolbar),
                        context.desc.model.filter != EditorAssetBrowserFilter::All, context.scale));
    constexpr std::array<std::string_view, 2> kLabels{"Name", "Asset Type"};
    const float itemHeight = Scaled(context, 23.0F);
    const Rect sortControl = ToRect(controls.sort);
    const Rect menu{sortControl.x, toolbar.y + toolbar.height + Scaled(context, 2.0F),
                    sortControl.width,
                    Scaled(context, 6.0F) + itemHeight * static_cast<float>(kLabels.size())};
    DUCT_TRY(Fill(context, menu, context.desc.style.popup, Scaled(context, 2.0F)));
    DUCT_TRY(Stroke(context, menu, context.desc.style.borderStrong, Scaled(context, 2.0F),
                    context.scale));
    for (std::size_t index = 0; index < kLabels.size(); ++index) {
        const Rect item{menu.x + Scaled(context, 3.0F),
                        menu.y + Scaled(context, 3.0F) + static_cast<float>(index) * itemHeight,
                        menu.width - Scaled(context, 6.0F), itemHeight};
        const std::string id = "editor.asset_browser.sort_menu." + std::to_string(index);
        DUCT_TRY_ASSIGN(auto interaction, Hit(context, id, item));
        const bool selected = static_cast<std::size_t>(context.desc.model.sort) == index;
        if (selected || interaction.hovered) {
            DUCT_TRY(
                Fill(context, item,
                     selected ? context.desc.style.surfaceSelected : context.desc.style.raisedHover,
                     context.scale));
        }
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, item, kLabels[index],
                                    selected ? context.desc.style.text
                                             : context.desc.style.textSecondary,
                                    7.0F, kFontBody));
        if (interaction.clicked) {
            context.result.intents.emplace_back(EditorSetAssetBrowserSortIntent{
                .sort = static_cast<EditorAssetBrowserSort>(index)});
            context.result.intents.emplace_back(
                EditorSetAssetBrowserOpenMenuIntent{.menu = EditorAssetBrowserMenu::None});
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawAddMenu(DrawContext& context, const Rect& surface) -> Result<void> {
    constexpr std::array<std::string_view, 3> kLabels{"New Folder", "New Material", "New Prefab"};
    constexpr std::array<EditorAssetBrowserAction, 3> kActions{
        EditorAssetBrowserAction::NewFolder,
        EditorAssetBrowserAction::NewMaterial,
        EditorAssetBrowserAction::NewPrefab,
    };
    const std::array enabled{context.desc.capabilities.createFolder,
                             context.desc.capabilities.createMaterial,
                             context.desc.capabilities.createPrefab};
    const Rect menu{surface.x + Scaled(context, 6.0F), surface.y + Scaled(context, 31.0F),
                    Scaled(context, 154.0F), Scaled(context, 82.0F)};
    DUCT_TRY(Fill(context, menu, context.desc.style.popup, Scaled(context, 2.0F)));
    DUCT_TRY(Stroke(context, menu, context.desc.style.borderStrong, Scaled(context, 2.0F),
                    context.scale));
    for (std::size_t index = 0; index < kLabels.size(); ++index) {
        const Rect item{menu.x + Scaled(context, 3.0F),
                        menu.y + Scaled(context, 3.0F + static_cast<float>(index) * 25.0F),
                        menu.width - Scaled(context, 6.0F), Scaled(context, 24.0F)};
        const std::string id = "editor.asset_browser.add_menu." + std::to_string(index);
        DUCT_TRY_ASSIGN(auto interaction, Hit(context, id, item, !enabled[index]));
        if (interaction.hovered && enabled[index]) {
            DUCT_TRY(Fill(context, item, context.desc.style.raisedHover, context.scale));
        }
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, item, kLabels[index],
                                    enabled[index] ? context.desc.style.textSecondary
                                                   : WithAlpha(context.desc.style.textMuted, 96),
                                    8.0F, kFontBody));
        if (interaction.clicked) {
            context.result.intents.emplace_back(
                EditorRequestAssetBrowserActionIntent{.action = kActions[index]});
            context.result.intents.emplace_back(
                EditorSetAssetBrowserOpenMenuIntent{.menu = EditorAssetBrowserMenu::None});
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawMenus(DrawContext& context, const Rect& surface, const Rect& toolbar)
    -> Result<void> {
    switch (context.desc.uiState.openMenu) {
    case EditorAssetBrowserMenu::None:
        return Result<void>::Ok();
    case EditorAssetBrowserMenu::Add:
        return DrawAddMenu(context, surface);
    case EditorAssetBrowserMenu::Filter:
        return DrawFilterMenu(context, toolbar);
    case EditorAssetBrowserMenu::Sort:
        return DrawSortMenu(context, toolbar);
    }
    return Result<void>::Err(ErrorCode::InvalidData, "Asset browser menu state is invalid",
                             ErrorSubsystem::Editor);
}

} // namespace

auto DrawEditorAssetBrowser(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                            const EditorAssetBrowserDesc& desc)
    -> Result<EditorAssetBrowserResult> {
    DUCT_TRY(ValidateEditorSurfaceAvailability(desc.availability));
    if (desc.availability.state == EditorSurfaceAvailabilityState::Unavailable) {
        DUCT_TRY(DrawEditorUnavailableSurface(canvas, {.rect = desc.rect,
                                                       .availability = desc.availability,
                                                       .titleFont = desc.fonts.body,
                                                       .bodyFont = desc.fonts.annotation,
                                                       .background = desc.style.canvas,
                                                       .titleColor = desc.style.text,
                                                       .reasonColor = desc.style.textMuted,
                                                       .uiScale = desc.uiScale}));
        return Result<EditorAssetBrowserResult>::Ok({});
    }
    DUCT_TRY(ValidateEditorAssetBrowserModel(desc.model));
    const Rect surface = ToRect(desc.rect);
    if (!std::isfinite(surface.x) || !std::isfinite(surface.y) || !std::isfinite(surface.width) ||
        !std::isfinite(surface.height) || surface.width <= 260.0F || surface.height <= 54.0F ||
        !std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F ||
        !std::isfinite(desc.uiState.preferredSourcesWidth) ||
        desc.uiState.preferredSourcesWidth < 0.0F || !std::isfinite(desc.uiState.sourceScroll) ||
        desc.uiState.sourceScroll < 0.0F || !std::isfinite(desc.uiState.contentScroll) ||
        desc.uiState.contentScroll < 0.0F ||
        static_cast<std::size_t>(desc.uiState.openMenu) >
            static_cast<std::size_t>(EditorAssetBrowserMenu::Sort) ||
        !IsValidFont(desc.fonts.body) || !IsValidFont(desc.fonts.annotation) ||
        !IsFinitePoint(desc.input.pointerPosition) || !IsFinitePoint(desc.input.pointerDelta) ||
        !IsFinitePoint(desc.input.scrollDelta)) {
        return Result<EditorAssetBrowserResult>::Err(ErrorCode::InvalidData,
                                                     "Asset browser surface description is invalid",
                                                     ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(auto visibleFolders, ProjectEditorAssetBrowserFolders(desc.model));
    DUCT_TRY_ASSIGN(auto visibleAssets, ProjectEditorAssetBrowserAssets(desc.model));
    DrawContext context{
        .canvas = canvas,
        .dguiContext = dguiContext,
        .desc = desc,
        .scale = desc.uiScale,
    };
    const Rect toolbar{surface.x, surface.y, surface.width, Scaled(context, kToolbarHeight)};
    const Rect body{surface.x, toolbar.y + toolbar.height, surface.width,
                    std::max(0.0F, surface.height - toolbar.height)};
    DUCT_TRY(DrawToolbar(context, toolbar));
    DUCT_TRY_ASSIGN(auto split, ComputeEditorAssetBrowserSplitLayout(
                                    body.width, desc.uiState.preferredSourcesWidth * context.scale,
                                    desc.uiState.sourcesOpen, context.scale));
    if (desc.uiState.sourcesOpen) {
        DUCT_TRY(DrawSourceTree(context, {body.x, body.y, split.sourcesWidth, body.height},
                                visibleFolders));
    }
    DUCT_TRY(DrawContent(context,
                         {body.x + split.sourcesWidth, body.y, split.contentWidth, body.height},
                         visibleAssets));
    if (desc.uiState.sourcesOpen) {
        const float dividerX = body.x + split.sourcesWidth;
        const Rect splitter{dividerX - Scaled(context, 3.0F), body.y, Scaled(context, 6.0F),
                            body.height};
        DUCT_TRY_ASSIGN(auto interaction,
                        Hit(context, "editor.asset_browser.sources.resize", splitter));
        if (interaction.hovered || interaction.active) {
            DUCT_TRY(dgui::SetPointerCursorShape(dguiContext,
                                                 dgui::DguiPointerCursorShape::ResizeEastWest));
        }
        if (interaction.active) {
            const float next = std::clamp(split.effectiveSourcesWidth + desc.input.pointerDelta.x,
                                          Scaled(context, 180.0F), split.maximumSourcesWidth);
            context.result.intents.emplace_back(
                EditorSetAssetBrowserSourcesWidthIntent{.width = next / context.scale});
        }
        DUCT_TRY(VerticalLine(context, dividerX, body.y, body.y + body.height,
                              interaction.hovered || interaction.active
                                  ? desc.style.accent
                                  : WithAlpha(desc.style.divider, 96),
                              interaction.hovered || interaction.active ? 2.0F : 1.0F));
    }
    DUCT_TRY(DrawMenus(context, surface, toolbar));
    return Result<EditorAssetBrowserResult>::Ok(std::move(context.result));
}

} // namespace duct::editor
