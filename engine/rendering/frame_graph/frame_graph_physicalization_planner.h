#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <array>
#include <functional>
#include <vector>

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

// Forward owns the last physical layout, not its frame's retirement or budget decision.
// Returned references live until the next different layout is requested.
class PhysicalizationLayoutCache {
  public:
    [[nodiscard]] auto Resolve(const CompilePlan& compile, rhi::Device& device,
                               std::uint64_t deviceGeneration, TransientMemoryDiagnostics& stats)
        -> Result<std::reference_wrapper<const PhysicalizationPlan>>;

  private:
    struct BatchOrder {
        rhi::GpuQueueClass queue;
        std::array<std::uint32_t, rhi::kGpuQueueCount> precedesThrough;
    };
    const rhi::Device* device_ = nullptr;
    std::uint64_t generation_ = 0;
    PhysicalizationPlan layout_;
    std::vector<BatchOrder> batches_;
    std::vector<std::uint32_t> passBatches_;
    std::vector<std::array<ResourceLifetimeInterval, rhi::kGpuQueueCount>> ranges_;
};

} // namespace duct::frame_graph
