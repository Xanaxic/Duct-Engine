#pragma once

namespace duct::render_residency {

enum class RenderResidencyState {
    Missing,
    Requested,
    Uploading,
    Resident,
    EvictionRequested,
    Retiring,
    Failed,
    DeviceLost,
};

[[nodiscard]] auto ToString(RenderResidencyState state) noexcept -> const char*;

} // namespace duct::render_residency
