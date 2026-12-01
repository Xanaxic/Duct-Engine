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
    std::vector<TransientPlacedResource> placedResources;
    std::vector<TransientLedgerRecord> ledgerRecords;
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
    for (const auto& record : compilePlan.resources) {
        if (record.handle == resource) {
            state = record.initialState;
            break;
        }
    }
    for (const auto& barrier : compilePlan.barriers) {
        if (barrier.resource == resource) {
            state = barrier.dstState;
        }
    }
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
    key.aliasGroupMembers = members;
    key.mergedBackingSize = group.capacity;
    key.mergedBackingAlignment = group.requirements.backingBlockAlignment;
    key.mergedCompatibilityKey = group.requirements.memoryCompatibilityMask;
    key.budgetClass = group.requirements.budgetClass;
    key.domain = group.requirements.domain;
    key.heapClass = group.requirements.heapClass;
    key.dedicated = group.requirements.requiresDedicatedAllocation;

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
        } else if (requirement->kind == ResourceKind::TransientBuffer) {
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
        .debugName = debugName,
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
            placed.texture = {};
        } else if (placed.kind == ResourceKind::TransientBuffer && placed.buffer.IsValid()) {
            device.DestroyBuffer(placed.buffer);
            placed.buffer = {};
        }
    }
    group.placedResources.clear();
    if (group.backingBlock.IsValid()) {
        device.ReleaseBackingBlock(group.backingBlock);
        sink.TrackBackingRelease(group.backingBlock, group.backingCharge);
        group.backingBlock = {};
        group.backingCharge = {};
    }
    return release;
}

void QueueLocalGroup(LocalGroupTransaction& group, TransientResourcePool& pool) {
    pool.QueueOwnedResourcesForRelease(group.backingBlock, std::move(group.placedResources),
                                       std::move(group.ledgerRecords), group.backingCharge);
    group.backingBlock = {};
    group.backingCharge = {};
    group.placedResources.clear();
    group.ledgerRecords.clear();
}

