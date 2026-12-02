#include "engine/rendering/render_transient_runtime/frame_graph_physicalize.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace duct::render_transient_runtime {

namespace {

using frame_graph::PhysicalBlockPlan;
using frame_graph::Physicalization;
using frame_graph::PhysicalizationPlan;
using frame_graph::PlacedResourceRequirement;
using frame_graph::ResourceHandle;
using frame_graph::ResourceKind;
using frame_graph::TransientPlacement;

struct LocalGroupTransaction {
    rhi::BackingBlockHandle backingBlock{};
    TransientBackingCharge backingCharge{};
    std::uint64_t capacity = 0;
    std::vector<TransientPlacedResource> placedResources;
    std::vector<TransientLedgerRecord> ledgerRecords;
};

constexpr auto kUnmatched = (std::numeric_limits<std::size_t>::max)();

struct BlockMatch {
    std::size_t entry = kUnmatched;
    bool exact = false;
};

struct PendingBlock {
    LocalGroupTransaction owned;
    std::vector<TransientPlacedResource> members;
    std::vector<frame_graph::TransientRangeOwner> previousOwners;
};

[[nodiscard]] auto FindAllocationForResource(const std::vector<TransientPlacement>& allocations,
                                             ResourceHandle handle) noexcept
    -> const TransientPlacement* {
    for (const auto& alloc : allocations) {
        if (alloc.resource == handle) {
            return &alloc;
        }
    }
    return nullptr;
}

[[nodiscard]] auto
FindRequirementForResource(const std::vector<PlacedResourceRequirement>& requirements,
                           ResourceHandle handle) noexcept -> const PlacedResourceRequirement* {
    for (const auto& requirement : requirements) {
        if (requirement.resource == handle) {
            return &requirement;
        }
    }
    return nullptr;
}

[[nodiscard]] auto FindFinalStateForResource(const frame_graph::CompilePlan& compilePlan,
                                             ResourceHandle resource)
    -> Result<rhi::ResourceState> {
    auto state = rhi::ResourceState::Undefined;
    if (const auto* record = frame_graph::FindResourceRecord(compilePlan, resource))
        state = record->initialState;
    for (const auto& barrier : compilePlan.barriers)
        if (barrier.resource == resource)
            state = barrier.dstState;
    if (state == rhi::ResourceState::Undefined) {
        return Result<rhi::ResourceState>::Err(ErrorCode::InvalidData,
                                               "Physicalize: transient resource " +
                                                   std::to_string(resource) +
                                                   " has no concrete final state",
                                               duct::ErrorSubsystem::Rendering);
    }
    return Result<rhi::ResourceState>::Ok(state);
}

[[nodiscard]] auto BuildPlanKey(const PhysicalBlockPlan& group, const PhysicalizationPlan& plan)
    -> Result<TransientPlanKey> {
    std::vector<ResourceHandle> members = group.members;
    std::sort(members.begin(), members.end());

    TransientPlanKey key;
    key.mergedBackingSize = group.capacity;
    key.mergedBackingAlignment = group.requirements.backingBlockAlignment;
    key.mergedCompatibilityKey = group.requirements.memoryCompatibilityMask;
    key.budgetClass = group.requirements.budgetClass;
    key.domain = group.requirements.domain;
    key.heapClass = group.requirements.heapClass;
    key.dedicated = group.requirements.requiresDedicatedAllocation;
    key.sharedScratchWorkspace = group.sharedScratchWorkspace;

    key.members.reserve(members.size());
    for (const auto memberHandle : members) {
        const auto* allocation = FindAllocationForResource(plan.placements, memberHandle);
        const auto* requirement =
            FindRequirementForResource(plan.placedResourceRequirements, memberHandle);
        if (allocation == nullptr || requirement == nullptr) {
            return Result<TransientPlanKey>::Err(
                ErrorCode::InvalidData,
                "Physicalize: group " + std::to_string(group.blockIndex) + " member " +
                    std::to_string(memberHandle) +
                    " is missing allocation or placed requirement data",
                duct::ErrorSubsystem::Rendering);
        }

        TransientPlanKey::MemberSignature signature{
            .kind = requirement->kind,
            .placedSize = requirement->requirements.requiredAllocationSize,
            .placedAlignment = requirement->requirements.requiredAllocationAlignment,
            .backingOffset = allocation->offset,
            .compatibilityKey = requirement->requirements.memoryCompatibilityMask,
        };
        if (requirement->kind == ResourceKind::TransientTexture) {
            signature.width = requirement->textureDesc.width;
            signature.height = requirement->textureDesc.height;
            signature.depth = requirement->textureDesc.depth;
            signature.mipLevels = requirement->textureDesc.mipLevels;
            signature.arrayLayers = requirement->textureDesc.arrayLayers;
            signature.dimension = requirement->textureDesc.dimension;
            signature.textureUsage = requirement->textureDesc.usage;
            signature.samples = requirement->textureDesc.samples;
            signature.format = requirement->textureDesc.format;
            signature.optimizedClearValue = requirement->textureDesc.optimizedClearValue;
        } else if (requirement->kind == ResourceKind::TransientBuffer ||
                   requirement->kind == ResourceKind::ScratchBuffer) {
            signature.bufferSize = requirement->bufferDesc.size;
            signature.bufferUsage = requirement->bufferDesc.usage;
            signature.memoryUsage = requirement->bufferDesc.memoryUsage;
        } else {
            return Result<TransientPlanKey>::Err(
                ErrorCode::InvalidData,
                "Physicalize: unsupported transient placed kind in plan key for resource " +
                    std::to_string(memberHandle),
                duct::ErrorSubsystem::Rendering);
        }
        key.members.push_back(signature);
    }
    key.aliasGroupMembers = std::move(members);
    return Result<TransientPlanKey>::Ok(std::move(key));
}

[[nodiscard]] auto MakeBackingBlockDesc(const PhysicalBlockPlan& group, const char* debugName)
    -> rhi::BackingBlockDesc {
    return rhi::BackingBlockDesc{
        .size = group.capacity,
        .alignment = group.requirements.backingBlockAlignment,
        .requiredResourceSize = group.requirements.requiredAllocationSize,
        .requiredResourceAlignment = group.requirements.requiredAllocationAlignment,
        .memoryTypeBits = group.requirements.memoryCompatibilityMask,
        .domain = group.requirements.domain,
        .allowedResourceKinds = group.requirements.allowedKinds,
        .mappingCoherency = group.requirements.mappingCoherency,
        .budgetClass = group.requirements.budgetClass,
        .debugName = group.sharedScratchWorkspace ? "ray_bake_scratch_workspace" : debugName,
        .heapClass = group.requirements.heapClass,
    };
}

[[nodiscard]] auto MakePlacedTextureDesc(const PlacedResourceRequirement& requirement,
                                         const TransientPlacement& allocation,
                                         rhi::BackingBlockHandle backingBlock,
                                         bool physicalAliasingEnabled) -> rhi::PlacedTextureDesc {
    auto texture = requirement.textureDesc;
    texture.debugName = requirement.debugName.c_str();
    return rhi::PlacedTextureDesc{
        .backingBlock = backingBlock,
        .offset = allocation.offset,
        .requiredAllocationSize = requirement.requirements.requiredAllocationSize,
        .requiredAllocationAlignment = requirement.requirements.requiredAllocationAlignment,
        .memoryTypeBits = requirement.requirements.memoryCompatibilityMask,
        .texture = texture,
        .initialState = rhi::ResourceState::Undefined,
        .initialization = static_cast<rhi::PlacedResourceInitialization>(allocation.initPolicy),
        .physicalAliasingEnabled = physicalAliasingEnabled && allocation.aliasesPhysicalMemory,
        .requiresDedicatedAllocation = requirement.requirements.requiresDedicatedAllocation,
    };
}

[[nodiscard]] auto MakePlacedBufferDesc(const PlacedResourceRequirement& requirement,
                                        const TransientPlacement& allocation,
                                        rhi::BackingBlockHandle backingBlock,
                                        bool physicalAliasingEnabled) -> rhi::PlacedBufferDesc {
    auto buffer = requirement.bufferDesc;
    buffer.debugName = requirement.debugName.c_str();
    return rhi::PlacedBufferDesc{
        .backingBlock = backingBlock,
        .offset = allocation.offset,
        .requiredAllocationSize = requirement.requirements.requiredAllocationSize,
        .requiredAllocationAlignment = requirement.requirements.requiredAllocationAlignment,
        .memoryTypeBits = requirement.requirements.memoryCompatibilityMask,
        .buffer = buffer,
        .initialState = rhi::ResourceState::Undefined,
        .initialization = static_cast<rhi::PlacedResourceInitialization>(allocation.initPolicy),
        .physicalAliasingEnabled = physicalAliasingEnabled && allocation.aliasesPhysicalMemory,
        .requiresDedicatedAllocation = requirement.requirements.requiresDedicatedAllocation,
    };
}

[[nodiscard]] auto MakeGpuAllocationDesc(const PhysicalBlockPlan& group,
                                         const PlacedResourceRequirement& requirement,
                                         const TransientPlacement& allocation,
                                         rhi::BackingBlockHandle backingBlock,
                                         const char* debugName) -> gpu_runtime::AllocationDesc {
    return gpu_runtime::AllocationDesc{
        .size = requirement.requirements.requiredAllocationSize,
        .alignment = requirement.requirements.requiredAllocationAlignment,
        .domain = rhi::GpuMemoryDomain::TransientFrame,
        .usage = gpu_runtime::AllocationUsage::TransientAliasable,
        .resourceKind = requirement.kind == ResourceKind::TransientTexture
                            ? gpu_runtime::AllocationResourceKind::PlacedTransientTexture
                            : gpu_runtime::AllocationResourceKind::PlacedTransientBuffer,
        .allocationStrategy = backingBlock.IsValid()
                                  ? gpu_runtime::AllocationStrategy::BackingBlockPlaced
                                  : gpu_runtime::AllocationStrategy::CommittedResource,
        .budgetClass = group.requirements.budgetClass,
        .backingBlock = backingBlock,
        .backingOffset = allocation.offset,
        .debugName = debugName,
    };
}

[[nodiscard]] auto ReleaseLedgerRecords(std::vector<TransientLedgerRecord>& records,
                                        ITransientLedgerSink& sink, rhi::GpuRetirementToken token)
    -> Result<void> {
    std::optional<Error> releaseError;
    for (auto& record : records) {
        if (!record.allocation.IsValid()) {
            continue;
        }
        auto release = sink.Release(record.allocation, token);
        if (release.IsErr()) {
            auto error = std::move(release).TakeError().WithContext(
                "Physicalize ledger release failed for resource " +
                std::to_string(record.resource));
            if (!releaseError.has_value()) {
                releaseError = std::move(error);
            } else {
                *releaseError = std::move(*releaseError).WithRelated(std::move(error));
            }
            continue;
        }
        record.allocation = {};
    }
    records.clear();
    if (releaseError.has_value()) {
        return Result<void>::Err(std::move(*releaseError));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ReleaseLocalGroup(LocalGroupTransaction& group, rhi::Device& device,
                                     ITransientLedgerSink& sink, rhi::GpuRetirementToken token)
    -> Result<void> {
    auto release = ReleaseLedgerRecords(group.ledgerRecords, sink, token);
    for (auto& placed : group.placedResources) {
        if (placed.kind == ResourceKind::TransientTexture && placed.texture.IsValid()) {
            device.DestroyTexture(placed.texture);
            if (!group.backingBlock.IsValid())
                sink.TrackAllocationRelease(placed.texture, group.backingCharge);
            placed.texture = {};
        } else if (placed.buffer.IsValid()) {
            device.DestroyBuffer(placed.buffer);
            if (!group.backingBlock.IsValid())
                sink.TrackAllocationRelease(placed.buffer, group.backingCharge);
            placed.buffer = {};
        }
    }
    group.placedResources.clear();
    if (group.backingBlock.IsValid()) {
        device.ReleaseBackingBlock(group.backingBlock);
        sink.TrackAllocationRelease(group.backingBlock, group.backingCharge);
        group.backingBlock = {};
    }
    group.backingCharge = {};
    return release;
}

void QueueLocalGroup(LocalGroupTransaction& group, TransientResourcePool& pool) {
    pool.QueueOwnedResourcesForRelease(group.backingBlock, std::move(group.placedResources),
                                       std::move(group.ledgerRecords), group.backingCharge,
                                       group.capacity);
    group.backingBlock = {};
    group.backingCharge = {};
    group.placedResources.clear();
    group.ledgerRecords.clear();
}

[[nodiscard]] auto FindFirstUsePassIndex(const frame_graph::CompilePlan& compilePlan,
                                         ResourceHandle resource) noexcept -> std::uint32_t {
    if (const auto* record = frame_graph::FindResourceRecord(compilePlan, resource))
        return record->lifetimeInterval.firstUsePassIndex;
    return frame_graph::kInvalidPassIndex;
}

[[nodiscard]] auto BuildAliasRef(const Physicalization& physicalization,
                                 ResourceHandle resource) noexcept -> rhi::AliasedResourceRef {
    rhi::AliasedResourceRef ref;
    auto texture = physicalization.textureHandles.find(resource);
    if (texture != physicalization.textureHandles.end()) {
        ref.kind = rhi::AliasedResourceKind::Texture;
        ref.texture = texture->second;
        return ref;
    }
    auto buffer = physicalization.bufferHandles.find(resource);
    if (buffer != physicalization.bufferHandles.end()) {
        ref.kind = rhi::AliasedResourceKind::Buffer;
        ref.buffer = buffer->second;
    }
    return ref;
}

[[nodiscard]] auto
AppendAliasBarriers(const frame_graph::CompilePlan& compilePlan, const PhysicalizationPlan& plan,
                    const PhysicalBlockPlan& group, rhi::BackingBlockHandle backingBlock,
                    Physicalization& physicalization,
                    std::span<const frame_graph::TransientRangeOwner> preceding) -> Result<void> {
    const auto emit = [&](ResourceHandle before, ResourceHandle after, std::uint64_t offset,
                          std::uint64_t size, std::uint32_t activation) -> Result<void> {
        const auto beforeRef = BuildAliasRef(physicalization, before);
        const auto afterRef = BuildAliasRef(physicalization, after);
        if ((before != frame_graph::kInvalidResourceHandle && !beforeRef.IsValid()) ||
            !afterRef.IsValid() || activation == frame_graph::kInvalidPassIndex)
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Physicalize: alias handoff needs a placed successor and a live activation pass",
                duct::ErrorSubsystem::Rendering);
        physicalization.aliasBarriers.push_back({group.blockIndex, backingBlock, offset, size,
                                                 beforeRef, afterRef, activation, after,
                                                 "activate overlapping transient placement"});
        return Result<void>::Ok();
    };
    for (const auto& handoff : plan.handoffs) {
        if (handoff.blockIndex != group.blockIndex)
            continue;
        for (const auto before : handoff.beforeResources)
            DUCT_TRY(emit(before, handoff.afterResource, handoff.overlapOffset, handoff.overlapSize,
                          handoff.activationPass));
    }
    // A retired slot retains its last submitted byte owners, not its last prepared graph.
    for (const auto& first : group.firstOwners) {
        for (const auto& last : preceding) {
            const auto begin = (std::max)(first.offset, last.offset);
            const auto end = (std::min)(first.offset + first.size, last.offset + last.size);
            if (begin < end && first.resource != last.resource)
                DUCT_TRY(emit(last.resource, first.resource, begin, end - begin,
                              FindFirstUsePassIndex(compilePlan, first.resource)));
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto KeptMember(const TransientSlotEntry& old, const TransientPlanKey& key,
                              ResourceHandle member) -> const TransientPlacedResource* {
    const auto& previousKey = *old.key;
    const auto oldId = std::ranges::lower_bound(previousKey.aliasGroupMembers, member);
    const auto nextId = std::ranges::lower_bound(key.aliasGroupMembers, member);
    if (oldId == previousKey.aliasGroupMembers.end() || *oldId != member ||
        nextId == key.aliasGroupMembers.end() || *nextId != member ||
        previousKey.members[oldId - previousKey.aliasGroupMembers.begin()] !=
            key.members[nextId - key.aliasGroupMembers.begin()])
        return nullptr;
    const auto found =
        std::ranges::find(old.placedResources, member, &TransientPlacedResource::resource);
    return found != old.placedResources.end() ? &*found : nullptr;
}

[[nodiscard]] bool BackingFits(const rhi::BackingBlockDesc& old, const PhysicalBlockPlan& block) {
    const auto& req = block.requirements;
    if (req.requiresDedicatedAllocation || old.size < block.capacity ||
        old.alignment < req.backingBlockAlignment || old.domain != req.domain ||
        old.budgetClass != req.budgetClass || old.mappingCoherency != req.mappingCoherency ||
        old.requiredResourceSize < req.requiredAllocationSize ||
        old.requiredResourceAlignment < req.requiredAllocationAlignment ||
        (old.allowedResourceKinds & req.allowedKinds) != req.allowedKinds)
        return false;
    if (old.heapClass == rhi::PlacedHeapClass::Mixed)
        return true;
    if (old.heapClass != req.heapClass)
        return false;
    if (old.heapClass == rhi::PlacedHeapClass::Unspecified)
        // The chosen Vulkan memory type is opaque here. Every type the old block could have
        // selected must also be admitted by the new plan.
        return (old.memoryTypeBits & req.memoryCompatibilityMask) == old.memoryTypeBits;
    return old.memoryTypeBits == req.memoryCompatibilityMask;
}

[[nodiscard]] bool RebindIsInitialized(const TransientSlotEntry& old,
                                       const PhysicalBlockPlan& block,
                                       const PhysicalizationPlan& plan,
                                       const TransientPlanKey& key) {
    for (const auto& first : block.firstOwners) {
        const auto* placement = FindAllocationForResource(plan.placements, first.resource);
        if (placement->initPolicy != frame_graph::TransientInitializationPolicy::Uninitialized)
            continue;
        const auto* retained = KeptMember(old, key, first.resource);
        for (const auto& previous : old.committedOwners) {
            if (first.offset < previous.offset + previous.size &&
                previous.offset < first.offset + first.size &&
                (!retained || previous.resource != first.resource))
                return false;
        }
    }
    return true;
}

} // namespace

static auto PhysicalizeFrameAllocations(
    const frame_graph::CompilePlan& compilePlan, const PhysicalizationPlan& plan,
    TransientResourcePool& pool, rhi::Device& device, ITransientLedgerSink& sink,
    render::FrameSlot slot, rhi::GpuRetirementToken rollbackToken, PhysicalizePolicy policy,
    frame_graph::TransientMemoryDiagnostics* diagnostics,
    const std::shared_ptr<const frame_graph::ScratchWorkspace>& scratchWorkspace)
    -> Result<PhysicalizeResult> {
    frame_graph::TransientMemoryDiagnostics localDiagnostics;
    auto& stats = diagnostics ? *diagnostics : localDiagnostics;
    stats = {.sampleRevision = policy.sampleRevision,
             .growthBudgetBytes = policy.growthBudgetBytes,
             .planCacheHitCount = stats.planCacheHitCount,
             .planRebuildCount = stats.planRebuildCount,
             .nativeRequirementQueryCount = stats.nativeRequirementQueryCount};
    stats.logicalRequirementBytes = plan.logicalBytes;
    stats.occupiedUnionBytes = plan.occupiedBytes;
    stats.plannedBlockCount = plan.blocks.size();
    stats.placedCount = plan.placements.size();
    stats.scratchRequestedBytes = plan.scratchRequestedBytes;

    PhysicalizeResult result;
    result.slot = slot;
    const bool empty = plan.blocks.empty() && plan.placements.empty();
    if (!policy.enablePhysicalAliasing && !plan.handoffs.empty()) {
        return Result<PhysicalizeResult>::Err(
            ErrorCode::InvalidData,
            "Physicalize cannot bind overlapping placements when physical aliasing is disabled",
            ErrorSubsystem::Rendering);
    }
    if (empty && !policy.trimUnusedCachedEntries)
        return Result<PhysicalizeResult>::Ok(std::move(result));
    if (!rollbackToken.IsValid()) {
        return Result<PhysicalizeResult>::Err(
            ErrorCode::InvalidData,
            "Physicalize requires a valid already-completed rollback GPU retirement token",
            ErrorSubsystem::Rendering);
    }

    pool.CollectRetiredSlot(slot, device);
    DUCT_TRY_ASSIGN(const auto retired, pool.RetiredEntries(slot));
    std::vector<TransientPlanKey> keys;
    keys.reserve(plan.blocks.size());
    for (const auto& block : plan.blocks) {
        DUCT_TRY_ASSIGN(auto key, BuildPlanKey(block, plan));
        keys.push_back(std::move(key));
        if (block.capacity > (std::numeric_limits<std::uint64_t>::max)() - stats.plannedBlockBytes)
            return Result<PhysicalizeResult>::Err(ErrorCode::InvalidData,
                                                  "Physicalize: backing byte count overflow",
                                                  ErrorSubsystem::Rendering);
        stats.plannedBlockBytes += block.capacity;
    }
    stats.requiredBackingBytes = stats.plannedBlockBytes;
    const bool matchBlocks = policy.reconcileCachedBlocks && pool.Policy().enableReuse;
    std::vector<BlockMatch> matches(keys.size());
    std::vector<bool> taken(retired.size(), false);
    // Reserve every exact match before considering repurposing a backing allocation.
    for (std::size_t i = 0; i < keys.size(); ++i) {
        if (!pool.Policy().enableReuse && !keys[i].sharedScratchWorkspace)
            continue;
        for (std::size_t j = 0; j < retired.size(); ++j) {
            if (!taken[j] && retired[j].key == keys[i]) {
                matches[i] = {.entry = j, .exact = true};
                taken[j] = true;
                break;
            }
        }
    }
    if (matchBlocks) {
        for (std::size_t i = 0; i < keys.size(); ++i) {
            if (matches[i].exact || keys[i].sharedScratchWorkspace)
                continue;
            std::size_t retainedChildren = 0;
            for (std::size_t j = 0; j < retired.size(); ++j) {
                const auto& old = retired[j];
                if (taken[j] || old.scratchWorkspace || !old.backingBlock.IsValid() ||
                    !BackingFits(old.backingDesc, plan.blocks[i]) ||
                    !RebindIsInitialized(old, plan.blocks[i], plan, keys[i]))
                    continue;
                const auto kept = static_cast<std::size_t>(
                    std::ranges::count_if(plan.blocks[i].members, [&](ResourceHandle member) {
                        return KeptMember(old, keys[i], member);
                    }));
                // Prefer the block already holding these children; smallest capacity only
                // breaks a tie. Otherwise a shrink can trade compatible shadow blocks.
                if (matches[i].entry == kUnmatched || kept > retainedChildren ||
                    (kept == retainedChildren &&
                     old.backingDesc.size < retired[matches[i].entry].backingDesc.size)) {
                    matches[i].entry = j;
                    retainedChildren = kept;
                }
            }
            if (matches[i].entry != kUnmatched)
                taken[matches[i].entry] = true;
        }
    }
    for (std::size_t i = 0; i < retired.size(); ++i)
        if (retired[i].scratchWorkspace && !taken[i])
            return Result<PhysicalizeResult>::Err(ErrorCode::InvalidState,
                                                  "Bake scratch workspace layout changed",
                                                  ErrorSubsystem::Rendering);
    for (std::size_t i = 0; i < keys.size(); ++i) {
        if (matches[i].entry == kUnmatched)
            continue;
        const auto& hit = retired[matches[i].entry];
        stats.reusedBackingBytes += plan.blocks[i].capacity;
        stats.reusedBlockBytes +=
            hit.backingBlock.IsValid() ? hit.backingDesc.size : hit.key->mergedBackingSize;
    }
    const auto fresh = stats.plannedBlockBytes - stats.reusedBackingBytes;
    if (stats.growthBudgetBytes && fresh > *stats.growthBudgetBytes) {
        return Result<PhysicalizeResult>::Err(
            ErrorCode::OutOfGPUMemory,
            "transient growth budget exceeded: slot=" + std::to_string(slot.value) +
                " requiredTotal=" + std::to_string(stats.plannedBlockBytes) + " reusable=" +
                std::to_string(stats.reusedBackingBytes) + " fresh=" + std::to_string(fresh) +
                " headroom=" + std::to_string(*stats.growthBudgetBytes) +
                " sampleRevision=" + std::to_string(stats.sampleRevision),
            ErrorSubsystem::Rendering);
    }
    if (!policy.reconcileCachedBlocks && !keys.empty() && !retired.empty() &&
        std::ranges::none_of(taken, [](bool used) { return used; })) {
        return Result<PhysicalizeResult>::Err(
            ErrorCode::InvalidData,
            "Physicalize: incompatible cached entries; release them before replacing the layout",
            ErrorSubsystem::Rendering);
    }

    result.physicalization.aliasBarriers.reserve(plan.handoffs.size());
    result.physicalization.initialStates.reserve(plan.placements.size());
    std::vector<PendingBlock> pending(keys.size());
    const auto charge = [&](LocalGroupTransaction& local, std::uint64_t capacity) {
        local.capacity = capacity;
        stats.freshBlockBytes += capacity;
        stats.newBackingBytes = stats.freshBlockBytes;
        if (stats.growthBudgetBytes) {
            local.backingCharge = {stats.sampleRevision, capacity};
            sink.ChargeBacking(local.backingCharge);
        }
    };
    const auto prepare = [&]() -> Result<void> {
        for (std::size_t i = 0; i < keys.size(); ++i) {
            const auto& block = plan.blocks[i];
            const auto match = matches[i];
            const auto* old = match.entry == kUnmatched ? nullptr : &retired[match.entry];
            auto& destination = pending[i];
            auto& local = destination.owned;
            auto backing = old ? old->backingBlock : rhi::BackingBlockHandle{};
            if (!old && !block.requirements.requiresDedicatedAllocation) {
                DUCT_TRY_ASSIGN(local.backingBlock,
                                device.AllocateBackingBlock(
                                    MakeBackingBlockDesc(block, policy.debugNamePrefix)));
                backing = local.backingBlock;
                charge(local, block.capacity);
                if (block.sharedScratchWorkspace)
                    stats.scratchPeakPhysicalGrowthBytes = block.capacity;
                ++result.newlyAllocatedBackingBlocks;
            }
            result.reusedAllFromPool = result.reusedAllFromPool && match.exact;
            for (const auto member : block.members) {
                const auto* placement = FindAllocationForResource(plan.placements, member);
                const auto* requirement =
                    FindRequirementForResource(plan.placedResourceRequirements, member);
                if (!placement || !requirement)
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Physicalize: missing member placement or requirement",
                                             ErrorSubsystem::Rendering);
                const auto* kept = old ? KeptMember(*old, keys[i], member) : nullptr;
                TransientPlacedResource placed{.resource = member, .kind = requirement->kind};
                if (kept)
                    placed = *kept;
                DUCT_TRY_ASSIGN(placed.pendingState,
                                FindFinalStateForResource(compilePlan, member));
                if (!kept) {
                    if (requirement->kind == ResourceKind::TransientTexture) {
                        DUCT_TRY_ASSIGN(
                            placed.texture,
                            device.CreatePlacedTexture(MakePlacedTextureDesc(
                                *requirement, *placement, backing, policy.enablePhysicalAliasing)));
                    } else {
                        DUCT_TRY_ASSIGN(
                            placed.buffer,
                            device.CreatePlacedBuffer(MakePlacedBufferDesc(
                                *requirement, *placement, backing, policy.enablePhysicalAliasing)));
                    }
                    if (block.requirements.requiresDedicatedAllocation)
                        charge(local, block.capacity);
                    local.placedResources.push_back(placed);
                    ++result.newlyCreatedPlacedResources;
                }
                const auto* name = policy.debugNamePrefix ? policy.debugNamePrefix
                                                          : requirement->debugName.c_str();
                DUCT_TRY_ASSIGN(const auto record,
                                sink.Track(MakeGpuAllocationDesc(block, *requirement, *placement,
                                                                 backing, name)));
                local.ledgerRecords.push_back({member, record});
                destination.members.push_back(placed);
                if (placed.kind == ResourceKind::TransientTexture)
                    result.physicalization.textureHandles.emplace(member, placed.texture);
                else
                    result.physicalization.bufferHandles.emplace(member, placed.buffer);
                result.physicalization.initialStates.emplace(member, placed.committedState);
            }
            if (old) {
                destination.previousOwners = old->committedOwners;
                if (!match.exact) {
                    for (auto& previous : destination.previousOwners) {
                        if (!KeptMember(*old, keys[i], previous.resource))
                            previous.resource = frame_graph::kInvalidResourceHandle;
                    }
                }
            }
            DUCT_TRY(AppendAliasBarriers(compilePlan, plan, block, backing, result.physicalization,
                                         destination.previousOwners));
        }
        return Result<void>::Ok();
    };
    bool adopted = false;
    const auto rollback = [&](Error error) -> Result<PhysicalizeResult> {
        for (auto& staged : pending) {
            auto& local = staged.owned;
            if (local.placedResources.empty() && local.ledgerRecords.empty() &&
                !local.backingBlock.IsValid())
                continue;
            if (policy.deferRhiResourceRelease) {
                QueueLocalGroup(local, pool);
            } else if (auto released = ReleaseLocalGroup(local, device, sink, rollbackToken);
                       released.IsErr()) {
                error = std::move(error).WithRelated(std::move(released).TakeError());
            }
        }
        if (adopted) {
            auto aborted = policy.deferRhiResourceRelease
                               ? pool.QueueAbortSlotResourcesForRelease(slot, sink, rollbackToken)
                               : pool.AbortSlotResources(slot, device, sink, rollbackToken);
            if (aborted.IsErr())
                error = std::move(error).WithRelated(std::move(aborted).TakeError());
        }
        stats.retiringBlockBytes = pool.QueuedBackingBytes();
        return duct::PropagateError(std::move(error), "Physicalize backing transaction");
    };

    if (auto prepared = prepare(); prepared.IsErr())
        return rollback(std::move(prepared).TakeError());

    // Do not detach an old child or transfer backing ownership until every new child exists.
    for (std::size_t i = 0; i < keys.size(); ++i) {
        auto& staged = pending[i];
        auto& local = staged.owned;
        const auto& block = plan.blocks[i];
        if (matches[i].exact) {
            std::vector<TransientResourceFinalState> finalStates;
            finalStates.reserve(staged.members.size());
            for (const auto& member : staged.members)
                finalStates.push_back({member.resource, member.pendingState});
            auto reused = pool.MarkReused(slot, std::move(keys[i]), std::move(local.ledgerRecords),
                                          std::move(finalStates), block.lastOwners);
            if (reused.IsErr())
                return rollback(std::move(reused).TakeError());
        } else if (matches[i].entry != kUnmatched) {
            pool.Rebind(slot, matches[i].entry, std::move(keys[i]), std::move(staged.members),
                        std::move(local.ledgerRecords), std::move(staged.previousOwners),
                        block.lastOwners);
        } else {
            auto stored =
                pool.Store(slot, std::move(keys[i]), local.backingBlock, std::move(staged.members),
                           local.ledgerRecords, local.backingCharge, block.lastOwners,
                           MakeBackingBlockDesc(block, nullptr),
                           block.sharedScratchWorkspace ? scratchWorkspace : nullptr);
            if (stored.IsErr())
                return rollback(std::move(stored).TakeError());
        }
        local = {};
        adopted = true;
    }
    if (policy.reconcileCachedBlocks || policy.trimUnusedCachedEntries) {
        auto queued = pool.QueueUnusedCachedResources(slot, {});
        if (queued.IsErr())
            return rollback(std::move(queued).TakeError());
        if (policy.trimUnusedCachedEntries)
            stats.trimmedCachedBytes = queued.Unwrap();
    }
    std::ranges::sort(result.physicalization.aliasBarriers, {},
                      &frame_graph::AliasBarrier::afterPassIndex);
    stats.aliasHandoffCount = result.physicalization.aliasBarriers.size();
    stats.retiringBlockBytes = pool.QueuedBackingBytes();
    if (!policy.deferRhiResourceRelease && pool.HasQueuedResources()) {
        auto released = pool.ReleaseQueuedResources(device, sink, rollbackToken);
        if (released.IsErr())
            return rollback(std::move(released).TakeError());
    }
    return Result<PhysicalizeResult>::Ok(std::move(result));
}

auto Physicalize(const frame_graph::CompilePlan& compilePlan, const PhysicalizationPlan& plan,
                 TransientResourcePool& pool, rhi::Device& device, ITransientLedgerSink& sink,
                 render::FrameSlot slot, rhi::GpuRetirementToken rollbackToken,
                 PhysicalizePolicy policy, frame_graph::TransientMemoryDiagnostics* diagnostics)
    -> Result<PhysicalizeResult> {
    std::shared_ptr<const frame_graph::ScratchWorkspace> workspace;
    const auto resource = plan.sharedScratchResource;
    if (resource != frame_graph::kInvalidResourceHandle) {
        if (const auto* record = frame_graph::FindResourceRecord(compilePlan, resource))
            workspace = record->scratchWorkspace.lock();
        if (!workspace)
            return Result<PhysicalizeResult>::Err(ErrorCode::InvalidState,
                                                  "Bake scratch workspace lease expired",
                                                  ErrorSubsystem::Rendering);
        DUCT_TRY(pool.BorrowScratchWorkspace(slot, workspace, resource, device));
    }
    auto result = PhysicalizeFrameAllocations(compilePlan, plan, pool, device, sink, slot,
                                              rollbackToken, policy, diagnostics, workspace);
    if (result.IsErr() && workspace)
        pool.ReturnScratchWorkspace(slot);
    return result;
}

} // namespace duct::render_transient_runtime
