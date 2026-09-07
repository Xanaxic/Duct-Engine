#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace duct::render {

struct RenderPipelineId {
    std::string value;
};

struct RenderOutputId {
    std::string value;
};

struct RenderSurfaceId {
    std::string value;
};

struct RenderViewportId {
    std::string value;
};

struct RenderRegistryEntryId {
    std::string value;
};

struct RenderFrameSerial {
    std::uint64_t value = 0;
};

struct RenderFrameSlot {
    std::uint32_t value = 0;
};

struct RenderFrameResourceIdentity {
    RenderFrameSerial serial{};
    RenderFrameSlot slot{};
    RenderOutputId outputId;
};

[[nodiscard]] inline auto IsValid(RenderPipelineId id) noexcept -> bool {
    return !id.value.empty();
}

[[nodiscard]] inline auto IsValid(const RenderOutputId& id) noexcept -> bool {
    return !id.value.empty();
}

[[nodiscard]] inline auto IsValid(const RenderSurfaceId& id) noexcept -> bool {
    return !id.value.empty();
}

[[nodiscard]] inline auto IsValid(const RenderViewportId& id) noexcept -> bool {
    return !id.value.empty();
}

[[nodiscard]] inline auto IsValid(const RenderRegistryEntryId& id) noexcept -> bool {
    return !id.value.empty();
}

[[nodiscard]] inline auto operator==(const RenderPipelineId& lhs,
                                     const RenderPipelineId& rhs) noexcept -> bool {
    return lhs.value == rhs.value;
}

[[nodiscard]] inline auto operator==(const RenderOutputId& lhs, const RenderOutputId& rhs) noexcept
    -> bool {
    return lhs.value == rhs.value;
}

[[nodiscard]] inline auto operator==(const RenderRegistryEntryId& lhs,
                                     const RenderRegistryEntryId& rhs) noexcept -> bool {
    return lhs.value == rhs.value;
}

[[nodiscard]] inline auto operator==(const RenderFrameSerial& lhs,
                                     const RenderFrameSerial& rhs) noexcept -> bool {
    return lhs.value == rhs.value;
}

[[nodiscard]] inline auto operator!=(const RenderFrameSerial& lhs,
                                     const RenderFrameSerial& rhs) noexcept -> bool {
    return lhs.value != rhs.value;
}

[[nodiscard]] inline auto MakeInvalidDataError(std::string message) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData, std::move(message),
                             duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] inline auto MakeDeviceLostError(std::string message) -> Result<void> {
    return Result<void>::Err(ErrorCode::DeviceLost, std::move(message),
                             duct::ErrorSubsystem::Rendering);
}

} // namespace duct::render
