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

// Policy for one Physicalize call. Controls whether multi-member alias groups request physical
// aliasing and produce executable aliasing barriers.
struct PhysicalizePolicy {
    // When true, populated Physicalization.aliasHazards and the physicalize step will
    // request RHI placed resources with physicalAliasingEnabled=true for members of multi-member
    // alias groups. When false, all placed resources are created with physicalAliasingEnabled=false
    // and no alias hazards are recorded — execute will not emit aliasing barriers.
    bool enablePhysicalAliasing = false;
    // When true, preflight the complete plan and replace a retired cached slot before allocating a
    // changed topology or extent. The slot must already be reusable; active or submitted entries
    // still fail through the pool state machine.
    bool replaceIncompatibleCachedSlot = false;
    // When true, replacement and rollback transfer owned RHI resources to the pool's queued-release
    // list instead of destroying them inside Physicalize. The concrete pipeline must flush that
    // list after the enclosing RHI presentation batch has submitted or aborted.
    bool deferRhiResourceRelease = false;
    const char* debugNamePrefix = nullptr;
    bool trimUnusedCachedEntries = false;
};

// Result of Physicalize. Carries the physicalization the caller feeds into
// FrameGraph::Execute(device, cmdList, physicalization), plus diagnostic counts for tests and
// drivers. The pool slot this frame used is recorded so the product driver can drive retirement
// and abort against the right slot.
struct PhysicalizeResult {
    frame_graph::Physicalization physicalization;
    render::FrameSlot slot{};
    bool reusedAllFromPool = true; // false if any new AllocateBackingBlock/CreatePlaced* ran
    std::uint32_t newlyAllocatedBackingBlocks = 0;
    std::uint32_t newlyCreatedPlacedResources = 0;
};

// Bind an immutable PhysicalizationPlan to real RHI backing blocks and placed
// resources via the pool. On a pool hit (matching key + retired slot), the cached backing block
// and placed resources are reused and re-tracked in the GPU runtime ledger (no new RHI alloc).
// On a miss, the step calls MergePlacedRequirements (already done by the planner — we re-derive
// the merged requirement from the plan's alias group fields), AllocateBackingBlock, then
// CreatePlacedBuffer / CreatePlacedTexture per member, and TrackAllocation in the ledger. A caller
// that owns a dynamic graph may opt into preflight replacement of an incompatible retired slot;
// the default remains strict and requires an explicit ReleaseSlotResources call. A caller running
// inside an active RHI presentation batch must also defer RHI release and flush the pool's queued
// resources after that batch closes.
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
// The caller supplies the frame-in-flight slot already acquired for this frame. The pool must be
// subscribed to the lifecycle before reuse is expected.
[[nodiscard]] auto Physicalize(const frame_graph::CompilePlan& compilePlan,
                               const frame_graph::PhysicalizationPlan& plan,
                               TransientResourcePool& pool, rhi::Device& device,
                               ITransientLedgerSink& sink, render::FrameSlot slot,
                               rhi::GpuRetirementToken rollbackToken, PhysicalizePolicy policy,
                               frame_graph::TransientMemoryDiagnostics* diagnostics = nullptr)
    -> Result<PhysicalizeResult>;

} // namespace duct::render_transient_runtime
