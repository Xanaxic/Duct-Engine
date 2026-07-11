#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <cstddef>
#include <span>

namespace duct::ui_runtime {

struct EditorUiRuntimeDesc {
    ui_theme::UiThemeId themeId = ui_theme::UiThemeId::PreviewGraphite;
    ui_theme::IUiFontResolver* fontResolver = nullptr;
    std::span<const UiIconAtlasDesc> iconAtlases{};
    UiIconManifestDesc iconManifest{};
    UiTexturePolicyDesc texturePolicy{};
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
    [[nodiscard]] auto ThemeStore() noexcept -> ui_theme::UiThemeRuntimeStore&;
    [[nodiscard]] auto ThemeStore() const noexcept -> const ui_theme::UiThemeRuntimeStore&;
    [[nodiscard]] auto IconRegistry() const noexcept -> const UiIconRegistry&;
    [[nodiscard]] auto TexturePolicy() const noexcept -> const UiTexturePolicy&;
    [[nodiscard]] auto CreateDrawContext() const -> Result<UiDrawContext>;
    // Re-resolves and re-applies a theme source (colors/spacing/rounding/border
    // only — fonts are not re-resolved) against the font resolver and DPI scale
    // captured at Initialize time. Additive to Initialize: does not change its
    // behavior. Intended for live theme tuning / experiments that hold a
    // mutable EditorThemeSourceTokens draft and want same-frame preview
    // updates without rebaking fonts.
    [[nodiscard]] auto ReapplyTheme(const ui_theme::UiThemeSourceTokens& src)
        -> Result<void>;

  private:
    bool initialized_ = false;
    ui_theme::UiThemeRuntimeStore themeStore_{};
    UiIconRegistry iconRegistry_{};
    UiTexturePolicy texturePolicy_{};
    ui_theme::IUiFontResolver* fontResolver_ = nullptr;
    float dpiScale_ = 1.0F;
};

} // namespace duct::ui_runtime
