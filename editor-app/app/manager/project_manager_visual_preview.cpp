#include "editor-app/app/manager/project_manager_visual_preview.h"

#include "engine/ui/editor_surfaces/project_manager_visual_preview_layout.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

enum class TagTone : std::uint8_t { Neutral, Info, Success, Warning, Error };
enum class ButtonTone : std::uint8_t { Primary, Secondary, Danger };
enum class ButtonContentLayout : std::uint8_t { Centered, ActionColumns };
enum class ButtonIconTone : std::uint8_t { Inherit, Accent };
enum class TemplateSource : std::uint8_t { BuiltIn, Custom };

constexpr char kSettingsModalId[] = "Settings##pm_visual_settings_modal";
constexpr char kNewProjectModalId[] = "New Project##pm_visual_new_project_modal";
constexpr char kSaveTemplateModalId[] = "Save as Template##pm_visual_save_template_modal";
constexpr char kConfirmationModalId[] = "Confirm##pm_visual_confirmation_modal";

struct FakeTag {
    const char* label = nullptr;
    TagTone tone = TagTone::Neutral;
};

struct FakeProject {
    const char* stableId = nullptr;
    const char* name = nullptr;
    const char* path = nullptr;
    const char* meta = nullptr;
    const char* status = nullptr;
    TagTone statusTone = TagTone::Neutral;
    bool favorite = false;
    bool missingPath = false;
    std::array<FakeTag, 4> tags{};
    std::size_t tagCount = 0;
    const char* engineVersion = nullptr;
    const char* created = nullptr;
    const char* lastEdited = nullptr;
    const char* projectType = nullptr;
};

struct FakeTemplate {
    const char* stableId = nullptr;
    const char* name = nullptr;
    const char* category = nullptr;
    const char* descriptionLine1 = nullptr;
    const char* descriptionLine2 = nullptr;
    const char* engineVersion = nullptr;
    TemplateSource source = TemplateSource::BuiltIn;
    std::array<FakeTag, 2> tags{};
    std::size_t tagCount = 0;
    std::array<const char*, 4> includes{};
    std::size_t includeCount = 0;
};

struct Palette {
    dgui::DguiColor canvas = 0;
    dgui::DguiColor navigation = 0;
    dgui::DguiColor toolbar = 0;
    dgui::DguiColor panel = 0;
    dgui::DguiColor inset = 0;
    dgui::DguiColor card = 0;
    dgui::DguiColor cardHover = 0;
    dgui::DguiColor control = 0;
    dgui::DguiColor controlHover = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor borderStrong = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor secondary = 0;
    dgui::DguiColor muted = 0;
    dgui::DguiColor textOnAccent = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor accentHover = 0;
    dgui::DguiColor error = 0;
    dgui::DguiColor danger = 0;
    dgui::DguiColor dangerHover = 0;
    dgui::DguiColor surfaceActive = 0;
    dgui::DguiColor surfaceSelected = 0;
    dgui::DguiColor popup = 0;
    dgui::DguiColor popupBorder = 0;
    dgui::DguiColor search = 0;
    dgui::DguiColor pathField = 0;
    dgui::DguiColor metadata = 0;
    dgui::DguiColor thumbnail = 0;
    dgui::DguiColor modal = 0;
    dgui::DguiColor modalHeader = 0;
    dgui::DguiColor modalFooter = 0;
    dgui::DguiColor modalSidebar = 0;
    dgui::DguiColor modalSidebarInset = 0;
    dgui::DguiColor modalAccent = 0;
    dgui::DguiColor modalAccentHover = 0;
    dgui::DguiColor statusBar = 0;
    dgui::DguiColor navigationShadow = 0;
    dgui::DguiColor divider = 0;
    dgui::DguiColor transparentOverlay = 0;
    dgui::DguiColor dimOverlay = 0;
    dgui::DguiColor tabInactive = 0;
    dgui::DguiColor settingsButton = 0;
    dgui::DguiColor scrollbarTrack = 0;
    dgui::DguiColor scrollbarGrab = 0;
    dgui::DguiColor tagNeutralFill = 0;
    dgui::DguiColor tagNeutralBorder = 0;
    dgui::DguiColor tagNeutralText = 0;
    dgui::DguiColor tagInfoFill = 0;
    dgui::DguiColor tagInfoBorder = 0;
    dgui::DguiColor tagInfoText = 0;
    dgui::DguiColor tagSuccessFill = 0;
    dgui::DguiColor tagSuccessBorder = 0;
    dgui::DguiColor tagSuccessText = 0;
    dgui::DguiColor tagWarningFill = 0;
    dgui::DguiColor tagWarningBorder = 0;
    dgui::DguiColor tagWarningText = 0;
    dgui::DguiColor tagErrorFill = 0;
    dgui::DguiColor tagErrorBorder = 0;
    dgui::DguiColor tagErrorText = 0;
    dgui::DguiColor checkboxOnFill = 0;
    dgui::DguiColor toggleOnFill = 0;
    dgui::DguiColor toggleOffFill = 0;
};

struct DrawContext {
    const dgui::DguiContext* dgui = nullptr;
    mutable dgui::DguiCanvas canvas{};
    Palette colors{};
    ProjectManagerVisualPreviewFonts fonts{};
};

[[nodiscard]] auto ThemeColor(const dgui::DguiContext& context, ui_theme::UiColorRole role)
    -> Result<dgui::DguiColor> {
    if (!context.IsActive() || context.Ui() == nullptr || context.Ui()->theme == nullptr ||
        context.Ui()->theme->Current() == nullptr) {
        return Result<dgui::DguiColor>::Err(ErrorCode::InvalidData,
                                            "ProjectManager visual preview requires theme tokens");
    }
    auto color = ui_theme::TryColor(*context.Ui()->theme, role);
    if (color.IsErr()) {
        return Result<dgui::DguiColor>::Err(color.GetError(), std::string(color.GetMessage()));
    }
    const math::float4 value = color.Unwrap();
    return Result<dgui::DguiColor>::Ok(dgui::PackColor(value));
}

[[nodiscard]] auto MakeDrawContext(dgui::DguiFrame& frame,
                                   const ProjectManagerVisualPreviewFonts& fonts)
    -> Result<DrawContext> {
    const dgui::DguiContext& context = frame.Context();
    if (!dgui::HasActiveWindow(context)) {
        return Result<DrawContext>::Err(ErrorCode::InvalidData,
                                        "ProjectManager visual preview requires a DGUI window");
    }
    if (context.Ui() == nullptr || context.Ui()->icons == nullptr ||
        !context.Ui()->icons->IsInitialized()) {
        return Result<DrawContext>::Err(ErrorCode::InvalidData,
                                        "ProjectManager visual preview requires icon registry");
    }

    Palette colors{};
    auto assignColor = [&](dgui::DguiColor& target,
                           ui_theme::UiColorRole role) -> Result<void> {
        auto color = ThemeColor(context, role);
        if (color.IsErr()) {
            return Result<void>::Err(color.GetError(), std::string(color.GetMessage()));
        }
        target = color.Unwrap();
        return Result<void>::Ok();
    };
    auto assign = [&](dgui::DguiColor& target, ui_theme::UiColorRole role) -> Result<void> {
        return assignColor(target, role);
    };

    const std::array<Result<void>, 62> colorResults = {
        assign(colors.canvas, ui_theme::UiColorRole::SurfaceCanvas),
        assign(colors.navigation, ui_theme::UiColorRole::SurfacePanel),
        assign(colors.toolbar, ui_theme::UiColorRole::SurfaceToolbar),
        assign(colors.panel, ui_theme::UiColorRole::SurfacePanel),
        assign(colors.inset, ui_theme::UiColorRole::SurfaceInset),
        assign(colors.card, ui_theme::UiColorRole::SurfaceRaised),
        assign(colors.cardHover, ui_theme::UiColorRole::SurfaceRaisedHover),
        assign(colors.control, ui_theme::UiColorRole::SurfaceControl),
        assign(colors.controlHover, ui_theme::UiColorRole::SurfaceControlHover),
        assign(colors.border, ui_theme::UiColorRole::Border),
        assign(colors.borderStrong, ui_theme::UiColorRole::BorderStrong),
        assign(colors.text, ui_theme::UiColorRole::TextPrimary),
        assign(colors.secondary, ui_theme::UiColorRole::TextSecondary),
        assign(colors.muted, ui_theme::UiColorRole::TextDisabled),
        assign(colors.textOnAccent, ui_theme::UiColorRole::TextOnAccent),
        assign(colors.accent, ui_theme::UiColorRole::Accent),
        assign(colors.accentHover, ui_theme::UiColorRole::AccentHovered),
        assign(colors.error, ui_theme::UiColorRole::Error),
        assign(colors.danger, ui_theme::UiColorRole::Danger),
        assign(colors.dangerHover, ui_theme::UiColorRole::DangerHovered),
        assign(colors.surfaceActive, ui_theme::UiColorRole::SurfaceActive),
        assign(colors.surfaceSelected, ui_theme::UiColorRole::SurfaceSelected),
        assign(colors.popup, ui_theme::UiColorRole::SurfacePopup),
        assign(colors.popupBorder, ui_theme::UiColorRole::SurfacePopupBorder),
        assign(colors.search, ui_theme::UiColorRole::SurfaceSearch),
        assign(colors.pathField, ui_theme::UiColorRole::SurfacePathField),
        assign(colors.metadata, ui_theme::UiColorRole::SurfaceMetadata),
        assign(colors.thumbnail, ui_theme::UiColorRole::SurfaceThumbnail),
        assign(colors.modal, ui_theme::UiColorRole::SurfaceModal),
        assign(colors.modalHeader, ui_theme::UiColorRole::SurfaceModalHeader),
        assign(colors.modalFooter, ui_theme::UiColorRole::SurfaceModalFooter),
        assign(colors.modalSidebar, ui_theme::UiColorRole::SurfaceModalSidebar),
        assign(colors.modalSidebarInset, ui_theme::UiColorRole::SurfaceModalSidebarInset),
        assign(colors.modalAccent, ui_theme::UiColorRole::SurfaceModalAccent),
        assign(colors.modalAccentHover, ui_theme::UiColorRole::SurfaceModalAccentHovered),
        assign(colors.statusBar, ui_theme::UiColorRole::SurfaceStatusBar),
        assign(colors.navigationShadow, ui_theme::UiColorRole::NavigationShadow),
        assign(colors.divider, ui_theme::UiColorRole::Divider),
        assign(colors.transparentOverlay, ui_theme::UiColorRole::OverlayTransparent),
        assign(colors.dimOverlay, ui_theme::UiColorRole::OverlayDim),
        assign(colors.tabInactive, ui_theme::UiColorRole::TabInactive),
        assign(colors.settingsButton, ui_theme::UiColorRole::SettingsButton),
        assign(colors.scrollbarTrack, ui_theme::UiColorRole::ScrollbarTrack),
        assign(colors.scrollbarGrab, ui_theme::UiColorRole::ScrollbarGrab),
        assign(colors.tagNeutralFill, ui_theme::UiColorRole::TagNeutralFill),
        assign(colors.tagNeutralBorder, ui_theme::UiColorRole::TagNeutralBorder),
        assign(colors.tagNeutralText, ui_theme::UiColorRole::TagNeutralText),
        assign(colors.tagInfoFill, ui_theme::UiColorRole::TagInfoFill),
        assign(colors.tagInfoBorder, ui_theme::UiColorRole::TagInfoBorder),
        assign(colors.tagInfoText, ui_theme::UiColorRole::TagInfoText),
        assign(colors.tagSuccessFill, ui_theme::UiColorRole::TagSuccessFill),
        assign(colors.tagSuccessBorder, ui_theme::UiColorRole::TagSuccessBorder),
        assign(colors.tagSuccessText, ui_theme::UiColorRole::TagSuccessText),
        assign(colors.tagWarningFill, ui_theme::UiColorRole::TagWarningFill),
        assign(colors.tagWarningBorder, ui_theme::UiColorRole::TagWarningBorder),
        assign(colors.tagWarningText, ui_theme::UiColorRole::TagWarningText),
        assign(colors.tagErrorFill, ui_theme::UiColorRole::TagErrorFill),
        assign(colors.tagErrorBorder, ui_theme::UiColorRole::TagErrorBorder),
        assign(colors.tagErrorText, ui_theme::UiColorRole::TagErrorText),
        assign(colors.checkboxOnFill, ui_theme::UiColorRole::CheckboxOnFill),
        assign(colors.toggleOnFill, ui_theme::UiColorRole::ToggleOnFill),
        assign(colors.toggleOffFill, ui_theme::UiColorRole::ToggleOffFill),
    };
    for (const auto& result : colorResults) {
        if (result.IsErr()) {
            return Result<DrawContext>::Err(result.GetError(), std::string(result.GetMessage()));
        }
    }

    if (!fonts.heading.handle.IsValid() || !fonts.ui.handle.IsValid() ||
        !fonts.small.handle.IsValid() || fonts.heading.sizePx <= 0.0F || fonts.ui.sizePx <= 0.0F ||
        fonts.small.sizePx <= 0.0F) {
        return Result<DrawContext>::Err(ErrorCode::InvalidData,
                                        "ProjectManager visual preview runtime is incomplete");
    }

    auto canvas = dgui::DguiCanvas::Create(frame);
    if (canvas.IsErr()) {
        return Result<DrawContext>::Err(canvas.GetError(), std::string(canvas.GetMessage()));
    }

    return Result<DrawContext>::Ok(DrawContext{
        .dgui = &context,
        .canvas = std::move(canvas).Unwrap(),
        .colors = colors,
        .fonts = fonts,
    });
}

[[nodiscard]] auto Min(const dgui::DguiVec2& origin, const ProjectManagerVisualRect& rect) noexcept
    -> dgui::DguiVec2 {
    return dgui::DguiVec2{origin.x + rect.x, origin.y + rect.y};
}

[[nodiscard]] auto Max(const dgui::DguiVec2& origin, const ProjectManagerVisualRect& rect) noexcept
    -> dgui::DguiVec2 {
    return dgui::DguiVec2{origin.x + rect.x + rect.width, origin.y + rect.y + rect.height};
}

[[nodiscard]] auto TextSize(const ui_theme::UiFontBinding& font, std::string_view text) noexcept
    -> dgui::DguiVec2 {
    auto measured = dgui::MeasureText(font, text);
    return measured.IsOk() ? measured.Unwrap() : dgui::DguiVec2{};
}

[[nodiscard]] auto SnapTextPosition(const dgui::DguiCanvas& canvas,
                                    const dgui::DguiVec2& pos) noexcept -> dgui::DguiVec2 {
    const float value = canvas.FramebufferScale();
    return dgui::DguiVec2{std::round(pos.x * value) / value, std::round(pos.y * value) / value};
}

auto Text(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font, const dgui::DguiVec2& pos,
          dgui::DguiColor color, std::string_view text) noexcept -> void {
    canvas.AddText(font, SnapTextPosition(canvas, pos), color, text);
}

auto ClippedText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                 const dgui::DguiVec2& pos, dgui::DguiColor color, std::string_view text,
                 const dgui::DguiVec2& clipMin, const dgui::DguiVec2& clipMax) noexcept -> void {
    canvas.AddTextClipped(font, SnapTextPosition(canvas, pos), color, text, clipMin, clipMax);
}

[[nodiscard]] auto OpenPopup(const DrawContext& context, std::string_view id) -> Result<void> {
    auto opened = context.canvas.OpenPopup(id);
    if (opened.IsErr()) {
        return Result<void>::Err(opened.GetError(), std::string(opened.GetMessage()));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CloseCurrentPopup(const DrawContext& context) -> Result<void> {
    auto closed = context.canvas.CloseCurrentPopup();
    if (closed.IsErr()) {
        return Result<void>::Err(closed.GetError(), std::string(closed.GetMessage()));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto IsPopupOpen(const DrawContext& context, std::string_view id) -> Result<bool> {
    auto open = context.canvas.IsPopupOpen(id);
    if (open.IsErr()) {
        return Result<bool>::Err(open.GetError(), std::string(open.GetMessage()));
    }
    return open;
}

[[nodiscard]] auto SetCanvasCursor(const DrawContext& context, dgui::DguiVec2 position)
    -> Result<void> {
    return context.canvas.SetCursorScreenPosition(position);
}

[[nodiscard]] auto SetCanvasItemWidth(const DrawContext& context, float width) -> Result<void> {
    return context.canvas.SetNextItemWidth(width);
}

[[nodiscard]] auto SetCanvasWindowPlacement(const DrawContext& context, dgui::DguiVec2 position,
                                            dgui::DguiVec2 size) -> Result<void> {
    auto placed = context.canvas.SetNextWindowPosition(position);
    if (placed.IsErr()) {
        return placed;
    }
    return context.canvas.SetNextWindowSize(size);
}

[[nodiscard]] auto AddCanvasDummy(const DrawContext& context, dgui::DguiVec2 size)
    -> Result<void> {
    return context.canvas.Dummy(size);
}

[[nodiscard]] auto EscapePressed(const DrawContext& context)
    -> Result<dgui::DguiCanvasKeyPressResult> {
    return context.canvas.KeyPressed(dgui::DguiCanvasKey::Escape);
}

[[nodiscard]] auto Icon(const DrawContext& context, ui_theme::EditorIconRole role,
                        const dgui::DguiVec2& min, const dgui::DguiVec2& max, dgui::DguiColor tint)
    -> Result<void> {
    auto icon = context.dgui->Ui()->icons->Icon(role);
    if (icon.IsErr()) {
        return Result<void>::Err(icon.GetError(), "ProjectManager visual preview icon: " +
                                                      std::string(icon.GetMessage()));
    }
    const auto desc = icon.Unwrap();
    context.canvas.AddImage(
        desc.texture, min, max,
        dgui::DguiUvRect{.u0 = desc.uv.u0, .v0 = desc.uv.v0, .u1 = desc.uv.u1, .v1 = desc.uv.v1},
        tint);
    return Result<void>::Ok();
}

[[nodiscard]] auto Button(const DrawContext& context, const char* id, std::string_view label,
                          ui_theme::EditorIconRole role, const dgui::DguiVec2& min,
                          const dgui::DguiVec2& max, ButtonTone tone,
                          ButtonContentLayout contentLayout = ButtonContentLayout::Centered,
                          ButtonIconTone iconTone = ButtonIconTone::Inherit, bool drawIcon = true)
    -> Result<bool> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = id,
        .rect = dgui::DguiRect{.min = min, .max = max},
    });
    if (hit.IsErr()) {
        return Result<bool>::Err(hit.GetError(), std::string(hit.GetMessage()));
    }
    const bool clicked = hit.Unwrap().pressed;
    const bool hovered = hit.Unwrap().hovered;
    const bool active = hit.Unwrap().active;

    dgui::DguiColor fill = hovered ? context.colors.controlHover : context.colors.control;
    dgui::DguiColor border = hovered ? context.colors.borderStrong : context.colors.border;
    dgui::DguiColor foreground = context.colors.text;
    if (tone == ButtonTone::Primary) {
        fill = hovered ? context.colors.accentHover : context.colors.accent;
        border = fill;
        foreground = context.colors.textOnAccent;
    } else if (tone == ButtonTone::Danger) {
        foreground = context.colors.error;
        border = hovered ? context.colors.error : context.colors.border;
    }
    if (active && tone != ButtonTone::Primary) {
        fill = context.colors.popup;
    }
    context.canvas.AddRectFilled(min, max, fill, 4.0F);
    context.canvas.AddRect(min, max, border, 4.0F);

    constexpr float kIconSize = 24.0F;
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, label);
    float iconX = 0.0F;
    float textX = 0.0F;
    if (!drawIcon) {
        textX = min.x + (max.x - min.x - labelSize.x) * 0.5F;
    } else if (contentLayout == ButtonContentLayout::ActionColumns) {
        auto content = ResolveProjectManagerVisualActionContentLayout(max.x - min.x);
        if (content.IsErr()) {
            return Result<bool>::Err(content.GetError(), std::string(content.GetMessage()));
        }
        iconX = min.x + content.Unwrap().iconX;
        textX = min.x + content.Unwrap().textX;
    } else {
        constexpr float kIconTextGap = 10.0F;
        auto content = ResolveProjectManagerVisualCenteredContentLayout(max.x - min.x, kIconSize,
                                                                        kIconTextGap, labelSize.x);
        if (content.IsErr()) {
            return Result<bool>::Err(content.GetError(), std::string(content.GetMessage()));
        }
        iconX = min.x + content.Unwrap().iconX;
        textX = min.x + content.Unwrap().textX;
    }
    auto vertical =
        ResolveProjectManagerVisualButtonVerticalLayout(max.y - min.y, kIconSize, labelSize.y);
    if (vertical.IsErr()) {
        return Result<bool>::Err(vertical.GetError(), std::string(vertical.GetMessage()));
    }
    if (drawIcon) {
        const dgui::DguiVec2 iconMin{iconX, min.y + vertical.Unwrap().iconY};
        const dgui::DguiColor iconForeground =
            iconTone == ButtonIconTone::Accent ? context.colors.accent : foreground;
        auto icon =
            Icon(context, role, iconMin,
                 dgui::DguiVec2{iconMin.x + kIconSize, iconMin.y + kIconSize}, iconForeground);
        if (icon.IsErr()) {
            return Result<bool>::Err(icon.GetError(), std::string(icon.GetMessage()));
        }
    }
    Text(context.canvas, context.fonts.ui, dgui::DguiVec2{textX, min.y + vertical.Unwrap().textY},
         foreground, label);
    return Result<bool>::Ok(clicked);
}

