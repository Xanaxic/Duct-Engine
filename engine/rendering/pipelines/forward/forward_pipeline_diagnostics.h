#pragma once

#include "engine/rendering/render_core/object_mask.h"
#include "engine/rendering/scene_renderer/render_metrics.h"

#include <cstddef>
#include <cstdint>

namespace duct::render_pipeline_forward {

// Observational subset of render_residency::Metrics for frame diagnostics: the
// frame clock plus resident, upload and cumulative eviction counters.
// render_residency::Metrics stays authoritative for the full field set. Plain
// counters keep this header free of the residency manager include, and the copy
// never carries residency records or handles.
struct ResidencyDiagnostics {
    std::uint32_t residentMeshCount = 0;
    std::uint32_t residentTextureCount = 0;
    std::uint32_t residentMaterialCount = 0;
    std::uint32_t residentEnvironmentCount = 0;
    std::uint64_t residentMeshBytes = 0;
    std::uint64_t residentTextureBytes = 0;
    std::uint64_t residentMaterialBytes = 0;
    std::uint64_t residentEnvironmentBytes = 0;
    std::uint64_t residentBytes = 0;
    std::uint64_t uploadBytes = 0;
    std::uint32_t failedRequests = 0;
    std::uint32_t evictionRequests = 0;
    std::uint32_t deviceLostInvalidationCount = 0;
    std::uint64_t appliedFrameIndex = 0;
    std::uint64_t evictionsPerformed = 0;
    std::uint64_t evictedBytes = 0;
};

struct PipelineFrameDiagnostics {
    std::size_t allowedNoEnvironmentUseCount = 0;
    scene_renderer::RenderMetrics extraction{};
    std::size_t fallbackTextureUseCount = 0;
    std::size_t hardGpuErrorCount = 0;
    std::size_t materialEntryCount = 0;
    std::size_t materialBindGroupCount = 0;
    std::size_t materialResidentBytes = 0;
    std::size_t preparedGeometryCount = 0;
    render::ObjectMaskFrameDiagnostics objectMask{};
    ResidencyDiagnostics residency{};
};

} // namespace duct::render_pipeline_forward
