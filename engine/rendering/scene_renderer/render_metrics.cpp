#include "render_metrics.h"

namespace duct::scene_renderer {

void RenderMetrics::Reset() noexcept {
    *this = {};
}

void RenderMetrics::CaptureMaterialCacheSnapshot(std::size_t cachedMaterialEntries,
                                                 std::size_t residentBytes) noexcept {
    materialEntryCount = cachedMaterialEntries;
    materialBindGroupCount = materialEntryCount;
    materialResidentBytes = residentBytes;
}

} // namespace duct::scene_renderer
