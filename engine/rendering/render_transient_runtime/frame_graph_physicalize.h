#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_transient_runtime/gpu_runtime_ledger_sink.h"
#include "engine/rendering/render_transient_runtime/transient_resource_pool.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"

#include <cstdint>

namespace duct::render_transient_runtime {

// Policy for one Physicalize call. The physicalize step is mandatory before Execute can resolve
// transient handles; this policy controls how alias barriers and initialization are handled this
// frame. Batch 4 fills initialization enforcement; Batch 3 ships the conservative defaults.
struct PhysicalizePolicy {
    // When true, populated FrameGraphPhysicalization.aliasHazards and the physicalize step will
    // request RHI placed resources with physicalAliasingEnabled=true for members of multi-member
    // alias groups. When false, all placed resources are created with physicalAliasingEnabled=false
    // and no alias hazards are recorded — execute will not emit aliasing barriers.
    bool enablePhysicalAliasing = false;
    const char* debugNamePrefix = nullptr;
};

// Result of Physicalize. Carries the physicalization the caller feeds into
// FrameGraph::Execute(device, cmdList, physicalization), plus diagnostic counts for tests and
// drivers. The pool slot this frame used is recorded so the product driver can drive retirement
// and abort against the right slot.
struct PhysicalizeResult {
    frame_graph::FrameGraphPhysicalization physicalization;
    render::RenderFrameSlot slot{};
    bool reusedAllFromPool = true; // false if any new AllocateBackingBlock/CreatePlaced* ran
    std::uint32_t newlyAllocatedBackingBlocks = 0;
    std::uint32_t newlyCreatedPlacedResources = 0;
    std::vector<std::string> diagnostics;
};

// Bind an immutable FrameGraphPhysicalizationPlan to real RHI backing blocks and placed
// resources via the pool. On a pool hit (matching key + retired slot), the cached backing block
// and placed resources are reused and re-tracked in the GPU runtime ledger (no new RHI alloc).
// On a miss, the step calls MergePlacedRequirements (already done by the planner — we re-derive
// the merged requirement from the plan's alias group fields), AllocateBackingBlock, then
// CreatePlacedBuffer / CreatePlacedTexture per member, and TrackAllocation in the ledger.
//
// `compilePlan` is the FrameGraph's compiled plan (the same one BuildPhysicalizationPlan
// consumed). It is used to look up each after-resource's first-use pass index for alias barrier
// scheduling and to resolve backing-block dimensions from the alias group. It must be the same
// plan that produced `plan`.
//
// On any per-group failure, the step rolls back ONLY the resources it created this call
// (newly-allocated backing blocks, newly-created placed resources, newly-tracked ledger
// records). Reused pool slot entries are left untouched (they were not created this call).
// `rollbackToken` must be a valid already-completed GPU retirement token for never-submitted
// physicalization work. Physicalize never invents an empty token internally.
//
// `slot` is the frame-in-flight slot the product driver has acquired for this frame. The pool
// must already be subscribed to the lifecycle (Batch 5 wires this in the product driver).
[[nodiscard]] auto Physicalize(const frame_graph::FrameGraphCompilePlan& compilePlan,
                               const frame_graph::FrameGraphPhysicalizationPlan& plan,
                               TransientResourcePool& pool, rhi::RHIDevice& device,
                               ITransientLedgerSink& sink, render::RenderFrameSlot slot,
                               rhi::GpuRetirementToken rollbackToken, PhysicalizePolicy policy)
    -> Result<PhysicalizeResult>;

} // namespace duct::render_transient_runtime
