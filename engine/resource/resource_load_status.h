#pragma once

#include "engine/core/error/error.h"
#include "engine/core/identity/asset_id.h"

#include <cstdint>
#include <optional>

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
    std::optional<duct::Error> error;
};

} // namespace duct::resource
