#pragma once

namespace duct::render_residency {

enum class State {
    Missing,
    Requested,
    Uploading,
    Resident,
    EvictionRequested,
    Retiring,
    Failed,
    DeviceLost,
};

[[nodiscard]] auto ToString(State state) noexcept -> const char*;

} // namespace duct::render_residency
