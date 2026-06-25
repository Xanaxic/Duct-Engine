#include "engine/ui/editor_widgets/duct_button.h"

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
using duct::imgui_theme::EditorFontRole;
using duct::imgui_theme::EditorThemeRuntimeTokens;

struct ButtonPalette {
    EditorColorRole base = EditorColorRole::Header;
    EditorColorRole hovered = EditorColorRole::HeaderHovered;
    EditorColorRole active = EditorColorRole::HeaderActive;
};

[[nodiscard]] auto ToImGuiColor(const duct::math::float4& c) noexcept -> ImVec4 {
    return ImVec4{c.x, c.y, c.z, c.w};
}

[[nodiscard]] auto PaletteFor(DuctButtonVariant variant) noexcept -> ButtonPalette {
    switch (variant) {
    case DuctButtonVariant::Primary:
        return ButtonPalette{
            .base = EditorColorRole::Accent,
            .hovered = EditorColorRole::AccentHovered,
            .active = EditorColorRole::AccentActive,
        };
    case DuctButtonVariant::Danger:
        return ButtonPalette{
            .base = EditorColorRole::Error,
            .hovered = EditorColorRole::Error,
            .active = EditorColorRole::Error,
        };
    case DuctButtonVariant::Secondary:
        return ButtonPalette{};
    }
    return ButtonPalette{};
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

[[nodiscard]] auto ToUtf8(char32_t codepoint) -> std::string {
    std::string out;
    if (codepoint <= 0x7F) {
        out.push_back(static_cast<char>(codepoint));
    } else if (codepoint <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (codepoint >> 6U)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3FU)));
    } else if (codepoint <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (codepoint >> 12U)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3FU)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (codepoint >> 18U)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 12U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3FU)));
    }
    return out;
}

[[nodiscard]] auto ResolveIconLabel(const ui_runtime::UiDrawContext& ui,
                                    const EditorThemeRuntimeTokens& tokens,
                                    const DuctButtonDesc& desc,
                                    bool includeText) -> Result<std::string> {
    if (ui.icons == nullptr) {
        return Result<std::string>::Err(ErrorCode::InvalidData,
                                        "DuctButton icon registry is unavailable");
    }

    const auto codepoint = ui.icons->Codepoint(desc.iconRole);
    if (codepoint.IsErr()) {
        return Result<std::string>::Err(codepoint.GetError(),
                                        "DuctButton icon role unavailable: " +
                                            std::string(codepoint.GetMessage()));
    }

    const auto iconFontIndex = static_cast<std::size_t>(EditorFontRole::Icon);
    if (tokens.fonts[iconFontIndex].font == nullptr) {
        return Result<std::string>::Err(ErrorCode::InvalidData,
                                        "DuctButton icon font is not bound");
    }

    std::string label = ToUtf8(codepoint.Unwrap());
    if (includeText) {
        label += " ";
        label += desc.label;
    } else {
        label += "##";
        label += desc.label;
    }
    return Result<std::string>::Ok(label);
}

[[nodiscard]] auto DrawButton(const EditorThemeRuntimeTokens& tokens,
                              const DuctButtonDesc& desc,
                              const char* label) -> Result<DuctButtonResult> {
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<DuctButtonResult>::Err(ErrorCode::InvalidData,
                                            "DuctButton requires a live ImGui context");
    }

    const ButtonPalette palette = PaletteFor(desc.variant);
    const bool disabled = HasFlag(desc.state, DuctButtonStateFlags::Disabled);
    const bool selected = HasFlag(desc.state, DuctButtonStateFlags::Selected);
    const EditorColorRole textRole =
        disabled ? EditorColorRole::TextDisabled : EditorColorRole::TextPrimary;

    const auto frameBg = imgui_theme::Color(tokens, disabled ? EditorColorRole::PanelBgAlt
                                                            : palette.base);
    const auto frameHovered = imgui_theme::Color(tokens, disabled ? EditorColorRole::PanelBgAlt
                                                                 : palette.hovered);
    const auto frameActive = imgui_theme::Color(tokens, palette.active);
    const auto text = imgui_theme::Color(tokens, textRole);
    const auto border =
        imgui_theme::Color(tokens, selected ? EditorColorRole::SelectionOutline
                                            : EditorColorRole::Border);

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

[[nodiscard]] auto DrawValidatedTextButton(const ui_runtime::UiDrawContext& ui,
                                           const DuctButtonDesc& desc,
                                           const char* label) -> Result<DuctButtonResult> {
    const auto labelResult = ValidateLabel(desc);
    if (labelResult.IsErr()) {
        return Result<DuctButtonResult>::Err(labelResult.GetError(),
                                            std::string(labelResult.GetMessage()));
    }

    const auto tokens = ValidateTheme(ui);
    if (tokens.IsErr()) {
        return Result<DuctButtonResult>::Err(tokens.GetError(),
                                            std::string(tokens.GetMessage()));
    }

    return DrawButton(*tokens.Unwrap(), desc, label);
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

    const auto tokens = ValidateTheme(ui);
    if (tokens.IsErr()) {
        return Result<DuctButtonResult>::Err(tokens.GetError(),
                                            std::string(tokens.GetMessage()));
    }

    const auto iconLabel = ResolveIconLabel(ui, *tokens.Unwrap(), desc, false);
    if (iconLabel.IsErr()) {
        return Result<DuctButtonResult>::Err(iconLabel.GetError(),
                                            std::string(iconLabel.GetMessage()));
    }

    return DrawButton(*tokens.Unwrap(), desc, iconLabel.Unwrap().c_str());
}

auto DuctToolButton(const ui_runtime::UiDrawContext& ui, const DuctButtonDesc& desc)
    -> Result<DuctButtonResult> {
    const auto labelResult = ValidateLabel(desc);
    if (labelResult.IsErr()) {
        return Result<DuctButtonResult>::Err(labelResult.GetError(),
                                            std::string(labelResult.GetMessage()));
    }

    const auto tokens = ValidateTheme(ui);
    if (tokens.IsErr()) {
        return Result<DuctButtonResult>::Err(tokens.GetError(),
                                            std::string(tokens.GetMessage()));
    }

    const auto iconLabel = ResolveIconLabel(ui, *tokens.Unwrap(), desc, true);
    if (iconLabel.IsErr()) {
        return Result<DuctButtonResult>::Err(iconLabel.GetError(),
                                            std::string(iconLabel.GetMessage()));
    }

    return DrawButton(*tokens.Unwrap(), desc, iconLabel.Unwrap().c_str());
}

} // namespace duct::editor_widgets
