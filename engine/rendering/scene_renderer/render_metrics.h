#pragma once

#include <cstddef>

namespace duct::scene_renderer {

struct RenderMetrics {
    bool hasActiveCamera = false;
    std::size_t matchedEntityCount = 0;
    std::size_t hiddenEntityCount = 0;
    std::size_t visibleEntityCount = 0;
    std::size_t culledEntityCount = 0;
    std::size_t skippedNullMeshCount = 0;
    std::size_t skippedMissingMeshCount = 0;
    std::size_t skippedZeroIndexSubmeshCount = 0;
    std::size_t skippedInvalidResourceCount = 0;
    std::size_t skippedMissingResourceCount = 0;
    std::size_t generatedRenderItemCount = 0;
    std::size_t generatedDrawCommandCount = 0;
    std::size_t migrationDrawCommandCount = 0;
    std::size_t conversionErrorCount = 0;
    std::size_t fallbackMaterialUseCount = 0;
    std::size_t missingMaterialFallbackCount = 0;
    std::size_t fallbackTextureUseCount = 0;
    std::size_t hardResourceErrorCount = 0;
    std::size_t hardGpuErrorCount = 0;
    std::size_t materialEntryCount = 0;
    std::size_t materialBindGroupCount = 0;
    std::size_t materialResidentBytes = 0;

    void Reset() noexcept;
    void CaptureMaterialCacheSnapshot(std::size_t cachedMaterialEntries, bool fallbackMaterialReady,
                                      std::size_t residentBytes) noexcept;
};

} // namespace duct::scene_renderer