[[nodiscard]] auto TextButton(const DrawContext& context, const char* id, std::string_view label,
                              const dgui::DguiVec2& min, const dgui::DguiVec2& max, ButtonTone tone,
                              bool enabled = true) -> Result<bool> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = id,
        .rect = dgui::DguiRect{.min = min, .max = max},
        .disabled = !enabled,
    });
    if (hit.IsErr()) {
        return Result<bool>::Err(hit.GetError(), std::string(hit.GetMessage()));
    }
    const bool pressed = hit.Unwrap().pressed;
    const bool hovered = hit.Unwrap().hovered;
    const bool active = hit.Unwrap().active;

    dgui::DguiColor fill = hovered ? context.colors.controlHover : context.colors.control;
    dgui::DguiColor border = hovered ? context.colors.borderStrong : context.colors.border;
    dgui::DguiColor foreground = enabled ? context.colors.text : context.colors.muted;
    if (tone == ButtonTone::Primary && enabled) {
        fill = hovered ? context.colors.accentHover : context.colors.accent;
        border = fill;
        foreground = context.colors.textOnAccent;
    } else if (tone == ButtonTone::Danger && enabled) {
        fill = hovered ? context.colors.dangerHover : context.colors.danger;
        border = fill;
        foreground = context.colors.textOnAccent;
    }
    if (active && tone == ButtonTone::Secondary) {
        fill = context.colors.popup;
    }
    context.canvas.AddRectFilled(min, max, fill, 4.0F);
    context.canvas.AddRect(min, max, border, 4.0F);
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, label);
    Text(context.canvas, context.fonts.ui,
         dgui::DguiVec2{min.x + (max.x - min.x - labelSize.x) * 0.5F,
                        min.y + (max.y - min.y - labelSize.y) * 0.5F - 1.0F},
         foreground, label);
    return Result<bool>::Ok(pressed);
}

[[nodiscard]] auto Projects() noexcept -> std::span<const FakeProject> {
    static constexpr FakeProject kProjects[] = {
        {.stableId = "preview.project.fft_ocean",
         .name = "FFT Ocean",
         .path = R"(D:\project\FFT OCEAN)",
         .meta = "Duct 0.1.0-dev   |   Edited 2026-07-02 11:45",
         .favorite = true,
         .tags = {FakeTag{"C++"}, FakeTag{"Vulkan"}, FakeTag{"WIP", TagTone::Warning}},
         .tagCount = 3,
         .engineVersion = "0.1.0-dev",
         .created = "2026-06-18",
         .lastEdited = "2026-07-02",
         .projectType = "C++ Project"},
        {.stableId = "preview.project.material_lab",
         .name = "Material Lab",
         .path = R"(D:\duct\samples\material_lab)",
         .meta = "Duct 0.1.0-dev   |   Edited 2026-07-01 15:28",
         .tags = {FakeTag{"C++"}, FakeTag{"Vulkan"}, FakeTag{"Sample", TagTone::Info}},
         .tagCount = 3,
         .engineVersion = "0.1.0-dev",
         .created = "2026-06-20",
         .lastEdited = "2026-07-01",
         .projectType = "C++ Project"},
        {.stableId = "preview.project.duct_sandbox",
         .name = "Duct Sandbox",
         .path = R"(D:\duct\sandbox)",
         .meta = "Duct 0.1.0-dev   |   Edited 2026-06-29 18:02",
         .tags = {FakeTag{"C++"}, FakeTag{"Vulkan"}, FakeTag{"Jolt"},
                  FakeTag{"WIP", TagTone::Warning}},
         .tagCount = 4,
         .engineVersion = "0.1.0-dev",
         .created = "2026-06-10",
         .lastEdited = "2026-06-29",
         .projectType = "C++ Project"},
        {.stableId = "preview.project.desert_test",
         .name = "Desert Test",
         .path = R"(D:\project\Desert Test)",
         .meta = "Duct 0.0.9   |   Edited 2026-06-20 09:11",
         .status = "Needs Upgrade",
         .statusTone = TagTone::Warning,
         .engineVersion = "0.0.9",
         .created = "2026-05-30",
         .lastEdited = "2026-06-20",
         .projectType = "C++ Project"},
        {.stableId = "preview.project.old_prototype",
         .name = "Old Prototype",
         .path = R"(D:\backup\old_prototype)",
         .meta = "Duct 0.0.7   |   Edited 2026-05-11 22:17",
         .status = "Missing Path",
         .statusTone = TagTone::Error,
         .missingPath = true,
         .engineVersion = "0.0.7",
         .created = "2026-04-01",
         .lastEdited = "2026-05-11",
         .projectType = "C++ Project"},
    };
    return kProjects;
}

[[nodiscard]] auto Templates() noexcept -> std::span<const FakeTemplate> {
    static constexpr FakeTemplate kTemplates[] = {
        {.stableId = "preview.template.empty_project",
         .name = "Empty Project",
         .category = "Built-in Template",
         .descriptionLine1 = "Clean project with an empty",
         .descriptionLine2 = "default scene.",
         .engineVersion = "Duct 0.1+",
         .source = TemplateSource::BuiltIn,
         .tags = {FakeTag{"Built-in", TagTone::Warning}, FakeTag{"Duct 0.1+"}},
         .tagCount = 2,
         .includes = {"Empty default scene", "Content and Config directories",
                      "Default engine configuration", "Project manifest"},
         .includeCount = 4},
        {.stableId = "preview.template.basic_3d",
         .name = "Basic 3D",
         .category = "Built-in Template",
         .descriptionLine1 = "Starter scene with camera, light,",
         .descriptionLine2 = "and test geometry.",
         .engineVersion = "Duct 0.1+",
         .source = TemplateSource::BuiltIn,
         .tags = {FakeTag{"Built-in", TagTone::Warning}, FakeTag{"Duct 0.1+"}},
         .tagCount = 2,
         .includes = {"Camera and directional light", "Primitive test scene",
                      "Default input profile", "Project manifest"},
         .includeCount = 4},
        {.stableId = "preview.template.material_lab",
         .name = "Material Lab",
         .category = "Built-in Template",
         .descriptionLine1 = "Focused workspace for shader and",
         .descriptionLine2 = "material iteration.",
         .engineVersion = "Duct 0.1+",
         .source = TemplateSource::BuiltIn,
         .tags = {FakeTag{"Built-in", TagTone::Warning}, FakeTag{"Rendering", TagTone::Info}},
         .tagCount = 2,
         .includes = {"Material preview scene", "Lighting presets", "Shader sample assets",
                      "Project manifest"},
         .includeCount = 4},
        {.stableId = "preview.template.first_person",
         .name = "First Person",
         .category = "Custom Template",
         .descriptionLine1 = "Movement, camera, and basic",
         .descriptionLine2 = "interaction setup.",
         .engineVersion = "Duct 0.1+",
         .source = TemplateSource::Custom,
         .tags = {FakeTag{"Custom"}, FakeTag{"Gameplay", TagTone::Success}},
         .tagCount = 2,
         .includes = {"First-person controller", "Input action map", "Interaction sample",
                      "Project manifest"},
         .includeCount = 4},
        {.stableId = "preview.template.physics_sandbox",
         .name = "Physics Sandbox",
         .category = "Custom Template",
         .descriptionLine1 = "Simple testbed for rigid bodies",
         .descriptionLine2 = "and scene experiments.",
         .engineVersion = "Duct 0.1+",
         .source = TemplateSource::Custom,
         .tags = {FakeTag{"Custom"}, FakeTag{"Jolt", TagTone::Success}},
         .tagCount = 2,
         .includes = {"Rigid-body test scene", "Collision layers", "Physics debug setup",
                      "Project manifest"},
         .includeCount = 4},
    };
    return kTemplates;
}

void CopyPreviewBuffer(char* destination, std::size_t capacity, std::string_view source) {
    if (capacity == 0) {
        return;
    }
    const std::size_t count = std::min(capacity - 1, source.size());
    std::copy_n(source.data(), count, destination);
    destination[count] = '\0';
}

void OpenNewProjectModal(ProjectManagerVisualPreviewState& state, int templateIndex) {
    if (!state.newProjectInitialized) {
        CopyPreviewBuffer(state.newProjectLocation, sizeof(state.newProjectLocation),
                          state.settingsProjectLocation);
        state.newProjectInitialized = true;
    }
    state.newProjectTemplateIndex =
        std::clamp(templateIndex, 0, static_cast<int>(Templates().size()) - 1);
    state.newProjectOpen = true;
}

void OpenSaveTemplateModal(ProjectManagerVisualPreviewState& state, int sourceProjectIndex) {
    state.saveTemplateSourceProjectIndex =
        std::clamp(sourceProjectIndex, 0, static_cast<int>(Projects().size()) - 1);
    const FakeProject& source =
        Projects()[static_cast<std::size_t>(state.saveTemplateSourceProjectIndex)];
    const std::string defaultName = std::string(source.name) + " Template";
    CopyPreviewBuffer(state.saveTemplateName, sizeof(state.saveTemplateName), defaultName);
    state.saveTemplateDescription[0] = '\0';
    state.saveTemplateIncludeContent = true;
    state.saveTemplateIncludeConfig = true;
    state.saveTemplateIncludeDefaultScene = true;
    state.saveTemplateOpen = true;
}

void OpenConfirmationModal(ProjectManagerVisualPreviewState& state,
                           ProjectManagerVisualConfirmation confirmation, int index) {
    state.pendingConfirmation = confirmation;
    state.pendingConfirmationIndex = index;
    state.confirmationOpen = true;
}

void ClearConfirmation(ProjectManagerVisualPreviewState& state) {
    state.pendingConfirmation = ProjectManagerVisualConfirmation::None;
    state.pendingConfirmationIndex = 0;
    state.confirmationOpen = false;
}

[[nodiscard]] auto IsBlank(std::string_view value) noexcept -> bool {
    return std::all_of(value.begin(), value.end(), [](char character) {
        return std::isspace(static_cast<unsigned char>(character)) != 0;
    });
}

[[nodiscard]] auto HasInvalidProjectNameCharacter(std::string_view value) noexcept -> bool {
    constexpr std::string_view kInvalidCharacters = R"(<>:"/\|?*)";
    return std::any_of(value.begin(), value.end(), [](char character) {
        const auto code = static_cast<unsigned char>(character);
        return code < 32 || kInvalidCharacters.find(character) != std::string_view::npos;
    });
}

[[nodiscard]] auto ResolveNewProjectPath(const ProjectManagerVisualPreviewState& state)
    -> std::string {
    std::string path = state.newProjectLocation;
    while (!path.empty() && (path.back() == '\\' || path.back() == '/')) {
        path.pop_back();
    }
    if (!path.empty() && !IsBlank(state.newProjectName)) {
        path.push_back('\\');
        path.append(state.newProjectName);
    }
    return path;
}

[[nodiscard]] auto ContainsAsciiCaseInsensitive(std::string_view text,
                                                std::string_view query) noexcept -> bool {
    if (query.empty()) {
        return true;
    }
    return std::search(text.begin(), text.end(), query.begin(), query.end(),
                       [](char left, char right) {
                           return std::tolower(static_cast<unsigned char>(left)) ==
                                  std::tolower(static_cast<unsigned char>(right));
                       }) != text.end();
}

[[nodiscard]] auto TemplateMatches(const FakeTemplate& item, int filter,
                                   std::string_view query) noexcept -> bool {
    const bool sourceMatches = filter == 0 ||
                               (filter == 1 && item.source == TemplateSource::BuiltIn) ||
                               (filter == 2 && item.source == TemplateSource::Custom);
    return sourceMatches && (ContainsAsciiCaseInsensitive(item.name, query) ||
                             ContainsAsciiCaseInsensitive(item.category, query));
}

[[nodiscard]] auto BadgeColors(const DrawContext& context, TagTone tone) noexcept
    -> std::array<dgui::DguiColor, 3> {
    switch (tone) {
    case TagTone::Info:
        return {context.colors.tagInfoFill, context.colors.tagInfoBorder, context.colors.tagInfoText};
    case TagTone::Success:
        return {context.colors.tagSuccessFill, context.colors.tagSuccessBorder, context.colors.tagSuccessText};
    case TagTone::Warning:
        return {context.colors.tagWarningFill, context.colors.tagWarningBorder, context.colors.accent};
    case TagTone::Error:
        return {context.colors.tagErrorFill, context.colors.tagErrorBorder, context.colors.error};
    case TagTone::Neutral:
        return {context.colors.tagNeutralFill, context.colors.border, context.colors.secondary};
    }
    return {context.colors.tagNeutralFill, context.colors.border, context.colors.secondary};
}

[[nodiscard]] auto BadgeWidth(const DrawContext& context, std::string_view label) noexcept
    -> float {
    return TextSize(context.fonts.small, label).x + 20.0F;
}

auto Badge(const DrawContext& context, std::string_view label, TagTone tone,
           const dgui::DguiVec2& min) noexcept -> void {
    const auto colors = BadgeColors(context, tone);
    const float width = BadgeWidth(context, label);
    const dgui::DguiVec2 max{min.x + width, min.y + 28.0F};
    context.canvas.AddRectFilled(min, max, colors[0], 4.0F);
    context.canvas.AddRect(min, max, colors[1], 4.0F);
    const dgui::DguiVec2 size = TextSize(context.fonts.small, label);
    Text(context.canvas, context.fonts.small,
         dgui::DguiVec2{min.x + (width - size.x) * 0.5F, min.y + (28.0F - size.y) * 0.5F - 1.0F},
         colors[2], label);
}

[[nodiscard]] auto TemplateFilterButton(const DrawContext& context, const char* id,
                                        std::string_view label, bool selected,
                                        const dgui::DguiVec2& min, const dgui::DguiVec2& max)
    -> Result<bool> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = id,
        .rect = dgui::DguiRect{.min = min, .max = max},
    });
    if (hit.IsErr()) {
        return Result<bool>::Err(hit.GetError(), std::string(hit.GetMessage()));
    }
    const bool clicked = hit.Unwrap().pressed;
    const bool hovered = hit.Unwrap().hovered;

    const dgui::DguiColor fill =
        selected ? context.colors.surfaceSelected
                 : (hovered ? context.colors.controlHover : context.colors.control);
    const dgui::DguiColor border = selected ? context.colors.accent : context.colors.border;
    context.canvas.AddRectFilled(min, max, fill, 4.0F);
    context.canvas.AddRect(min, max, border, 4.0F);
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, label);
    Text(context.canvas, context.fonts.ui,
         dgui::DguiVec2{min.x + (max.x - min.x - labelSize.x) * 0.5F,
                        min.y + (max.y - min.y - labelSize.y) * 0.5F - 1.0F},
         selected ? context.colors.accent : context.colors.secondary, label);
    return Result<bool>::Ok(clicked);
}

[[nodiscard]] auto DrawSearchField(const DrawContext& context, const char* id, const char* hint,
                                   char* buffer, std::size_t bufferSize, const dgui::DguiVec2& min,
                                   const dgui::DguiVec2& max) -> Result<void> {
    context.canvas.AddRectFilled(min, max, context.colors.search, 4.0F);
    context.canvas.AddRect(min, max, context.colors.border, 4.0F);
    const float height = max.y - min.y;
    constexpr float kIconSize = 24.0F;
    const dgui::DguiVec2 searchIconMin{min.x + 12.0F, min.y + (height - kIconSize) * 0.5F};
    auto searchIcon = Icon(context, ui_theme::EditorIconRole::ProjectManagerSearch, searchIconMin,
                           dgui::DguiVec2{searchIconMin.x + kIconSize, searchIconMin.y + kIconSize},
                           context.colors.muted);
    if (searchIcon.IsErr()) {
        return searchIcon;
    }

    auto cursor = SetCanvasCursor(context, dgui::DguiVec2{min.x + 42.0F, min.y});
    if (cursor.IsErr()) {
        return cursor;
    }
    auto itemWidth = SetCanvasItemWidth(context, max.x - min.x - 50.0F);
    if (itemWidth.IsErr()) {
        return itemWidth;
    }
    const dgui::DguiVec2 inputPadding{0.0F,
                                      std::max(0.0F, (height - context.fonts.ui.sizePx) * 0.5F)};
    auto inputStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::TransparentInput,
        .padding = inputPadding,
        .firstColor = context.colors.transparentOverlay,
    });
    if (inputStyleResult.IsErr()) {
        return Result<void>::Err(inputStyleResult.GetError(),
                                 std::string(inputStyleResult.GetMessage()));
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    auto input = context.canvas.TextInput(dgui::DguiCanvasTextInputDesc{
        .stableId = id,
        .placeholder = hint,
        .buffer = buffer,
        .bufferSize = bufferSize,
        .width = max.x - min.x - 50.0F,
    });
    if (input.IsErr()) {
        return Result<void>::Err(input.GetError(), std::string(input.GetMessage()));
    }
    return Result<void>::Ok();
}

void DrawSettingsControlFrame(const DrawContext& context, const dgui::DguiVec2& min,
                              const dgui::DguiVec2& max, bool hovered, bool active) {
    const dgui::DguiColor fill =
        active ? context.colors.surfaceActive
               : (hovered ? context.colors.controlHover : context.colors.control);
    const dgui::DguiColor border =
        active ? context.colors.accent
               : (hovered ? context.colors.borderStrong : context.colors.border);
    context.canvas.AddRectFilled(min, max, fill, 4.0F);
    context.canvas.AddRect(min, max, border, 4.0F, active ? 1.5F : 1.0F);
}

void DrawSettingsSectionHeader(const DrawContext& context, std::string_view label,
                               const dgui::DguiVec2& min, float width) {
    constexpr float kAccentWidth = 3.0F;
    constexpr float kAccentHeight = 18.0F;
    context.canvas.AddRectFilled(dgui::DguiVec2{min.x, min.y + 6.0F},
                                 dgui::DguiVec2{min.x + kAccentWidth, min.y + 6.0F + kAccentHeight},
                                 context.colors.accent, 1.0F);
    Text(context.canvas, context.fonts.ui, dgui::DguiVec2{min.x + 12.0F, min.y + 5.0F},
         context.colors.text, label);
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, label);
    context.canvas.AddLine(dgui::DguiVec2{min.x + 24.0F + labelSize.x, min.y + 15.0F},
                           dgui::DguiVec2{min.x + width, min.y + 15.0F}, context.colors.border);
}

void DrawSettingsRowLabel(const DrawContext& context, std::string_view label,
                          const dgui::DguiVec2& min, const dgui::DguiVec2& max, float controlLeft) {
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, label);
    Text(context.canvas, context.fonts.ui,
         dgui::DguiVec2{min.x, min.y + (max.y - min.y - labelSize.y) * 0.5F - 1.0F},
         context.colors.secondary, label);
    context.canvas.AddLine(dgui::DguiVec2{min.x, max.y - 1.0F},
                           dgui::DguiVec2{controlLeft - 16.0F, max.y - 1.0F}, context.colors.divider);
}

