#pragma once

#include "engine/rendering/render_core/residency_metrics.h"

#include "engine/rendering/render_core/object_mask.h"
#include "engine/rendering/scene_renderer/render_metrics.h"

#include <cstddef>
#include <cstdint>

namespace duct::render_pipeline_forward {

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
    render::ResidencyMetrics residency{};
};

} // namespace duct::render_pipeline_forward
