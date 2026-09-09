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
    ui_theme::ThemeId themeId = ui_theme::ThemeId::EditorGraphite;
    ui_theme::IFontResolver* fontResolver = nullptr;
    std::span<const IconAtlasDesc> iconAtlases{};
    IconManifestDesc iconManifest{};
    TexturePolicyDesc texturePolicy{};
    ScaleEnvironment scale{};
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
    [[nodiscard]] auto ThemeStore() noexcept -> ui_theme::RuntimeStore&;
    [[nodiscard]] auto ThemeStore() const noexcept -> const ui_theme::RuntimeStore&;
    [[nodiscard]] auto IconRegistry() const noexcept -> const ui_runtime::IconRegistry&;
    [[nodiscard]] auto TexturePolicy() const noexcept -> const ui_runtime::TexturePolicy&;
    [[nodiscard]] auto CreateDrawContext() const -> Result<UiDrawContext>;
    // Re-resolves and re-applies a theme source against the resolver and scale
    // environment captured at Initialize time. Font handles must resolve to the
    // already baked generation; this does not rebuild backend raster assets.
    [[nodiscard]] auto ReapplyTheme(const ui_theme::SourceTokens& src) -> Result<void>;

  private:
    bool initialized_ = false;
    ui_theme::RuntimeStore themeStore_{};
    ui_runtime::IconRegistry iconRegistry_{};
    ui_runtime::TexturePolicy texturePolicy_{};
    ui_theme::IFontResolver* fontResolver_ = nullptr;
    ScaleEnvironment scale_{};
};

} // namespace duct::ui_runtime
