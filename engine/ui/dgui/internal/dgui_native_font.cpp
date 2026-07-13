#include "engine/ui/dgui/internal/dgui_native_font.h"

#include "engine/core/error/error_code.h"

#include <imgui.h>

#include <string>

namespace duct::dgui::detail {

auto ResolveNativeFont(ui_theme::UiFontHandle handle, std::string_view owner) -> Result<ImFont*> {
    if (!handle.IsValid()) {
        return Result<ImFont*>::Err(ErrorCode::InvalidData,
                                    std::string(owner) + ": font handle is invalid",
                                    duct::ErrorSubsystem::Editor);
    }
    if (ImGui::GetCurrentContext() == nullptr || ImGui::GetIO().Fonts == nullptr) {
        return Result<ImFont*>::Err(ErrorCode::InvalidData,
                                    std::string(owner) + ": native font atlas is unavailable",
                                    duct::ErrorSubsystem::Editor);
    }

    const std::string expectedKey = ui_theme::UiFontHandleKey(handle);
    const ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    for (int index = 0; index < atlas->Fonts.Size; ++index) {
        ImFont* font = atlas->Fonts[index];
        if (font != nullptr && expectedKey == font->GetDebugName()) {
            return Result<ImFont*>::Ok(font);
        }
    }
    return Result<ImFont*>::Err(
        ErrorCode::InvalidData,
        std::string(owner) + ": font handle is stale or unavailable in this native font generation",
        duct::ErrorSubsystem::Editor);
}

} // namespace duct::dgui::detail
