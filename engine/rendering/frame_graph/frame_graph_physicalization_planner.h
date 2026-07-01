#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/rhi/rhi_device.h"

namespace duct::frame_graph {

// Device-read-only CPU planner. Consumes an immutable compile plan plus an RHI device (for
// GetPlaced*Requirements + MergePlacedRequirements) and an advisory budget input, and produces a
// FrameGraphPhysicalizationPlan describing alias groups, per-resource backing layout and
// aliasing-barrier hazards. Does NOT create any GPU resource — physical Texture/Buffer handles are
// materialized later by the pool-backed Physicalize step.
//
// Compile() must have succeeded before calling this. The plan's lifetime intervals must be
// post-cull (Compile recomputes them after culling).
[[nodiscard]] auto BuildPhysicalizationPlan(const FrameGraphCompilePlan& plan,
                                            rhi::RHIDevice& device,
                                            const FrameGraphTransientBudgetInput& budgetInput)
    -> Result<FrameGraphPhysicalizationPlan>;

} // namespace duct::frame_graph
