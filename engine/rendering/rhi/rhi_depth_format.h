#pragma once

#include "rhi_types.h"

#include <array>

namespace duct::rhi {

// Depth attachment format negotiation policy.
//
// Ordered by preference, highest-quality first. Entries stay depth-only so callers do
// not need stencil-aspect handling. Backends still probe each candidate before use.
inline constexpr std::array<Format, 2> kPreferredDepthFormats = {
    Format::D32_SFloat, // High-precision default.
    Format::D16_UNorm,  // Lower-precision depth-only fallback.
};

// Choose the highest-priority depth format the device supports.
//
// `isSupported` is a predicate (Format -> bool) that reports whether a format can be
// used as a depth attachment on the target device. Pure logic with no GPU dependency.
//
// Returns Format::Undefined when no preferred format is supported.
template <typename SupportedPred>
[[nodiscard]] constexpr auto SelectDepthFormat(SupportedPred&& isSupported) -> Format {
    for (const Format format : kPreferredDepthFormats) {
        if (isSupported(format)) {
            return format;
        }
    }
    return Format::Undefined;
}

} // namespace duct::rhi
