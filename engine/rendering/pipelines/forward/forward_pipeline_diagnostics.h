#pragma once

#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/pipelines/forward/local_shadow_atlas.h"
#include "engine/rendering/render_core/material_color_metrics.h"
#include "engine/rendering/render_core/residency_metrics.h"

#include "engine/rendering/render_core/object_mask.h"
#include "engine/rendering/scene_renderer/render_metrics.h"

#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_indirect_lighting.h"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace duct::render_pipeline_forward {

struct LocalShadowWorldDiagnostics {
    render::WorldId world{};
    LocalShadowStatistics stats;
};

struct PipelineFrameDiagnostics {
    std::vector<LocalShadowWorldDiagnostics> localShadows;
    std::vector<render::ReflectionProbeViewDiagnostics> reflectionProbes;
    // Only set after the complete-preview upload failed and its rollback succeeded.
    bool lightingPreviewUploadFailed = false;
    bool reflectionShadowBudgetExceeded = false;
    std::size_t allowedNoEnvironmentUseCount = 0;
    scene_renderer::RenderMetrics extraction{};
    std::size_t fallbackTextureUseCount = 0;
    std::size_t hardGpuErrorCount = 0;
    std::size_t materialResidentBytes = 0;
    render::MaterialBindingCounts materialBindings;
    std::size_t preparedGeometryCount = 0;
    render::ObjectMaskFrameDiagnostics objectMask{};
    render::ResidencyMetrics residency{};
    std::optional<frame_graph::TransientMemoryDiagnostics> transientMemory;
    render::MaterialColorFrame submittedColorMaterials;
    render::MaterialColorFrame canceledColorMaterials;
};

} // namespace duct::render_pipeline_forward
