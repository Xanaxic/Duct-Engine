#include "engine/ui/editor_widgets/duct_compact_divider.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_color.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ValidateDesc(const CompactDividerDesc& desc) -> Result<void> {
    if (desc.orientation != CompactDividerOrientation::Horizontal &&
        desc.orientation != CompactDividerOrientation::Vertical) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctCompactDivider requires a valid orientation",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.position) || !std::isfinite(desc.start) || !std::isfinite(desc.end) ||
        desc.end <= desc.start) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctCompactDivider requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto BuildCompactDividerBands(const CompactDividerDesc& desc)
    -> Result<CompactDividerBands> {
    auto valid = ValidateDesc(desc);
    if (valid.IsErr()) {
        return Result<CompactDividerBands>::Err(std::move(valid).TakeError());
    }

    constexpr std::array kSrgbProfile{-2, -8, 6, 2};
    const float alignedPosition = std::floor(desc.position);
    const float alignedStart = std::floor(desc.start);
    const float alignedEnd = std::ceil(desc.end);
    CompactDividerBands bands{};
    for (std::size_t index = 0; index < kSrgbProfile.size(); ++index) {
        const float offset = static_cast<float>(index) - 1.0F;
        const dgui::Color tone =
            dgui::MakeSrgbDeltaOverlay(desc.baseColor, kSrgbProfile[index]);
        if (desc.orientation == CompactDividerOrientation::Vertical) {
            const float x = alignedPosition + offset;
            bands[index] = CompactDividerBand{
                .rect = {.min = {.x = x, .y = alignedStart},
                         .max = {.x = x + 1.0F, .y = alignedEnd}},
                .color = tone,
            };
        } else {
            const float y = alignedPosition + offset;
            bands[index] = CompactDividerBand{
                .rect = {.min = {.x = alignedStart, .y = y},
                         .max = {.x = alignedEnd, .y = y + 1.0F}},
                .color = tone,
            };
        }
    }
    return Result<CompactDividerBands>::Ok(bands);
}

auto DrawCompactDivider(dgui::Canvas& canvas, const CompactDividerDesc& desc)
    -> Result<void> {
    auto bands = BuildCompactDividerBands(desc);
    if (bands.IsErr()) {
        return Result<void>::Err(std::move(bands).TakeError());
    }
    for (const CompactDividerBand& band : bands.Unwrap()) {
        auto drawn = canvas.AddRectFilled(band.rect.min, band.rect.max, band.color);
        if (drawn.IsErr()) {
            return drawn;
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::editor_widgets
