#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/rhi/rhi_device.h"

namespace duct::frame_graph {

// Device-read-only CPU planner. Consumes an immutable compile plan plus an RHI device (for
// GetPlaced*Requirements + MergePlacedRequirements) and an advisory budget input, and produces a
// PhysicalizationPlan describing backing blocks, byte-range placements and true overlap handoffs.
// Does NOT create any GPU resource — physical Texture/Buffer handles are
// materialized later by the pool-backed Physicalize step.
//
// Compile() must have succeeded before calling this. The plan's lifetime intervals must be
// post-cull (Compile recomputes them after culling).
[[nodiscard]] auto BuildPhysicalizationPlan(const CompilePlan& plan, rhi::Device& device,
                                            const TransientBudgetInput& budgetInput)
    -> Result<PhysicalizationPlan>;

} // namespace duct::frame_graph
