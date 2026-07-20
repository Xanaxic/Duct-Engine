#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/display.h"

#include <cstdint>
#include <span>
#include <vector>

namespace duct::platform::detail {

/// Backend-private normalized input used to validate SDL display data without a live display.
struct SdlDisplaySnapshotInput {
    std::uint32_t id = 0;
    std::int32_t boundsX = 0;
    std::int32_t boundsY = 0;
    std::int32_t boundsWidth = 0;
    std::int32_t boundsHeight = 0;
    std::int32_t usableX = 0;
    std::int32_t usableY = 0;
    std::int32_t usableWidth = 0;
    std::int32_t usableHeight = 0;
    float dpiScale = 0.0F;
};

[[nodiscard]] auto BuildSdlDisplaySnapshots(std::span<const SdlDisplaySnapshotInput> inputs,
                                            std::uint32_t primaryDisplayId)
    -> Result<std::vector<DisplaySnapshot>>;

/// Queries SDL on the caller thread and returns an owned, backend-neutral topology snapshot.
[[nodiscard]] auto QuerySdlDisplaySnapshots() -> Result<std::vector<DisplaySnapshot>>;

} // namespace duct::platform::detail
