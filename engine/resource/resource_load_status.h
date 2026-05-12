#pragma once

#include "engine/core/identity/asset_id.h"
#include "engine/core/error/error_code.h"

#include <cstdint>
#include <optional>
#include <string>

namespace duct::resource {

enum class ResourceLoadState : std::uint8_t {
    Pending,
    LoadingCpu,
    WaitingForGpuUpload,
    Ready,
    Failed,
    Cancelled,
};

struct ResourceLoadTicket {
    std::uint64_t id = 0;
};

struct ResourceLoadProgress {
    ResourceLoadState state = ResourceLoadState::Pending;
    duct::core::AssetId assetId{};
    float progress01 = 0.0f;
    std::optional<duct::ErrorCode> error;
    std::string message;
};

} // namespace duct::resource
