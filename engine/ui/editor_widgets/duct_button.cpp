#include "engine/ui/editor_widgets/duct_button.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/math/vec4.h"
#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include <imgui.h>

#include <cstddef>
#include <string>

namespace duct::editor_widgets {

namespace {

using duct::imgui_theme::EditorColorRole;
using duct::imgui_theme::EditorThemeRuntimeTokens;

struct ButtonPalette {
    EditorColorRole base = EditorColorRole::Header;
    EditorColorRole hovered = EditorColorRole::HeaderHovered;
    EditorColorRole active = EditorColorRole::HeaderActive;
};

[[nodiscard]] auto ToImGuiColor(const duct::math::float4& c) noexcept -> ImVec4 {
    return ImVec4{c.x, c.y, c.z, c.w};
}

[[nodiscard]] auto ThemeColor(const EditorThemeRuntimeTokens& tokens, EditorColorRole role)
    -> duct::math::float4 {
    const std::size_t index = static_cast<std::size_t>(role);
    DUCT_ASSERT(index < tokens.colors.size(), "DuctButton theme color role out of range");
    return tokens.colors[index];
}

[[nodiscard]] auto ThemeSpacing(const EditorThemeRuntimeTokens& tokens,
                                imgui_theme::EditorSpacingRole role) -> float {
    const std::size_t index = static_cast<std::size_t>(role);
    DUCT_ASSERT(index < tokens.spacing.size(), "DuctButton theme spacing role out of range");
    return tokens.spacing[index];
}

[[nodiscard]] auto PaletteFor(DuctButtonVariant variant) -> Result<ButtonPalette> {
    switch (variant) {
    case DuctButtonVariant::Primary:
        return Result<ButtonPalette>::Ok(ButtonPalette{
            .base = EditorColorRole::Accent,
            .hovered = EditorColorRole::AccentHovered,
            .active = EditorColorRole::AccentActive,
        });
    case DuctButtonVariant::Danger:
        return Result<ButtonPalette>::Ok(ButtonPalette{
            .base = EditorColorRole::Error,
            .hovered = EditorColorRole::ErrorHovered,
            .active = EditorColorRole::ErrorActive,
        });
    case DuctButtonVariant::Secondary:
        return Result<ButtonPalette>::Ok(ButtonPalette{});
    }
    return Result<ButtonPalette>::Err(ErrorCode::InvalidData, "DuctButton variant is invalid");
}

[[nodiscard]] auto ValidateTheme(const ui_runtime::UiDrawContext& ui)
    -> Result<const EditorThemeRuntimeTokens*> {
    if (ui.theme == nullptr) {
        return Result<const EditorThemeRuntimeTokens*>::Err(ErrorCode::InvalidData,
                                                            "DuctButton requires theme store");
    }

    const EditorThemeRuntimeTokens* tokens = ui.theme->Current();
    if (tokens == nullptr) {
        return Result<const EditorThemeRuntimeTokens*>::Err(ErrorCode::InvalidData,
                                                            "DuctButton theme store is empty");
    }

    return Result<const EditorThemeRuntimeTokens*>::Ok(tokens);
}

[[nodiscard]] auto ValidateLabel(const DuctButtonDesc& desc) -> Result<void> {
    if (desc.label == nullptr || desc.label[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctButton requires a stable label");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveIcon(const ui_runtime::UiDrawContext& ui, const DuctButtonDesc& desc)
    -> Result<ui_runtime::UiIconDesc> {
    if (ui.icons == nullptr) {
        return Result<ui_runtime::UiIconDesc>::Err(ErrorCode::InvalidData,
                                                   "DuctButton icon registry is unavailable");
    }

    const auto icon = ui.icons->Icon(desc.iconRole);
    if (icon.IsErr()) {
        return Result<ui_runtime::UiIconDesc>::Err(
            icon.GetError(), "DuctButton icon role unavailable: " + std::string(icon.GetMessage()));
    }

    return Result<ui_runtime::UiIconDesc>::Ok(icon.Unwrap());
}

[[nodiscard]] auto DrawButton(const EditorThemeRuntimeTokens& tokens, const DuctButtonDesc& desc,
                              const char* label, const ButtonPalette& palette)
    -> Result<DuctButtonResult> {
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<DuctButtonResult>::Err(ErrorCode::InvalidData,
                                             "DuctButton requires a live ImGui context");
    }

    const bool disabled = HasFlag(desc.state, DuctButtonStateFlags::Disabled);
    const bool selected = HasFlag(desc.state, DuctButtonStateFlags::Selected);
    const EditorColorRole textRole =
        disabled ? EditorColorRole::TextDisabled : EditorColorRole::TextPrimary;

    const auto frameBg =
        ThemeColor(tokens, disabled ? EditorColorRole::PanelBgAlt
                                    : (selected ? EditorColorRole::AccentActive : palette.base));
    const auto frameHovered = ThemeColor(
        tokens, disabled ? EditorColorRole::PanelBgAlt
                         : (selected ? EditorColorRole::AccentHovered : palette.hovered));
    const auto frameActive =
        ThemeColor(tokens, selected ? EditorColorRole::AccentActive : palette.active);
    const auto text = ThemeColor(tokens, textRole);
    const auto border =
        ThemeColor(tokens, selected ? EditorColorRole::SelectionOutline : EditorColorRole::Border);

    ImGui::PushStyleColor(ImGuiCol_Button, ToImGuiColor(frameBg));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ToImGuiColor(frameHovered));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ToImGuiColor(frameActive));
    ImGui::PushStyleColor(ImGuiCol_Text, ToImGuiColor(text));
    ImGui::PushStyleColor(ImGuiCol_Border, ToImGuiColor(border));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, tokens.rounding);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, selected ? tokens.borderSize : 0.0F);