[[nodiscard]] auto DrawSettingsSelect(const DrawContext& context, const char* id,
                                      std::span<const char* const> items, int& selectedIndex,
                                      const dgui::DguiVec2& min, const dgui::DguiVec2& max)
    -> Result<void> {
    if (items.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager settings select requires options");
    }
    selectedIndex = std::clamp(selectedIndex, 0, static_cast<int>(items.size()) - 1);

    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = id,
        .rect = dgui::DguiRect{.min = min, .max = max},
    });
    if (hit.IsErr()) {
        return Result<void>::Err(hit.GetError(), std::string(hit.GetMessage()));
    }
    const std::string popupId = std::string(id) + ".popup";
    const bool hovered = hit.Unwrap().hovered;
    auto popupOpen = IsPopupOpen(context, popupId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(popupOpen.GetError(), std::string(popupOpen.GetMessage()));
    }
    const bool active = hit.Unwrap().active || popupOpen.Unwrap();
    if (hit.Unwrap().pressed) {
        auto opened = OpenPopup(context, popupId);
        if (opened.IsErr()) {
            return opened;
        }
    }

    DrawSettingsControlFrame(context, min, max, hovered, active);
    const char* selected = items[static_cast<std::size_t>(selectedIndex)];
    const dgui::DguiVec2 selectedSize = TextSize(context.fonts.ui, selected);
    Text(context.canvas, context.fonts.ui,
         dgui::DguiVec2{min.x + 14.0F, min.y + (max.y - min.y - selectedSize.y) * 0.5F - 1.0F},
         context.colors.text, selected);
    constexpr float kChevronSize = 20.0F;
    const dgui::DguiVec2 chevronMin{max.x - 30.0F, min.y + (max.y - min.y - kChevronSize) * 0.5F};
    auto chevron = Icon(context, ui_theme::EditorIconRole::ProjectManagerSortChevron, chevronMin,
                        dgui::DguiVec2{chevronMin.x + kChevronSize, chevronMin.y + kChevronSize},
                        context.colors.secondary);

    auto popupPlacement = SetCanvasWindowPlacement(
        context, dgui::DguiVec2{min.x, max.y + 4.0F}, dgui::DguiVec2{max.x - min.x, 0.0F});
    if (popupPlacement.IsErr()) {
        return popupPlacement;
    }
    auto popupStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::Popup,
        .padding = dgui::DguiVec2{6.0F, 6.0F},
        .firstColor = context.colors.popup,
        .secondColor = context.colors.popupBorder,
    });
    if (popupStyleResult.IsErr()) {
        return Result<void>::Err(popupStyleResult.GetError(),
                                 std::string(popupStyleResult.GetMessage()));
    }
    auto popupStyle = std::move(popupStyleResult).Unwrap();
    auto popupScopeResult =
        context.canvas.BeginPopupScope(dgui::DguiCanvasPopupDesc{.stableId = popupId});
    if (popupScopeResult.IsErr()) {
        return Result<void>::Err(popupScopeResult.GetError(),
                                 std::string(popupScopeResult.GetMessage()));
    }
    auto popupScope = std::move(popupScopeResult).Unwrap();
    if (popupScope.IsVisible()) {
        for (int index = 0; index < static_cast<int>(items.size()); ++index) {
            auto option = context.canvas.SelectOption(dgui::DguiCanvasSelectOptionDesc{
                .stableId = popupId + "." + std::to_string(index),
                .label = items[static_cast<std::size_t>(index)],
                .selected = selectedIndex == index,
            });
            if (option.IsErr()) {
                return Result<void>::Err(option.GetError(), std::string(option.GetMessage()));
            }
            if (option.Unwrap().pressed) {
                selectedIndex = index;
            }
        }
    }

    if (chevron.IsErr()) {
        return chevron;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawProjectLocationControl(const DrawContext& context, const char* id,
                                              char* buffer, std::size_t bufferSize,
                                              const dgui::DguiVec2& min, const dgui::DguiVec2& max)
    -> Result<void> {
    constexpr float kBrowseWidth = 44.0F;
    constexpr float kControlGap = 8.0F;
    const dgui::DguiVec2 fieldMax{max.x - kBrowseWidth - kControlGap, max.y};

    context.canvas.AddRectFilled(min, fieldMax, context.colors.control, 4.0F);
    auto cursor = SetCanvasCursor(context, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto itemWidth = SetCanvasItemWidth(context, fieldMax.x - min.x);
    if (itemWidth.IsErr()) {
        return itemWidth;
    }
    auto inputStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::TransparentInput,
        .padding =
            dgui::DguiVec2{12.0F,
                           std::max(0.0F, (fieldMax.y - min.y - context.fonts.ui.sizePx) * 0.5F)},
        .firstColor = context.colors.transparentOverlay,
    });
    if (inputStyleResult.IsErr()) {
        return Result<void>::Err(inputStyleResult.GetError(),
                                 std::string(inputStyleResult.GetMessage()));
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    const std::string fieldId = std::string(id) + ".location";
    auto input = context.canvas.TextInput(dgui::DguiCanvasTextInputDesc{
        .stableId = fieldId,
        .buffer = buffer,
        .bufferSize = bufferSize,
        .width = fieldMax.x - min.x,
    });
    if (input.IsErr()) {
        return Result<void>::Err(input.GetError(), std::string(input.GetMessage()));
    }
    const bool fieldHovered = input.Unwrap().hovered;
    const bool fieldActive = input.Unwrap().active;
    inputStyle.Reset();
    context.canvas.AddRect(
        min, fieldMax,
        fieldActive ? context.colors.accent
                    : (fieldHovered ? context.colors.borderStrong : context.colors.border),
        4.0F, fieldActive ? 1.5F : 1.0F);

    const dgui::DguiVec2 browseMin{max.x - kBrowseWidth, min.y};
    const std::string browseId = std::string(id) + ".browse";
    auto browse = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = browseId,
        .rect = dgui::DguiRect{.min = browseMin, .max = max},
    });
    if (browse.IsErr()) {
        return Result<void>::Err(browse.GetError(), std::string(browse.GetMessage()));
    }
    const bool browseHovered = browse.Unwrap().hovered;
    const bool browseActive = browse.Unwrap().active;
    DrawSettingsControlFrame(context, browseMin, max, browseHovered, browseActive);
    constexpr float kIconSize = 20.0F;
    const dgui::DguiVec2 iconMin{browseMin.x + (kBrowseWidth - kIconSize) * 0.5F,
                                 browseMin.y + (max.y - min.y - kIconSize) * 0.5F};
    auto folder = Icon(context, ui_theme::EditorIconRole::ProjectManagerOpenFolder, iconMin,
                       dgui::DguiVec2{iconMin.x + kIconSize, iconMin.y + kIconSize},
                       browseHovered ? context.colors.text : context.colors.secondary);
    return folder;
}

[[nodiscard]] auto DrawNewProjectInput(const DrawContext& context, const char* id, char* buffer,
                                       std::size_t bufferSize, const dgui::DguiVec2& min,
                                       const dgui::DguiVec2& max) -> Result<void> {
    context.canvas.AddRectFilled(min, max, context.colors.control, 4.0F);
    auto cursor = SetCanvasCursor(context, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto itemWidth = SetCanvasItemWidth(context, max.x - min.x);
    if (itemWidth.IsErr()) {
        return itemWidth;
    }
    auto inputStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::TransparentInput,
        .padding =
            dgui::DguiVec2{12.0F, std::max(0.0F, (max.y - min.y - context.fonts.ui.sizePx) * 0.5F)},
        .firstColor = context.colors.transparentOverlay,
    });
    if (inputStyleResult.IsErr()) {
        return Result<void>::Err(inputStyleResult.GetError(),
                                 std::string(inputStyleResult.GetMessage()));
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    auto input = context.canvas.TextInput(dgui::DguiCanvasTextInputDesc{
        .stableId = id,
        .buffer = buffer,
        .bufferSize = bufferSize,
        .width = max.x - min.x,
    });
    if (input.IsErr()) {
        return Result<void>::Err(input.GetError(), std::string(input.GetMessage()));
    }
    const bool hovered = input.Unwrap().hovered;
    const bool active = input.Unwrap().active;
    inputStyle.Reset();
    context.canvas.AddRect(min, max,
                           active ? context.colors.accent
                                  : (hovered ? context.colors.borderStrong : context.colors.border),
                           4.0F, active ? 1.5F : 1.0F);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawPreviewMultilineInput(const DrawContext& context, const char* id,
                                             char* buffer, std::size_t bufferSize,
                                             const dgui::DguiVec2& min, const dgui::DguiVec2& max)
    -> Result<void> {
    context.canvas.AddRectFilled(min, max, context.colors.control, 4.0F);
    auto cursor = SetCanvasCursor(context, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto inputStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::TransparentInput,
        .padding = dgui::DguiVec2{12.0F, 10.0F},
        .firstColor = context.colors.transparentOverlay,
    });
    if (inputStyleResult.IsErr()) {
        return Result<void>::Err(inputStyleResult.GetError(),
                                 std::string(inputStyleResult.GetMessage()));
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    auto input = context.canvas.TextInput(dgui::DguiCanvasTextInputDesc{
        .stableId = id,
        .buffer = buffer,
        .bufferSize = bufferSize,
        .multilineSize = dgui::DguiVec2{max.x - min.x, max.y - min.y},
        .multiline = true,
    });
    if (input.IsErr()) {
        return Result<void>::Err(input.GetError(), std::string(input.GetMessage()));
    }
    const bool hovered = input.Unwrap().hovered;
    const bool active = input.Unwrap().active;
    inputStyle.Reset();
    context.canvas.AddRect(min, max,
                           active ? context.colors.accent
                                  : (hovered ? context.colors.borderStrong : context.colors.border),
                           4.0F, active ? 1.5F : 1.0F);
    return Result<void>::Ok();
}

auto DrawTemplateContentToggle(const DrawContext& context, const char* id, std::string_view label,
                               bool& value, bool required, const dgui::DguiVec2& min,
                               const dgui::DguiVec2& max) -> Result<void> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = id,
        .rect = dgui::DguiRect{.min = min, .max = max},
        .disabled = required,
    });
    if (hit.IsErr()) {
        return Result<void>::Err(hit.GetError(), std::string(hit.GetMessage()));
    }
    if (hit.Unwrap().pressed) {
        value = !value;
    }
    const bool hovered = hit.Unwrap().hovered;
    if (hovered) {
        context.canvas.AddRectFilled(min, max, context.colors.popup, 3.0F);
    }
    context.canvas.AddLine(dgui::DguiVec2{min.x, max.y - 1.0F}, dgui::DguiVec2{max.x, max.y - 1.0F},
                           context.colors.divider);

    constexpr float kBoxSize = 18.0F;
    const dgui::DguiVec2 boxMin{min.x, min.y + (max.y - min.y - kBoxSize) * 0.5F};
    const dgui::DguiVec2 boxMax{boxMin.x + kBoxSize, boxMin.y + kBoxSize};
    context.canvas.AddRectFilled(boxMin, boxMax,
                                 value ? context.colors.checkboxOnFill : context.colors.control, 3.0F);
    context.canvas.AddRect(boxMin, boxMax,
                           value ? context.colors.accent : context.colors.borderStrong, 3.0F);
    if (value) {
        context.canvas.AddLine(dgui::DguiVec2{boxMin.x + 4.0F, boxMin.y + 9.0F},
                               dgui::DguiVec2{boxMin.x + 7.5F, boxMin.y + 12.5F},
                               context.colors.textOnAccent, 2.0F);
        context.canvas.AddLine(dgui::DguiVec2{boxMin.x + 7.5F, boxMin.y + 12.5F},
                               dgui::DguiVec2{boxMin.x + 14.0F, boxMin.y + 5.5F},
                               context.colors.textOnAccent, 2.0F);
    }
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.small, label);
    Text(context.canvas, context.fonts.small,
         dgui::DguiVec2{boxMax.x + 10.0F, min.y + (max.y - min.y - labelSize.y) * 0.5F - 1.0F},
         required ? context.colors.secondary : context.colors.text, label);
    if (required) {
        constexpr std::string_view kRequired = "Required";
        const dgui::DguiVec2 requiredSize = TextSize(context.fonts.small, kRequired);
        Text(context.canvas, context.fonts.small,
             dgui::DguiVec2{max.x - requiredSize.x,
                            min.y + (max.y - min.y - requiredSize.y) * 0.5F - 1.0F},
             context.colors.muted, kRequired);
    }
    return Result<void>::Ok();
}

auto DrawSettingsToggle(const DrawContext& context, const char* id, bool& value,
                        const dgui::DguiVec2& min, const dgui::DguiVec2& max) -> Result<void> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = id,
        .rect = dgui::DguiRect{.min = min, .max = max},
    });
    if (hit.IsErr()) {
        return Result<void>::Err(hit.GetError(), std::string(hit.GetMessage()));
    }
    if (hit.Unwrap().pressed) {
        value = !value;
    }
    const bool hovered = hit.Unwrap().hovered;
    const bool active = hit.Unwrap().active;
    DrawSettingsControlFrame(context, min, max, hovered, active);

    const char* stateLabel = value ? "On" : "Off";
    const dgui::DguiVec2 stateSize = TextSize(context.fonts.ui, stateLabel);
    Text(context.canvas, context.fonts.ui,
         dgui::DguiVec2{min.x + 14.0F, min.y + (max.y - min.y - stateSize.y) * 0.5F - 1.0F},
         value ? context.colors.text : context.colors.secondary, stateLabel);

    constexpr float kTrackWidth = 46.0F;
    constexpr float kTrackHeight = 24.0F;
    const dgui::DguiVec2 trackMin{max.x - 14.0F - kTrackWidth,
                                  min.y + (max.y - min.y - kTrackHeight) * 0.5F};
    const dgui::DguiVec2 trackMax{trackMin.x + kTrackWidth, trackMin.y + kTrackHeight};
    context.canvas.AddRectFilled(
        trackMin, trackMax, value ? context.colors.toggleOnFill : context.colors.toggleOffFill, kTrackHeight * 0.5F);
    context.canvas.AddRect(trackMin, trackMax,
                           value ? context.colors.accent : context.colors.borderStrong,
                           kTrackHeight * 0.5F);
    constexpr float kKnobRadius = 8.0F;
    const float knobX = value ? trackMax.x - 12.0F : trackMin.x + 12.0F;
    context.canvas.AddCircleFilled(dgui::DguiVec2{knobX, (trackMin.y + trackMax.y) * 0.5F},
                                   kKnobRadius,
                                   value ? context.colors.accent : context.colors.secondary);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawSettingsModal(const DrawContext& context, const dgui::DguiVec2& origin,
                                     const dgui::DguiVec2& canvasSize,
                                     ProjectManagerVisualPreviewState& state) -> Result<void> {
    auto layoutResult = ResolveProjectManagerSettingsModalLayout(canvasSize.x, canvasSize.y);
    if (layoutResult.IsErr()) {
        return Result<void>::Err(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
    }
    const auto layout = layoutResult.Unwrap();
    const dgui::DguiVec2 modalPos{origin.x + layout.modal.x, origin.y + layout.modal.y};
    auto modalPlacement = SetCanvasWindowPlacement(
        context, modalPos, dgui::DguiVec2{layout.modal.width, layout.modal.height});
    if (modalPlacement.IsErr()) {
        return modalPlacement;
    }
    auto modalStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::ModalPopup,
        .padding = dgui::DguiVec2{0.0F, 0.0F},
        .firstColor = context.colors.modal,
        .secondColor = context.colors.popupBorder,
        .thirdColor = context.colors.dimOverlay,
    });
    if (modalStyleResult.IsErr()) {
        return Result<void>::Err(modalStyleResult.GetError(),
                                 std::string(modalStyleResult.GetMessage()));
    }
    auto modalStyle = std::move(modalStyleResult).Unwrap();
    if (state.settingsOpen) {
        auto opened = OpenPopup(context, kSettingsModalId);
        if (opened.IsErr()) {
            return opened;
        }
    }
    auto result = Result<void>::Ok();
    auto modalScopeResult = context.canvas.BeginModalPopupScope(dgui::DguiCanvasPopupDesc{
        .stableId = kSettingsModalId,
        .noCollapse = true,
        .autoResize = false,
    });
    if (modalScopeResult.IsErr()) {
        return Result<void>::Err(modalScopeResult.GetError(),
                                 std::string(modalScopeResult.GetMessage()));
    }
    auto modalScope = std::move(modalScopeResult).Unwrap();
    if (modalScope.IsVisible()) {
        const DrawContext& modalContext = context;

        const dgui::DguiVec2 min = context.canvas.WindowPosition();
        const dgui::DguiVec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
        const dgui::DguiVec2 headerMax{max.x, min.y + layout.header.height};
        const dgui::DguiVec2 footerMin{min.x, max.y - layout.footer.height};

        modalContext.canvas.AddRectFilled(min, headerMax, context.colors.modalHeader, 6.0F);
        modalContext.canvas.AddLine(dgui::DguiVec2{min.x, headerMax.y - 1.0F},
                                    dgui::DguiVec2{max.x, headerMax.y - 1.0F},
                                    context.colors.border);
        const dgui::DguiVec2 titleSize = TextSize(context.fonts.heading, "Settings");
        Text(modalContext.canvas, context.fonts.heading,
             dgui::DguiVec2{min.x + 20.0F,
                            min.y + (layout.header.height - titleSize.y) * 0.5F - 1.0F},
             context.colors.text, "Settings");

        const dgui::DguiVec2 closeMin{max.x - 48.0F, min.y + 11.0F};
        const dgui::DguiVec2 closeMax{max.x - 12.0F, closeMin.y + 36.0F};
        auto closeHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .stableId = "pm.settings.close_header",
            .rect = dgui::DguiRect{.min = closeMin, .max = closeMax},
        });
        if (closeHit.IsErr()) {
            return Result<void>::Err(closeHit.GetError(), std::string(closeHit.GetMessage()));
        }
        const bool closeHeader = closeHit.Unwrap().pressed;
        const bool closeHovered = closeHit.Unwrap().hovered;
        if (closeHovered) {
            modalContext.canvas.AddRectFilled(closeMin, closeMax, context.colors.controlHover,
                                              4.0F);
        }
        constexpr float kCloseIconSize = 20.0F;
        const dgui::DguiVec2 closeIconMin{closeMin.x + 8.0F, closeMin.y + 8.0F};
        auto closeIcon =
            Icon(modalContext, ui_theme::EditorIconRole::ChromeClose, closeIconMin,
                 dgui::DguiVec2{closeIconMin.x + kCloseIconSize, closeIconMin.y + kCloseIconSize},
                 closeHovered ? context.colors.text : context.colors.secondary);
        if (closeIcon.IsErr()) {
            result = closeIcon;
        }
        auto escape = EscapePressed(context);
        if (escape.IsErr()) {
            return Result<void>::Err(escape.GetError(), std::string(escape.GetMessage()));
        }
        if (closeHeader || escape.Unwrap().pressed) {
            state.settingsOpen = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }

        const dgui::DguiVec2 contentMin{min.x, headerMax.y};
        auto cursor = SetCanvasCursor(context, contentMin);
        if (cursor.IsErr()) {
            return cursor;
        }
        auto childStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
            .preset = dgui::DguiCanvasStylePreset::ChildList,
            .padding = dgui::DguiVec2{0.0F, 0.0F},
            .firstColor = context.colors.modal,
            .secondColor = context.colors.modalSidebar,
            .thirdColor = context.colors.modalAccent,
            .fourthColor = context.colors.modalAccentHover,
        });
        if (childStyleResult.IsErr()) {
            return Result<void>::Err(childStyleResult.GetError(),
                                     std::string(childStyleResult.GetMessage()));
        }
        auto childStyle = std::move(childStyleResult).Unwrap();
        auto childScopeResult = context.canvas.BeginChildScope(dgui::DguiCanvasChildDesc{
            .stableId = "pm.settings.content",
            .size = dgui::DguiVec2{layout.content.width, layout.content.height},
            .border = false,
        });
        if (childScopeResult.IsErr()) {
            return Result<void>::Err(childScopeResult.GetError(),
                                     std::string(childScopeResult.GetMessage()));
        }
        auto childScope = std::move(childScopeResult).Unwrap();
        if (childScope.IsVisible()) {

            const dgui::DguiVec2 childOrigin = context.canvas.WindowPosition();
            const float rowLeft = childOrigin.x + layout.contentPadding;
            const float rowRight =
                childOrigin.x + layout.content.width - layout.contentPadding - 10.0F;
            const float controlLeft = rowRight - layout.controlWidth;
            float y = childOrigin.y + 18.0F;

            constexpr float kSectionHeight = 34.0F;
            constexpr float kSectionGap = 14.0F;
            constexpr float kControlInsetY = 3.0F;
            const auto drawRowChrome = [&](std::string_view label) {
                const dgui::DguiVec2 rowMin{rowLeft, y};
                const dgui::DguiVec2 rowMax{rowRight, y + layout.rowHeight};
                DrawSettingsRowLabel(modalContext, label, rowMin, rowMax, controlLeft);
                return std::pair{dgui::DguiVec2{controlLeft, y + kControlInsetY},
                                 dgui::DguiVec2{rowRight, y + layout.rowHeight - kControlInsetY}};
            };

            constexpr std::array<const char*, 3> kLanguages{"System Default", "English",
                                                            "Chinese (Simplified)"};
            constexpr std::array<const char*, 6> kDisplayScales{"Auto (100%)", "100%", "125%",
                                                                "150%",        "175%", "200%"};
            constexpr std::array<const char*, 2> kStartupBehaviors{"Show Project Manager",
                                                                   "Open Last Project"};
            constexpr std::array<const char*, 2> kUpdateChannels{"Stable", "Preview"};

            DrawSettingsSectionHeader(modalContext, "General", dgui::DguiVec2{rowLeft, y},
                                      rowRight - rowLeft);
            y += kSectionHeight;
            auto languageRect = drawRowChrome("Language");
            auto language =
                DrawSettingsSelect(modalContext, "pm_settings_language", kLanguages,
                                   state.settingsLanguage, languageRect.first, languageRect.second);
            if (language.IsErr()) {
                result = Result<void>::Err(language.GetError(), std::string(language.GetMessage()));
            }
            y += layout.rowHeight;
            auto scaleRect = drawRowChrome("Display Scale");
            auto scale =
                DrawSettingsSelect(modalContext, "pm_settings_scale", kDisplayScales,
                                   state.settingsDisplayScale, scaleRect.first, scaleRect.second);
            if (result.IsOk() && scale.IsErr()) {
                result = Result<void>::Err(scale.GetError(), std::string(scale.GetMessage()));
            }
            y += layout.rowHeight + kSectionGap;

            DrawSettingsSectionHeader(modalContext, "Projects", dgui::DguiVec2{rowLeft, y},
                                      rowRight - rowLeft);
            y += kSectionHeight;
            auto locationRect = drawRowChrome("Default Project Location");
            auto location = DrawProjectLocationControl(
                modalContext, "settings_project_location", state.settingsProjectLocation,
                sizeof(state.settingsProjectLocation), locationRect.first, locationRect.second);
            if (result.IsOk() && location.IsErr()) {
                result = Result<void>::Err(location.GetError(), std::string(location.GetMessage()));
            }
            y += layout.rowHeight;
            auto startupRect = drawRowChrome("On Launch");
            auto startup = DrawSettingsSelect(modalContext, "pm_settings_startup",
                                              kStartupBehaviors, state.settingsStartupBehavior,
                                              startupRect.first, startupRect.second);
            if (result.IsOk() && startup.IsErr()) {
                result = Result<void>::Err(startup.GetError(), std::string(startup.GetMessage()));
            }
            y += layout.rowHeight + kSectionGap;

            DrawSettingsSectionHeader(modalContext, "Updates", dgui::DguiVec2{rowLeft, y},
                                      rowRight - rowLeft);
            y += kSectionHeight;
            auto automaticRect = drawRowChrome("Check Automatically");
            auto automatic = DrawSettingsToggle(modalContext, "pm.settings.check_automatically",
                                                state.settingsCheckUpdatesAutomatically,
                                                automaticRect.first, automaticRect.second);
            if (result.IsOk() && automatic.IsErr()) {
                result =
                    Result<void>::Err(automatic.GetError(), std::string(automatic.GetMessage()));
            }
            y += layout.rowHeight;
            auto channelRect = drawRowChrome("Update Channel");
            auto channel = DrawSettingsSelect(modalContext, "pm_settings_update_channel",
                                              kUpdateChannels, state.settingsUpdateChannel,
                                              channelRect.first, channelRect.second);
            if (result.IsOk() && channel.IsErr()) {
                result = Result<void>::Err(channel.GetError(), std::string(channel.GetMessage()));
            }
            y += layout.rowHeight + 18.0F;
            auto scrollCursor = SetCanvasCursor(context, dgui::DguiVec2{childOrigin.x, y});
            if (scrollCursor.IsErr()) {
                result = scrollCursor;
            } else {
                auto dummy = AddCanvasDummy(context, dgui::DguiVec2{1.0F, 1.0F});
                if (dummy.IsErr()) {
                    result = dummy;
                }
            }
        }
        childScope.Reset();
        childStyle.Reset();

        modalContext.canvas.AddRectFilled(footerMin, max, context.colors.modalFooter, 6.0F);
        modalContext.canvas.AddLine(footerMin, dgui::DguiVec2{max.x, footerMin.y},
                                    context.colors.border);
        const dgui::DguiVec2 closeButtonMax{max.x - 20.0F, max.y - 11.0F};
        const dgui::DguiVec2 closeButtonMin{closeButtonMax.x - 116.0F, closeButtonMax.y - 42.0F};
        auto closeButton = Button(modalContext, "pm_settings_close_footer", "Close",
                                  ui_theme::EditorIconRole::ChromeClose, closeButtonMin,
                                  closeButtonMax, ButtonTone::Secondary,
                                  ButtonContentLayout::Centered, ButtonIconTone::Inherit, false);
        if (result.IsOk() && closeButton.IsErr()) {
            result =
                Result<void>::Err(closeButton.GetError(), std::string(closeButton.GetMessage()));
        } else if (closeButton.IsOk() && closeButton.Unwrap()) {
            state.settingsOpen = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                result = closed;
            }
        }
    }
    modalScope.Reset();
    modalStyle.Reset();
    auto popupOpen = IsPopupOpen(context, kSettingsModalId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(popupOpen.GetError(), std::string(popupOpen.GetMessage()));
    }
    if (!popupOpen.Unwrap()) {
        state.settingsOpen = false;
    }
    return result;
}

