#pragma once

namespace duct::ui_theme {
class IUiFontResolver;
class UiThemeRuntimeStore;
} // namespace duct::ui_theme

namespace duct::ui_runtime {

class UiIconRegistry;
class UiTexturePolicy;

struct UiDrawContext {
    const ui_theme::UiThemeRuntimeStore* theme = nullptr;
    ui_theme::IUiFontResolver* fontResolver = nullptr;
    const UiIconRegistry* icons = nullptr;
    const UiTexturePolicy* texturePolicy = nullptr;
    float dpiScale = 1.0F;
};

} // namespace duct::ui_runtime