    if (disabled) {
        ImGui::BeginDisabled();
    }

    DuctButtonResult result{};
    result.clicked = ImGui::Button(label, ImVec2{desc.width, desc.height});
    if (ImGui::IsItemActive()) {
        result.interactionState = DuctButtonInteractionState::Pressed;
    } else if (ImGui::IsItemHovered()) {
        result.interactionState = DuctButtonInteractionState::Hovered;
    }

    if (disabled) {
        ImGui::EndDisabled();
        result.clicked = false;
        result.interactionState = DuctButtonInteractionState::Idle;
    }

    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(5);

    return Result<DuctButtonResult>::Ok(result);
}

[[nodiscard]] auto DrawImageButton(const EditorThemeRuntimeTokens& tokens,
                                   const DuctButtonDesc& desc, const ui_runtime::UiIconDesc& icon,
                                   const ButtonPalette& palette, bool includeText)
    -> Result<DuctButtonResult> {
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<DuctButtonResult>::Err(ErrorCode::InvalidData,
                                             "DuctButton requires a live ImGui context");
    }

    const bool disabled = HasFlag(desc.state, DuctButtonStateFlags::Disabled);
    const bool selected = HasFlag(desc.state, DuctButtonStateFlags::Selected);
    const EditorColorRole textRole =
        disabled ? EditorColorRole::TextDisabled : EditorColorRole::TextPrimary;

    const auto frameBg =
        ThemeColor(tokens, disabled ? EditorColorRole::PanelBgAlt
                                    : (selected ? EditorColorRole::AccentActive : palette.base));
    const auto frameHovered = ThemeColor(
        tokens, disabled ? EditorColorRole::PanelBgAlt
                         : (selected ? EditorColorRole::AccentHovered : palette.hovered));
    const auto frameActive =
        ThemeColor(tokens, selected ? EditorColorRole::AccentActive : palette.active);
    const auto text = ThemeColor(tokens, textRole);
    const auto border =
        ThemeColor(tokens, selected ? EditorColorRole::SelectionOutline : EditorColorRole::Border);

    const float padding = ThemeSpacing(tokens, imgui_theme::EditorSpacingRole::ToolbarPadding);
    const float iconSize = desc.height > 0.0F ? desc.height - padding * 2.0F : 18.0F;
    const ImVec2 textSize = includeText ? ImGui::CalcTextSize(desc.label) : ImVec2{0.0F, 0.0F};
    const float defaultHeight = iconSize + padding * 2.0F;
    const float defaultWidth =
        includeText ? iconSize + padding * 3.0F + textSize.x : iconSize + padding * 2.0F;
    const ImVec2 size{
        desc.width > 0.0F ? desc.width : defaultWidth,
        desc.height > 0.0F ? desc.height : defaultHeight,
    };

    if (disabled) {
        ImGui::BeginDisabled();
    }

    DuctButtonResult result{};
    const bool pressed = ImGui::InvisibleButton(desc.label, size);
    result.clicked = pressed;
    if (ImGui::IsItemActive()) {
        result.interactionState = DuctButtonInteractionState::Pressed;
    } else if (ImGui::IsItemHovered()) {
        result.interactionState = DuctButtonInteractionState::Hovered;
    }

    if (disabled) {
        ImGui::EndDisabled();
        result.clicked = false;
        result.interactionState = DuctButtonInteractionState::Idle;
    }

    const bool hovered = result.interactionState == DuctButtonInteractionState::Hovered;
    const bool active = result.interactionState == DuctButtonInteractionState::Pressed;
    const duct::math::float4 fill = active ? frameActive : (hovered ? frameHovered : frameBg);

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    drawList->AddRectFilled(min, max, ImGui::ColorConvertFloat4ToU32(ToImGuiColor(fill)),
                            tokens.rounding);
    drawList->AddRect(min, max, ImGui::ColorConvertFloat4ToU32(ToImGuiColor(border)),
                      tokens.rounding, 0, selected ? tokens.borderSize : 1.0F);

    const float drawIconSize = iconSize > 1.0F ? iconSize : 1.0F;
    const ImVec2 iconMin{min.x + padding, min.y + (size.y - drawIconSize) * 0.5F};
    const ImVec2 iconMax{iconMin.x + drawIconSize, iconMin.y + drawIconSize};
    drawList->AddImage(static_cast<ImTextureID>(icon.textureId), iconMin, iconMax,
                       ImVec2{icon.uv.u0, icon.uv.v0}, ImVec2{icon.uv.u1, icon.uv.v1},
                       ImGui::ColorConvertFloat4ToU32(ToImGuiColor(text)));

    if (includeText) {
        const ImVec2 textPos{iconMax.x + padding, min.y + (size.y - textSize.y) * 0.5F};
        drawList->AddText(textPos, ImGui::ColorConvertFloat4ToU32(ToImGuiColor(text)), desc.label);
    }

    return Result<DuctButtonResult>::Ok(result);
}

