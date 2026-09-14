#include "engine/platform/startup_presentation/startup_window_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/startup_presentation/startup_window_layout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

namespace duct::startup_presentation::detail {
namespace {

[[nodiscard]] auto IsFinitePositive(float value) noexcept -> bool {
    return std::isfinite(value) && value > 0.0F;
}

[[nodiscard]] auto IsValidSingleLineUtf8(std::string_view text) noexcept -> bool {
    std::size_t offset = 0;
    while (offset < text.size()) {
        const auto first = static_cast<std::uint8_t>(text[offset]);
        std::size_t continuationCount = 0;
        std::uint32_t codePoint = 0;
        std::uint32_t minimumCodePoint = 0;
        if (first <= 0x7FU) {
            codePoint = first;
        } else if ((first & 0xE0U) == 0xC0U) {
            continuationCount = 1;
            codePoint = first & 0x1FU;
            minimumCodePoint = 0x80U;
        } else if ((first & 0xF0U) == 0xE0U) {
            continuationCount = 2;
            codePoint = first & 0x0FU;
            minimumCodePoint = 0x800U;
        } else if ((first & 0xF8U) == 0xF0U) {
            continuationCount = 3;
            codePoint = first & 0x07U;
            minimumCodePoint = 0x10000U;
        } else {
            return false;
        }

        if (offset + continuationCount >= text.size()) {
            return false;
        }
        for (std::size_t index = 1; index <= continuationCount; ++index) {
            const auto continuation = static_cast<std::uint8_t>(text[offset + index]);
            if ((continuation & 0xC0U) != 0x80U) {
                return false;
            }
            codePoint = (codePoint << 6U) | (continuation & 0x3FU);
        }

        if (codePoint < minimumCodePoint || codePoint > 0x10FFFFU ||
            (codePoint >= 0xD800U && codePoint <= 0xDFFFU) || codePoint <= 0x1FU ||
            (codePoint >= 0x7FU && codePoint <= 0x9FU) || codePoint == 0x2028U ||
            codePoint == 0x2029U) {
            return false;
        }
        offset += continuationCount + 1;
    }
    return true;
}

struct NamedRect final {
    std::string_view name;
    const DipRect* value;
};

[[nodiscard]] auto ValidateRect(const NamedRect& namedRect, DipSize clientSize) -> Result<void> {
    const DipRect& rect = *namedRect.value;
    if (!std::isfinite(rect.x) || !std::isfinite(rect.y) || !IsFinitePositive(rect.width) ||
        !IsFinitePositive(rect.height) || rect.x < 0.0F || rect.y < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(namedRect.name) +
                                     " must be a finite positive DIP rectangle",
                                 ErrorSubsystem::Platform);
    }

    const double right = static_cast<double>(rect.x) + static_cast<double>(rect.width);
    const double bottom = static_cast<double>(rect.y) + static_cast<double>(rect.height);
    if (right > static_cast<double>(clientSize.width) ||
        bottom > static_cast<double>(clientSize.height)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(namedRect.name) +
                                     " must stay within preferred client bounds",
                                 ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto RectanglesOverlap(const DipRect& left, const DipRect& right) noexcept -> bool {
    return left.x < right.x + right.width && right.x < left.x + left.width &&
           left.y < right.y + right.height && right.y < left.y + left.height;
}

[[nodiscard]] auto ValidateColor(std::string_view name, const RgbaColor& color) -> Result<void> {
    const std::array channels = {color.red, color.green, color.blue, color.alpha};
    const bool valid = std::all_of(channels.begin(), channels.end(), [](float channel) {
        return std::isfinite(channel) && channel >= 0.0F && channel <= 1.0F;
    });
    if (!valid) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(name) +
                                     " must contain finite normalized RGBA channels",
                                 ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto IsValidAlignment(TextAlignment alignment) noexcept -> bool {
    switch (alignment) {
    case TextAlignment::Leading:
    case TextAlignment::Trailing:
        return true;
    }
    return false;
}

[[nodiscard]] auto ValidateTypography(std::string_view name, const DipTypography& typography)
    -> Result<void> {
    if (!IsFinitePositive(typography.fontSize) || !IsFinitePositive(typography.minimumFontSize) ||
        typography.minimumFontSize > typography.fontSize ||
        !IsValidAlignment(typography.alignment)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(name) +
                                     " typography is outside the frozen DIP contract",
                                 ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto RoundedExpectedPixels(float clientDip, std::uint16_t scalePercent)
    -> Result<std::uint32_t> {
    const double scaled =
        static_cast<double>(clientDip) * static_cast<double>(scalePercent) / 100.0;
    if (!std::isfinite(scaled) || scaled < 0.5 ||
        scaled > static_cast<double>(std::numeric_limits<std::uint32_t>::max())) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData,
            "Startup image density produces an unrepresentable pixel extent",
            ErrorSubsystem::Platform);
    }
    return Result<std::uint32_t>::Ok(static_cast<std::uint32_t>(std::floor(scaled + 0.5)));
}

[[nodiscard]] auto IsValidPlacement(SplashPlacement placement) noexcept -> bool {
    switch (placement) {
    case SplashPlacement::CursorMonitorWithPrimaryFallback:
        return true;
    }
    return false;
}

} // namespace

auto CompareProgress(std::uint64_t leftNumerator, std::uint64_t leftDenominator,
                     std::uint64_t rightNumerator, std::uint64_t rightDenominator) noexcept -> int {
    int direction = 1;
    while (true) {
        const std::uint64_t leftQuotient = leftNumerator / leftDenominator;
        const std::uint64_t rightQuotient = rightNumerator / rightDenominator;
        if (leftQuotient != rightQuotient) {
            return (leftQuotient < rightQuotient ? -1 : 1) * direction;
        }

        const std::uint64_t leftRemainder = leftNumerator % leftDenominator;
        const std::uint64_t rightRemainder = rightNumerator % rightDenominator;
        if (leftRemainder == 0 || rightRemainder == 0) {
            if (leftRemainder == rightRemainder) {
                return 0;
            }
            return (leftRemainder == 0 ? -1 : 1) * direction;
        }

        leftNumerator = leftDenominator;
        leftDenominator = leftRemainder;
        rightNumerator = rightDenominator;
        rightDenominator = rightRemainder;
        direction = -direction;
    }
}

auto ValidateSplashSpec(const SplashSpec& spec) -> Result<void> {
    if (!IsFinitePositive(spec.layout.preferredClientSize.width) ||
        !IsFinitePositive(spec.layout.preferredClientSize.height)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Preferred startup client size must be finite and positive",
                                 ErrorSubsystem::Platform);
    }
    if (spec.layout.preferredClientSize != kPreferredClientSize) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Startup client size must match the frozen 800 x 450 DIP design grid",
            ErrorSubsystem::Platform);
    }