[[nodiscard]] auto DrawNewProjectModal(const DrawContext& context, const dgui::DguiVec2& origin,
                                       const dgui::DguiVec2& canvasSize,
                                       ProjectManagerVisualPreviewState& state) -> Result<void> {
    auto layoutResult = ResolveProjectManagerNewProjectModalLayout(canvasSize.x, canvasSize.y);
    if (layoutResult.IsErr()) {
        return Result<void>::Err(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
    }
    const auto layout = layoutResult.Unwrap();
    state.newProjectTemplateIndex =
        std::clamp(state.newProjectTemplateIndex, 0, static_cast<int>(Templates().size()) - 1);
    const dgui::DguiVec2 modalPos{origin.x + layout.modal.x, origin.y + layout.modal.y};
    auto modalPlacement = SetCanvasWindowPlacement(
        context, modalPos, dgui::DguiVec2{layout.modal.width, layout.modal.height});
    if (modalPlacement.IsErr()) {
        return modalPlacement;
    }
    auto modalStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::ModalPopup,
        .padding = dgui::DguiVec2{0.0F, 0.0F},
        .firstColor = context.colors.modal,
        .secondColor = context.colors.popupBorder,
        .thirdColor = context.colors.dimOverlay,
    });
    if (modalStyleResult.IsErr()) {
        return Result<void>::Err(modalStyleResult.GetError(),
                                 std::string(modalStyleResult.GetMessage()));
    }
    auto modalStyle = std::move(modalStyleResult).Unwrap();
    if (state.newProjectOpen) {
        auto opened = OpenPopup(context, kNewProjectModalId);
        if (opened.IsErr()) {
            return opened;
        }
    }
    auto result = Result<void>::Ok();
    auto modalScopeResult = context.canvas.BeginModalPopupScope(dgui::DguiCanvasPopupDesc{
        .stableId = kNewProjectModalId,
        .noCollapse = true,
        .autoResize = false,
    });
    if (modalScopeResult.IsErr()) {
        return Result<void>::Err(modalScopeResult.GetError(),
                                 std::string(modalScopeResult.GetMessage()));
    }
    auto modalScope = std::move(modalScopeResult).Unwrap();
    if (modalScope.IsVisible()) {
        bool nameMissing = false;
        bool nameInvalid = false;
        bool locationMissing = false;
        const DrawContext& modalContext = context;

        const dgui::DguiVec2 min = context.canvas.WindowPosition();
        const dgui::DguiVec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
        const dgui::DguiVec2 headerMax{max.x, min.y + layout.header.height};
        const dgui::DguiVec2 footerMin{min.x, max.y - layout.footer.height};

        modalContext.canvas.AddRectFilled(min, max, context.colors.modal, 6.0F);
        modalContext.canvas.AddRectFilled(min, headerMax, context.colors.modalHeader, 6.0F);
        modalContext.canvas.AddLine(dgui::DguiVec2{min.x, headerMax.y}, headerMax,
                                    context.colors.border);
        Text(modalContext.canvas, context.fonts.heading,
             dgui::DguiVec2{min.x + 20.0F, min.y + 17.0F}, context.colors.text, "New Project");

        const dgui::DguiVec2 closeMin{max.x - 48.0F, min.y + 11.0F};
        const dgui::DguiVec2 closeMax{max.x - 12.0F, closeMin.y + 36.0F};
        auto closeHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .stableId = "pm.new_project.close_header",
            .rect = dgui::DguiRect{.min = closeMin, .max = closeMax},
        });
        if (closeHit.IsErr()) {
            return Result<void>::Err(closeHit.GetError(), std::string(closeHit.GetMessage()));
        }
        const bool closeHeader = closeHit.Unwrap().pressed;
        const bool closeHovered = closeHit.Unwrap().hovered;
        if (closeHovered) {
            modalContext.canvas.AddRectFilled(closeMin, closeMax, context.colors.controlHover,
                                              4.0F);
        }
        constexpr float kCloseIconSize = 20.0F;
        const dgui::DguiVec2 closeIconMin{closeMin.x + 8.0F, closeMin.y + 8.0F};
        auto closeIcon =
            Icon(modalContext, ui_theme::EditorIconRole::ChromeClose, closeIconMin,
                 dgui::DguiVec2{closeIconMin.x + kCloseIconSize, closeIconMin.y + kCloseIconSize},
                 closeHovered ? context.colors.text : context.colors.secondary);
        if (closeIcon.IsErr()) {
            result = closeIcon;
        }
        auto escape = EscapePressed(context);
        if (escape.IsErr()) {
            return Result<void>::Err(escape.GetError(), std::string(escape.GetMessage()));
        }
        if (closeHeader || escape.Unwrap().pressed) {
            state.newProjectOpen = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }

        const dgui::DguiVec2 contentMin{min.x, headerMax.y};
        auto cursor = SetCanvasCursor(context, contentMin);
        if (cursor.IsErr()) {
            return cursor;
        }
        auto childStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
            .preset = dgui::DguiCanvasStylePreset::ChildList,
            .padding = dgui::DguiVec2{0.0F, 0.0F},
            .firstColor = context.colors.modal,
            .secondColor = context.colors.modalSidebar,
            .thirdColor = context.colors.modalAccent,
            .fourthColor = context.colors.modalAccentHover,
        });
        if (childStyleResult.IsErr()) {
            return Result<void>::Err(childStyleResult.GetError(),
                                     std::string(childStyleResult.GetMessage()));
        }
        auto childStyle = std::move(childStyleResult).Unwrap();
        auto childScopeResult = context.canvas.BeginChildScope(dgui::DguiCanvasChildDesc{
            .stableId = "pm.new_project.content",
            .size = dgui::DguiVec2{layout.content.width, layout.content.height},
            .border = false,
        });
        if (childScopeResult.IsErr()) {
            return Result<void>::Err(childScopeResult.GetError(),
                                     std::string(childScopeResult.GetMessage()));
        }
        auto childScope = std::move(childScopeResult).Unwrap();
        if (childScope.IsVisible()) {

            const dgui::DguiVec2 childOrigin = context.canvas.WindowPosition();
            const dgui::DguiVec2 leftMin{childOrigin.x + layout.contentPadding,
                                         childOrigin.y + layout.contentPadding};
            const dgui::DguiVec2 rightMin{leftMin.x + layout.leftColumn.width + 28.0F, leftMin.y};
            const float leftRight = leftMin.x + layout.leftColumn.width;
            const float rightRight = rightMin.x + layout.rightColumn.width;
            const float dividerX = leftRight + 14.0F;
            modalContext.canvas.AddLine(dgui::DguiVec2{dividerX, leftMin.y},
                                        dgui::DguiVec2{dividerX, footerMin.y - 20.0F},
                                        context.colors.border);

            Text(modalContext.canvas, context.fonts.small, leftMin, context.colors.secondary,
                 "Project Name");
            const dgui::DguiVec2 nameInputMin{leftMin.x, leftMin.y + 25.0F};
            const dgui::DguiVec2 nameInputMax{leftRight, nameInputMin.y + 44.0F};
            auto nameInput =
                DrawNewProjectInput(modalContext, "new_project_name", state.newProjectName,
                                    sizeof(state.newProjectName), nameInputMin, nameInputMax);
            if (result.IsOk() && nameInput.IsErr()) {
                result =
                    Result<void>::Err(nameInput.GetError(), std::string(nameInput.GetMessage()));
            }

            const std::string_view projectName = state.newProjectName;
            nameMissing = projectName.empty() || IsBlank(projectName);
            nameInvalid = !nameMissing && HasInvalidProjectNameCharacter(projectName);
            if (nameMissing || nameInvalid) {
                Text(modalContext.canvas, context.fonts.small,
                     dgui::DguiVec2{leftMin.x, nameInputMax.y + 7.0F}, context.colors.error,
                     nameMissing ? "Enter a project name"
                                 : "Project name contains invalid path characters");
            }

            const float locationLabelY = leftMin.y + 106.0F;
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{leftMin.x, locationLabelY}, context.colors.secondary, "Location");
            const dgui::DguiVec2 locationMin{leftMin.x, locationLabelY + 25.0F};
            const dgui::DguiVec2 locationMax{leftRight, locationMin.y + 44.0F};
            auto location = DrawProjectLocationControl(
                modalContext, "new_project_location", state.newProjectLocation,
                sizeof(state.newProjectLocation), locationMin, locationMax);
            if (result.IsOk() && location.IsErr()) {
                result = location;
            }
            const std::string_view projectLocation = state.newProjectLocation;
            locationMissing = projectLocation.empty() || IsBlank(projectLocation);
            if (locationMissing) {
                Text(modalContext.canvas, context.fonts.small,
                     dgui::DguiVec2{leftMin.x, locationMax.y + 7.0F}, context.colors.error,
                     "Choose a project location");
            }

            const float pathLabelY = leftMin.y + 212.0F;
            Text(modalContext.canvas, context.fonts.small, dgui::DguiVec2{leftMin.x, pathLabelY},
                 context.colors.secondary, "Project Path");
            const dgui::DguiVec2 pathMin{leftMin.x, pathLabelY + 25.0F};
            const dgui::DguiVec2 pathMax{leftRight, pathMin.y + 46.0F};
            modalContext.canvas.AddRectFilled(pathMin, pathMax, context.colors.pathField, 4.0F);
            modalContext.canvas.AddRect(pathMin, pathMax, context.colors.border, 4.0F);
            const std::string projectPath = ResolveNewProjectPath(state);
            ClippedText(modalContext.canvas, context.fonts.ui,
                        dgui::DguiVec2{pathMin.x + 12.0F, pathMin.y + 14.0F},
                        context.colors.secondary, projectPath,
                        dgui::DguiVec2{pathMin.x + 12.0F, pathMin.y},
                        dgui::DguiVec2{pathMax.x - 12.0F, pathMax.y});
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{leftMin.x, pathMax.y + 12.0F}, context.colors.muted,
                 "Project files will be created in this folder.");

            constexpr std::array<const char*, 5> kTemplateNames{
                "Empty Project", "Basic 3D", "Material Lab", "First Person", "Physics Sandbox"};
            Text(modalContext.canvas, context.fonts.small, rightMin, context.colors.secondary,
                 "Template");
            const dgui::DguiVec2 templateSelectMin{rightMin.x, rightMin.y + 25.0F};
            const dgui::DguiVec2 templateSelectMax{rightRight, templateSelectMin.y + 44.0F};
            auto selected = DrawSettingsSelect(modalContext, "pm_new_project_template",
                                               kTemplateNames, state.newProjectTemplateIndex,
                                               templateSelectMin, templateSelectMax);
            if (result.IsOk() && selected.IsErr()) {
                result = selected;
            }

            const FakeTemplate& currentTemplate =
                Templates()[static_cast<std::size_t>(state.newProjectTemplateIndex)];
            Text(modalContext.canvas, context.fonts.ui,
                 dgui::DguiVec2{rightMin.x, rightMin.y + 92.0F}, context.colors.text,
                 currentTemplate.name);
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{rightMin.x, rightMin.y + 119.0F}, context.colors.accent,
                 currentTemplate.category);
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{rightMin.x, rightMin.y + 151.0F}, context.colors.secondary,
                 currentTemplate.descriptionLine1);
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{rightMin.x, rightMin.y + 171.0F}, context.colors.secondary,
                 currentTemplate.descriptionLine2);
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{rightMin.x, rightMin.y + 207.0F}, context.colors.secondary,
                 "Compatible Engine");
            const dgui::DguiVec2 engineSize =
                TextSize(context.fonts.small, currentTemplate.engineVersion);
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{rightRight - engineSize.x, rightMin.y + 207.0F},
                 context.colors.text, currentTemplate.engineVersion);
            modalContext.canvas.AddLine(dgui::DguiVec2{rightMin.x, rightMin.y + 236.0F},
                                        dgui::DguiVec2{rightRight, rightMin.y + 236.0F},
                                        context.colors.border);
            Text(modalContext.canvas, context.fonts.ui,
                 dgui::DguiVec2{rightMin.x, rightMin.y + 253.0F}, context.colors.text, "Includes");
            float includeY = rightMin.y + 282.0F;
            for (std::size_t index = 0; index < currentTemplate.includeCount; ++index) {
                modalContext.canvas.AddRectFilled(
                    dgui::DguiVec2{rightMin.x, includeY + 6.0F},
                    dgui::DguiVec2{rightMin.x + 4.0F, includeY + 10.0F}, context.colors.accent,
                    1.0F);
                ClippedText(modalContext.canvas, context.fonts.small,
                            dgui::DguiVec2{rightMin.x + 13.0F, includeY}, context.colors.secondary,
                            currentTemplate.includes[index],
                            dgui::DguiVec2{rightMin.x + 13.0F, includeY},
                            dgui::DguiVec2{rightRight, includeY + 18.0F});
                includeY += 24.0F;
            }
            auto scrollCursor =
                SetCanvasCursor(context, dgui::DguiVec2{childOrigin.x, childOrigin.y + 405.0F});
            if (scrollCursor.IsErr()) {
                result = scrollCursor;
            } else {
                auto dummy = AddCanvasDummy(context, dgui::DguiVec2{1.0F, 1.0F});
                if (dummy.IsErr()) {
                    result = dummy;
                }
            }
        }
        childScope.Reset();
        childStyle.Reset();

        modalContext.canvas.AddRectFilled(footerMin, max, context.colors.modalFooter, 6.0F);
        modalContext.canvas.AddLine(footerMin, dgui::DguiVec2{max.x, footerMin.y},
                                    context.colors.border);
        const FakeTemplate& footerTemplate =
            Templates()[static_cast<std::size_t>(state.newProjectTemplateIndex)];
        const std::string footerSummary = std::string("Duct 0.1.0-dev  ·  ") + footerTemplate.name;
        ClippedText(modalContext.canvas, context.fonts.small,
                    dgui::DguiVec2{min.x + 20.0F, footerMin.y + 24.0F}, context.colors.secondary,
                    footerSummary, dgui::DguiVec2{min.x + 20.0F, footerMin.y},
                    dgui::DguiVec2{max.x - 226.0F, max.y});

        const dgui::DguiVec2 createMax{max.x - 20.0F, max.y - 11.0F};
        const dgui::DguiVec2 createMin{createMax.x - 104.0F, createMax.y - 42.0F};
        const dgui::DguiVec2 cancelMax{createMin.x - 8.0F, createMax.y};
        const dgui::DguiVec2 cancelMin{cancelMax.x - 88.0F, createMin.y};
        const bool createEnabled = !nameMissing && !nameInvalid && !locationMissing;
        auto cancel = TextButton(modalContext, "pm_new_project_cancel", "Cancel", cancelMin,
                                 cancelMax, ButtonTone::Secondary);
        auto create = TextButton(modalContext, "pm_new_project_create", "Create", createMin,
                                 createMax, ButtonTone::Primary, createEnabled);
        if (cancel.IsErr() || create.IsErr()) {
            const auto& error = cancel.IsErr() ? cancel : create;
            return Result<void>::Err(error.GetError(), std::string(error.GetMessage()));
        }
        if (cancel.Unwrap() || create.Unwrap()) {
            state.newProjectOpen = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }
    }
    modalScope.Reset();
    modalStyle.Reset();
    auto popupOpen = IsPopupOpen(context, kNewProjectModalId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(popupOpen.GetError(), std::string(popupOpen.GetMessage()));
    }
    if (!popupOpen.Unwrap()) {
        state.newProjectOpen = false;
    }
    return result;
}