[[nodiscard]] auto DrawValidatedTextButton(const ui_runtime::UiDrawContext& ui,
                                           const DuctButtonDesc& desc, const char* label)
    -> Result<DuctButtonResult> {
    const auto labelResult = ValidateLabel(desc);
    if (labelResult.IsErr()) {
        return Result<DuctButtonResult>::Err(labelResult.GetError(),
                                             std::string(labelResult.GetMessage()));
    }

    const auto palette = PaletteFor(desc.variant);
    if (palette.IsErr()) {
        return Result<DuctButtonResult>::Err(palette.GetError(), std::string(palette.GetMessage()));
    }

    const auto tokens = ValidateTheme(ui);
    if (tokens.IsErr()) {
        return Result<DuctButtonResult>::Err(tokens.GetError(), std::string(tokens.GetMessage()));
    }

    return DrawButton(*tokens.Unwrap(), desc, label, palette.Unwrap());
}

} // namespace

auto DuctTextButton(const ui_runtime::UiDrawContext& ui, const DuctButtonDesc& desc)
    -> Result<DuctButtonResult> {
    return DrawValidatedTextButton(ui, desc, desc.label);
}

auto DuctIconButton(const ui_runtime::UiDrawContext& ui, const DuctButtonDesc& desc)
    -> Result<DuctButtonResult> {
    const auto labelResult = ValidateLabel(desc);
    if (labelResult.IsErr()) {
        return Result<DuctButtonResult>::Err(labelResult.GetError(),
                                             std::string(labelResult.GetMessage()));
    }

    const auto palette = PaletteFor(desc.variant);
    if (palette.IsErr()) {
        return Result<DuctButtonResult>::Err(palette.GetError(), std::string(palette.GetMessage()));
    }

    const auto tokens = ValidateTheme(ui);
    if (tokens.IsErr()) {
        return Result<DuctButtonResult>::Err(tokens.GetError(), std::string(tokens.GetMessage()));
    }

    const auto icon = ResolveIcon(ui, desc);
    if (icon.IsErr()) {
        return Result<DuctButtonResult>::Err(icon.GetError(), std::string(icon.GetMessage()));
    }

    return DrawImageButton(*tokens.Unwrap(), desc, icon.Unwrap(), palette.Unwrap(), false);
}

auto DuctToolButton(const ui_runtime::UiDrawContext& ui, const DuctButtonDesc& desc)
    -> Result<DuctButtonResult> {
    const auto labelResult = ValidateLabel(desc);
    if (labelResult.IsErr()) {
        return Result<DuctButtonResult>::Err(labelResult.GetError(),
                                             std::string(labelResult.GetMessage()));
    }

    const auto palette = PaletteFor(desc.variant);
    if (palette.IsErr()) {
        return Result<DuctButtonResult>::Err(palette.GetError(), std::string(palette.GetMessage()));
    }

    const auto tokens = ValidateTheme(ui);
    if (tokens.IsErr()) {
        return Result<DuctButtonResult>::Err(tokens.GetError(), std::string(tokens.GetMessage()));
    }

    const auto icon = ResolveIcon(ui, desc);
    if (icon.IsErr()) {
        return Result<DuctButtonResult>::Err(icon.GetError(), std::string(icon.GetMessage()));
    }

    return DrawImageButton(*tokens.Unwrap(), desc, icon.Unwrap(), palette.Unwrap(), true);
}

} // namespace duct::editor_widgets
