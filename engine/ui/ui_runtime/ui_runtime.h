#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <cstddef>
#include <span>

namespace duct::ui_runtime {

struct EditorUiRuntimeDesc {
    imgui_theme::EditorThemeId themeId = imgui_theme::EditorThemeId::DuctIndustrialGraphite;
    imgui_theme::IEditorFontResolver* fontResolver = nullptr;
    std::span<const UiIconAtlasDesc> iconAtlases{};
    UiIconManifestDesc iconManifest{};
    UiTexturePolicyDesc texturePolicy{};
    const UiEffectTextureDesc* effectTextures = nullptr;
    std::size_t effectTextureCount = 0;
    float dpiScale = 1.0F;
};

class EditorUiRuntime {
  public:
    EditorUiRuntime() = default;

    EditorUiRuntime(const EditorUiRuntime&) = delete;
    auto operator=(const EditorUiRuntime&) -> EditorUiRuntime& = delete;
    EditorUiRuntime(EditorUiRuntime&&) = delete;
    auto operator=(EditorUiRuntime&&) -> EditorUiRuntime& = delete;

    [[nodiscard]] auto Initialize(const EditorUiRuntimeDesc& desc) -> Result<void>;
    void Reset() noexcept;
    [[nodiscard]] auto IsInitialized() const noexcept -> bool;
    [[nodiscard]] auto ThemeStore() noexcept -> imgui_theme::EditorThemeRuntimeStore&;
    [[nodiscard]] auto ThemeStore() const noexcept -> const imgui_theme::EditorThemeRuntimeStore&;
    [[nodiscard]] auto IconRegistry() const noexcept -> const UiIconRegistry&;
    [[nodiscard]] auto TexturePolicy() const noexcept -> const UiTexturePolicy&;
    [[nodiscard]] auto EffectTextures() const noexcept -> const UiEffectTextureCatalog&;
    [[nodiscard]] auto CreateDrawContext() const -> Result<UiDrawContext>;
    // Re-resolves and re-applies a theme source (colors/spacing/rounding/border
    // only — fonts are not re-resolved) against the font resolver and DPI scale
    // captured at Initialize time. Additive to Initialize: does not change its
    // behavior. Intended for live theme tuning / experiments that hold a
    // mutable EditorThemeSourceTokens draft and want same-frame preview
    // updates without rebaking fonts.
    [[nodiscard]] auto ReapplyTheme(const imgui_theme::EditorThemeSourceTokens& src)
        -> Result<void>;

  private:
    bool initialized_ = false;
    imgui_theme::EditorThemeRuntimeStore themeStore_{};
    UiIconRegistry iconRegistry_{};
    UiTexturePolicy texturePolicy_{};
    UiEffectTextureCatalog effectTextures_{};
    imgui_theme::IEditorFontResolver* fontResolver_ = nullptr;
    float dpiScale_ = 1.0F;
};

} // namespace duct::ui_runtime
