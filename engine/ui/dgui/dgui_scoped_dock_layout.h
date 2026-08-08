#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <string>

namespace duct::dgui {

/// Host-local opaque docking state. The product may persist this value, but
/// only DGUI may inspect or synthesize nativePayload.
struct DguiScopedDockLayoutBlob {
    static constexpr std::uint32_t kSchemaVersion = 1;

    std::uint32_t schemaVersion = kSchemaVersion;
    std::string hostStableId;
    std::string nativePayload;

    auto operator==(const DguiScopedDockLayoutBlob&) const noexcept -> bool = default;
};

[[nodiscard]] auto ValidateDguiScopedDockLayoutBlob(const DguiScopedDockLayoutBlob& blob)
    -> Result<void>;

} // namespace duct::dgui
