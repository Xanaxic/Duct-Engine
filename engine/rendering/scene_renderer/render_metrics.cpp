#include "render_metrics.h"

namespace duct::scene_renderer {

void RenderMetrics::Reset() noexcept {
    *this = {};
}

void RenderMetrics::CaptureMaterialCacheSnapshot(std::size_t cachedMaterialEntries,
                                                 bool fallbackMaterialReady,
                                                 std::size_t residentBytes) noexcept {
    materialEntryCount = cachedMaterialEntries + (fallbackMaterialReady ? 1U : 0U);
    materialDescriptorSetCount = materialEntryCount;
    materialResidentBytes = residentBytes;
}

} // namespace duct::scene_renderer
