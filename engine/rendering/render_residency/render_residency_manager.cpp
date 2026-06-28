#include "engine/rendering/render_residency/render_residency_manager.h"

namespace duct::render_residency {

auto RenderResidencyManager::Metrics() const noexcept -> const RenderResidencyMetrics& {
    return metrics_;
}

} // namespace duct::render_residency
