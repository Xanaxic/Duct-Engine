#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>

namespace duct::ui_theme {

[[nodiscard]] auto Srgb8ChannelToLinear(std::uint8_t channel) noexcept -> float;
[[nodiscard]] auto LinearChannelToSrgb8(float linear) noexcept -> std::uint8_t;
[[nodiscard]] auto MakeLinearColorFromSrgb8(std::uint8_t r, std::uint8_t g, std::uint8_t b,
                                            float a = 1.0F) noexcept -> duct::math::float4;
[[nodiscard]] auto LinearColorToSrgb8(const duct::math::float4& linear) noexcept -> UiSrgb8Color;

[[nodiscard]] auto MakeEditorGraphiteSource() -> UiThemeSourceTokens;
[[nodiscard]] auto MakeThemeSource(UiThemeId id) -> Result<UiThemeSourceTokens>;

class IUiFontResolver {
  public:
    virtual ~IUiFontResolver() = default;
    [[nodiscard]] virtual auto ResolveFont(const UiFontSpec& spec) -> Result<UiFontBinding> = 0;
};

[[nodiscard]] auto ResolveThemeTokens(const UiThemeSourceTokens& source, IUiFontResolver& fonts,
                                      float userScale, float framebufferScale)
    -> Result<UiThemeRuntimeTokens>;

class UiThemeRuntimeStore {
  public:
    UiThemeRuntimeStore() = default;

    UiThemeRuntimeStore(const UiThemeRuntimeStore&) = delete;
    auto operator=(const UiThemeRuntimeStore&) -> UiThemeRuntimeStore& = delete;
    UiThemeRuntimeStore(UiThemeRuntimeStore&&) = delete;
    auto operator=(UiThemeRuntimeStore&&) -> UiThemeRuntimeStore& = delete;

    [[nodiscard]] auto Apply(const UiThemeRuntimeTokens& tokens) -> Result<void>;
    void Reset() noexcept;
    [[nodiscard]] auto Current() const noexcept -> const UiThemeRuntimeTokens*;
    // Monotonic process-local revision of successfully applied runtime tokens.
    // Consumers use it only to invalidate derived caches; it is not persisted.
    [[nodiscard]] auto Revision() const noexcept -> std::uint64_t;

  private:
    bool hasValue_ = false;
    std::uint64_t revision_ = 0;
    UiThemeRuntimeTokens tokens_{};
};

[[nodiscard]] auto TryColor(const UiThemeRuntimeStore& store, UiColorRole role)
    -> Result<duct::math::float4>;
[[nodiscard]] auto TryMetric(const UiThemeRuntimeStore& store, UiMetricRole role) -> Result<float>;
[[nodiscard]] auto TryFont(const UiThemeRuntimeStore& store, UiFontRole role)
    -> Result<UiFontBinding>;

} // namespace duct::ui_theme
