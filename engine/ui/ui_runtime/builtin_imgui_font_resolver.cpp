#include "engine/ui/ui_runtime/builtin_imgui_font_resolver.h"

#include "engine/core/error/error_code.h"

#include <imgui.h>

namespace duct::ui_runtime {

namespace {

constexpr const char* kBuiltInDefaultFontFamily = "ImGuiDefault";
constexpr const char* kBuiltInDefaultFontStyle = "Regular";

} // namespace

auto BuiltInImGuiFontResolver::ResolveFont(const imgui_theme::EditorFontSpec& spec)
    -> Result<imgui_theme::EditorFontBinding> {
    if (spec.family != kBuiltInDefaultFontFamily) {
        return Result<imgui_theme::EditorFontBinding>::Err(
            ErrorCode::InvalidData, "BuiltInImGuiFontResolver: unsupported font family '" +
                                        spec.family + "'; only ImGuiDefault is available");
    }
    if (spec.style != kBuiltInDefaultFontStyle) {
        return Result<imgui_theme::EditorFontBinding>::Err(
            ErrorCode::InvalidData,
            "BuiltInImGuiFontResolver: unsupported font style '" + spec.style + "'");
    }
    if (spec.sizePx <= 0.0F) {
        return Result<imgui_theme::EditorFontBinding>::Err(
            ErrorCode::InvalidData, "BuiltInImGuiFontResolver: font size must be positive");
    }

    ImGuiContext* context = ImGui::GetCurrentContext();
    if (context == nullptr) {
        return Result<imgui_theme::EditorFontBinding>::Err(
            ErrorCode::InvalidData, "BuiltInImGuiFontResolver: no current ImGui context");
    }

    ImGuiIO& io = ImGui::GetIO();
    if (io.Fonts == nullptr || io.Fonts->Fonts.Size <= 0 || io.Fonts->Fonts[0] == nullptr) {
        return Result<imgui_theme::EditorFontBinding>::Err(
            ErrorCode::InvalidData, "BuiltInImGuiFontResolver: ImGui font atlas is empty");
    }

    return Result<imgui_theme::EditorFontBinding>::Ok(
        imgui_theme::EditorFontBinding{.font = io.Fonts->Fonts[0], .sizePx = spec.sizePx});
}

} // namespace duct::ui_runtime
