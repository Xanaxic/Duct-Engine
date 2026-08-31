#include "engine/rendering/render_transient_runtime/frame_graph_physicalize.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <utility>

namespace duct::render_transient_runtime {

namespace {

using frame_graph::FrameGraphAliasGroup;
using frame_graph::FrameGraphPhysicalization;
using frame_graph::FrameGraphPhysicalizationPlan;
using frame_graph::FrameGraphPlacedResourceRequirement;
using frame_graph::FrameGraphResourceKind;
using frame_graph::FrameGraphTransientAllocation;
using frame_graph::ResourceHandle;

struct LocalGroupTransaction {
    rhi::RhiBackingBlockHandle backingBlock{};
    std::vector<TransientPlacedResource> placedResources;
    std::vector<TransientLedgerRecord> ledgerRecords;
};

[[nodiscard]] auto
FindAllocationForResource(const std::vector<FrameGraphTransientAllocation>& allocations,
                          ResourceHandle handle) noexcept -> const FrameGraphTransientAllocation* {
    for (const auto& alloc : allocations) {
        if (alloc.resource == handle) {
            return &alloc;
        }
    }
    return nullptr;
}

[[nodiscard]] auto
FindRequirementForResource(const std::vector<FrameGraphPlacedResourceRequirement>& requirements,
                           ResourceHandle handle) noexcept
    -> const FrameGraphPlacedResourceRequirement* {
    for (const auto& requirement : requirements) {
        if (requirement.resource == handle) {
            return &requirement;
        }
    }
    return nullptr;
}

[[nodiscard]] auto FindFinalStateForResource(const frame_graph::FrameGraphCompilePlan& compilePlan,
                                             ResourceHandle resource)
    -> Result<rhi::ResourceState> {
    auto state = frame_graph::FrameResourceState::Undefined;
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
    if (state == frame_graph::FrameResourceState::Undefined) {
        return Result<rhi::ResourceState>::Err(ErrorCode::InvalidData,
                                               "Physicalize: transient resource " +
                                                   std::to_string(resource) +
                                                   " has no concrete final state",
                                               duct::ErrorSubsystem::Rendering);
    }
    return Result<rhi::ResourceState>::Ok(frame_graph::ToRhiResourceState(state));
}

[[nodiscard]] auto BuildPlanKey(const FrameGraphAliasGroup& group,
                                const FrameGraphPhysicalizationPlan& plan)
    -> Result<TransientPlanKey> {
    std::vector<ResourceHandle> members = group.members;
    std::sort(members.begin(), members.end());

    TransientPlanKey key;
    key.aliasGroupMembers = members;
    key.mergedBackingSize = group.mergedBackingSize;
    key.mergedBackingAlignment = group.mergedBackingAlignment;
    key.mergedCompatibilityKey = group.mergedCompatibilityKey;
    key.budgetClass = group.budgetClass;
    key.domain = rhi::GpuMemoryDomain::TransientFrame;

    key.members.reserve(members.size());
    for (const auto memberHandle : members) {
        const auto* allocation = FindAllocationForResource(plan.allocations, memberHandle);
        const auto* requirement =
            FindRequirementForResource(plan.placedResourceRequirements, memberHandle);
        if (allocation == nullptr || requirement == nullptr) {
            return Result<TransientPlanKey>::Err(
                ErrorCode::InvalidData,
                "Physicalize: group " + std::to_string(group.groupIndex) + " member " +
                    std::to_string(memberHandle) +
                    " is missing allocation or placed requirement data",
                duct::ErrorSubsystem::Rendering);
        }

        TransientPlanKey::MemberSignature signature{
            .kind = requirement->kind,
            .placedSize = requirement->requirements.requiredAllocationSize,
            .placedAlignment = requirement->requirements.requiredAllocationAlignment,
            .backingOffset = allocation->backingBlockOffset,
            .compatibilityKey = requirement->requirements.memoryCompatibilityMask,
        };
        if (requirement->kind == FrameGraphResourceKind::TransientTexture) {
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
        } else if (requirement->kind == FrameGraphResourceKind::TransientBuffer) {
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

[[nodiscard]] auto MakeBackingBlockDesc(const FrameGraphAliasGroup& group)
    -> rhi::RhiBackingBlockDesc {
    return rhi::RhiBackingBlockDesc{
        .size = group.mergedBackingSize,
        .alignment = group.mergedBackingAlignment,
        .requiredResourceSize = group.mergedBackingSize,
        .requiredResourceAlignment = group.mergedBackingAlignment,
        .memoryTypeBits = group.mergedCompatibilityKey,
        .domain = rhi::GpuMemoryDomain::TransientFrame,
        .allowedResourceKinds =
            rhi::RhiPlacedResourceKind::Buffer | rhi::RhiPlacedResourceKind::Texture,
        .mappingCoherency =
            rhi::GpuMappingCoherencyForMemoryDomain(rhi::GpuMemoryDomain::TransientFrame),
        .budgetClass = group.budgetClass,
    };
}

[[nodiscard]] auto MakePlacedTextureDesc(const FrameGraphPlacedResourceRequirement& requirement,
                                         const FrameGraphTransientAllocation& allocation,
                                         rhi::RhiBackingBlockHandle backingBlock,
                                         bool physicalAliasingEnabled)
    -> rhi::RhiPlacedTextureDesc {
    auto texture = requirement.textureDesc;
    texture.debugName = requirement.debugName.c_str();
    return rhi::RhiPlacedTextureDesc{
        .backingBlock = backingBlock,
        .offset = allocation.backingBlockOffset,
        .requiredAllocationSize = requirement.requirements.requiredAllocationSize,
        .requiredAllocationAlignment = requirement.requirements.requiredAllocationAlignment,
        .memoryTypeBits = requirement.requirements.memoryCompatibilityMask,
        .texture = texture,
        .initialState = rhi::ResourceState::Undefined,
        .initialization = rhi::RhiPlacedResourceInitialization::Discard,
        .physicalAliasingEnabled = physicalAliasingEnabled,
    };
}

[[nodiscard]] auto MakePlacedBufferDesc(const FrameGraphPlacedResourceRequirement& requirement,
                                        const FrameGraphTransientAllocation& allocation,
                                        rhi::RhiBackingBlockHandle backingBlock,
                                        bool physicalAliasingEnabled) -> rhi::RhiPlacedBufferDesc {
    auto buffer = requirement.bufferDesc;
    buffer.debugName = requirement.debugName.c_str();
    return rhi::RhiPlacedBufferDesc{
        .backingBlock = backingBlock,
        .offset = allocation.backingBlockOffset,
        .requiredAllocationSize = requirement.requirements.requiredAllocationSize,
        .requiredAllocationAlignment = requirement.requirements.requiredAllocationAlignment,
        .memoryTypeBits = requirement.requirements.memoryCompatibilityMask,
        .buffer = buffer,
        .initialState = rhi::ResourceState::Undefined,
        .initialization = rhi::RhiPlacedResourceInitialization::Discard,
        .physicalAliasingEnabled = physicalAliasingEnabled,
    };
}

[[nodiscard]] auto MakeGpuAllocationDesc(const FrameGraphAliasGroup& group,
                                         const FrameGraphPlacedResourceRequirement& requirement,
                                         const FrameGraphTransientAllocation& allocation,
                                         rhi::RhiBackingBlockHandle backingBlock,
                                         const char* debugName) -> gpu_runtime::GpuAllocationDesc {
    return gpu_runtime::GpuAllocationDesc{
        .size = requirement.requirements.requiredAllocationSize,
        .alignment = requirement.requirements.requiredAllocationAlignment,
        .domain = rhi::GpuMemoryDomain::TransientFrame,
        .usage = gpu_runtime::GpuAllocationUsage::TransientAliasable,
        .resourceKind = requirement.kind == FrameGraphResourceKind::TransientTexture
                            ? gpu_runtime::GpuAllocationResourceKind::PlacedTransientTexture
                            : gpu_runtime::GpuAllocationResourceKind::PlacedTransientBuffer,
        .allocationStrategy = gpu_runtime::GpuAllocationStrategy::BackingBlockPlaced,
        .budgetClass = group.budgetClass,
        .backingBlock = backingBlock,
        .backingOffset = allocation.backingBlockOffset,
        .debugName = debugName,
    };
}

[[nodiscard]] auto ReleaseLocalGroup(LocalGroupTransaction& group, rhi::RHIDevice& device,
                                     ITransientLedgerSink& sink, rhi::GpuRetirementToken token)
    -> Result<void> {
    std::optional<Error> releaseError;
    for (auto& record : group.ledgerRecords) {
        if (record.allocation.IsValid()) {
            auto release = sink.Release(record.allocation, token);
            if (release.IsErr()) {
                auto error = std::move(release).TakeError().WithContext(
                    "Physicalize rollback ledger release failed for resource " +
                    std::to_string(record.resource));
                if (!releaseError.has_value()) {
                    releaseError = std::move(error);
                } else {
                    *releaseError = std::move(*releaseError).WithRelated(std::move(error));
                }
            } else {
                record.allocation = {};
            }
        }
    }
    group.ledgerRecords.clear();
    for (auto& placed : group.placedResources) {
        if (placed.kind == FrameGraphResourceKind::TransientTexture && placed.texture.IsValid()) {
            device.DestroyTexture(placed.texture);
            placed.texture = {};
        } else if (placed.kind == FrameGraphResourceKind::TransientBuffer &&
                   placed.buffer.IsValid()) {
            device.DestroyBuffer(placed.buffer);
            placed.buffer = {};
        }
    }
    group.placedResources.clear();
    if (group.backingBlock.IsValid()) {
        device.ReleaseBackingBlock(group.backingBlock);
        group.backingBlock = {};
    }
    if (releaseError.has_value()) {
        return Result<void>::Err(std::move(*releaseError));
    }
    return Result<void>::Ok();
}

void QueueLocalGroup(LocalGroupTransaction& group, TransientResourcePool& pool) {
    pool.QueueOwnedResourcesForRelease(group.backingBlock, std::move(group.placedResources),
                                       std::move(group.ledgerRecords));
    group.backingBlock = {};
    group.placedResources.clear();
    group.ledgerRecords.clear();
}

[[nodiscard]] auto ReleaseLedgerRecords(std::vector<TransientLedgerRecord>& records,
                                        ITransientLedgerSink& sink, rhi::GpuRetirementToken token)
    -> Result<void> {
    std::optional<Error> releaseError;
    for (auto& record : records) {
        if (record.allocation.IsValid()) {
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
            } else {
                record.allocation = {};
            }
        }
    }
    records.clear();
    if (releaseError.has_value()) {
        return Result<void>::Err(std::move(*releaseError));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto FindFirstUsePassIndex(const frame_graph::FrameGraphCompilePlan& compilePlan,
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

[[nodiscard]] auto BuildAliasRef(const FrameGraphPhysicalization& physicalization,
                                 ResourceHandle resource) noexcept -> rhi::RhiAliasedResourceRef {
    rhi::RhiAliasedResourceRef ref;
    auto texture = physicalization.textureHandles.find(resource);
    if (texture != physicalization.textureHandles.end()) {
        ref.kind = rhi::RhiAliasedResourceKind::Texture;
        ref.texture = texture->second;
        return ref;
    }
    auto buffer = physicalization.bufferHandles.find(resource);
    if (buffer != physicalization.bufferHandles.end()) {
        ref.kind = rhi::RhiAliasedResourceKind::Buffer;
        ref.buffer = buffer->second;
    }
    return ref;
}

[[nodiscard]] auto AppendAliasBarriers(const frame_graph::FrameGraphCompilePlan& compilePlan,
                                       const FrameGraphAliasGroup& group,
                                       rhi::RhiBackingBlockHandle backingBlock,
                                       FrameGraphPhysicalization& physicalization,
                                       bool physicalAliasingEnabled) -> Result<void> {
    if (!physicalAliasingEnabled || group.members.size() <= 1) {
        return Result<void>::Ok();
    }

    for (std::size_t memberIndex = 1; memberIndex < group.members.size(); ++memberIndex) {
        const auto beforeResource = group.members[memberIndex - 1];
        const auto afterResource = group.members[memberIndex];

        const auto beforeRef = BuildAliasRef(physicalization, beforeResource);
        const auto afterRef = BuildAliasRef(physicalization, afterResource);
        if (!beforeRef.IsValid() || !afterRef.IsValid()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Physicalize: alias barrier for group " +
                                         std::to_string(group.groupIndex) +
                                         " cannot resolve before/after placed handles",
                                     duct::ErrorSubsystem::Rendering);
        }

        const auto afterPassIndex = FindFirstUsePassIndex(compilePlan, afterResource);
        if (afterPassIndex == frame_graph::kInvalidPassIndex) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Physicalize: alias barrier for resource " +
                                         std::to_string(afterResource) +
                                         " has no live first-use pass",
                                     duct::ErrorSubsystem::Rendering);
        }

        physicalization.aliasHazards.push_back(frame_graph::FrameGraphAliasHazard{
            .aliasGroupIndex = group.groupIndex,
            .beforeResource = beforeResource,
            .afterResource = afterResource,
            .reason = "aliasing enabled: backing range reuse between group members",
        });
        physicalization.aliasBarriers.push_back(frame_graph::FrameGraphAliasBarrier{
            .aliasGroupIndex = group.groupIndex,
            .backingBlock = backingBlock,
            .offset = 0,
            .size = group.mergedBackingSize,
            .before = beforeRef,
            .after = afterRef,
            .afterPassIndex = afterPassIndex,
            .reason = "aliasing barrier: backing range reuse between group members",
        });
    }
    return Result<void>::Ok();
}

} // namespace

auto Physicalize(const frame_graph::FrameGraphCompilePlan& compilePlan,
                 const FrameGraphPhysicalizationPlan& plan, TransientResourcePool& pool,
                 rhi::RHIDevice& device, ITransientLedgerSink& sink, render::RenderFrameSlot slot,
                 rhi::GpuRetirementToken rollbackToken, PhysicalizePolicy policy)
    -> Result<PhysicalizeResult> {
    if (plan.aliasGroups.empty() && plan.allocations.empty()) {
        PhysicalizeResult result;
        result.slot = slot;
        result.reusedAllFromPool = true;
        return Result<PhysicalizeResult>::Ok(std::move(result));
    }
    if (!rollbackToken.IsValid()) {
        return Result<PhysicalizeResult>::Err(
            ErrorCode::InvalidData,
            "Physicalize requires a valid already-completed rollback GPU retirement token",
            duct::ErrorSubsystem::Rendering);
    }

    std::vector<TransientPlanKey> planKeys;
    planKeys.reserve(plan.aliasGroups.size());
    bool incompatibleCachedSlot = false;
    for (const auto& group : plan.aliasGroups) {
        auto key = BuildPlanKey(group, plan);
        if (key.IsErr()) {
            return Result<PhysicalizeResult>::Err(std::move(key).TakeError());
        }
        incompatibleCachedSlot =
            incompatibleCachedSlot || pool.SlotHoldsIncompatibleKey(slot, key.Unwrap());
        planKeys.push_back(std::move(key).Unwrap());
    }
    if (policy.replaceIncompatibleCachedSlot && incompatibleCachedSlot) {
        auto replaced = policy.deferRhiResourceRelease
                            ? pool.QueueSlotResourcesForRelease(slot)
                            : pool.ReleaseSlotResources(slot, device, sink, rollbackToken);
        if (replaced.IsErr()) {
            return Result<PhysicalizeResult>::Err(std::move(replaced).TakeError().WithContext(
                "Physicalize incompatible retired slot replacement failed"));
        }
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

    for (std::size_t groupIndex = 0; groupIndex < plan.aliasGroups.size(); ++groupIndex) {
        const auto& group = plan.aliasGroups[groupIndex];
        auto key = std::move(planKeys[groupIndex]);
        const bool physicalAliasingForMembers =
            policy.enablePhysicalAliasing && group.members.size() > 1;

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
                    FindAllocationForResource(plan.allocations, placed.resource);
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
                if (placed.kind == FrameGraphResourceKind::TransientTexture) {
                    result.physicalization.textureHandles[placed.resource] = placed.texture;
                } else if (placed.kind == FrameGraphResourceKind::TransientBuffer) {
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
                AppendAliasBarriers(compilePlan, group, cachedEntry->backingBlock,
                                    result.physicalization, physicalAliasingForMembers);
            if (barrierResult.IsErr()) {
                return failAfterLedgerRollbackError(ledgerRecords,
                                                    std::move(barrierResult).TakeError());
            }

            auto markReused = pool.MarkReused(slot, std::move(key), std::move(ledgerRecords),
                                              std::move(finalStates));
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

        auto backing = device.AllocateBackingBlock(MakeBackingBlockDesc(group));
        if (backing.IsErr()) {
            return failAfterCommittedRollback(
                backing.GetError().Code(), "Physicalize: AllocateBackingBlock failed for group " +
                                               std::to_string(group.groupIndex) + ": " +
                                               std::string(backing.GetError().Message()));
        }

        LocalGroupTransaction local;
        local.backingBlock = backing.Unwrap();
        ++result.newlyAllocatedBackingBlocks;
        result.reusedAllFromPool = false;

        for (const auto memberHandle : group.members) {
            const auto* allocation = FindAllocationForResource(plan.allocations, memberHandle);
            const auto* requirement =
                FindRequirementForResource(plan.placedResourceRequirements, memberHandle);
            if (allocation == nullptr || requirement == nullptr) {
                return failAfterLocalRollback(local, ErrorCode::InvalidData,
                                              "Physicalize: group " +
                                                  std::to_string(group.groupIndex) + " member " +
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

            if (requirement->kind == FrameGraphResourceKind::TransientTexture) {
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
            } else if (requirement->kind == FrameGraphResourceKind::TransientBuffer) {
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

        auto barrierResult =
            AppendAliasBarriers(compilePlan, group, local.backingBlock, result.physicalization,
                                physicalAliasingForMembers);
        if (barrierResult.IsErr()) {
            return failAfterLocalRollbackError(local, std::move(barrierResult).TakeError());
        }

        auto store = pool.Store(slot, std::move(key), local.backingBlock, local.placedResources,
                                local.ledgerRecords);
        if (store.IsErr()) {
            return failAfterLocalRollbackError(local, std::move(store).TakeError());
        }
        committedNeverSubmittedPoolEntry = true;
    }

    return Result<PhysicalizeResult>::Ok(std::move(result));
}

} // namespace duct::render_transient_runtime