[[nodiscard]] auto DrawSaveTemplateModal(const DrawContext& context, const dgui::DguiVec2& origin,
                                         const dgui::DguiVec2& canvasSize,
                                         ProjectManagerVisualPreviewState& state) -> Result<void> {
    auto layoutResult = ResolveProjectManagerSaveTemplateModalLayout(canvasSize.x, canvasSize.y);
    if (layoutResult.IsErr()) {
        return Result<void>::Err(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
    }
    const auto layout = layoutResult.Unwrap();
    state.saveTemplateSourceProjectIndex = std::clamp(state.saveTemplateSourceProjectIndex, 0,
                                                      static_cast<int>(Projects().size()) - 1);

    const dgui::DguiVec2 modalPos{origin.x + layout.modal.x, origin.y + layout.modal.y};
    auto modalPlacement = SetCanvasWindowPlacement(
        context, modalPos, dgui::DguiVec2{layout.modal.width, layout.modal.height});
    if (modalPlacement.IsErr()) {
        return modalPlacement;
    }
    auto modalStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::ModalPopup,
        .padding = dgui::DguiVec2{0.0F, 0.0F},
        .firstColor = context.colors.modal,
        .secondColor = context.colors.popupBorder,
        .thirdColor = context.colors.dimOverlay,
    });
    if (modalStyleResult.IsErr()) {
        return Result<void>::Err(modalStyleResult.GetError(),
                                 std::string(modalStyleResult.GetMessage()));
    }
    auto modalStyle = std::move(modalStyleResult).Unwrap();
    if (state.saveTemplateOpen) {
        auto opened = OpenPopup(context, kSaveTemplateModalId);
        if (opened.IsErr()) {
            return opened;
        }
    }
    auto result = Result<void>::Ok();
    auto modalScopeResult = context.canvas.BeginModalPopupScope(dgui::DguiCanvasPopupDesc{
        .stableId = kSaveTemplateModalId,
        .noCollapse = true,
        .autoResize = false,
    });
    if (modalScopeResult.IsErr()) {
        return Result<void>::Err(modalScopeResult.GetError(),
                                 std::string(modalScopeResult.GetMessage()));
    }
    auto modalScope = std::move(modalScopeResult).Unwrap();
    if (modalScope.IsVisible()) {
        bool nameMissing = false;
        bool nameInvalid = false;
        const DrawContext& modalContext = context;

        const dgui::DguiVec2 min = context.canvas.WindowPosition();
        const dgui::DguiVec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
        const dgui::DguiVec2 headerMax{max.x, min.y + layout.header.height};
        const dgui::DguiVec2 footerMin{min.x, max.y - layout.footer.height};

        modalContext.canvas.AddRectFilled(min, max, context.colors.modal, 6.0F);
        modalContext.canvas.AddRectFilled(min, headerMax, context.colors.modalHeader, 6.0F);
        modalContext.canvas.AddLine(dgui::DguiVec2{min.x, headerMax.y}, headerMax,
                                    context.colors.border);
        Text(modalContext.canvas, context.fonts.heading,
             dgui::DguiVec2{min.x + 20.0F, min.y + 17.0F}, context.colors.text, "Save as Template");

        const dgui::DguiVec2 closeMin{max.x - 48.0F, min.y + 11.0F};
        const dgui::DguiVec2 closeMax{max.x - 12.0F, closeMin.y + 36.0F};
        auto closeHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .stableId = "pm.save_template.close_header",
            .rect = dgui::DguiRect{.min = closeMin, .max = closeMax},
        });
        if (closeHit.IsErr()) {
            return Result<void>::Err(closeHit.GetError(), std::string(closeHit.GetMessage()));
        }
        const bool closeHeader = closeHit.Unwrap().pressed;
        const bool closeHovered = closeHit.Unwrap().hovered;
        if (closeHovered) {
            modalContext.canvas.AddRectFilled(closeMin, closeMax, context.colors.controlHover,
                                              4.0F);
        }
        constexpr float kCloseIconSize = 20.0F;
        const dgui::DguiVec2 closeIconMin{closeMin.x + 8.0F, closeMin.y + 8.0F};
        auto closeIcon =
            Icon(modalContext, ui_theme::EditorIconRole::ChromeClose, closeIconMin,
                 dgui::DguiVec2{closeIconMin.x + kCloseIconSize, closeIconMin.y + kCloseIconSize},
                 closeHovered ? context.colors.text : context.colors.secondary);
        if (closeIcon.IsErr()) {
            result = closeIcon;
        }
        auto escape = EscapePressed(context);
        if (escape.IsErr()) {
            return Result<void>::Err(escape.GetError(), std::string(escape.GetMessage()));
        }
        if (closeHeader || escape.Unwrap().pressed) {
            state.saveTemplateOpen = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }

        const dgui::DguiVec2 contentMin{min.x, headerMax.y};
        auto cursor = SetCanvasCursor(context, contentMin);
        if (cursor.IsErr()) {
            return cursor;
        }
        auto childStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
            .preset = dgui::DguiCanvasStylePreset::ChildList,
            .padding = dgui::DguiVec2{0.0F, 0.0F},
            .firstColor = context.colors.modal,
            .secondColor = context.colors.modalSidebar,
            .thirdColor = context.colors.modalAccent,
            .fourthColor = context.colors.modalAccentHover,
        });
        if (childStyleResult.IsErr()) {
            return Result<void>::Err(childStyleResult.GetError(),
                                     std::string(childStyleResult.GetMessage()));
        }
        auto childStyle = std::move(childStyleResult).Unwrap();
        auto childScopeResult = context.canvas.BeginChildScope(dgui::DguiCanvasChildDesc{
            .stableId = "pm.save_template.content",
            .size = dgui::DguiVec2{layout.content.width, layout.content.height},
            .border = false,
        });
        if (childScopeResult.IsErr()) {
            return Result<void>::Err(childScopeResult.GetError(),
                                     std::string(childScopeResult.GetMessage()));
        }
        auto childScope = std::move(childScopeResult).Unwrap();
        if (childScope.IsVisible()) {

            const dgui::DguiVec2 childOrigin = context.canvas.WindowPosition();
            const dgui::DguiVec2 leftMin{childOrigin.x + layout.contentPadding,
                                         childOrigin.y + layout.contentPadding};
            const dgui::DguiVec2 rightMin{leftMin.x + layout.leftColumn.width + 28.0F, leftMin.y};
            const float leftRight = leftMin.x + layout.leftColumn.width;
            const float rightRight = rightMin.x + layout.rightColumn.width;
            const float dividerX = leftRight + 14.0F;
            modalContext.canvas.AddLine(dgui::DguiVec2{dividerX, leftMin.y},
                                        dgui::DguiVec2{dividerX, footerMin.y - 20.0F},
                                        context.colors.border);

            constexpr std::array<const char*, 5> kProjectNames{
                "FFT Ocean", "Material Lab", "Duct Sandbox", "Desert Test", "Old Prototype"};
            Text(modalContext.canvas, context.fonts.small, leftMin, context.colors.secondary,
                 "Source Project");
            const dgui::DguiVec2 sourceMin{leftMin.x, leftMin.y + 25.0F};
            const dgui::DguiVec2 sourceMax{leftRight, sourceMin.y + 44.0F};
            auto source =
                DrawSettingsSelect(modalContext, "pm_save_template_source", kProjectNames,
                                   state.saveTemplateSourceProjectIndex, sourceMin, sourceMax);
            if (source.IsErr()) {
                result = source;
            }
            const FakeProject& selectedProject =
                Projects()[static_cast<std::size_t>(state.saveTemplateSourceProjectIndex)];
            ClippedText(modalContext.canvas, context.fonts.small,
                        dgui::DguiVec2{leftMin.x, sourceMax.y + 9.0F}, context.colors.muted,
                        selectedProject.path, dgui::DguiVec2{leftMin.x, sourceMax.y},
                        dgui::DguiVec2{leftRight, sourceMax.y + 28.0F});

            const float nameLabelY = leftMin.y + 108.0F;
            Text(modalContext.canvas, context.fonts.small, dgui::DguiVec2{leftMin.x, nameLabelY},
                 context.colors.secondary, "Template Name");
            const dgui::DguiVec2 nameMin{leftMin.x, nameLabelY + 25.0F};
            const dgui::DguiVec2 nameMax{leftRight, nameMin.y + 44.0F};
            auto nameInput =
                DrawNewProjectInput(modalContext, "save_template_name", state.saveTemplateName,
                                    sizeof(state.saveTemplateName), nameMin, nameMax);
            if (result.IsOk() && nameInput.IsErr()) {
                result =
                    Result<void>::Err(nameInput.GetError(), std::string(nameInput.GetMessage()));
            }
            const std::string_view templateName = state.saveTemplateName;
            nameMissing = templateName.empty() || IsBlank(templateName);
            nameInvalid = !nameMissing && HasInvalidProjectNameCharacter(templateName);
            if (nameMissing || nameInvalid) {
                Text(modalContext.canvas, context.fonts.small,
                     dgui::DguiVec2{leftMin.x, nameMax.y + 7.0F}, context.colors.error,
                     nameMissing ? "Enter a template name"
                                 : "Template name contains invalid path characters");
            }

            const float descriptionLabelY = leftMin.y + 216.0F;
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{leftMin.x, descriptionLabelY}, context.colors.secondary,
                 "Description");
            const dgui::DguiVec2 descriptionMin{leftMin.x, descriptionLabelY + 25.0F};
            const dgui::DguiVec2 descriptionMax{leftRight, descriptionMin.y + 96.0F};
            auto descriptionInput = DrawPreviewMultilineInput(
                modalContext, "save_template_description", state.saveTemplateDescription,
                sizeof(state.saveTemplateDescription), descriptionMin, descriptionMax);
            if (result.IsOk() && descriptionInput.IsErr()) {
                result = Result<void>::Err(descriptionInput.GetError(),
                                           std::string(descriptionInput.GetMessage()));
            }

            DrawSettingsSectionHeader(modalContext, "Template Contents", rightMin,
                                      layout.rightColumn.width);
            float toggleY = rightMin.y + 42.0F;
            constexpr float kToggleHeight = 46.0F;
            const auto recordToggleError = [&result](const Result<void>& toggle) {
                if (result.IsOk() && toggle.IsErr()) {
                    result = Result<void>::Err(toggle.GetError(), std::string(toggle.GetMessage()));
                }
            };
            recordToggleError(DrawTemplateContentToggle(
                modalContext, "pm.save_template.include_content", "Content",
                state.saveTemplateIncludeContent, false, dgui::DguiVec2{rightMin.x, toggleY},
                dgui::DguiVec2{rightRight, toggleY + kToggleHeight}));
            toggleY += kToggleHeight;
            recordToggleError(DrawTemplateContentToggle(
                modalContext, "pm.save_template.include_config", "Config",
                state.saveTemplateIncludeConfig, false, dgui::DguiVec2{rightMin.x, toggleY},
                dgui::DguiVec2{rightRight, toggleY + kToggleHeight}));
            toggleY += kToggleHeight;
            recordToggleError(DrawTemplateContentToggle(
                modalContext, "pm.save_template.include_default_scene", "Default Scene",
                state.saveTemplateIncludeDefaultScene, false, dgui::DguiVec2{rightMin.x, toggleY},
                dgui::DguiVec2{rightRight, toggleY + kToggleHeight}));
            toggleY += kToggleHeight;
            bool manifestIncluded = true;
            recordToggleError(DrawTemplateContentToggle(
                modalContext, "pm.save_template.include_project_manifest", "Project Manifest",
                manifestIncluded, true, dgui::DguiVec2{rightMin.x, toggleY},
                dgui::DguiVec2{rightRight, toggleY + kToggleHeight}));

            const float detailsY = toggleY + kToggleHeight + 24.0F;
            Text(modalContext.canvas, context.fonts.small, dgui::DguiVec2{rightMin.x, detailsY},
                 context.colors.secondary, "Template Type");
            const dgui::DguiVec2 typeSize = TextSize(context.fonts.small, "Custom");
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{rightRight - typeSize.x, detailsY}, context.colors.accent,
                 "Custom");
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{rightMin.x, detailsY + 32.0F}, context.colors.secondary,
                 "Compatible Engine");
            const dgui::DguiVec2 engineSize = TextSize(context.fonts.small, "Duct 0.1+");
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{rightRight - engineSize.x, detailsY + 32.0F}, context.colors.text,
                 "Duct 0.1+");
            auto scrollCursor =
                SetCanvasCursor(context, dgui::DguiVec2{childOrigin.x, childOrigin.y + 425.0F});
            if (scrollCursor.IsErr()) {
                result = scrollCursor;
            } else {
                auto dummy = AddCanvasDummy(context, dgui::DguiVec2{1.0F, 1.0F});
                if (dummy.IsErr()) {
                    result = dummy;
                }
            }
        }
        childScope.Reset();
        childStyle.Reset();

        modalContext.canvas.AddRectFilled(footerMin, max, context.colors.modalFooter, 6.0F);
        modalContext.canvas.AddLine(footerMin, dgui::DguiVec2{max.x, footerMin.y},
                                    context.colors.border);
        ClippedText(modalContext.canvas, context.fonts.small,
                    dgui::DguiVec2{min.x + 20.0F, footerMin.y + 24.0F}, context.colors.secondary,
                    "Custom Template  ·  Duct 0.1+", dgui::DguiVec2{min.x + 20.0F, footerMin.y},
                    dgui::DguiVec2{max.x - 260.0F, max.y});

        const dgui::DguiVec2 saveMax{max.x - 20.0F, max.y - 11.0F};
        const dgui::DguiVec2 saveMin{saveMax.x - 132.0F, saveMax.y - 42.0F};
        const dgui::DguiVec2 cancelMax{saveMin.x - 8.0F, saveMax.y};
        const dgui::DguiVec2 cancelMin{cancelMax.x - 88.0F, saveMin.y};
        const bool saveEnabled = !nameMissing && !nameInvalid;
        auto cancel = TextButton(modalContext, "pm_save_template_cancel", "Cancel", cancelMin,
                                 cancelMax, ButtonTone::Secondary);
        auto save = TextButton(modalContext, "pm_save_template_save", "Save Template", saveMin,
                               saveMax, ButtonTone::Primary, saveEnabled);
        if (cancel.IsErr() || save.IsErr()) {
            const auto& error = cancel.IsErr() ? cancel : save;
            return Result<void>::Err(error.GetError(), std::string(error.GetMessage()));
        }
        if (cancel.Unwrap() || save.Unwrap()) {
            state.saveTemplateOpen = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }
    }
    modalScope.Reset();
    modalStyle.Reset();
    auto popupOpen = IsPopupOpen(context, kSaveTemplateModalId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(popupOpen.GetError(), std::string(popupOpen.GetMessage()));
    }
    if (!popupOpen.Unwrap()) {
        state.saveTemplateOpen = false;
    }
    return result;
}

[[nodiscard]] auto DrawConfirmationModal(const DrawContext& context, const dgui::DguiVec2& origin,
                                         const dgui::DguiVec2& canvasSize,
                                         ProjectManagerVisualPreviewState& state) -> Result<void> {
    auto layoutResult = ResolveProjectManagerConfirmationModalLayout(canvasSize.x, canvasSize.y);
    if (layoutResult.IsErr()) {
        return Result<void>::Err(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
    }
    const auto layout = layoutResult.Unwrap();
    const bool removeProject =
        state.pendingConfirmation == ProjectManagerVisualConfirmation::RemoveProject;
    const bool deleteTemplate =
        state.pendingConfirmation == ProjectManagerVisualConfirmation::DeleteCustomTemplate;
    const char* title = removeProject ? "Remove Project" : "Delete Template";
    const char* dangerLabel = removeProject ? "Remove" : "Delete Template";

    const dgui::DguiVec2 modalPos{origin.x + layout.modal.x, origin.y + layout.modal.y};
    auto modalPlacement = SetCanvasWindowPlacement(
        context, modalPos, dgui::DguiVec2{layout.modal.width, layout.modal.height});
    if (modalPlacement.IsErr()) {
        return modalPlacement;
    }
    auto modalStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::ModalPopup,
        .padding = dgui::DguiVec2{0.0F, 0.0F},
        .firstColor = context.colors.modal,
        .secondColor = context.colors.popupBorder,
        .thirdColor = context.colors.dimOverlay,
    });
    if (modalStyleResult.IsErr()) {
        return Result<void>::Err(modalStyleResult.GetError(),
                                 std::string(modalStyleResult.GetMessage()));
    }
    auto modalStyle = std::move(modalStyleResult).Unwrap();
    if (state.confirmationOpen) {
        auto opened = OpenPopup(context, kConfirmationModalId);
        if (opened.IsErr()) {
            return opened;
        }
    }
    auto result = Result<void>::Ok();
    auto modalScopeResult = context.canvas.BeginModalPopupScope(dgui::DguiCanvasPopupDesc{
        .stableId = kConfirmationModalId,
        .noCollapse = true,
        .autoResize = false,
    });
    if (modalScopeResult.IsErr()) {
        return Result<void>::Err(modalScopeResult.GetError(),
                                 std::string(modalScopeResult.GetMessage()));
    }
    auto modalScope = std::move(modalScopeResult).Unwrap();
    if (modalScope.IsVisible()) {
        const DrawContext& modalContext = context;

        const dgui::DguiVec2 min = context.canvas.WindowPosition();
        const dgui::DguiVec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
        const dgui::DguiVec2 headerMax{max.x, min.y + layout.header.height};
        const dgui::DguiVec2 footerMin{min.x, max.y - layout.footer.height};

        modalContext.canvas.AddRectFilled(min, max, context.colors.modal, 6.0F);
        modalContext.canvas.AddRectFilled(min, headerMax, context.colors.modalHeader, 6.0F);
        modalContext.canvas.AddLine(dgui::DguiVec2{min.x, headerMax.y}, headerMax,
                                    context.colors.border);
        Text(modalContext.canvas, context.fonts.heading,
             dgui::DguiVec2{min.x + 20.0F, min.y + 17.0F}, context.colors.text, title);

        const dgui::DguiVec2 closeMin{max.x - 48.0F, min.y + 11.0F};
        const dgui::DguiVec2 closeMax{max.x - 12.0F, closeMin.y + 36.0F};
        auto closeHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .stableId = "pm.confirmation.close_header",
            .rect = dgui::DguiRect{.min = closeMin, .max = closeMax},
        });
        if (closeHit.IsErr()) {
            return Result<void>::Err(closeHit.GetError(), std::string(closeHit.GetMessage()));
        }
        const bool closeHeader = closeHit.Unwrap().pressed;
        const bool closeHovered = closeHit.Unwrap().hovered;
        if (closeHovered) {
            modalContext.canvas.AddRectFilled(closeMin, closeMax, context.colors.controlHover,
                                              4.0F);
        }
        constexpr float kCloseIconSize = 20.0F;
        const dgui::DguiVec2 closeIconMin{closeMin.x + 8.0F, closeMin.y + 8.0F};
        auto closeIcon =
            Icon(modalContext, ui_theme::EditorIconRole::ChromeClose, closeIconMin,
                 dgui::DguiVec2{closeIconMin.x + kCloseIconSize, closeIconMin.y + kCloseIconSize},
                 closeHovered ? context.colors.text : context.colors.secondary);
        if (closeIcon.IsErr()) {
            result = closeIcon;
        }

        std::string question;
        if (removeProject) {
            const int index = std::clamp(state.pendingConfirmationIndex, 0,
                                         static_cast<int>(Projects().size()) - 1);
            question = std::string("Remove \"") + Projects()[static_cast<std::size_t>(index)].name +
                       "\" from the project list?";
        } else if (deleteTemplate) {
            const int index = std::clamp(state.pendingConfirmationIndex, 0,
                                         static_cast<int>(Templates().size()) - 1);
            question = std::string("Delete \"") +
                       Templates()[static_cast<std::size_t>(index)].name + "\"?";
        }
        Text(modalContext.canvas, context.fonts.ui,
             dgui::DguiVec2{min.x + 20.0F, headerMax.y + 17.0F}, context.colors.text, question);
        if (removeProject) {
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{min.x + 20.0F, headerMax.y + 49.0F}, context.colors.secondary,
                 "The project files will remain on disk.");
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{min.x + 20.0F, headerMax.y + 69.0F}, context.colors.secondary,
                 "You can add the project again later.");
        } else {
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{min.x + 20.0F, headerMax.y + 45.0F}, context.colors.secondary,
                 "This removes the template and its template files.");
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{min.x + 20.0F, headerMax.y + 65.0F}, context.colors.secondary,
                 "The source project and projects created from this template");
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{min.x + 20.0F, headerMax.y + 85.0F}, context.colors.secondary,
                 "will not be affected.");
        }

        modalContext.canvas.AddRectFilled(footerMin, max, context.colors.modalFooter, 6.0F);
        modalContext.canvas.AddLine(footerMin, dgui::DguiVec2{max.x, footerMin.y},
                                    context.colors.border);
        const float dangerWidth = removeProject ? 96.0F : 132.0F;
        const dgui::DguiVec2 dangerMax{max.x - 20.0F, max.y - 11.0F};
        const dgui::DguiVec2 dangerMin{dangerMax.x - dangerWidth, dangerMax.y - 42.0F};
        const dgui::DguiVec2 cancelMax{dangerMin.x - 8.0F, dangerMax.y};
        const dgui::DguiVec2 cancelMin{cancelMax.x - 88.0F, dangerMin.y};
        auto cancel = TextButton(modalContext, "pm_confirmation_cancel", "Cancel", cancelMin,
                                 cancelMax, ButtonTone::Secondary);
        auto confirm = TextButton(modalContext, "pm_confirmation_confirm", dangerLabel, dangerMin,
                                  dangerMax, ButtonTone::Danger);
        if (cancel.IsErr() || confirm.IsErr()) {
            const auto& error = cancel.IsErr() ? cancel : confirm;
            return Result<void>::Err(error.GetError(), std::string(error.GetMessage()));
        }
        auto escape = EscapePressed(context);
        if (escape.IsErr()) {
            return Result<void>::Err(escape.GetError(), std::string(escape.GetMessage()));
        }
        if (closeHeader || escape.Unwrap().pressed || cancel.Unwrap() || confirm.Unwrap()) {
            ClearConfirmation(state);
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }
    }
    modalScope.Reset();
    modalStyle.Reset();
    auto popupOpen = IsPopupOpen(context, kConfirmationModalId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(popupOpen.GetError(), std::string(popupOpen.GetMessage()));
    }
    if (!popupOpen.Unwrap()) {
        state.confirmationOpen = false;
    }
    return result;
}