[[nodiscard]] auto FindFirstUsePassIndex(const frame_graph::CompilePlan& compilePlan,
                                         ResourceHandle resource) noexcept -> std::uint32_t {
    for (const auto passIndex : compilePlan.execution.passes) {
        if (passIndex >= compilePlan.passes.size()) {
            continue;
        }
        const auto& pass = compilePlan.passes[passIndex];
        for (const auto& use : pass.uses) {
            if (use.resource == resource) {
                return pass.passIndex;
            }
        }
    }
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
        if (!beforeRef.IsValid() || !afterRef.IsValid() ||
            activation == frame_graph::kInvalidPassIndex)
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Physicalize: alias handoff needs two placed resources and a live activation pass",
                duct::ErrorSubsystem::Rendering);
        physicalization.aliasHazards.push_back(
            {group.blockIndex, before, after, "overlapping transient byte range"});
        physicalization.aliasBarriers.push_back({group.blockIndex, backingBlock, offset, size,
                                                 beforeRef, afterRef, activation,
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

} // namespace

auto Physicalize(const frame_graph::CompilePlan& compilePlan, const PhysicalizationPlan& plan,
                 TransientResourcePool& pool, rhi::Device& device, ITransientLedgerSink& sink,
                 render::FrameSlot slot, rhi::GpuRetirementToken rollbackToken,
                 PhysicalizePolicy policy, frame_graph::TransientMemoryDiagnostics* diagnostics)
    -> Result<PhysicalizeResult> {
    frame_graph::TransientMemoryDiagnostics localDiagnostics;
    auto& stats = diagnostics ? *diagnostics : localDiagnostics;
    stats = {.sampleRevision = plan.sampleRevision,
             .growthBudgetBytes = plan.localGrowthBudgetBytes};
    const bool empty = plan.blocks.empty() && plan.placements.empty();
    if (!policy.enablePhysicalAliasing && !plan.handoffs.empty()) {
        return Result<PhysicalizeResult>::Err(
            ErrorCode::InvalidData,
            "Physicalize cannot bind overlapping placements when physical aliasing is disabled",
            ErrorSubsystem::Rendering);
    }
    if ((!empty || policy.trimUnusedCachedEntries) && !rollbackToken.IsValid()) {
        return Result<PhysicalizeResult>::Err(
            ErrorCode::InvalidData,
            "Physicalize requires a valid already-completed rollback GPU retirement token",
            duct::ErrorSubsystem::Rendering);
    }

    pool.CollectRetiredSlot(slot, device);
    std::vector<TransientPlanKey> planKeys;
    planKeys.reserve(plan.blocks.size());
    bool incompatibleCachedSlot = false;
    for (const auto& group : plan.blocks) {
        DUCT_TRY_ASSIGN(auto key, BuildPlanKey(group, plan));
        incompatibleCachedSlot = incompatibleCachedSlot || pool.SlotHoldsIncompatibleKey(slot, key);
        planKeys.push_back(std::move(key));
        if (group.capacity >
            std::numeric_limits<std::uint64_t>::max() - stats.requiredBackingBytes) {
            return Result<PhysicalizeResult>::Err(ErrorCode::InvalidData,
                                                  "Physicalize: backing byte count overflow",
                                                  ErrorSubsystem::Rendering);
        }
        stats.requiredBackingBytes += group.capacity;
    }
    const bool replaceSlot = policy.replaceIncompatibleCachedSlot && incompatibleCachedSlot;
    if (!replaceSlot) {
        for (const auto& key : planKeys) {
            DUCT_TRY_ASSIGN(const auto* entry, pool.Lookup(slot, key));
            if (entry != nullptr)
                stats.reusedBackingBytes += key.mergedBackingSize;
        }
    }
    const auto fresh = stats.requiredBackingBytes - stats.reusedBackingBytes;
    if (stats.growthBudgetBytes && fresh > *stats.growthBudgetBytes) {
        return Result<PhysicalizeResult>::Err(
            ErrorCode::OutOfGPUMemory,
            "transient growth budget exceeded: slot=" + std::to_string(slot.value) +
                " requiredTotal=" + std::to_string(stats.requiredBackingBytes) + " reusable=" +
                std::to_string(stats.reusedBackingBytes) + " fresh=" + std::to_string(fresh) +
                " headroom=" + std::to_string(*stats.growthBudgetBytes) +
                " sampleRevision=" + std::to_string(stats.sampleRevision),
            ErrorSubsystem::Rendering);
    }

    if (replaceSlot) {
        auto replaced = policy.deferRhiResourceRelease
                            ? pool.QueueSlotResourcesForRelease(slot)
                            : pool.ReleaseSlotResources(slot, device, sink, rollbackToken);
        if (replaced.IsErr()) {
            return Result<PhysicalizeResult>::Err(std::move(replaced).TakeError().WithContext(
                "Physicalize incompatible retired slot replacement failed"));
        }
    } else if (policy.trimUnusedCachedEntries) {
        DUCT_TRY_ASSIGN(stats.trimmedCachedBytes, pool.QueueUnusedCachedResources(slot, planKeys));
    }

    PhysicalizeResult result;
    result.slot = slot;
    bool committedNeverSubmittedPoolEntry = false;

    auto abortCommittedActive = [&]() -> Result<void> {
        if (!committedNeverSubmittedPoolEntry) {
            return Result<void>::Ok();
        }
        auto abort = policy.deferRhiResourceRelease
                         ? pool.QueueAbortSlotResourcesForRelease(slot, sink, rollbackToken)
                         : pool.AbortSlotResources(slot, device, sink, rollbackToken);
        if (abort.IsErr()) {
            return Result<void>::Err(std::move(abort).TakeError().WithContext(
                "Physicalize rollback of committed pool entries failed"));
        }
        return Result<void>::Ok();
    };

    auto failAfterCommittedRollbackError = [&](Error error) -> Result<PhysicalizeResult> {
        auto abort = abortCommittedActive();
        if (abort.IsErr()) {
            error = std::move(error).WithRelated(std::move(abort).TakeError());
        }
        return Result<PhysicalizeResult>::Err(std::move(error));
    };
    auto failAfterCommittedRollback = [&](ErrorCode code,
                                          std::string message) -> Result<PhysicalizeResult> {
        return failAfterCommittedRollbackError(
            Error(code, std::move(message), ErrorSubsystem::Rendering));
    };

    auto failAfterLedgerRollbackError = [&](std::vector<TransientLedgerRecord>& ledgerRecords,
                                            Error error) -> Result<PhysicalizeResult> {
        auto release = ReleaseLedgerRecords(ledgerRecords, sink, rollbackToken);
        if (release.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(release).TakeError().WithContext("Transient ledger rollback failed"));
        }
        return failAfterCommittedRollbackError(std::move(error));
    };
    auto failAfterLedgerRollback = [&](std::vector<TransientLedgerRecord>& ledgerRecords,
                                       ErrorCode code,
                                       std::string message) -> Result<PhysicalizeResult> {
        return failAfterLedgerRollbackError(
            ledgerRecords, Error(code, std::move(message), ErrorSubsystem::Rendering));
    };

    auto failAfterLocalRollbackError = [&](LocalGroupTransaction& local,
                                           Error error) -> Result<PhysicalizeResult> {
        if (policy.deferRhiResourceRelease) {
            QueueLocalGroup(local, pool);
        } else {
            auto release = ReleaseLocalGroup(local, device, sink, rollbackToken);
            if (release.IsErr()) {
                error = std::move(error).WithRelated(std::move(release).TakeError().WithContext(
                    "Local transient group rollback failed"));
            }
        }
        return failAfterCommittedRollbackError(std::move(error));
    };
    auto failAfterLocalRollback = [&](LocalGroupTransaction& local, ErrorCode code,
                                      std::string message) -> Result<PhysicalizeResult> {
        return failAfterLocalRollbackError(
            local, Error(code, std::move(message), ErrorSubsystem::Rendering));
    };

    for (std::size_t groupIndex = 0; groupIndex < plan.blocks.size(); ++groupIndex) {
        const auto& group = plan.blocks[groupIndex];
        auto key = std::move(planKeys[groupIndex]);
        const bool physicalAliasingForMembers = policy.enablePhysicalAliasing;

        auto lookup = pool.Lookup(slot, key);
        if (lookup.IsErr()) {
            return failAfterCommittedRollbackError(std::move(lookup).TakeError());
        }
        if (const auto* cachedEntry = lookup.Unwrap(); cachedEntry != nullptr) {
            std::vector<TransientLedgerRecord> ledgerRecords;
            std::vector<TransientResourceFinalState> finalStates;
            ledgerRecords.reserve(cachedEntry->placedResources.size());
            finalStates.reserve(cachedEntry->placedResources.size());
            for (const auto& placed : cachedEntry->placedResources) {
                const auto* allocation =
                    FindAllocationForResource(plan.placements, placed.resource);
                const auto* requirement =
                    FindRequirementForResource(plan.placedResourceRequirements, placed.resource);
                if (allocation == nullptr || requirement == nullptr) {
                    return failAfterLedgerRollback(
                        ledgerRecords, ErrorCode::InvalidData,
                        "Physicalize: pool hit member " + std::to_string(placed.resource) +
                            " is missing allocation or requirement data");
                }

                const auto* debugName = policy.debugNamePrefix != nullptr
                                            ? policy.debugNamePrefix
                                            : requirement->debugName.c_str();
                auto track = sink.Track(MakeGpuAllocationDesc(
                    group, *requirement, *allocation, cachedEntry->backingBlock, debugName));
                if (track.IsErr()) {
                    return failAfterLedgerRollback(
                        ledgerRecords, track.GetError().Code(),
                        "Physicalize: ledger Track failed on reused resource " +
                            std::to_string(placed.resource) + ": " +
                            std::string(track.GetError().Message()));
                }
                ledgerRecords.push_back(TransientLedgerRecord{.resource = placed.resource,
                                                              .allocation = track.Unwrap()});
                if (placed.kind == ResourceKind::TransientTexture) {
                    result.physicalization.textureHandles[placed.resource] = placed.texture;
                } else if (placed.kind == ResourceKind::TransientBuffer) {
                    result.physicalization.bufferHandles[placed.resource] = placed.buffer;
                }
                result.physicalization.initialStates[placed.resource] = placed.committedState;
                auto finalState = FindFinalStateForResource(compilePlan, placed.resource);
                if (finalState.IsErr()) {
                    return failAfterLedgerRollbackError(ledgerRecords,
                                                        std::move(finalState).TakeError());
                }
                finalStates.push_back(TransientResourceFinalState{
                    .resource = placed.resource,
                    .state = finalState.Unwrap(),
                });
            }

            auto barrierResult =
                AppendAliasBarriers(compilePlan, plan, group, cachedEntry->backingBlock,
                                    result.physicalization, cachedEntry->committedOwners);
            if (barrierResult.IsErr()) {
                return failAfterLedgerRollbackError(ledgerRecords,
                                                    std::move(barrierResult).TakeError());
            }

            auto markReused = pool.MarkReused(slot, std::move(key), std::move(ledgerRecords),
                                              std::move(finalStates), group.lastOwners);
            if (markReused.IsErr()) {
                return failAfterLedgerRollbackError(ledgerRecords,
                                                    std::move(markReused).TakeError());
            }
            committedNeverSubmittedPoolEntry = true;
            continue;
        }

        if (pool.SlotHoldsIncompatibleKey(slot, key)) {
            return failAfterCommittedRollback(
                ErrorCode::InvalidData,
                "Physicalize: slot " + std::to_string(slot.value) +
                    " holds incompatible cached entries; call ReleaseSlotResources first");
        }

        LocalGroupTransaction local;
        if (!group.requirements.requiresDedicatedAllocation) {
            auto backing =
                device.AllocateBackingBlock(MakeBackingBlockDesc(group, policy.debugNamePrefix));
            if (backing.IsErr())
                return failAfterCommittedRollbackError(std::move(backing).TakeError().WithContext(
                    "Physicalize: allocate transient backing block " +
                    std::to_string(group.blockIndex)));
            local.backingBlock = backing.Unwrap();
            ++result.newlyAllocatedBackingBlocks;
        }
        if (plan.localGrowthBudgetBytes) {
            local.backingCharge = {plan.sampleRevision, group.capacity};
            sink.ChargeBacking(local.backingCharge);
        }
        stats.newBackingBytes += group.capacity;
        result.reusedAllFromPool = false;

        for (const auto memberHandle : group.members) {
            const auto* allocation = FindAllocationForResource(plan.placements, memberHandle);
            const auto* requirement =
                FindRequirementForResource(plan.placedResourceRequirements, memberHandle);
            if (allocation == nullptr || requirement == nullptr) {
                return failAfterLocalRollback(local, ErrorCode::InvalidData,
                                              "Physicalize: group " +
                                                  std::to_string(group.blockIndex) + " member " +
                                                  std::to_string(memberHandle) +
                                                  " is missing allocation or requirement data");
            }

            const auto* debugName = policy.debugNamePrefix != nullptr
                                        ? policy.debugNamePrefix
                                        : requirement->debugName.c_str();
            TransientPlacedResource placedResource{
                .resource = memberHandle,
                .kind = requirement->kind,
            };
            auto finalState = FindFinalStateForResource(compilePlan, memberHandle);
            if (finalState.IsErr()) {
                return failAfterLocalRollbackError(local, std::move(finalState).TakeError());
            }
            placedResource.pendingState = finalState.Unwrap();

            if (requirement->kind == ResourceKind::TransientTexture) {
                auto placed = device.CreatePlacedTexture(MakePlacedTextureDesc(
                    *requirement, *allocation, local.backingBlock, physicalAliasingForMembers));
                if (placed.IsErr()) {
                    return failAfterLocalRollback(
                        local, placed.GetError().Code(),
                        "Physicalize: CreatePlacedTexture failed for resource " +
                            std::to_string(memberHandle) + ": " +
                            std::string(placed.GetError().Message()));
                }
                placedResource.texture = placed.Unwrap();
                result.physicalization.textureHandles[memberHandle] = placedResource.texture;
            } else if (requirement->kind == ResourceKind::TransientBuffer) {
                auto placed = device.CreatePlacedBuffer(MakePlacedBufferDesc(
                    *requirement, *allocation, local.backingBlock, physicalAliasingForMembers));
                if (placed.IsErr()) {
                    return failAfterLocalRollback(
                        local, placed.GetError().Code(),
                        "Physicalize: CreatePlacedBuffer failed for resource " +
                            std::to_string(memberHandle) + ": " +
                            std::string(placed.GetError().Message()));
                }
                placedResource.buffer = placed.Unwrap();
                result.physicalization.bufferHandles[memberHandle] = placedResource.buffer;
            } else {
                return failAfterLocalRollback(
                    local, ErrorCode::InvalidData,
                    "Physicalize: unsupported transient placed kind for resource " +
                        std::to_string(memberHandle));
            }
            result.physicalization.initialStates[memberHandle] = placedResource.committedState;

            auto track = sink.Track(MakeGpuAllocationDesc(group, *requirement, *allocation,
                                                          local.backingBlock, debugName));
            if (track.IsErr()) {
                if (placedResource.texture.IsValid()) {
                    device.DestroyTexture(placedResource.texture);
                    result.physicalization.textureHandles.erase(memberHandle);
                }
                if (placedResource.buffer.IsValid()) {
                    device.DestroyBuffer(placedResource.buffer);
                    result.physicalization.bufferHandles.erase(memberHandle);
                }
                return failAfterLocalRollback(local, track.GetError().Code(),
                                              "Physicalize: ledger Track failed for resource " +
                                                  std::to_string(memberHandle) + ": " +
                                                  std::string(track.GetError().Message()));
            }

            local.ledgerRecords.push_back(
                TransientLedgerRecord{.resource = memberHandle, .allocation = track.Unwrap()});
            local.placedResources.push_back(placedResource);
            ++result.newlyCreatedPlacedResources;
        }

        auto barrierResult = AppendAliasBarriers(compilePlan, plan, group, local.backingBlock,
                                                 result.physicalization, {});
        if (barrierResult.IsErr()) {
            return failAfterLocalRollbackError(local, std::move(barrierResult).TakeError());
        }

        auto store = pool.Store(slot, std::move(key), local.backingBlock, local.placedResources,
                                local.ledgerRecords, local.backingCharge, group.lastOwners);
        if (store.IsErr()) {
            return failAfterLocalRollbackError(local, std::move(store).TakeError());
        }
        committedNeverSubmittedPoolEntry = true;
    }

    return Result<PhysicalizeResult>::Ok(std::move(result));
}

} // namespace duct::render_transient_runtime
