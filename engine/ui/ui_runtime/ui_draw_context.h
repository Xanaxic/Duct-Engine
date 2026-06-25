#pragma once

namespace duct::imgui_theme {
class EditorThemeRuntimeStore;
} // namespace duct::imgui_theme

namespace duct::ui_runtime {

class UiIconRegistry;
class UiEffectTextureCatalog;
class UiTexturePolicy;

struct UiDrawContext {
    const imgui_theme::EditorThemeRuntimeStore* theme = nullptr;
    const UiIconRegistry* icons = nullptr;
    const UiTexturePolicy* texturePolicy = nullptr;
    const UiEffectTextureCatalog* effectTextures = nullptr;
};

} // namespace duct::ui_runtime