[[nodiscard]] auto DrawNavigation(const DrawContext& context, const dgui::DguiVec2& origin,
                                  const ProjectManagerVisualPreviewLayout& layout,
                                  ProjectManagerVisualPreviewState& state) -> Result<void> {
    const dgui::DguiVec2 min = Min(origin, layout.navigation);
    const dgui::DguiVec2 max = Max(origin, layout.navigation);
    context.canvas.AddRectFilled(min, max, context.colors.navigation);
    context.canvas.AddLine(dgui::DguiVec2{min.x, max.y - 1.0F}, max, context.colors.navigationShadow);

    struct Tab {
        const char* id;
        const char* label;
        float width;
        int index;
    };
    constexpr Tab kTabs[] = {
        {"pm_visual_projects", "Projects", 150.0F, 0},
        {"pm_visual_templates", "Templates", 146.0F, 1},
    };
    float x = min.x;
    for (const Tab& tab : kTabs) {
        const dgui::DguiVec2 tabMin{x, min.y};
        const dgui::DguiVec2 tabMax{x + tab.width, max.y};
        auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .stableId = tab.id,
            .rect = dgui::DguiRect{.min = tabMin, .max = tabMax},
        });
        if (hit.IsErr()) {
            return Result<void>::Err(hit.GetError(), std::string(hit.GetMessage()));
        }
        if (hit.Unwrap().pressed) {
            state.activeTab = tab.index;
        }
        const bool hovered = hit.Unwrap().hovered;
        const bool selected = state.activeTab == tab.index;
        if (selected || hovered) {
            context.canvas.AddRectFilled(
                tabMin, tabMax, selected ? context.colors.cardHover : context.colors.tabInactive);
        }
        if (selected) {
            context.canvas.AddRectFilled(dgui::DguiVec2{tabMin.x, tabMax.y - 2.0F}, tabMax,
                                         context.colors.accent);
        }
        const dgui::DguiVec2 size = TextSize(context.fonts.ui, tab.label);
        Text(context.canvas, context.fonts.ui,
             dgui::DguiVec2{tabMin.x + (tab.width - size.x) * 0.5F,
                            tabMin.y + (tabMax.y - tabMin.y - size.y) * 0.5F - 1.0F},
             selected ? context.colors.accent : context.colors.secondary, tab.label);
        x += tab.width;
    }

    constexpr float kSettingsWidth = 142.0F;
    const dgui::DguiVec2 settingsMin{max.x - layout.outerMargin - kSettingsWidth, min.y};
    const dgui::DguiVec2 settingsMax{settingsMin.x + kSettingsWidth, max.y};
    auto settings = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = "pm_visual_settings",
        .rect = dgui::DguiRect{.min = settingsMin, .max = settingsMax},
    });
    if (settings.IsErr()) {
        return Result<void>::Err(settings.GetError(), std::string(settings.GetMessage()));
    }
    if (settings.Unwrap().pressed) {
        state.settingsOpen = true;
    }
    const bool settingsHovered = settings.Unwrap().hovered;
    if (settingsHovered) {
        context.canvas.AddRectFilled(settingsMin, settingsMax, context.colors.settingsButton);
    }
    constexpr float kSettingsIconSize = 24.0F;
    constexpr float kSettingsIconTextGap = 10.0F;
    const dgui::DguiVec2 settingsLabelSize = TextSize(context.fonts.ui, "Settings");
    auto horizontal = ResolveProjectManagerVisualCenteredContentLayout(
        kSettingsWidth, kSettingsIconSize, kSettingsIconTextGap, settingsLabelSize.x);
    auto vertical = ResolveProjectManagerVisualButtonVerticalLayout(
        settingsMax.y - settingsMin.y, kSettingsIconSize, settingsLabelSize.y);
    if (horizontal.IsErr() || vertical.IsErr()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager visual preview settings content is invalid");
    }
    const dgui::DguiVec2 iconMin{settingsMin.x + horizontal.Unwrap().iconX,
                                 settingsMin.y + vertical.Unwrap().iconY};
    auto icon = Icon(context, ui_theme::EditorIconRole::ProjectManagerSettings, iconMin,
                     dgui::DguiVec2{iconMin.x + kSettingsIconSize, iconMin.y + kSettingsIconSize},
                     settingsHovered ? context.colors.text : context.colors.secondary);
    if (icon.IsErr()) {
        return icon;
    }
    Text(context.canvas, context.fonts.ui,
         dgui::DguiVec2{settingsMin.x + horizontal.Unwrap().textX,
                        settingsMin.y + vertical.Unwrap().textY},
         settingsHovered ? context.colors.text : context.colors.secondary, "Settings");
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawProjectToolbar(const DrawContext& context, const dgui::DguiVec2& origin,
                                      const ProjectManagerVisualPreviewLayout& layout,
                                      ProjectManagerVisualPreviewState& state) -> Result<void> {
    const dgui::DguiVec2 min = Min(origin, layout.toolbar);
    const dgui::DguiVec2 max = Max(origin, layout.toolbar);
    context.canvas.AddRectFilled(min, max, context.colors.toolbar);

    struct Action {
        const char* id;
        const char* label;
        ui_theme::EditorIconRole icon;
        float width;
        ButtonIconTone iconTone;
        bool opensNewProject;
    };
    constexpr Action kActions[] = {
        {"pm_visual_new", "New Project", ui_theme::EditorIconRole::ProjectManagerNewProject, 164.0F,
         ButtonIconTone::Accent, true},
        {"pm_visual_import", "Import", ui_theme::EditorIconRole::ProjectManagerImport, 124.0F,
         ButtonIconTone::Inherit, false},
        {"pm_visual_scan", "Scan Folder", ui_theme::EditorIconRole::ProjectManagerScanFolder,
         164.0F, ButtonIconTone::Inherit, false},
    };
    constexpr float kTop = 14.0F;
    constexpr float kHeight = 48.0F;
    float x = min.x + layout.outerMargin;
    for (const Action& action : kActions) {
        auto button =
            Button(context, action.id, action.label, action.icon, dgui::DguiVec2{x, min.y + kTop},
                   dgui::DguiVec2{x + action.width, min.y + kTop + kHeight}, ButtonTone::Secondary,
                   ButtonContentLayout::Centered, action.iconTone);
        if (button.IsErr()) {
            return Result<void>::Err(button.GetError(), std::string(button.GetMessage()));
        }
        if (button.Unwrap() && action.opensNewProject) {
            OpenNewProjectModal(state, 0);
        }
        x += action.width + 8.0F;
    }

    constexpr float kSortWidth = 204.0F;
    constexpr float kSearchWidth = 334.0F;
    constexpr float kSortLabelWidth = 68.0F;
    const float right = max.x - layout.outerMargin;
    const float filterTop =
        layout.responsiveClass == ui::ProjectManagerResponsiveClass::Wide ? kTop : 70.0F;
    const dgui::DguiVec2 sortMin{right - kSortWidth, min.y + filterTop};
    const dgui::DguiVec2 sortMax{right, sortMin.y + kHeight};
    const dgui::DguiVec2 searchMax{sortMin.x - kSortLabelWidth - 12.0F, sortMax.y};
    const dgui::DguiVec2 searchMin{searchMax.x - kSearchWidth, sortMin.y};

    context.canvas.AddRectFilled(searchMin, searchMax, context.colors.search, 4.0F);
    context.canvas.AddRect(searchMin, searchMax, context.colors.border, 4.0F);
    const dgui::DguiVec2 searchIconMin{searchMin.x + 12.0F, searchMin.y + 12.0F};
    auto searchIcon = Icon(context, ui_theme::EditorIconRole::ProjectManagerSearch, searchIconMin,
                           dgui::DguiVec2{searchIconMin.x + 24.0F, searchIconMin.y + 24.0F},
                           context.colors.muted);
    if (searchIcon.IsErr()) {
        return searchIcon;
    }

    auto cursor = SetCanvasCursor(context, dgui::DguiVec2{searchMin.x + 42.0F, searchMin.y});
    if (cursor.IsErr()) {
        return cursor;
    }
    auto itemWidth = SetCanvasItemWidth(context, searchMax.x - searchMin.x - 50.0F);
    if (itemWidth.IsErr()) {
        return itemWidth;
    }
    auto searchStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::TransparentInput,
        .padding = dgui::DguiVec2{0.0F, std::max(0.0F, (kHeight - context.fonts.ui.sizePx) * 0.5F)},
        .firstColor = context.colors.transparentOverlay,
    });
    if (searchStyleResult.IsErr()) {
        return Result<void>::Err(searchStyleResult.GetError(),
                                 std::string(searchStyleResult.GetMessage()));
    }
    auto searchStyle = std::move(searchStyleResult).Unwrap();
    auto searchInput = context.canvas.TextInput(dgui::DguiCanvasTextInputDesc{
        .stableId = "pm.projects.search",
        .placeholder = "Search projects...",
        .buffer = state.searchBuffer,
        .bufferSize = sizeof(state.searchBuffer),
        .width = searchMax.x - searchMin.x - 50.0F,
    });
    if (searchInput.IsErr()) {
        return Result<void>::Err(searchInput.GetError(), std::string(searchInput.GetMessage()));
    }
    searchStyle.Reset();

    const dgui::DguiVec2 sortLabelSize = TextSize(context.fonts.ui, "Sort by:");
    Text(context.canvas, context.fonts.ui,
         dgui::DguiVec2{sortMin.x - kSortLabelWidth,
                        sortMin.y + (kHeight - sortLabelSize.y) * 0.5F - 1.0F},
         context.colors.secondary, "Sort by:");

    auto sort = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = "pm_visual_sort",
        .rect = dgui::DguiRect{.min = sortMin, .max = sortMax},
    });
    if (sort.IsErr()) {
        return Result<void>::Err(sort.GetError(), std::string(sort.GetMessage()));
    }
    if (sort.Unwrap().pressed) {
        auto opened = OpenPopup(context, "pm_visual_sort_popup");
        if (opened.IsErr()) {
            return opened;
        }
    }
    const bool sortHovered = sort.Unwrap().hovered;
    context.canvas.AddRectFilled(
        sortMin, sortMax, sortHovered ? context.colors.controlHover : context.colors.control, 4.0F);
    context.canvas.AddRect(sortMin, sortMax, context.colors.border, 4.0F);
    constexpr std::array<const char*, 3> kSortItems{"Recently Edited", "Name", "Path"};
    const int sortIndex = std::clamp(state.sortPreset, 0, 2);
    Text(context.canvas, context.fonts.ui, dgui::DguiVec2{sortMin.x + 16.0F, sortMin.y + 14.0F},
         context.colors.text, kSortItems[static_cast<std::size_t>(sortIndex)]);
    auto chevron =
        Icon(context, ui_theme::EditorIconRole::ProjectManagerSortChevron,
             dgui::DguiVec2{sortMax.x - 32.0F, sortMin.y + 13.0F},
             dgui::DguiVec2{sortMax.x - 10.0F, sortMin.y + 35.0F}, context.colors.secondary);
    if (chevron.IsErr()) {
        return chevron;
    }

    auto popupPlacement = SetCanvasWindowPlacement(
        context, dgui::DguiVec2{sortMin.x, sortMax.y + 4.0F}, dgui::DguiVec2{kSortWidth, 0.0F});
    if (popupPlacement.IsErr()) {
        return popupPlacement;
    }
    auto popupStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::Popup,
        .padding = dgui::DguiVec2{6.0F, 6.0F},
        .firstColor = context.colors.scrollbarTrack,
        .secondColor = context.colors.popupBorder,
    });
    if (popupStyleResult.IsErr()) {
        return Result<void>::Err(popupStyleResult.GetError(),
                                 std::string(popupStyleResult.GetMessage()));
    }
    auto popupStyle = std::move(popupStyleResult).Unwrap();
    auto popupScopeResult = context.canvas.BeginPopupScope(
        dgui::DguiCanvasPopupDesc{.stableId = "pm_visual_sort_popup"});
    if (popupScopeResult.IsErr()) {
        return Result<void>::Err(popupScopeResult.GetError(),
                                 std::string(popupScopeResult.GetMessage()));
    }
    auto popupScope = std::move(popupScopeResult).Unwrap();
    if (popupScope.IsVisible()) {
        for (int i = 0; i < static_cast<int>(kSortItems.size()); ++i) {
            auto option = context.canvas.SelectOption(dgui::DguiCanvasSelectOptionDesc{
                .stableId = std::string("pm.projects.sort.") + std::to_string(i),
                .label = kSortItems[static_cast<std::size_t>(i)],
                .selected = state.sortPreset == i,
            });
            if (option.IsErr()) {
                return Result<void>::Err(option.GetError(), std::string(option.GetMessage()));
            }
            if (option.Unwrap().pressed) {
                state.sortPreset = i;
            }
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawTemplateToolbar(const DrawContext& context, const dgui::DguiVec2& origin,
                                       const ProjectManagerVisualPreviewLayout& layout,
                                       ProjectManagerVisualPreviewState& state) -> Result<void> {
    const dgui::DguiVec2 min = Min(origin, layout.toolbar);
    const dgui::DguiVec2 max = Max(origin, layout.toolbar);
    context.canvas.AddRectFilled(min, max, context.colors.toolbar);

    auto toolbar =
        ResolveProjectManagerTemplateToolbarLayout(layout.toolbar.width, layout.responsiveClass);
    if (toolbar.IsErr()) {
        return Result<void>::Err(toolbar.GetError(), std::string(toolbar.GetMessage()));
    }
    const auto controls = toolbar.Unwrap();
    const auto controlMin = [min](const ProjectManagerVisualRect& rect) {
        return dgui::DguiVec2{min.x + rect.x, min.y + rect.y};
    };
    const auto controlMax = [min](const ProjectManagerVisualRect& rect) {
        return dgui::DguiVec2{min.x + rect.x + rect.width, min.y + rect.y + rect.height};
    };

    state.templateFilter = std::clamp(state.templateFilter, 0, 2);
    auto all =
        TemplateFilterButton(context, "pm_template_filter_all", "All", state.templateFilter == 0,
                             controlMin(controls.allFilter), controlMax(controls.allFilter));
    if (all.IsErr()) {
        return Result<void>::Err(all.GetError(), std::string(all.GetMessage()));
    }
    if (all.Unwrap()) {
        state.templateFilter = 0;
    }
    auto builtIn = TemplateFilterButton(
        context, "pm_template_filter_builtin", "Built-in", state.templateFilter == 1,
        controlMin(controls.builtInFilter), controlMax(controls.builtInFilter));
    if (builtIn.IsErr()) {
        return Result<void>::Err(builtIn.GetError(), std::string(builtIn.GetMessage()));
    }
    if (builtIn.Unwrap()) {
        state.templateFilter = 1;
    }
    auto custom = TemplateFilterButton(context, "pm_template_filter_custom", "Custom",
                                       state.templateFilter == 2, controlMin(controls.customFilter),
                                       controlMax(controls.customFilter));
    if (custom.IsErr()) {
        return Result<void>::Err(custom.GetError(), std::string(custom.GetMessage()));
    }
    if (custom.Unwrap()) {
        state.templateFilter = 2;
    }
    return DrawSearchField(context, "pm.templates.search", "Search templates...",
                           state.templateSearchBuffer, sizeof(state.templateSearchBuffer),
                           controlMin(controls.search), controlMax(controls.search));
}

[[nodiscard]] auto DrawProjectRow(const DrawContext& context,
                                  const ProjectManagerVisualPreviewLayout& layout,
                                  const dgui::DguiVec2& min, const dgui::DguiVec2& max,
                                  std::size_t index, ProjectManagerVisualPreviewState& state)
    -> Result<void> {
    const FakeProject& project = Projects()[index];
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = project.stableId,
        .rect = dgui::DguiRect{.min = min, .max = max},
    });
    if (hit.IsErr()) {
        return Result<void>::Err(hit.GetError(), std::string(hit.GetMessage()));
    }
    const bool clicked = hit.Unwrap().pressed;
    const bool hovered = hit.Unwrap().hovered;
    if (clicked) {
        state.selectedIndex = static_cast<int>(index);
        if (layout.detailIsDrawer) {
            state.detailDrawerOpen = true;
        }
    }
    const bool selected = state.selectedIndex == static_cast<int>(index);
    context.canvas.AddRectFilled(min, max, hovered ? context.colors.cardHover : context.colors.card,
                                 5.0F);
    context.canvas.AddRect(min, max, selected ? context.colors.accent : context.colors.border, 5.0F,
                           selected ? 1.5F : 1.0F);

    constexpr float kStarSize = 26.0F;
    const dgui::DguiVec2 starMin{min.x + 16.0F, min.y + (max.y - min.y - kStarSize) * 0.5F};
    auto star = Icon(context,
                     project.favorite ? ui_theme::EditorIconRole::ProjectManagerFavoriteFilled
                                      : ui_theme::EditorIconRole::ProjectManagerFavoriteOutline,
                     starMin, dgui::DguiVec2{starMin.x + kStarSize, starMin.y + kStarSize},
                     project.favorite ? context.colors.accent : context.colors.muted);
    if (star.IsErr()) {
        return star;
    }

    const float kThumbSize = layout.thumbnailSize;
    const dgui::DguiVec2 thumbMin{min.x + 64.0F, min.y + (max.y - min.y - kThumbSize) * 0.5F};
    const dgui::DguiVec2 thumbMax{thumbMin.x + kThumbSize, thumbMin.y + kThumbSize};
    context.canvas.AddRectFilled(thumbMin, thumbMax, context.colors.thumbnail, 4.0F);
    context.canvas.AddRect(thumbMin, thumbMax, context.colors.border, 4.0F);
    if (project.missingPath) {
        const dgui::DguiVec2 folderMin{thumbMin.x + 38.0F, thumbMin.y + 38.0F};
        auto folder =
            Icon(context, ui_theme::EditorIconRole::ProjectManagerOpenFolder, folderMin,
                 dgui::DguiVec2{folderMin.x + 36.0F, folderMin.y + 36.0F}, context.colors.muted);
        if (folder.IsErr()) {
            return folder;
        }
        auto warning =
            Icon(context, ui_theme::EditorIconRole::ProjectManagerMissingPath,
                 dgui::DguiVec2{thumbMax.x - 28.0F, thumbMax.y - 28.0F},
                 dgui::DguiVec2{thumbMax.x - 4.0F, thumbMax.y - 4.0F}, context.colors.error);
        if (warning.IsErr()) {
            return warning;
        }
    }

    const float textLeft = thumbMax.x + 24.0F;
    const float textRight = max.x - 18.0F;
    const bool wide = layout.responsiveClass == ui::ProjectManagerResponsiveClass::Wide;
    ClippedText(context.canvas, context.fonts.heading,
                dgui::DguiVec2{textLeft, min.y + (wide ? 27.0F : 20.0F)}, context.colors.text,
                project.name, dgui::DguiVec2{textLeft, min.y}, dgui::DguiVec2{textRight, max.y});
    ClippedText(context.canvas, context.fonts.ui,
                dgui::DguiVec2{textLeft, min.y + (wide ? 61.0F : 52.0F)}, context.colors.secondary,
                project.path, dgui::DguiVec2{textLeft, min.y}, dgui::DguiVec2{textRight, max.y});
    if (layout.showLowPriorityMeta) {
        ClippedText(context.canvas, context.fonts.small, dgui::DguiVec2{textLeft, min.y + 104.0F},
                    context.colors.muted, project.meta, dgui::DguiVec2{textLeft, min.y},
                    dgui::DguiVec2{textRight, max.y});
    }

    if (project.tagCount > 0) {
        float totalWidth = 0.0F;
        for (std::size_t i = 0; i < project.tagCount; ++i) {
            totalWidth += BadgeWidth(context, project.tags[i].label);
            if (i + 1 < project.tagCount) {
                totalWidth += 8.0F;
            }
        }
        float tagX = max.x - 18.0F - totalWidth;
        for (std::size_t i = 0; i < project.tagCount; ++i) {
            Badge(context, project.tags[i].label, project.tags[i].tone,
                  dgui::DguiVec2{tagX, min.y + (wide ? 76.0F : 68.0F)});
            tagX += BadgeWidth(context, project.tags[i].label) + 8.0F;
        }
    } else if (project.status != nullptr) {
        const float width = BadgeWidth(context, project.status);
        Badge(context, project.status, project.statusTone,
              dgui::DguiVec2{max.x - 18.0F - width, min.y + (wide ? 76.0F : 68.0F)});
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawProjectList(const DrawContext& context, const dgui::DguiVec2& origin,
                                   const ProjectManagerVisualPreviewLayout& layout,
                                   ProjectManagerVisualPreviewState& state) -> Result<void> {
    const dgui::DguiVec2 min = Min(origin, layout.projectList);
    const dgui::DguiVec2 max = Max(origin, layout.projectList);
    context.canvas.AddRectFilled(min, max, context.colors.panel, 5.0F);
    auto cursor = SetCanvasCursor(context, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto childStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::ChildList,
        .padding = dgui::DguiVec2{0.0F, 0.0F},
        .firstColor = context.colors.modal,
        .secondColor = context.colors.modalSidebarInset,
        .thirdColor = context.colors.scrollbarGrab,
        .fourthColor = context.colors.modalAccentHover,
    });
    if (childStyleResult.IsErr()) {
        return Result<void>::Err(childStyleResult.GetError(),
                                 std::string(childStyleResult.GetMessage()));
    }
    auto childStyle = std::move(childStyleResult).Unwrap();
    auto result = Result<void>::Ok();
    auto childScopeResult = context.canvas.BeginChildScope(dgui::DguiCanvasChildDesc{
        .stableId = "pm_visual_project_list",
        .size = dgui::DguiVec2{max.x - min.x, max.y - min.y},
        .border = false,
    });
    if (childScopeResult.IsErr()) {
        return Result<void>::Err(childScopeResult.GetError(),
                                 std::string(childScopeResult.GetMessage()));
    }
    auto childScope = std::move(childScopeResult).Unwrap();
    if (childScope.IsVisible()) {
        const DrawContext& child = context;

        for (std::size_t i = 0; i < Projects().size(); ++i) {
            const dgui::DguiVec2 rowMin = context.canvas.CursorScreenPosition();
            const float width = context.canvas.ContentRegionAvailable().x;
            const dgui::DguiVec2 rowMax{rowMin.x + width, rowMin.y + layout.projectRowHeight};
            auto row = DrawProjectRow(child, layout, rowMin, rowMax, i, state);
            if (row.IsErr()) {
                result = Result<void>::Err(row.GetError(), std::string(row.GetMessage()));
                break;
            }
            auto dummy = AddCanvasDummy(context, dgui::DguiVec2{0.0F, layout.projectRowGap});
            if (dummy.IsErr()) {
                result = dummy;
                break;
            }
        }
    }
    childScope.Reset();
    childStyle.Reset();
    return result;
}

[[nodiscard]] auto DrawDetailPanel(const DrawContext& context, const dgui::DguiVec2& origin,
                                   const ProjectManagerVisualPreviewLayout& layout,
                                   ProjectManagerVisualPreviewState& state) -> Result<void> {
    if (layout.detailIsDrawer && !state.detailDrawerOpen) {
        return Result<void>::Ok();
    }
    const int selected =
        std::clamp(state.selectedIndex, 0, static_cast<int>(Projects().size()) - 1);
    const FakeProject& project = Projects()[static_cast<std::size_t>(selected)];
    const dgui::DguiVec2 min = Min(origin, layout.detailPanel);
    const dgui::DguiVec2 max = Max(origin, layout.detailPanel);
    if (layout.detailIsDrawer) {
        const dgui::DguiVec2 maskMin{origin.x, min.y};
        const dgui::DguiVec2 maskMax{min.x, max.y};
        context.canvas.AddRectFilled(maskMin, maskMax, context.colors.dimOverlay);
        auto maskHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .stableId = "pm.project_detail.drawer_mask",
            .rect = dgui::DguiRect{.min = maskMin, .max = maskMax},
        });
        if (maskHit.IsErr()) {
            return Result<void>::Err(maskHit.GetError(), std::string(maskHit.GetMessage()));
        }
        if (maskHit.Unwrap().pressed) {
            state.detailDrawerOpen = false;
            return Result<void>::Ok();
        }
    }
    context.canvas.AddRectFilled(min, max, context.colors.panel, 5.0F);
    context.canvas.AddRect(min, max, context.colors.border, 5.0F);
    if (layout.detailIsDrawer) {
        const dgui::DguiVec2 closeMin{max.x - 44.0F, min.y + 12.0F};
        const dgui::DguiVec2 closeMax{closeMin.x + 28.0F, closeMin.y + 28.0F};
        auto closeHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .stableId = "pm.project_detail.close_drawer",
            .rect = dgui::DguiRect{.min = closeMin, .max = closeMax},
        });
        if (closeHit.IsErr()) {
            return Result<void>::Err(closeHit.GetError(), std::string(closeHit.GetMessage()));
        }
        if (closeHit.Unwrap().hovered) {
            context.canvas.AddRectFilled(closeMin, closeMax, context.colors.controlHover, 4.0F);
        }
        auto closeIcon =
            Icon(context, ui_theme::EditorIconRole::ChromeClose,
                 dgui::DguiVec2{closeMin.x + 4.0F, closeMin.y + 4.0F},
                 dgui::DguiVec2{closeMax.x - 4.0F, closeMax.y - 4.0F},
                 closeHit.Unwrap().hovered ? context.colors.text : context.colors.secondary);
        if (closeIcon.IsErr()) {
            return closeIcon;
        }
        if (closeHit.Unwrap().pressed) {
            state.detailDrawerOpen = false;
            return Result<void>::Ok();
        }
    }

    ClippedText(context.canvas, context.fonts.heading, dgui::DguiVec2{min.x + 20.0F, min.y + 20.0F},
                context.colors.text, project.name, dgui::DguiVec2{min.x + 20.0F, min.y},
                dgui::DguiVec2{max.x - 20.0F, max.y});
    ClippedText(context.canvas, context.fonts.ui, dgui::DguiVec2{min.x + 20.0F, min.y + 52.0F},
                context.colors.secondary, project.path, dgui::DguiVec2{min.x + 20.0F, min.y},
                dgui::DguiVec2{max.x - 20.0F, max.y});
    context.canvas.AddLine(dgui::DguiVec2{min.x + 20.0F, min.y + 90.0F},
                           dgui::DguiVec2{max.x - 20.0F, min.y + 90.0F}, context.colors.border);

    struct Action {
        const char* id;
        const char* label;
        ui_theme::EditorIconRole icon;
        ButtonTone tone;
        bool savesTemplate;
        bool removesProject;
    };
    constexpr Action kActions[] = {
        {"pm_visual_open", "Open Project", ui_theme::EditorIconRole::ProjectManagerPlay,
         ButtonTone::Primary, false, false},
        {"pm_visual_folder", "Open Folder", ui_theme::EditorIconRole::ProjectManagerOpenFolder,
         ButtonTone::Secondary, false, false},
        {"pm_visual_duplicate", "Duplicate", ui_theme::EditorIconRole::ProjectManagerDuplicate,
         ButtonTone::Secondary, false, false},
        {"pm_visual_save_template", "Save as Template",
         ui_theme::EditorIconRole::ProjectManagerSaveAsTemplate, ButtonTone::Secondary, true,
         false},
        {"pm_visual_rename", "Rename", ui_theme::EditorIconRole::ProjectManagerRename,
         ButtonTone::Secondary, false, false},
        {"pm_visual_remove", "Remove from List", ui_theme::EditorIconRole::ProjectManagerRemove,
         ButtonTone::Danger, false, true},
    };
    const float buttonGap = (max.y - min.y) < 520.0F ? 4.0F : 10.0F;
    constexpr float kDestructiveSectionGap = 10.0F;
    constexpr float kActionBottomGap = 22.0F;
    const float interButtonGaps = buttonGap * static_cast<float>(std::size(kActions) - 1U);
    const float height = std::clamp(
        (max.y - min.y - 110.0F - interButtonGaps - kDestructiveSectionGap - kActionBottomGap) /
            static_cast<float>(std::size(kActions)),
        28.0F, 50.0F);
    float y = min.y + 110.0F;
    for (std::size_t actionIndex = 0; actionIndex < std::size(kActions); ++actionIndex) {
        const Action& action = kActions[actionIndex];
        if (actionIndex > 0) {
            y += buttonGap;
        }
        if (action.tone == ButtonTone::Danger) {
            y += kDestructiveSectionGap;
        }
        auto button =
            Button(context, action.id, action.label, action.icon, dgui::DguiVec2{min.x + 20.0F, y},
                   dgui::DguiVec2{max.x - 20.0F, y + height}, action.tone,
                   ButtonContentLayout::ActionColumns);
        if (button.IsErr()) {
            return Result<void>::Err(button.GetError(), std::string(button.GetMessage()));
        }
        if (button.Unwrap() && action.savesTemplate) {
            OpenSaveTemplateModal(state, selected);
        }
        if (button.Unwrap() && action.removesProject) {
            OpenConfirmationModal(state, ProjectManagerVisualConfirmation::RemoveProject, selected);
        }
        y += height;
    }

    const dgui::DguiVec2 metadataMin{min.x + 20.0F, y + kActionBottomGap};
    const dgui::DguiVec2 metadataMax{max.x - 20.0F, std::min(max.y - 20.0F, y + 195.0F)};
    if (metadataMax.y > metadataMin.y + 40.0F) {
        context.canvas.AddRectFilled(metadataMin, metadataMax, context.colors.metadata, 2.0F);
        context.canvas.AddRect(metadataMin, metadataMax, context.colors.border, 2.0F);
        constexpr std::array<const char*, 4> kLabels{"Engine Version", "Created", "Last Edited",
                                                     "Project Type"};
        const std::array<const char*, 4> kValues{project.engineVersion, project.created,
                                                 project.lastEdited, project.projectType};
        float rowY = metadataMin.y + 18.0F;
        for (std::size_t i = 0; i < kLabels.size(); ++i) {
            Text(context.canvas, context.fonts.small, dgui::DguiVec2{metadataMin.x + 14.0F, rowY},
                 context.colors.secondary, kLabels[i]);
            const dgui::DguiVec2 valueSize = TextSize(context.fonts.small, kValues[i]);
            Text(context.canvas, context.fonts.small,
                 dgui::DguiVec2{metadataMax.x - 14.0F - valueSize.x, rowY},
                 context.colors.secondary, kValues[i]);
            rowY += 34.0F;
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawTemplateCard(const DrawContext& context,
                                    const ProjectManagerVisualPreviewLayout& layout,
                                    const dgui::DguiVec2& min, const dgui::DguiVec2& max,
                                    float previewHeight, std::size_t index,
                                    ProjectManagerVisualPreviewState& state) -> Result<void> {
    const FakeTemplate& item = Templates()[index];
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = item.stableId,
        .rect = dgui::DguiRect{.min = min, .max = max},
    });
    if (hit.IsErr()) {
        return Result<void>::Err(hit.GetError(), std::string(hit.GetMessage()));
    }
    const bool clicked = hit.Unwrap().pressed;
    const bool hovered = hit.Unwrap().hovered;
    if (clicked) {
        state.selectedTemplateIndex = static_cast<int>(index);
        if (layout.detailIsDrawer) {
            state.detailDrawerOpen = true;
        }
    }

    const bool selected = state.selectedTemplateIndex == static_cast<int>(index);
    context.canvas.AddRectFilled(min, max, hovered ? context.colors.cardHover : context.colors.card,
                                 5.0F);
    context.canvas.AddRect(min, max, selected ? context.colors.accent : context.colors.border, 5.0F,
                           selected ? 1.5F : 1.0F);

    const dgui::DguiVec2 previewMin{min.x + 10.0F, min.y + 10.0F};
    const dgui::DguiVec2 previewMax{max.x - 10.0F, previewMin.y + previewHeight};
    context.canvas.AddRectFilled(previewMin, previewMax, context.colors.metadata, 4.0F);
    context.canvas.AddRect(previewMin, previewMax, context.colors.border, 4.0F);

    const float textLeft = min.x + 14.0F;
    const float textRight = max.x - 14.0F;
    const float titleY = previewMax.y + 14.0F;
    ClippedText(context.canvas, context.fonts.ui, dgui::DguiVec2{textLeft, titleY},
                context.colors.text, item.name, dgui::DguiVec2{textLeft, min.y},
                dgui::DguiVec2{textRight, max.y});
    ClippedText(context.canvas, context.fonts.small, dgui::DguiVec2{textLeft, titleY + 31.0F},
                context.colors.secondary, item.descriptionLine1, dgui::DguiVec2{textLeft, min.y},
                dgui::DguiVec2{textRight, max.y});
    ClippedText(context.canvas, context.fonts.small, dgui::DguiVec2{textLeft, titleY + 51.0F},
                context.colors.secondary, item.descriptionLine2, dgui::DguiVec2{textLeft, min.y},
                dgui::DguiVec2{textRight, max.y});

    float tagX = textLeft;
    for (std::size_t tagIndex = 0; tagIndex < item.tagCount; ++tagIndex) {
        Badge(context, item.tags[tagIndex].label, item.tags[tagIndex].tone,
              dgui::DguiVec2{tagX, max.y - 38.0F});
        tagX += BadgeWidth(context, item.tags[tagIndex].label) + 8.0F;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawTemplateList(const DrawContext& context, const dgui::DguiVec2& origin,
                                    const ProjectManagerVisualPreviewLayout& layout,
                                    ProjectManagerVisualPreviewState& state,
                                    std::span<const std::size_t> visible) -> Result<void> {
    const dgui::DguiVec2 min = Min(origin, layout.projectList);
    const dgui::DguiVec2 max = Max(origin, layout.projectList);
    context.canvas.AddRectFilled(min, max, context.colors.panel, 5.0F);
    context.canvas.AddRect(min, max, context.colors.border, 5.0F);

    auto cursor = SetCanvasCursor(context, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto childStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::ChildList,
        .padding = dgui::DguiVec2{12.0F, 12.0F},
        .firstColor = context.colors.modal,
        .secondColor = context.colors.modalSidebarInset,
        .thirdColor = context.colors.scrollbarGrab,
        .fourthColor = context.colors.modalAccentHover,
    });
    if (childStyleResult.IsErr()) {
        return Result<void>::Err(childStyleResult.GetError(),
                                 std::string(childStyleResult.GetMessage()));
    }
    auto childStyle = std::move(childStyleResult).Unwrap();
    auto result = Result<void>::Ok();
    auto childScopeResult = context.canvas.BeginChildScope(dgui::DguiCanvasChildDesc{
        .stableId = "pm_visual_template_list",
        .size = dgui::DguiVec2{max.x - min.x, max.y - min.y},
        .border = false,
    });
    if (childScopeResult.IsErr()) {
        return Result<void>::Err(childScopeResult.GetError(),
                                 std::string(childScopeResult.GetMessage()));
    }
    auto childScope = std::move(childScopeResult).Unwrap();
    if (childScope.IsVisible()) {
        const DrawContext& child = context;

        const dgui::DguiVec2 gridOrigin = context.canvas.CursorScreenPosition();
        constexpr float kCardGap = 10.0F;
        const int columns =
            layout.responsiveClass == ui::ProjectManagerResponsiveClass::Wide ? 3 : 2;
        const float availableWidth = context.canvas.ContentRegionAvailable().x;
        const float cardWidth = (availableWidth - kCardGap * static_cast<float>(columns - 1)) /
                                static_cast<float>(columns);
        auto previewHeight = ResolveProjectManagerTemplatePreviewHeight(cardWidth - 20.0F);
        if (previewHeight.IsErr()) {
            result = Result<void>::Err(previewHeight.GetError(),
                                       std::string(previewHeight.GetMessage()));
        } else {
            const float cardHeight = previewHeight.Unwrap() + 140.0F;
            for (std::size_t visibleIndex = 0; visibleIndex < visible.size(); ++visibleIndex) {
                const int column =
                    static_cast<int>(visibleIndex % static_cast<std::size_t>(columns));
                const int row = static_cast<int>(visibleIndex / static_cast<std::size_t>(columns));
                const dgui::DguiVec2 cardMin{
                    gridOrigin.x + static_cast<float>(column) * (cardWidth + kCardGap),
                    gridOrigin.y + static_cast<float>(row) * (cardHeight + kCardGap)};
                const dgui::DguiVec2 cardMax{cardMin.x + cardWidth, cardMin.y + cardHeight};
                auto card = DrawTemplateCard(child, layout, cardMin, cardMax,
                                             previewHeight.Unwrap(), visible[visibleIndex], state);
                if (card.IsErr()) {
                    result = Result<void>::Err(card.GetError(), std::string(card.GetMessage()));
                    break;
                }
            }
            if (visible.empty()) {
                const dgui::DguiVec2 messageSize =
                    TextSize(context.fonts.ui, "No matching templates");
                Text(child.canvas, context.fonts.ui,
                     dgui::DguiVec2{gridOrigin.x + (availableWidth - messageSize.x) * 0.5F,
                                    gridOrigin.y + 48.0F},
                     context.colors.secondary, "No matching templates");
            }
            const std::size_t rowCount = (visible.size() + static_cast<std::size_t>(columns) - 1U) /
                                         static_cast<std::size_t>(columns);
            auto scrollCursor = SetCanvasCursor(context, gridOrigin);
            if (scrollCursor.IsErr()) {
                result = scrollCursor;
            } else {
                auto dummy = AddCanvasDummy(
                    context, dgui::DguiVec2{availableWidth, static_cast<float>(rowCount) *
                                                                (cardHeight + kCardGap)});
                if (dummy.IsErr()) {
                    result = dummy;
                }
            }
        }
    }
    childScope.Reset();
    childStyle.Reset();
    return result;
}

[[nodiscard]] auto DrawTemplateDetailPanel(const DrawContext& context, const dgui::DguiVec2& origin,
                                           const ProjectManagerVisualPreviewLayout& layout,
                                           ProjectManagerVisualPreviewState& state,
                                           const FakeTemplate* item) -> Result<void> {
    if (layout.detailIsDrawer && !state.detailDrawerOpen) {
        return Result<void>::Ok();
    }
    const dgui::DguiVec2 min = Min(origin, layout.detailPanel);
    const dgui::DguiVec2 max = Max(origin, layout.detailPanel);
    if (layout.detailIsDrawer) {
        const dgui::DguiVec2 maskMin{origin.x, min.y};
        const dgui::DguiVec2 maskMax{min.x, max.y};
        context.canvas.AddRectFilled(maskMin, maskMax, context.colors.dimOverlay);
        auto maskHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .stableId = "pm.template_detail.drawer_mask",
            .rect = dgui::DguiRect{.min = maskMin, .max = maskMax},
        });
        if (maskHit.IsErr()) {
            return Result<void>::Err(maskHit.GetError(), std::string(maskHit.GetMessage()));
        }
        if (maskHit.Unwrap().pressed) {
            state.detailDrawerOpen = false;
            return Result<void>::Ok();
        }
    }
    context.canvas.AddRectFilled(min, max, context.colors.panel, 5.0F);
    context.canvas.AddRect(min, max, context.colors.border, 5.0F);
    if (layout.detailIsDrawer) {
        const dgui::DguiVec2 closeMin{max.x - 44.0F, min.y + 12.0F};
        const dgui::DguiVec2 closeMax{closeMin.x + 28.0F, closeMin.y + 28.0F};
        auto closeHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .stableId = "pm.template_detail.close_drawer",
            .rect = dgui::DguiRect{.min = closeMin, .max = closeMax},
        });
        if (closeHit.IsErr()) {
            return Result<void>::Err(closeHit.GetError(), std::string(closeHit.GetMessage()));
        }
        if (closeHit.Unwrap().hovered) {
            context.canvas.AddRectFilled(closeMin, closeMax, context.colors.controlHover, 4.0F);
        }
        auto closeIcon =
            Icon(context, ui_theme::EditorIconRole::ChromeClose,
                 dgui::DguiVec2{closeMin.x + 4.0F, closeMin.y + 4.0F},
                 dgui::DguiVec2{closeMax.x - 4.0F, closeMax.y - 4.0F},
                 closeHit.Unwrap().hovered ? context.colors.text : context.colors.secondary);
        if (closeIcon.IsErr()) {
            return closeIcon;
        }
        if (closeHit.Unwrap().pressed) {
            state.detailDrawerOpen = false;
            return Result<void>::Ok();
        }
    }
    if (item == nullptr) {
        Text(context.canvas, context.fonts.ui, dgui::DguiVec2{min.x + 20.0F, min.y + 24.0F},
             context.colors.secondary, "No template selected");
        return Result<void>::Ok();
    }
    const bool customTemplate = item->source == TemplateSource::Custom;
    auto actionsResult = ResolveProjectManagerTemplateDetailActionsLayout(
        max.x - min.x, max.y - min.y, customTemplate);
    if (actionsResult.IsErr()) {
        return Result<void>::Err(actionsResult.GetError(), std::string(actionsResult.GetMessage()));
    }
    const auto actions = actionsResult.Unwrap();
    const auto actionMin = [min](const ProjectManagerVisualRect& rect) {
        return dgui::DguiVec2{min.x + rect.x, min.y + rect.y};
    };
    const auto actionMax = [min](const ProjectManagerVisualRect& rect) {
        return dgui::DguiVec2{min.x + rect.x + rect.width, min.y + rect.y + rect.height};
    };

    if (max.y - min.y < 520.0F) {
        const float compactTextLeft = min.x + 20.0F;
        ClippedText(context.canvas, context.fonts.ui,
                    dgui::DguiVec2{compactTextLeft, min.y + 17.0F}, context.colors.text, item->name,
                    dgui::DguiVec2{compactTextLeft, min.y}, dgui::DguiVec2{max.x - 48.0F, max.y});
        ClippedText(context.canvas, context.fonts.small,
                    dgui::DguiVec2{compactTextLeft, min.y + 48.0F}, context.colors.secondary,
                    item->category, dgui::DguiVec2{compactTextLeft, min.y},
                    dgui::DguiVec2{max.x - 20.0F, max.y});
        Text(context.canvas, context.fonts.small, dgui::DguiVec2{min.x + 20.0F, min.y + 82.0F},
             context.colors.secondary, item->descriptionLine1);
        Text(context.canvas, context.fonts.small, dgui::DguiVec2{min.x + 20.0F, min.y + 102.0F},
             context.colors.secondary, item->descriptionLine2);
        Text(context.canvas, context.fonts.small, dgui::DguiVec2{min.x + 20.0F, min.y + 132.0F},
             context.colors.secondary, "Includes 4 configured items");
        const float compatibleY = min.y + actions.compatibleEngineY;
        Text(context.canvas, context.fonts.small, dgui::DguiVec2{min.x + 20.0F, compatibleY},
             context.colors.secondary, "Compatible Engine");
        const dgui::DguiVec2 versionSize = TextSize(context.fonts.small, item->engineVersion);
        Text(context.canvas, context.fonts.small,
             dgui::DguiVec2{max.x - 20.0F - versionSize.x, compatibleY}, context.colors.secondary,
             item->engineVersion);
        auto create =
            Button(context, "pm_template_create_compact", "Create Project",
                   ui_theme::EditorIconRole::ProjectManagerNewProject, actionMin(actions.create),
                   actionMax(actions.create), ButtonTone::Primary);
        if (create.IsErr()) {
            return Result<void>::Err(create.GetError(), std::string(create.GetMessage()));
        }
        if (create.Unwrap()) {
            OpenNewProjectModal(state, state.selectedTemplateIndex);
        }
        auto openFolder = Button(context, "pm_template_open_folder_compact", "Open Template Folder",
                                 ui_theme::EditorIconRole::ProjectManagerOpenFolder,
                                 actionMin(actions.openFolder), actionMax(actions.openFolder),
                                 ButtonTone::Secondary);
        if (openFolder.IsErr()) {
            return Result<void>::Err(openFolder.GetError(), std::string(openFolder.GetMessage()));
        }
        if (actions.showDelete) {
            auto deleteTemplate = Button(context, "pm_template_delete_compact", "Delete Template",
                                         ui_theme::EditorIconRole::ProjectManagerRemove,
                                         actionMin(actions.deleteTemplate),
                                         actionMax(actions.deleteTemplate), ButtonTone::Danger);
            if (deleteTemplate.IsErr()) {
                return Result<void>::Err(deleteTemplate.GetError(),
                                         std::string(deleteTemplate.GetMessage()));
            }
            if (deleteTemplate.Unwrap()) {
                OpenConfirmationModal(state, ProjectManagerVisualConfirmation::DeleteCustomTemplate,
                                      state.selectedTemplateIndex);
            }
        }
        return Result<void>::Ok();
    }

    ClippedText(context.canvas, context.fonts.heading, dgui::DguiVec2{min.x + 20.0F, min.y + 20.0F},
                context.colors.text, item->name, dgui::DguiVec2{min.x + 20.0F, min.y},
                dgui::DguiVec2{max.x - 20.0F, max.y});
    ClippedText(context.canvas, context.fonts.small, dgui::DguiVec2{min.x + 20.0F, min.y + 54.0F},
                context.colors.secondary, item->category, dgui::DguiVec2{min.x + 20.0F, min.y},
                dgui::DguiVec2{max.x - 20.0F, max.y});

    const dgui::DguiVec2 previewMin{min.x + 20.0F, min.y + 88.0F};
    const float previewWidth = max.x - min.x - 40.0F;
    auto previewHeight = ResolveProjectManagerTemplatePreviewHeight(previewWidth);
    if (previewHeight.IsErr()) {
        return Result<void>::Err(previewHeight.GetError(), std::string(previewHeight.GetMessage()));
    }
    const dgui::DguiVec2 previewMax{max.x - 20.0F, previewMin.y + previewHeight.Unwrap()};
    context.canvas.AddRectFilled(previewMin, previewMax, context.colors.metadata, 4.0F);
    context.canvas.AddRect(previewMin, previewMax, context.colors.border, 4.0F);

    const float descriptionY = previewMax.y + 18.0F;
    Text(context.canvas, context.fonts.small, dgui::DguiVec2{min.x + 20.0F, descriptionY},
         context.colors.secondary, item->descriptionLine1);
    Text(context.canvas, context.fonts.small, dgui::DguiVec2{min.x + 20.0F, descriptionY + 20.0F},
         context.colors.secondary, item->descriptionLine2);
    const float includesTitleY = descriptionY + 56.0F;
    Text(context.canvas, context.fonts.ui, dgui::DguiVec2{min.x + 20.0F, includesTitleY},
         context.colors.text, "Includes");

    constexpr std::array<ui_theme::EditorIconRole, 4> kIncludeIcons{
        ui_theme::EditorIconRole::TemplateEmptyProject,
        ui_theme::EditorIconRole::ProjectManagerOpenFolder,
        ui_theme::EditorIconRole::ProjectManagerSettings,
        ui_theme::EditorIconRole::ProjectManagerNewProject,
    };
    float includeY = includesTitleY + 34.0F;
    for (std::size_t includeIndex = 0; includeIndex < item->includeCount; ++includeIndex) {
        const dgui::DguiVec2 rowMin{min.x + 20.0F, includeY};
        const dgui::DguiVec2 rowMax{max.x - 20.0F, includeY + 36.0F};
        context.canvas.AddRectFilled(rowMin, rowMax, context.colors.metadata, 2.0F);
        context.canvas.AddRect(rowMin, rowMax, context.colors.border, 2.0F);
        auto includeIcon = Icon(
            context, kIncludeIcons[includeIndex], dgui::DguiVec2{rowMin.x + 10.0F, rowMin.y + 9.0F},
            dgui::DguiVec2{rowMin.x + 28.0F, rowMin.y + 27.0F}, context.colors.secondary);
        if (includeIcon.IsErr()) {
            return includeIcon;
        }
        ClippedText(context.canvas, context.fonts.small,
                    dgui::DguiVec2{rowMin.x + 38.0F, rowMin.y + 9.0F}, context.colors.secondary,
                    item->includes[includeIndex], dgui::DguiVec2{rowMin.x + 38.0F, rowMin.y},
                    rowMax);
        includeY += 36.0F;
    }

    const float compatibleY = min.y + actions.compatibleEngineY;
    Text(context.canvas, context.fonts.small, dgui::DguiVec2{min.x + 20.0F, compatibleY},
         context.colors.secondary, "Compatible Engine");
    const dgui::DguiVec2 versionSize = TextSize(context.fonts.small, item->engineVersion);
    Text(context.canvas, context.fonts.small,
         dgui::DguiVec2{max.x - 20.0F - versionSize.x, compatibleY}, context.colors.secondary,
         item->engineVersion);
    auto create = Button(context, "pm_template_create", "Create Project",
                         ui_theme::EditorIconRole::ProjectManagerNewProject,
                         actionMin(actions.create), actionMax(actions.create), ButtonTone::Primary);
    if (create.IsErr()) {
        return Result<void>::Err(create.GetError(), std::string(create.GetMessage()));
    }
    if (create.Unwrap()) {
        OpenNewProjectModal(state, state.selectedTemplateIndex);
    }
    auto openFolder =
        Button(context, "pm_template_open_folder", "Open Template Folder",
               ui_theme::EditorIconRole::ProjectManagerOpenFolder, actionMin(actions.openFolder),
               actionMax(actions.openFolder), ButtonTone::Secondary);
    if (openFolder.IsErr()) {
        return Result<void>::Err(openFolder.GetError(), std::string(openFolder.GetMessage()));
    }
    if (actions.showDelete) {
        auto deleteTemplate = Button(context, "pm_template_delete", "Delete Template",
                                     ui_theme::EditorIconRole::ProjectManagerRemove,
                                     actionMin(actions.deleteTemplate),
                                     actionMax(actions.deleteTemplate), ButtonTone::Danger);
        if (deleteTemplate.IsErr()) {
            return Result<void>::Err(deleteTemplate.GetError(),
                                     std::string(deleteTemplate.GetMessage()));
        }
        if (deleteTemplate.Unwrap()) {
            OpenConfirmationModal(state, ProjectManagerVisualConfirmation::DeleteCustomTemplate,
                                  state.selectedTemplateIndex);
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawTemplates(const DrawContext& context, const dgui::DguiVec2& origin,
                                 const ProjectManagerVisualPreviewLayout& layout,
                                 ProjectManagerVisualPreviewState& state) -> Result<void> {
    state.selectedTemplateIndex =
        std::clamp(state.selectedTemplateIndex, 0, static_cast<int>(Templates().size()) - 1);
    std::array<std::size_t, 5> visible{};
    std::size_t visibleCount = 0;
    for (std::size_t index = 0; index < Templates().size(); ++index) {
        if (TemplateMatches(Templates()[index], state.templateFilter, state.templateSearchBuffer)) {
            visible[visibleCount++] = index;
        }
    }

    const auto selected = static_cast<std::size_t>(state.selectedTemplateIndex);
    const bool selectedVisible = std::find(visible.begin(), visible.begin() + visibleCount,
                                           selected) != visible.begin() + visibleCount;
    if (!selectedVisible && visibleCount > 0) {
        state.selectedTemplateIndex = static_cast<int>(visible[0]);
    }
    const FakeTemplate* detail =
        visibleCount == 0 ? nullptr
                          : &Templates()[static_cast<std::size_t>(state.selectedTemplateIndex)];

    auto list = DrawTemplateList(context, origin, layout, state,
                                 std::span<const std::size_t>{visible.data(), visibleCount});
    if (list.IsErr()) {
        return list;
    }
    return DrawTemplateDetailPanel(context, origin, layout, state, detail);
}

[[nodiscard]] auto DrawStatusBar(const DrawContext& context, const dgui::DguiVec2& origin,
                                 const ProjectManagerVisualPreviewLayout& layout,
                                 const ProjectManagerVisualPreviewState& state) -> Result<void> {
    const dgui::DguiVec2 min = Min(origin, layout.statusBar);
    const dgui::DguiVec2 max = Max(origin, layout.statusBar);
    context.canvas.AddRectFilled(min, max, context.colors.statusBar);
    context.canvas.AddLine(min, dgui::DguiVec2{max.x, min.y}, context.colors.border);
    if (state.activeTab == 1) {
        const dgui::DguiVec2 engineSize =
            TextSize(context.fonts.small, kProjectManagerVisualStatusEngine);
        Text(context.canvas, context.fonts.small,
             dgui::DguiVec2{min.x + layout.outerMargin,
                            min.y + (max.y - min.y - engineSize.y) * 0.5F - 1.0F},
             context.colors.secondary, kProjectManagerVisualStatusEngine);
        const dgui::DguiVec2 countSize =
            TextSize(context.fonts.small, kProjectManagerVisualTemplateCount);
        Text(context.canvas, context.fonts.small,
             dgui::DguiVec2{max.x - layout.outerMargin - countSize.x,
                            min.y + (max.y - min.y - countSize.y) * 0.5F - 1.0F},
             context.colors.secondary, kProjectManagerVisualTemplateCount);
        return Result<void>::Ok();
    }
    constexpr std::array<std::string_view, 3> kStatuses{
        kProjectManagerVisualStatusEngine,
        kProjectManagerVisualStatusCount,
        kProjectManagerVisualStatusScan,
    };
    float x = min.x + 24.0F;
    const std::size_t statusCount =
        layout.responsiveClass == ui::ProjectManagerResponsiveClass::Wide
            ? kStatuses.size()
            : (layout.responsiveClass == ui::ProjectManagerResponsiveClass::Compact ? 2U : 1U);
    for (std::size_t i = 0; i < statusCount; ++i) {
        const dgui::DguiVec2 size = TextSize(context.fonts.small, kStatuses[i]);
        Text(context.canvas, context.fonts.small,
             dgui::DguiVec2{x, min.y + (max.y - min.y - size.y) * 0.5F - 1.0F},
             context.colors.secondary, kStatuses[i]);
        x += size.x + 18.0F;
        if (i + 1 < statusCount) {
            context.canvas.AddLine(dgui::DguiVec2{x, min.y + 14.0F},
                                   dgui::DguiVec2{x, max.y - 14.0F}, context.colors.border);
            x += 18.0F;
        }
    }

    const dgui::DguiVec2 updateSize = TextSize(context.fonts.ui, kProjectManagerVisualStatusUpdate);
    constexpr float kIconSize = 24.0F;
    const float groupWidth = kIconSize + 10.0F + updateSize.x;
    const dgui::DguiVec2 hitMin{max.x - layout.outerMargin - groupWidth, min.y};
    auto updateHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = "pm.status.update",
        .rect =
            dgui::DguiRect{
                .min = hitMin,
                .max = dgui::DguiVec2{hitMin.x + groupWidth, max.y},
            },
    });
    if (updateHit.IsErr()) {
        return Result<void>::Err(updateHit.GetError(), std::string(updateHit.GetMessage()));
    }
    const bool hovered = updateHit.Unwrap().hovered;
    const dgui::DguiColor foreground = hovered ? context.colors.text : context.colors.secondary;
    const dgui::DguiVec2 iconMin{hitMin.x, min.y + (max.y - min.y - kIconSize) * 0.5F};
    auto icon = Icon(context, ui_theme::EditorIconRole::ProjectManagerUpdate, iconMin,
                     dgui::DguiVec2{iconMin.x + kIconSize, iconMin.y + kIconSize}, foreground);
    if (icon.IsErr()) {
        return icon;
    }
    Text(context.canvas, context.fonts.ui,
         dgui::DguiVec2{iconMin.x + kIconSize + 10.0F,
                        min.y + (max.y - min.y - updateSize.y) * 0.5F - 1.0F},
         foreground, kProjectManagerVisualStatusUpdate);
    return Result<void>::Ok();
}

} // namespace

