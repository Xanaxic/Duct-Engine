#include "labs/ui_lab/screens/button_gallery.h"

#include "engine/ui/imgui_theme/imgui_theme_tokens.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include <imgui.h>

#include <string>

namespace duct::ui_lab {

namespace {

[[nodiscard]] auto ToUtf8(char32_t codepoint) -> std::string {
    std::string out;
    if (codepoint <= 0x7F) {
        out.push_back(static_cast<char>(codepoint));
    } else if (codepoint <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    } else if (codepoint <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (codepoint >> 18)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    }
    return out;
}

} // namespace

void DrawButtonGallery(UiLabAppState& state, const ui_runtime::UiDrawContext& ui) {
    ImGui::TextUnformatted("Button Gallery");
    ImGui::Separator();

    if (ImGui::Button("Primary")) {
    }
    ImGui::SameLine();
    if (ImGui::Button("Secondary")) {
    }
    ImGui::SameLine();
    ImGui::BeginDisabled();
    ImGui::Button("Disabled");
    ImGui::EndDisabled();

    ImGui::Spacing();

    if (ui.icons == nullptr) {
        ImGui::TextUnformatted("Icon registry is unavailable.");
        return;
    }

    auto saveIcon = ui.icons->Codepoint(imgui_theme::EditorIconRole::Save);
    if (saveIcon.IsErr()) {
        state.lastIconError = std::string(saveIcon.GetMessage());
        ImGui::TextUnformatted("Icon font is not bound.");
        ImGui::TextUnformatted(state.lastIconError.c_str());
        return;
    }

    const std::string label = ToUtf8(saveIcon.Unwrap()) + " Save";
    if (ImGui::Button(label.c_str())) {
    }
}

} // namespace duct::ui_lab
