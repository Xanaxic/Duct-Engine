#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>

namespace duct::ui_theme {

[[nodiscard]] auto Srgb8ChannelToLinear(std::uint8_t channel) noexcept -> float;
[[nodiscard]] auto LinearChannelToSrgb8(float linear) noexcept -> std::uint8_t;
[[nodiscard]] auto MakeLinearColorFromSrgb8(std::uint8_t r, std::uint8_t g, std::uint8_t b,
                                            float a = 1.0F) noexcept -> duct::math::float4;
[[nodiscard]] auto LinearColorToSrgb8(const duct::math::float4& linear) noexcept -> Srgb8Color;

[[nodiscard]] auto MakeEditorGraphiteSource() -> SourceTokens;
[[nodiscard]] auto MakeThemeSource(ThemeId id) -> Result<SourceTokens>;

class IFontResolver {
  public:
    virtual ~IFontResolver() = default;
    [[nodiscard]] virtual auto ResolveFont(const FontSpec& spec) -> Result<FontBinding> = 0;
};

[[nodiscard]] auto ResolveThemeTokens(const SourceTokens& source, IFontResolver& fonts,
                                      float userScale, float framebufferScale)
    -> Result<RuntimeTokens>;

class RuntimeStore {
  public:
    RuntimeStore() = default;

    RuntimeStore(const RuntimeStore&) = delete;
    auto operator=(const RuntimeStore&) -> RuntimeStore& = delete;
    RuntimeStore(RuntimeStore&&) = delete;
    auto operator=(RuntimeStore&&) -> RuntimeStore& = delete;

    [[nodiscard]] auto Apply(const RuntimeTokens& tokens) -> Result<void>;
    void Reset() noexcept;
    [[nodiscard]] auto Current() const noexcept -> const RuntimeTokens*;
    // Monotonic process-local revision of successfully applied runtime tokens.
    // Consumers use it only to invalidate derived caches; it is not persisted.
    [[nodiscard]] auto Revision() const noexcept -> std::uint64_t;

  private:
    bool hasValue_ = false;
    std::uint64_t revision_ = 0;
    RuntimeTokens tokens_{};
};

[[nodiscard]] auto TryColor(const RuntimeStore& store, ColorRole role)
    -> Result<duct::math::float4>;
[[nodiscard]] auto TryMetric(const RuntimeStore& store, MetricRole role) -> Result<float>;
[[nodiscard]] auto TryFont(const RuntimeStore& store, FontRole role)
    -> Result<FontBinding>;

} // namespace duct::ui_theme
