#include "engine/ui/editor_surfaces/editor_work_tray_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>

namespace duct::editor {

namespace {

struct Rect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct TabDescriptor {
    EditorWorkTrayTab tab = EditorWorkTrayTab::AssetBrowser;
    std::string_view label;
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorAssetBrowser;
    float width = 0.0F;
};

constexpr std::array kTabs{
    TabDescriptor{EditorWorkTrayTab::AssetBrowser, "Asset Browser",
                  ui_theme::EditorIconRole::EditorAssetBrowser, 112.0F},
    TabDescriptor{EditorWorkTrayTab::Console, "Console", ui_theme::EditorIconRole::EditorConsole,
                  82.0F},
    TabDescriptor{EditorWorkTrayTab::OutputLog, "Output Log",
                  ui_theme::EditorIconRole::EditorOutput, 102.0F},
};

struct DrawContext {
    dgui::DguiCanvas& canvas;
    const dgui::DguiContext& dguiContext;
    const EditorWorkTrayDesc& desc;
    EditorWorkTrayResult result;
};

[[nodiscard]] auto ToRect(const dgui::DguiRect& rect) noexcept -> Rect {
    return {.x = rect.min.x, .y = rect.min.y, .width = rect.Width(), .height = rect.Height()};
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

[[nodiscard]] auto Scaled(const DrawContext& context, float value) noexcept -> float {
    return value * context.desc.uiScale;
}

[[nodiscard]] auto WithAlpha(dgui::DguiColor color, std::uint8_t alpha) noexcept
    -> dgui::DguiColor {
    return (color & 0x00FFFFFFU) | (static_cast<dgui::DguiColor>(alpha) << 24U);
}

[[nodiscard]] auto Fill(DrawContext& context, const Rect& rect, dgui::DguiColor color,
                        float rounding = 0.0F) -> Result<void> {
    return context.canvas.AddRectFilled(Min(rect), Max(rect), color, rounding);
}

[[nodiscard]] auto HorizontalLine(DrawContext& context, float x0, float x1, float y,
                                  dgui::DguiColor color, float thickness = 1.0F) -> Result<void> {
    const float aligned = std::floor(y / context.desc.uiScale) * context.desc.uiScale;
    return context.canvas.AddLine({.x = x0, .y = aligned}, {.x = x1, .y = aligned}, color,
                                  Scaled(context, thickness));
}

[[nodiscard]] auto Text(DrawContext& context, const ui_theme::UiFontBinding& font,
                        dgui::DguiVec2 position, std::string_view text, dgui::DguiColor color,
                        float size) -> Result<void> {
    position.x = std::round(position.x);
    position.y = std::round(position.y);
    return context.canvas.AddText(font, Scaled(context, size), position, color, text);
}

[[nodiscard]] auto Measure(DrawContext& context, const ui_theme::UiFontBinding& font,
                           std::string_view text, float size) -> Result<dgui::DguiVec2> {
    return context.canvas.MeasureText(font, Scaled(context, size), text);
}

[[nodiscard]] auto TextVerticalCenter(DrawContext& context, const Rect& rect, std::string_view text,
                                      dgui::DguiColor color, float leftInset, float size)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto measured, Measure(context, context.desc.fonts.body, text, size));
    return Text(
        context, context.desc.fonts.body,
        {.x = rect.x + Scaled(context, leftInset), .y = rect.y + (rect.height - measured.y) * 0.5F},
        text, color, size);
}

[[nodiscard]] auto Hit(DrawContext& context, std::string_view id, const Rect& rect)
    -> Result<dgui::DguiHitTargetResult> {
    if (!context.desc.interactionEnabled) {
        return Result<dgui::DguiHitTargetResult>::Ok({});
    }
    return context.canvas.HitTarget({.id = {.value = id}, .rect = ToDguiRect(rect)});
}

[[nodiscard]] auto DrawHeaderSurface(DrawContext& context, const Rect& rect) -> Result<void> {
    DUCT_TRY(Fill(context, rect, context.desc.style.toolbar, Scaled(context, 3.0F)));
    return HorizontalLine(context, rect.x, rect.x + rect.width,
                          rect.y + rect.height - Scaled(context, 1.0F),
                          WithAlpha(context.desc.style.shadow, 160));
}

[[nodiscard]] auto DrawTabs(DrawContext& context, const Rect& header, bool open) -> Result<void> {
    float x = header.x + Scaled(context, open ? 4.0F : 6.0F);
    for (std::size_t index = 0; index < kTabs.size(); ++index) {
        const auto& descriptor = kTabs[index];
        const Rect tab{x, header.y + Scaled(context, 1.0F), Scaled(context, descriptor.width),
                       header.height - Scaled(context, open ? 1.0F : 2.0F)};
        const std::string id = "editor.work_tray.tab." + std::to_string(index);
        DUCT_TRY_ASSIGN(auto interaction, Hit(context, id, tab));
        const bool selected = context.desc.model.activeTab == descriptor.tab;
        if (selected) {
            DUCT_TRY(Fill(context, tab, context.desc.style.surfaceSelected, Scaled(context, 1.5F)));
            if (!open) {
                DUCT_TRY(HorizontalLine(context, tab.x + Scaled(context, 2.0F),
                                        tab.x + tab.width - Scaled(context, 2.0F),
                                        tab.y + tab.height - Scaled(context, 1.0F),
                                        context.desc.style.accent, 2.0F));
            }
        } else if (interaction.hovered) {
            DUCT_TRY(Fill(context, tab, context.desc.style.raisedHover, Scaled(context, 1.5F)));
        }
        if (interaction.pressed) {
            context.result.intents.emplace_back(EditorSetWorkTrayTabIntent{.tab = descriptor.tab});
            if (!open) {
                context.result.intents.emplace_back(EditorSetWorkTrayOpenIntent{.open = true});
            }
        }
        const float iconSize = Scaled(context, 14.0F);
        DUCT_TRY(context.canvas.AddIcon(
            descriptor.icon,
            {.x = tab.x + Scaled(context, 8.0F), .y = tab.y + Scaled(context, 6.0F)},
            {.x = tab.x + Scaled(context, 8.0F) + iconSize,
             .y = tab.y + Scaled(context, 6.0F) + iconSize},
            selected || interaction.hovered ? context.desc.style.text
                                            : context.desc.style.textSecondary));
        DUCT_TRY(TextVerticalCenter(context, tab, descriptor.label,
                                    selected || interaction.hovered
                                        ? context.desc.style.text
                                        : context.desc.style.textSecondary,
                                    28.0F, 11.0F));
        if (descriptor.tab == EditorWorkTrayTab::OutputLog &&
            context.desc.model.outputErrorCount > 0) {
            DUCT_TRY_ASSIGN(auto labelSize,
                            Measure(context, context.desc.fonts.body, descriptor.label, 11.0F));
            DUCT_TRY(TextVerticalCenter(
                context,
                {tab.x + Scaled(context, 28.0F) + labelSize.x + Scaled(context, 6.0F), tab.y,
                 Scaled(context, 22.0F), tab.height},
                std::to_string(context.desc.model.outputErrorCount), context.desc.style.error, 0.0F,
                11.0F));
        }
        x += tab.width + Scaled(context, 2.0F);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto IsValidFont(const ui_theme::UiFontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

} // namespace

auto IsValidEditorWorkTrayTab(EditorWorkTrayTab tab) noexcept -> bool {
    return tab == EditorWorkTrayTab::AssetBrowser || tab == EditorWorkTrayTab::Console ||
           tab == EditorWorkTrayTab::OutputLog;
}

auto ValidateEditorWorkTrayModel(const EditorWorkTrayModel& model) -> Result<void> {
    if (!IsValidEditorWorkTrayTab(model.activeTab) || !std::isfinite(model.preferredDrawerHeight) ||
        model.preferredDrawerHeight < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData, "Work Tray model is invalid",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto DrawEditorWorkTray(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                        const EditorWorkTrayDesc& desc) -> Result<EditorWorkTrayResult> {
    DUCT_TRY(ValidateEditorWorkTrayModel(desc.model));
    if (!std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F || !IsValidFont(desc.fonts.body) ||
        !IsValidFont(desc.fonts.annotation) || desc.layout.open != desc.model.open) {
        return Result<EditorWorkTrayResult>::Err(
            ErrorCode::InvalidData, "Work Tray surface requires valid layout, fonts, and scale",
            ErrorSubsystem::Editor);
    }

    DrawContext context{.canvas = canvas, .dguiContext = dguiContext, .desc = desc};
    const Rect strip = ToRect(desc.layout.strip);
    if (!desc.model.open) {
        DUCT_TRY(DrawHeaderSurface(context, strip));
        DUCT_TRY(DrawTabs(context, strip, false));
        const std::string tasks =
            std::to_string(desc.model.backgroundTaskCount) +
            (desc.model.backgroundTaskCount == 1 ? " background task" : " background tasks");
        DUCT_TRY_ASSIGN(auto measured, Measure(context, desc.fonts.annotation, tasks, 10.0F));
        const float textX = strip.x + strip.width - measured.x - Scaled(context, 18.0F);
        DUCT_TRY(context.canvas.AddCircleFilled(
            {.x = textX - Scaled(context, 8.0F), .y = strip.y + strip.height * 0.5F},
            Scaled(context, 3.0F), desc.style.warning));
        DUCT_TRY(Text(context, desc.fonts.annotation,
                      {.x = textX, .y = strip.y + (strip.height - measured.y) * 0.5F}, tasks,
                      desc.style.textMuted, 10.0F));
        return Result<EditorWorkTrayResult>::Ok(std::move(context.result));
    }

    const Rect drawer = ToRect(desc.layout.drawer);
    const Rect resize = ToRect(desc.layout.resizeHandle);
    const Rect header = ToRect(desc.layout.header);
    DUCT_TRY_ASSIGN(auto resizeInteraction, Hit(context, "editor.work_tray.resize", resize));
    if (resizeInteraction.hovered || resizeInteraction.active) {
        DUCT_TRY(dgui::SetPointerCursorShape(dguiContext,
                                             dgui::DguiPointerCursorShape::ResizeNorthSouth));
    }
    if (resizeInteraction.active) {
        const float nextOutputHeight =
            std::clamp(desc.layout.drawerHeight - desc.input.pointerDelta.y,
                       desc.layout.minimumDrawerHeight, desc.layout.maximumDrawerHeight);
        context.result.intents.emplace_back(
            EditorSetWorkTrayDrawerHeightIntent{.height = nextOutputHeight / desc.uiScale});
    }

    DUCT_TRY(Fill(context, drawer, desc.style.browser, Scaled(context, 3.0F)));
    DUCT_TRY(DrawHeaderSurface(context, header));
    DUCT_TRY(DrawTabs(context, header, true));
    const Rect close{header.x + header.width - Scaled(context, 29.0F),
                     header.y + Scaled(context, 2.0F), Scaled(context, 26.0F),
                     Scaled(context, 25.0F)};
    DUCT_TRY_ASSIGN(auto closeInteraction, Hit(context, "editor.work_tray.close", close));
    if (closeInteraction.hovered) {
        DUCT_TRY(Fill(context, close, desc.style.raisedHover, Scaled(context, 1.5F)));
    }
    if (closeInteraction.pressed) {
        context.result.intents.emplace_back(EditorSetWorkTrayOpenIntent{.open = false});
    }
    const float closeIconSize = Scaled(context, 12.0F);
    DUCT_TRY(
        canvas.AddIcon(ui_theme::EditorIconRole::EditorChevronDown,
                       {.x = close.x + Scaled(context, 7.0F), .y = close.y + Scaled(context, 7.0F)},
                       {.x = close.x + Scaled(context, 7.0F) + closeIconSize,
                        .y = close.y + Scaled(context, 7.0F) + closeIconSize},
                       closeInteraction.hovered ? desc.style.text : desc.style.textMuted));
    DUCT_TRY(HorizontalLine(context, drawer.x + Scaled(context, 2.0F),
                            drawer.x + drawer.width - Scaled(context, 2.0F), drawer.y,
                            resizeInteraction.hovered || resizeInteraction.active
                                ? desc.style.accent
                                : WithAlpha(desc.style.borderStrong, 165),
                            resizeInteraction.hovered || resizeInteraction.active ? 2.0F : 1.0F));
    return Result<EditorWorkTrayResult>::Ok(std::move(context.result));
}

} // namespace duct::editor