auto ResolveProjectManagerVisualPreviewFonts(ui_theme::IUiFontResolver& resolver, float dpiScale)
    -> Result<ProjectManagerVisualPreviewFonts> {
    if (dpiScale <= 0.0F) {
        return Result<ProjectManagerVisualPreviewFonts>::Err(
            ErrorCode::InvalidData, "ProjectManager visual preview dpi scale must be positive");
    }

    auto heading = resolver.ResolveFont(
        ui_theme::UiFontSpec{.family = "Inter", .style = "Medium", .sizePx = 24.0F * dpiScale});
    auto ui = resolver.ResolveFont(
        ui_theme::UiFontSpec{.family = "Inter", .style = "Regular", .sizePx = 19.0F * dpiScale});
    auto small = resolver.ResolveFont(
        ui_theme::UiFontSpec{.family = "Inter", .style = "Regular", .sizePx = 14.0F * dpiScale});
    if (heading.IsErr()) {
        return Result<ProjectManagerVisualPreviewFonts>::Err(
            heading.GetError(),
            "ProjectManager visual preview heading font: " + std::string(heading.GetMessage()));
    }
    if (ui.IsErr()) {
        return Result<ProjectManagerVisualPreviewFonts>::Err(
            ui.GetError(),
            "ProjectManager visual preview UI font: " + std::string(ui.GetMessage()));
    }
    if (small.IsErr()) {
        return Result<ProjectManagerVisualPreviewFonts>::Err(
            small.GetError(),
            "ProjectManager visual preview small font: " + std::string(small.GetMessage()));
    }
    return Result<ProjectManagerVisualPreviewFonts>::Ok(ProjectManagerVisualPreviewFonts{
        .heading = heading.Unwrap(), .ui = ui.Unwrap(), .small = small.Unwrap()});
}

