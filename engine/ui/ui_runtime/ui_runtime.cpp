#include "engine/ui/ui_runtime/ui_runtime.h"

#include "engine/core/error/error_code.h"

#include <string>

namespace duct::ui_runtime {

auto EditorUiRuntime::Initialize(const EditorUiRuntimeDesc& desc) -> Result<void> {
    if (initialized_) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorUiRuntime already initialized");
    }
    if (desc.fontResolver == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorUiRuntime requires a font resolver");
    }
    if (desc.dpiScale <= 0.0F || desc.dpiScale > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorUiRuntime dpiScale out of range (0,8]");
    }

    auto source = imgui_theme::MakeThemeSource(desc.themeId);
    if (source.IsErr()) {
        return Result<void>::Err(source.GetError(), "EditorUiRuntime theme source: " +
                                                        std::string(source.GetMessage()));
    }

    auto runtime =
        imgui_theme::ResolveThemeTokens(source.Unwrap(), *desc.fontResolver, desc.dpiScale);
    if (runtime.IsErr()) {
        return Result<void>::Err(runtime.GetError(), "EditorUiRuntime theme resolve: " +
                                                         std::string(runtime.GetMessage()));
    }

    const auto& tokens = runtime.Unwrap();
    auto styleResult = imgui_theme::ApplyThemeToImGuiStyle(tokens);
    if (styleResult.IsErr()) {
        return Result<void>::Err(styleResult.GetError(), "EditorUiRuntime theme style: " +
                                                             std::string(styleResult.GetMessage()));
    }

    auto storeResult = themeStore_.Apply(tokens);
    if (storeResult.IsErr()) {
        return Result<void>::Err(storeResult.GetError(), "EditorUiRuntime theme store: " +
                                                             std::string(storeResult.GetMessage()));
    }

    auto iconResult = iconRegistry_.ApplyAtlas(desc.iconAtlas, desc.iconManifest);
    if (iconResult.IsErr()) {
        return Result<void>::Err(iconResult.GetError(), "EditorUiRuntime icon registry: " +
                                                            std::string(iconResult.GetMessage()));
    }

    initialized_ = true;
    return Result<void>::Ok();
}

auto EditorUiRuntime::IsInitialized() const noexcept -> bool {
    return initialized_;
}

auto EditorUiRuntime::ThemeStore() noexcept -> imgui_theme::EditorThemeRuntimeStore& {
    return themeStore_;
}

auto EditorUiRuntime::ThemeStore() const noexcept -> const imgui_theme::EditorThemeRuntimeStore& {
    return themeStore_;
}

auto EditorUiRuntime::IconRegistry() const noexcept -> const UiIconRegistry& {
    return iconRegistry_;
}

auto EditorUiRuntime::CreateDrawContext() const -> Result<UiDrawContext> {
    if (!initialized_) {
        return Result<UiDrawContext>::Err(
            ErrorCode::InvalidData, "EditorUiRuntime draw context requested before initialization");
    }
    return Result<UiDrawContext>::Ok(UiDrawContext{
        .theme = &themeStore_,
        .icons = &iconRegistry_,
    });
}

} // namespace duct::ui_runtime
