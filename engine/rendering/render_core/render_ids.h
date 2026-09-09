#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace duct::render {

struct PipelineId {
    std::string value;
};

struct OutputId {
    std::string value;
};

struct SurfaceId {
    std::string value;
};

struct ViewportId {
    std::string value;
};

struct RegistryEntryId {
    std::string value;
};

struct FrameSerial {
    std::uint64_t value = 0;
};

struct FrameSlot {
    std::uint32_t value = 0;
};

struct FrameResourceIdentity {
    FrameSerial serial{};
    FrameSlot slot{};
    OutputId outputId;
};

[[nodiscard]] inline auto IsValid(PipelineId id) noexcept -> bool {
    return !id.value.empty();
}

[[nodiscard]] inline auto IsValid(const OutputId& id) noexcept -> bool {
    return !id.value.empty();
}

[[nodiscard]] inline auto IsValid(const SurfaceId& id) noexcept -> bool {
    return !id.value.empty();
}

[[nodiscard]] inline auto IsValid(const ViewportId& id) noexcept -> bool {
    return !id.value.empty();
}

[[nodiscard]] inline auto IsValid(const RegistryEntryId& id) noexcept -> bool {
    return !id.value.empty();
}

[[nodiscard]] inline auto operator==(const PipelineId& lhs,
                                     const PipelineId& rhs) noexcept -> bool {
    return lhs.value == rhs.value;
}

[[nodiscard]] inline auto operator==(const OutputId& lhs, const OutputId& rhs) noexcept
    -> bool {
    return lhs.value == rhs.value;
}

[[nodiscard]] inline auto operator==(const RegistryEntryId& lhs,
                                     const RegistryEntryId& rhs) noexcept -> bool {
    return lhs.value == rhs.value;
}

[[nodiscard]] inline auto operator==(const FrameSerial& lhs,
                                     const FrameSerial& rhs) noexcept -> bool {
    return lhs.value == rhs.value;
}

[[nodiscard]] inline auto operator!=(const FrameSerial& lhs,
                                     const FrameSerial& rhs) noexcept -> bool {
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
