#pragma once

#include "engine/core/error/result.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace duct::startup_presentation {

namespace detail {
class StartupWindowFactory;
class StartupWindowTestAccess;
} // namespace detail

struct PixelSize {
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    auto operator==(const PixelSize&) const noexcept -> bool = default;
};

struct DipSize {
    float width = 0.0F;
    float height = 0.0F;

    auto operator==(const DipSize&) const noexcept -> bool = default;
};

struct DipRect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;

    auto operator==(const DipRect&) const noexcept -> bool = default;
};

struct RgbaColor {
    float red = 0.0F;
    float green = 0.0F;
    float blue = 0.0F;
    float alpha = 1.0F;

    auto operator==(const RgbaColor&) const noexcept -> bool = default;
};

enum class TextAlignment : std::uint8_t {
    Leading,
    Trailing,
};

struct DipTypography {
    float fontSize = 0.0F;
    float minimumFontSize = 0.0F;
    TextAlignment alignment = TextAlignment::Leading;

    auto operator==(const DipTypography&) const noexcept -> bool = default;
};

struct ImageVariant {
    std::uint16_t scalePercent = 0;
    std::filesystem::path physicalPath;
    PixelSize expectedPixels{};

    auto operator==(const ImageVariant&) const -> bool = default;
};

struct SplashAssets {
    // S1 requires 100%, 200%, and 400%. Additional strictly ordered density tiers remain valid.
    std::vector<ImageVariant> backgrounds;

    auto operator==(const SplashAssets&) const -> bool = default;
};

struct SplashLayout {
    DipSize preferredClientSize{};
    DipRect brand{};
    DipRect action{};
    DipRect subject{};
    DipRect status{};
    DipRect version{};
    DipRect progress{};

    auto operator==(const SplashLayout&) const noexcept -> bool = default;
};

struct SplashStyle {
    std::filesystem::path monoFont;
    std::filesystem::path subjectFont;
    RgbaColor textPrimary{};
    RgbaColor textSecondary{};
    RgbaColor progressTrack{};
    RgbaColor progressFill{};
    DipTypography brandTypography{};
    DipTypography actionTypography{};
    DipTypography subjectTypography{};
    DipTypography statusTypography{};
    DipTypography versionTypography{};

    auto operator==(const SplashStyle&) const -> bool = default;
};

enum class SplashPlacement : std::uint8_t {
    CursorMonitorWithPrimaryFallback,
};

struct SplashSpec {
    SplashAssets assets;
    SplashLayout layout;
    SplashStyle style;
    SplashPlacement placement = SplashPlacement::CursorMonitorWithPrimaryFallback;
    std::chrono::milliseconds revealDelay{0};

    auto operator==(const SplashSpec&) const -> bool = default;
};

struct SplashSnapshot {
    // Sequence 0 is reserved for the product bootstrap snapshot. Transaction snapshots start at 1.
    std::uint64_t sequence = 0;
    std::string brand;
    std::string action;
    std::string subject;
    // Base status text; the presentation layer owns the animated 0..3 trailing periods.
    std::string status;
    std::string version;
    std::uint64_t progressNumerator = 0;
    std::uint64_t progressDenominator = 0;
    bool activityWithinCurrentGate = false;

    auto operator==(const SplashSnapshot&) const -> bool = default;
};

struct StartupWindowAvailable {};

struct StartupWindowUnavailable {
    Error diagnostic;
};

using StartupWindowCapability = std::variant<StartupWindowAvailable, StartupWindowUnavailable>;

class IStartupWindowEventSink {
  public:
    virtual ~IStartupWindowEventSink() = default;

    // May be called from the native presentation thread. Implementations must be thread-safe.
    virtual void OnUserExitRequested() noexcept = 0;
};

class StartupWindow final {
  public:
    [[nodiscard]] static auto QueryCapability() -> StartupWindowCapability;
    [[nodiscard]] static auto Create(SplashSpec spec, SplashSnapshot snapshot,
                                     std::shared_ptr<IStartupWindowEventSink> eventSink = nullptr)
        -> Result<StartupWindow>;

    StartupWindow(StartupWindow&&) noexcept;
    auto operator=(StartupWindow&&) noexcept -> StartupWindow&;
    ~StartupWindow();

    StartupWindow(const StartupWindow&) = delete;
    auto operator=(const StartupWindow&) -> StartupWindow& = delete;

    [[nodiscard]] auto Update(SplashSnapshot snapshot) -> Result<void>;
    [[nodiscard]] auto Close() -> Result<void>;

  private:
    struct State;

    explicit StartupWindow(std::unique_ptr<State> state) noexcept;

    std::unique_ptr<State> state_;

    friend class detail::StartupWindowFactory;
    friend class detail::StartupWindowTestAccess;
};

} // namespace duct::startup_presentation