auto DrawProjectManagerVisualPreview(dgui::DguiFrame& frame,
                                     const ProjectManagerVisualPreviewFonts& fonts,
                                     ProjectManagerVisualPreviewState& state) -> Result<void> {
    auto contextResult = MakeDrawContext(frame, fonts);
    if (contextResult.IsErr()) {
        return Result<void>::Err(contextResult.GetError(), std::string(contextResult.GetMessage()));
    }
    const DrawContext context = std::move(contextResult).Unwrap();
    const dgui::DguiVec2 origin = context.canvas.WindowPosition();
    const dgui::DguiVec2 size = context.canvas.WindowSize();
    auto layoutResult = ResolveProjectManagerVisualPreviewLayout(size.x, size.y);
    if (layoutResult.IsErr()) {
        return Result<void>::Err(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
    }
    const auto layout = layoutResult.Unwrap();
    state.activeTab = std::clamp(state.activeTab, 0, 1);
    state.selectedIndex =
        std::clamp(state.selectedIndex, 0, static_cast<int>(Projects().size()) - 1);

    context.canvas.AddRectFilled(origin, dgui::DguiVec2{origin.x + size.x, origin.y + size.y},
                                 context.colors.canvas);
    auto navigation = DrawNavigation(context, origin, layout, state);
    if (navigation.IsErr()) {
        return navigation;
    }
    auto toolbar = state.activeTab == 0 ? DrawProjectToolbar(context, origin, layout, state)
                                        : DrawTemplateToolbar(context, origin, layout, state);
    if (toolbar.IsErr()) {
        return toolbar;
    }
    if (state.activeTab == 0) {
        auto list = DrawProjectList(context, origin, layout, state);
        if (list.IsErr()) {
            return list;
        }
        auto detail = DrawDetailPanel(context, origin, layout, state);
        if (detail.IsErr()) {
            return detail;
        }
    } else {
        auto templates = DrawTemplates(context, origin, layout, state);
        if (templates.IsErr()) {
            return templates;
        }
    }
    auto status = DrawStatusBar(context, origin, layout, state);
    if (status.IsErr()) {
        return status;
    }
    auto settings = DrawSettingsModal(context, origin, size, state);
    if (settings.IsErr()) {
        return settings;
    }
    auto newProject = DrawNewProjectModal(context, origin, size, state);
    if (newProject.IsErr()) {
        return newProject;
    }
    auto saveTemplate = DrawSaveTemplateModal(context, origin, size, state);
    if (saveTemplate.IsErr()) {
        return saveTemplate;
    }
    return DrawConfirmationModal(context, origin, size, state);
}

} // namespace duct::editor
