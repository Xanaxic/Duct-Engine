#pragma once

#include "engine/core/error/error.h"
#include "engine/core/identity/asset_id.h"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace duct::render {

enum class OutputCompleteness : std::uint8_t { Complete, Incomplete, Failed, Loading };

// This-frame graph content, not GPU completion or persistent texture validity.
// Optional material texture slots use their declared defaults and are not missing content.
struct OutputContent {
    OutputCompleteness completeness = OutputCompleteness::Incomplete;
    std::size_t skippedObjectCount = 0;
    std::size_t drawnObjectCount = 0;
    std::optional<Error> failure{};
    core::AssetId fallbackEnvironment{}; // Default IBL bound by a shaded draw in this graph.
};

} // namespace duct::render
