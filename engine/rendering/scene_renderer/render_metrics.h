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
    std::size_t skippedInvalidResourceCount = 0;
    std::size_t skippedMissingResourceCount = 0;
    std::size_t generatedRenderItemCount = 0;
    std::size_t conversionErrorCount = 0;
    std::size_t hardResourceErrorCount = 0;

    void Reset() noexcept;
};

} // namespace duct::scene_renderer