    const std::array<NamedRect, 6> rectangles = {
        NamedRect{"brand", &spec.layout.brand},     NamedRect{"action", &spec.layout.action},
        NamedRect{"subject", &spec.layout.subject}, NamedRect{"status", &spec.layout.status},
        NamedRect{"version", &spec.layout.version}, NamedRect{"progress", &spec.layout.progress},
    };
    for (const NamedRect& rectangle : rectangles) {
        auto result = ValidateRect(rectangle, spec.layout.preferredClientSize);
        if (result.IsErr()) {
            return result;
        }
    }
    for (std::size_t left = 0; left < rectangles.size(); ++left) {
        for (std::size_t right = left + 1; right < rectangles.size(); ++right) {
            if (RectanglesOverlap(*rectangles[left].value, *rectangles[right].value)) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         std::string(rectangles[left].name) + " and " +
                                             std::string(rectangles[right].name) +
                                             " startup slots must not overlap",
                                         ErrorSubsystem::Platform);
            }
        }
    }

    if (spec.assets.backgrounds.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Startup background catalog must not be empty",
                                 ErrorSubsystem::Platform);
    }
    constexpr std::array<std::uint16_t, 3> kRequiredScales = {100, 200, 400};
    std::array<bool, kRequiredScales.size()> requiredScaleSeen{};
    std::uint16_t previousScale = 0;
    PixelSize previousPixels{};
    for (const ImageVariant& variant : spec.assets.backgrounds) {
        if (variant.scalePercent == 0 || variant.scalePercent <= previousScale) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Startup background density tiers must be non-zero, unique, and strictly sorted",
                ErrorSubsystem::Platform);
        }
        if (variant.physicalPath.empty() || !variant.physicalPath.is_absolute()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Startup background paths must be non-empty absolute physical paths",
                ErrorSubsystem::Platform);
        }

        auto expectedWidth =
            RoundedExpectedPixels(spec.layout.preferredClientSize.width, variant.scalePercent);
        if (expectedWidth.IsErr()) {
            return Result<void>::Err(std::move(expectedWidth).TakeError());
        }
        auto expectedHeight =
            RoundedExpectedPixels(spec.layout.preferredClientSize.height, variant.scalePercent);
        if (expectedHeight.IsErr()) {
            return Result<void>::Err(std::move(expectedHeight).TakeError());
        }
        if (variant.expectedPixels.width != expectedWidth.Unwrap() ||
            variant.expectedPixels.height != expectedHeight.Unwrap()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Startup background pixel metadata must match its DIP density tier",
                ErrorSubsystem::Platform);
        }
        if (previousScale != 0 && (variant.expectedPixels.width <= previousPixels.width ||
                                   variant.expectedPixels.height <= previousPixels.height)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Startup background pixel extents must increase with density tier",
                ErrorSubsystem::Platform);
        }

        for (std::size_t index = 0; index < kRequiredScales.size(); ++index) {
            if (variant.scalePercent == kRequiredScales[index]) {
                requiredScaleSeen[index] = true;
            }
        }
        previousScale = variant.scalePercent;
        previousPixels = variant.expectedPixels;
    }
    if (!std::all_of(requiredScaleSeen.begin(), requiredScaleSeen.end(),
                     [](bool present) { return present; })) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Startup background catalog requires 100/200/400 tiers",
                                 ErrorSubsystem::Platform);
    }

    if (spec.style.monoFont.empty() || !spec.style.monoFont.is_absolute() ||
        spec.style.subjectFont.empty() || !spec.style.subjectFont.is_absolute()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Startup font paths must be non-empty absolute paths",
                                 ErrorSubsystem::Platform);
    }

    const std::array<std::pair<std::string_view, const RgbaColor*>, 4> colors = {
        std::pair{"textPrimary", &spec.style.textPrimary},
        std::pair{"textSecondary", &spec.style.textSecondary},
        std::pair{"progressTrack", &spec.style.progressTrack},
        std::pair{"progressFill", &spec.style.progressFill},
    };
    for (const auto& [name, color] : colors) {
        auto result = ValidateColor(name, *color);
        if (result.IsErr()) {
            return result;
        }
    }

    const std::array<std::pair<std::string_view, const DipTypography*>, 5> typographies = {
        std::pair{"brand", &spec.style.brandTypography},
        std::pair{"action", &spec.style.actionTypography},
        std::pair{"subject", &spec.style.subjectTypography},
        std::pair{"status", &spec.style.statusTypography},
        std::pair{"version", &spec.style.versionTypography},
    };
    for (const auto& [name, typography] : typographies) {
        auto result = ValidateTypography(name, *typography);
        if (result.IsErr()) {
            return result;
        }
    }

    if (!IsValidPlacement(spec.placement)) {
        return Result<void>::Err(ErrorCode::InvalidData, "Startup window placement is invalid",
                                 ErrorSubsystem::Platform);
    }
    if (spec.revealDelay.count() < 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Startup reveal delay must not be negative",
                                 ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto ValidateSplashSnapshot(const SplashSnapshot& snapshot) -> Result<void> {
    const std::array<std::pair<std::string_view, const std::string*>, 5> texts = {
        std::pair{"brand", &snapshot.brand},     std::pair{"action", &snapshot.action},
        std::pair{"subject", &snapshot.subject}, std::pair{"status", &snapshot.status},
        std::pair{"version", &snapshot.version},
    };
    for (const auto& [name, text] : texts) {
        if (!IsValidSingleLineUtf8(*text)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     std::string(name) + " must be valid single-line UTF-8 text",
                                     ErrorSubsystem::Platform);
        }
    }
    if (snapshot.progressDenominator == 0 ||
        snapshot.progressNumerator > snapshot.progressDenominator) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Startup progress must be a bounded rational with a non-zero denominator",
            ErrorSubsystem::Platform);
    }
    if (snapshot.sequence == 0 && snapshot.progressNumerator != 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Startup bootstrap snapshot sequence 0 must begin at zero progress",
            ErrorSubsystem::Platform);
    }
    return Result<void>::Ok();
}

