#include "engine/rendering/rhi/rhi_depth_format.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cassert>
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
void TestPreferredOrder() {
    assert(kPreferredDepthFormats.size() == 2);
    assert(kPreferredDepthFormats[0] == Format::D32_SFloat);
    assert(kPreferredDepthFormats[1] == Format::D16_UNorm);
}

// D32 supported: choose D32, even when D16 is also supported.
void TestSelectPrefersD32() {
    const Format chosen = SelectDepthFormat(SupportedBy({Format::D32_SFloat, Format::D16_UNorm}));
    assert(chosen == Format::D32_SFloat);
}

// D32 unsupported: fall back to the next supported format (D16).
void TestSelectFallsBackToD16() {
    const Format chosen = SelectDepthFormat(SupportedBy({Format::D16_UNorm}));
    assert(chosen == Format::D16_UNorm);
}

// No preferred depth format supported: return Undefined.
void TestSelectNoneSupported() {
    const Format chosen = SelectDepthFormat(SupportedBy({}));
    assert(chosen == Format::Undefined);

    // A device exposing only a non-depth format is equally unusable for depth.
    const Format chosenColorOnly =
        SelectDepthFormat(SupportedBy({Format::B8G8R8A8_UNorm, Format::R16G16B16A16_SFloat}));
    assert(chosenColorOnly == Format::Undefined);
}

// IsDepthFormat recognizes both depth formats and rejects color formats.
void TestIsDepthFormat() {
    assert(IsDepthFormat(Format::D32_SFloat));
    assert(IsDepthFormat(Format::D16_UNorm));
    assert(!IsDepthFormat(Format::Undefined));
    assert(!IsDepthFormat(Format::B8G8R8A8_UNorm));
    assert(!IsDepthFormat(Format::R16G16B16A16_SFloat));
}

} // namespace

int main() {
    TestPreferredOrder();
    TestSelectPrefersD32();
    TestSelectFallsBackToD16();
    TestSelectNoneSupported();
    TestIsDepthFormat();
    return 0;
}
