#include "engine/rendering/render_residency/render_residency_state.h"

namespace duct::render_residency {

auto ToString(RenderResidencyState state) noexcept -> const char* {
    switch (state) {
    case RenderResidencyState::Missing:
        return "Missing";
    case RenderResidencyState::Requested:
        return "Requested";
    case RenderResidencyState::Uploading:
        return "Uploading";
    case RenderResidencyState::Resident:
        return "Resident";
    case RenderResidencyState::EvictionRequested:
        return "EvictionRequested";
    case RenderResidencyState::Retiring:
        return "Retiring";
    case RenderResidencyState::Failed:
        return "Failed";
    case RenderResidencyState::DeviceLost:
        return "DeviceLost";
    }
    return "Unknown";
}

} // namespace duct::render_residency