auto LatestStartupSnapshotMailbox::Publish(SplashSnapshot snapshot) -> Result<void> {
    auto validation = ValidateSplashSnapshot(snapshot);
    if (validation.IsErr()) {
        return validation;
    }

    std::scoped_lock lock(mutex_);
    if (!lastPublishedSequence_.has_value() && snapshot.sequence != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Startup snapshot mailbox must begin with bootstrap sequence 0",
                                 ErrorSubsystem::Platform);
    }
    if (lastPublishedSequence_.has_value() && snapshot.sequence <= lastPublishedSequence_.value()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Startup snapshot sequence must increase for every mailbox publish",
            ErrorSubsystem::Platform);
    }
    if (lastPublishedSequence_.has_value() &&
        CompareProgress(snapshot.progressNumerator, snapshot.progressDenominator,
                        lastProgressNumerator_, lastProgressDenominator_) < 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Startup snapshot progress must not regress",
                                 ErrorSubsystem::Platform);
    }

    lastPublishedSequence_ = snapshot.sequence;
    lastProgressNumerator_ = snapshot.progressNumerator;
    lastProgressDenominator_ = snapshot.progressDenominator;
    latest_ = std::move(snapshot);
    return Result<void>::Ok();
}

auto LatestStartupSnapshotMailbox::TakeLatest() -> std::optional<SplashSnapshot> {
    std::scoped_lock lock(mutex_);
    auto latest = std::move(latest_);
    latest_.reset();
    return latest;
}

void StartupWindowTerminalMailbox::ReportFailure(Error error) {
    std::scoped_lock lock(mutex_);
    if (!kind_.has_value()) {
        kind_ = StartupWindowTerminalKind::Failed;
        failure_ = std::move(error);
    }
}

auto StartupWindowTerminalMailbox::Take() -> std::optional<StartupWindowTerminalEvent> {
    std::scoped_lock lock(mutex_);
    if (!kind_.has_value() || consumed_) {
        return std::nullopt;
    }

    consumed_ = true;
    StartupWindowTerminalEvent event{.kind = kind_.value(), .failure = std::nullopt};
    if (event.kind == StartupWindowTerminalKind::Failed) {
        event.failure = std::move(failure_);
    }
    return event;
}

auto StartupWindowTerminalMailbox::IsTerminal() const -> bool {
    std::scoped_lock lock(mutex_);
    return kind_.has_value();
}

} // namespace duct::startup_presentation::detail
