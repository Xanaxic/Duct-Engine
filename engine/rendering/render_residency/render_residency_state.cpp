#include "engine/rendering/render_residency/render_residency_state.h"

namespace duct::render_residency {

auto ToString(State state) noexcept -> const char* {
    switch (state) {
    case State::Missing:
        return "Missing";
    case State::Requested:
        return "Requested";
    case State::Uploading:
        return "Uploading";
    case State::Resident:
        return "Resident";
    case State::EvictionRequested:
        return "EvictionRequested";
    case State::Retiring:
        return "Retiring";
    case State::Failed:
        return "Failed";
    case State::DeviceLost:
        return "DeviceLost";
    }
    return "Unknown";
}

} // namespace duct::render_residency
