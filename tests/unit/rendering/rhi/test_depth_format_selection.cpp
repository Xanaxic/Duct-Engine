#include "engine/rendering/rhi/rhi_depth_format.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <gtest/gtest.h>
#include <vector>

namespace {

using duct::rhi::Format;
using duct::rhi::IsDepthFormat;
using duct::rhi::kPreferredDepthFormats;
using duct::rhi::SelectDepthFormat;

// Predicate factory: a format is "supported" iff it appears in the given set.
auto SupportedBy(std::vector<Format> supported) {
    return [supported = std::move(supported)](Format f) {
        for (const Format s : supported) {
            if (s == f) {
                return true;
            }
        }
        return false;
    };
}

// Preferred order: D32 must precede D16.
TEST(DepthFormatSelection, PreferredOrder) {
    EXPECT_TRUE(kPreferredDepthFormats.size() == 2);
    EXPECT_TRUE(kPreferredDepthFormats[0] == Format::D32_SFloat);
    EXPECT_TRUE(kPreferredDepthFormats[1] == Format::D16_UNorm);
}

// D32 supported: choose D32, even when D16 is also supported.
TEST(DepthFormatSelection, SelectPrefersD32) {
    const Format chosen = SelectDepthFormat(SupportedBy({Format::D32_SFloat, Format::D16_UNorm}));
    EXPECT_TRUE(chosen == Format::D32_SFloat);
}

// D32 unsupported: fall back to the next supported format (D16).
TEST(DepthFormatSelection, SelectFallsBackToD16) {
    const Format chosen = SelectDepthFormat(SupportedBy({Format::D16_UNorm}));
    EXPECT_TRUE(chosen == Format::D16_UNorm);
}

// No preferred depth format supported: return Undefined.
TEST(DepthFormatSelection, SelectNoneSupported) {
    const Format chosen = SelectDepthFormat(SupportedBy({}));
    EXPECT_TRUE(chosen == Format::Undefined);

    // A device exposing only a non-depth format is equally unusable for depth.
    const Format chosenColorOnly =
        SelectDepthFormat(SupportedBy({Format::B8G8R8A8_UNorm, Format::R16G16B16A16_SFloat}));
    EXPECT_TRUE(chosenColorOnly == Format::Undefined);
}

// IsDepthFormat recognizes both depth formats and rejects color formats.
TEST(DepthFormatSelection, IsDepthFormat) {
    EXPECT_TRUE(IsDepthFormat(Format::D32_SFloat));
    EXPECT_TRUE(IsDepthFormat(Format::D16_UNorm));
    EXPECT_TRUE(!IsDepthFormat(Format::Undefined));
    EXPECT_TRUE(!IsDepthFormat(Format::B8G8R8A8_UNorm));
    EXPECT_TRUE(!IsDepthFormat(Format::R16G16B16A16_SFloat));
}

} // namespace
