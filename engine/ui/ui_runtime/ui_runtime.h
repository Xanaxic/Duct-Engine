#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cstddef>
#include <span>

namespace duct::ui_runtime {

struct RuntimeDesc {
    ui_theme::UiThemeId themeId = ui_theme::UiThemeId::EditorGraphite;
    ui_theme::IUiFontResolver* fontResolver = nullptr;
    std::span<const UiIconAtlasDesc> iconAtlases{};
    UiIconManifestDesc iconManifest{};
    UiTexturePolicyDesc texturePolicy{};
    UiScaleEnvironment scale{};
};

class Runtime {
  public:
    Runtime() = default;

    Runtime(const Runtime&) = delete;
    auto operator=(const Runtime&) -> Runtime& = delete;
    Runtime(Runtime&&) = delete;
    auto operator=(Runtime&&) -> Runtime& = delete;

    [[nodiscard]] auto Initialize(const RuntimeDesc& desc) -> Result<void>;
    void Reset() noexcept;
    [[nodiscard]] auto IsInitialized() const noexcept -> bool;
    [[nodiscard]] auto ThemeStore() noexcept -> ui_theme::UiThemeRuntimeStore&;
    [[nodiscard]] auto ThemeStore() const noexcept -> const ui_theme::UiThemeRuntimeStore&;
    [[nodiscard]] auto IconRegistry() const noexcept -> const UiIconRegistry&;
    [[nodiscard]] auto TexturePolicy() const noexcept -> const UiTexturePolicy&;
    [[nodiscard]] auto CreateDrawContext() const -> Result<UiDrawContext>;
    // Re-resolves and re-applies a theme source against the resolver and scale
    // environment captured at Initialize time. Font handles must resolve to the
    // already baked generation; this does not rebuild backend raster assets.
    [[nodiscard]] auto ReapplyTheme(const ui_theme::UiThemeSourceTokens& src) -> Result<void>;

  private:
    bool initialized_ = false;
    ui_theme::UiThemeRuntimeStore themeStore_{};
    UiIconRegistry iconRegistry_{};
    UiTexturePolicy texturePolicy_{};
    ui_theme::IUiFontResolver* fontResolver_ = nullptr;
    UiScaleEnvironment scale_{};
};

} // namespace duct::ui_runtime
