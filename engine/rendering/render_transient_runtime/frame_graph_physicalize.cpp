#include "frame_graph_physicalize.h"

#include <algorithm>
#include <utility>

namespace duct::render_transient_runtime {

namespace {

using frame_graph::FrameGraphAliasGroup;
using frame_graph::FrameGraphPhysicalization;
using frame_graph::FrameGraphPhysicalizationPlan;
using frame_graph::FrameGraphResourceKind;
using frame_graph::FrameGraphTransientAllocation;
using frame_graph::ResourceHandle;

[[nodiscard]] auto FindAllocationForResource(
    const std::vector<FrameGraphTransientAllocation>& allocations, ResourceHandle handle) noexcept
    -> const FrameGraphTransientAllocation* {
    for (const auto& alloc : allocations) {
        if (alloc.resource == handle) {
            return &alloc;
        }
    }
    return nullptr;
}

// Build a TransientPlanKey from one alias group + the plan's per-resource allocations. Members
// are sorted by handle for a stable canonical form regardless of the plan's group member order.
[[nodiscard]] auto BuildPlanKey(const FrameGraphAliasGroup& group,
                                const std::vector<FrameGraphTransientAllocation>& allocations)
    -> TransientPlanKey {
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
        const auto* alloc = FindAllocationForResource(allocations, memberHandle);
        if (alloc == nullptr) {
            // Plan invariant violation; surface as an empty signature that will not match any
            // cached entry, forcing fresh allocation.
            key.members.push_back({});
            continue;
        }
        TransientPlanKey::MemberSignature sig{
            .kind = alloc->placedResourceKind,
            .placedSize = alloc->backingBlockSize,
            .placedAlignment = alloc->backingBlockAlignment,
            .backingOffset = alloc->backingBlockOffset,
            .compatibilityKey = alloc->compatibilityKey,
        };
        key.members.push_back(sig);
    }
    return key;
}

[[nodiscard]] auto MakeRhiTextureDescFromAllocation(
    const frame_graph::FrameGraphCompilePlan& compilePlan,
    const FrameGraphTransientAllocation& allocation) -> rhi::TextureDesc {
    const auto* record = frame_graph::FindResourceRecord(compilePlan, allocation.resource);
    if (record == nullptr) {
        return rhi::TextureDesc{};
    }
    return rhi::TextureDesc{
        .width = record->width,
        .height = record->height,
        .depth = record->depth,
        .mipLevels = record->mipLevels,
        .arrayLayers = record->arrayLayers,
        .format = record->format,
        .dimension = record->dimension,
        .usage = record->textureUsage,
        .samples = record->samples,
        .debugName = record->name.c_str(),
    };
}

[[nodiscard]] auto MakeBackingBlockDesc(const FrameGraphAliasGroup& group) -> rhi::RhiBackingBlockDesc {
    rhi::RhiBackingBlockDesc desc{
        .size = group.mergedBackingSize,
        .alignment = group.mergedBackingAlignment,
        .requiredResourceSize = group.mergedBackingSize,
        .requiredResourceAlignment = group.mergedBackingAlignment,
        .memoryTypeBits = group.mergedCompatibilityKey,
        .domain = rhi::GpuMemoryDomain::TransientFrame,
        .allowedResourceKinds = rhi::RhiPlacedResourceKind::Buffer | rhi::RhiPlacedResourceKind::Texture,
        .mappingCoherency = rhi::GpuMappingCoherencyForMemoryDomain(rhi::GpuMemoryDomain::TransientFrame),
        .budgetClass = group.budgetClass,
    };
    return desc;
}

[[nodiscard]] auto MakePlacedTextureDesc(const frame_graph::FrameGraphCompilePlan& compilePlan,
                                         const FrameGraphAliasGroup& group,
                                         const FrameGraphTransientAllocation& allocation,
                                         rhi::RhiBackingBlockHandle backingBlock,
                                         bool physicalAliasingEnabled)
    -> rhi::RhiPlacedTextureDesc {
    rhi::RhiPlacedTextureDesc desc{
        .backingBlock = backingBlock,
        .offset = allocation.backingBlockOffset,
        .requiredAllocationSize = allocation.backingBlockSize,
        .requiredAllocationAlignment = allocation.backingBlockAlignment,
        .memoryTypeBits = allocation.compatibilityKey,
        .texture = MakeRhiTextureDescFromAllocation(compilePlan, allocation),
        .initialState = rhi::ResourceState::Undefined,
        .initialization = rhi::RhiPlacedResourceInitialization::Discard,
        .physicalAliasingEnabled = physicalAliasingEnabled,
    };
    (void)group;
    return desc;
}

[[nodiscard]] auto MakePlacedBufferDesc(const FrameGraphAliasGroup& group,
                                        const FrameGraphTransientAllocation& allocation,
                                        rhi::RhiBackingBlockHandle backingBlock,
                                        bool physicalAliasingEnabled) -> rhi::RhiPlacedBufferDesc {
    rhi::RhiPlacedBufferDesc desc{
        .backingBlock = backingBlock,
        .offset = allocation.backingBlockOffset,
        .requiredAllocationSize = allocation.backingBlockSize,
        .requiredAllocationAlignment = allocation.backingBlockAlignment,
        .memoryTypeBits = allocation.compatibilityKey,
        .buffer =
            rhi::BufferDesc{
                .size = allocation.backingBlockSize,
                .usage = rhi::BufferUsage::Storage,
                .memoryUsage = rhi::MemoryUsage::GpuOnly,
                .debugName = "transient_buffer",
            },
        .initialState = rhi::ResourceState::Undefined,
        .initialization = rhi::RhiPlacedResourceInitialization::Discard,
        .physicalAliasingEnabled = physicalAliasingEnabled,
    };
    (void)group;
    return desc;
}

[[nodiscard]] auto MakeGpuAllocationDesc(const FrameGraphAliasGroup& group,
                                         const FrameGraphTransientAllocation& allocation,
                                         rhi::RhiBackingBlockHandle backingBlock,
                                         FrameGraphResourceKind kind, const char* debugName)
    -> gpu_runtime::GpuAllocationDesc {
    gpu_runtime::GpuAllocationDesc desc{
        .size = allocation.backingBlockSize,
        .alignment = allocation.backingBlockAlignment,
        .domain = rhi::GpuMemoryDomain::TransientFrame,
        .usage = gpu_runtime::GpuAllocationUsage::TransientAliasable,
        .resourceKind = kind == FrameGraphResourceKind::TransientTexture
                            ? gpu_runtime::GpuAllocationResourceKind::PlacedTransientTexture
                            : gpu_runtime::GpuAllocationResourceKind::PlacedTransientBuffer,
        .allocationStrategy = gpu_runtime::GpuAllocationStrategy::BackingBlockPlaced,
        .budgetClass = group.budgetClass,
        .backingBlock = backingBlock,
        .backingOffset = allocation.backingBlockOffset,
        .debugName = debugName,
    };
    return desc;
}

} // namespace

auto Physicalize(const frame_graph::FrameGraphCompilePlan& compilePlan,
                 const FrameGraphPhysicalizationPlan& plan, TransientResourcePool& pool,
                 rhi::RHIDevice& device, ITransientLedgerSink& sink,
                 render::RenderFrameSlot slot, PhysicalizePolicy policy)
    -> Result<PhysicalizeResult> {
    if (plan.aliasGroups.empty() && plan.allocations.empty()) {
        // No transient resources this frame. Empty physicalization is a valid state — Execute
        // returns immediately for empty graphs and resolves imported/history resources from
        // the compile plan.
        PhysicalizeResult result;
        result.slot = slot;
        result.reusedAllFromPool = true;
        return Result<PhysicalizeResult>::Ok(std::move(result));
    }

    PhysicalizeResult result;
    result.slot = slot;

    // Rollback state for this call only. On any failure we destroy only what we created here.
    struct CreatedResource {
        ResourceHandle resource = frame_graph::kInvalidResourceHandle;
        FrameGraphResourceKind kind = FrameGraphResourceKind::TransientTexture;
        rhi::TextureHandle texture{};
        rhi::BufferHandle buffer{};
        gpu_runtime::GpuAllocationHandle allocation{};
    };
    struct CreatedGroup {
        rhi::RhiBackingBlockHandle backingBlock{};
        std::vector<CreatedResource> resources;
    };
    std::vector<CreatedGroup> createdThisCall;
    bool anyNewAllocation = false;

    for (std::uint32_t gi = 0; gi < plan.aliasGroups.size(); ++gi) {
        const auto& group = plan.aliasGroups[gi];
        TransientPlanKey key = BuildPlanKey(group, plan.allocations);

        auto lookup = pool.Lookup(slot, key);
        if (lookup.IsErr()) {
            // Roll back everything we created so far.
            for (auto& created : createdThisCall) {
                for (auto& res : created.resources) {
                    if (res.allocation.IsValid()) {
                        (void)sink.Release(res.allocation, rhi::GpuRetirementToken{});
                    }
                    if (res.texture.IsValid()) {
                        device.DestroyTexture(res.texture);
                    }
                    if (res.buffer.IsValid()) {
                        device.DestroyBuffer(res.buffer);
                    }
                }
                if (created.backingBlock.IsValid()) {
                    device.ReleaseBackingBlock(created.backingBlock);
                }
            }
            return Result<PhysicalizeResult>::Err(lookup.GetError(),
                                                  std::string(lookup.GetMessage()));
        }
        const auto* cachedEntry = lookup.Unwrap();
        if (cachedEntry != nullptr) {
            // Pool hit: reuse cached backing + placed resources. Map them into the result and
            // re-track each in the ledger. The pool slot is still marked inUse=false here; we
            // MarkReused after all members are re-tracked.
            bool anyTrackFailed = false;
            for (const auto& placed : cachedEntry->placedResources) {
                // Find this member's allocation desc for the ledger track.
                const auto* alloc = FindAllocationForResource(plan.allocations, placed.resource);
                if (alloc == nullptr) {
                    result.diagnostics.push_back(
                        "Physicalize: pool hit but member " + std::to_string(placed.resource) +
                        " missing from plan allocations");
                    anyTrackFailed = true;
                    break;
                }
                const auto debugName = policy.debugNamePrefix ? policy.debugNamePrefix
                                                              : "transient_retrack";
                auto trackDesc = MakeGpuAllocationDesc(group, *alloc, cachedEntry->backingBlock,
                                                       placed.kind, debugName);
                auto track = sink.Track(trackDesc);
                if (track.IsErr()) {
                    result.diagnostics.push_back(
                        "Physicalize: ledger Track failed on reused resource " +
                        std::to_string(placed.resource) + ": " + std::string(track.GetMessage()));
                    anyTrackFailed = true;
                    break;
                }
                // Stash the new allocation handle for rollback if a later member fails.
                createdThisCall.push_back(CreatedGroup{
                    .backingBlock = {},
                    .resources =
                        {CreatedResource{
                            .resource = placed.resource,
                            .kind = placed.kind,
                            .texture = placed.texture,
                            .buffer = placed.buffer,
                            .allocation = track.Unwrap(),
                        }},
                });
                if (placed.kind == FrameGraphResourceKind::TransientTexture) {
                    result.physicalization.textureHandles[placed.resource] = placed.texture;
                } else {
                    result.physicalization.bufferHandles[placed.resource] = placed.buffer;
                }
            }
            if (anyTrackFailed) {
                // Roll back the retracked allocations from this group (we did not create the
                // underlying RHI resources — those stay cached — but we must release the ledger
                // records we just created).
                for (auto& created : createdThisCall) {
                    for (auto& res : created.resources) {
                        if (res.allocation.IsValid()) {
                            (void)sink.Release(res.allocation, rhi::GpuRetirementToken{});
                            res.allocation = {};
                        }
                    }
                }
                // Clear partial physicalization state for this group.
                for (const auto memberHandle : group.members) {
                    result.physicalization.textureHandles.erase(memberHandle);
                    result.physicalization.bufferHandles.erase(memberHandle);
                }
                return Result<PhysicalizeResult>::Err(
                    ErrorCode::InvalidData,
                    "Physicalize: pool reuse failed during ledger re-track for group " +
                        std::to_string(gi));
            }
            auto markReused = pool.MarkReused(slot, key);
            if (markReused.IsErr()) {
                // Roll back retracks.
                for (auto& created : createdThisCall) {
                    for (auto& res : created.resources) {
                        if (res.allocation.IsValid()) {
                            (void)sink.Release(res.allocation, rhi::GpuRetirementToken{});
                            res.allocation = {};
                        }
                    }
                }
                return Result<PhysicalizeResult>::Err(markReused.GetError(),
                                                      std::string(markReused.GetMessage()));
            }
            continue;
        }

        // Pool miss: allocate fresh backing block + placed resources.
        anyNewAllocation = true;
        result.reusedAllFromPool = false;

        // Short-circuit a topology/size change: if the slot is everAllocated with a different
        // key, fail before allocating anything. The caller must ReleaseSlotResources and retry.
        if (pool.SlotHoldsIncompatibleKey(slot, key)) {
            return Result<PhysicalizeResult>::Err(
                ErrorCode::InvalidData,
                "Physicalize: slot " + std::to_string(slot.value) +
                    " holds an incompatible cached allocation (topology/size change); call "
                    "ReleaseSlotResources first");
        }

        auto backingDesc = MakeBackingBlockDesc(group);
        auto backing = device.AllocateBackingBlock(backingDesc);
        if (backing.IsErr()) {
            // Roll back everything so far.
            for (auto& created : createdThisCall) {
                for (auto& res : created.resources) {
                    if (res.allocation.IsValid()) {
                        (void)sink.Release(res.allocation, rhi::GpuRetirementToken{});
                    }
                    if (res.texture.IsValid()) {
                        device.DestroyTexture(res.texture);
                    }
                    if (res.buffer.IsValid()) {
                        device.DestroyBuffer(res.buffer);
                    }
                }
                if (created.backingBlock.IsValid()) {
                    device.ReleaseBackingBlock(created.backingBlock);
                }
            }
            return Result<PhysicalizeResult>::Err(
                backing.GetError(),
                "Physicalize: AllocateBackingBlock failed for group " + std::to_string(gi) +
                    ": " + std::string(backing.GetMessage()));
        }
        CreatedGroup created;
        created.backingBlock = backing.Unwrap();
        result.newlyAllocatedBackingBlocks++;

        const bool physicalAliasingForMembers =
            policy.enablePhysicalAliasing && group.members.size() > 1;

        for (const auto memberHandle : group.members) {
            const auto* alloc = FindAllocationForResource(plan.allocations, memberHandle);
            if (alloc == nullptr) {
                // Roll back.
                for (auto& res : created.resources) {
                    if (res.allocation.IsValid()) {
                        (void)sink.Release(res.allocation, rhi::GpuRetirementToken{});
                    }
                    if (res.texture.IsValid()) {
                        device.DestroyTexture(res.texture);
                    }
                    if (res.buffer.IsValid()) {
                        device.DestroyBuffer(res.buffer);
                    }
                }
                device.ReleaseBackingBlock(created.backingBlock);
                for (auto& prior : createdThisCall) {
                    for (auto& res : prior.resources) {
                        if (res.allocation.IsValid()) {
                            (void)sink.Release(res.allocation, rhi::GpuRetirementToken{});
                        }
                        if (res.texture.IsValid()) {
                            device.DestroyTexture(res.texture);
                        }
                        if (res.buffer.IsValid()) {
                            device.DestroyBuffer(res.buffer);
                        }
                    }
                    if (prior.backingBlock.IsValid()) {
                        device.ReleaseBackingBlock(prior.backingBlock);
                    }
                }
                return Result<PhysicalizeResult>::Err(
                    ErrorCode::InvalidData,
                    "Physicalize: group " + std::to_string(gi) + " member " +
                        std::to_string(memberHandle) + " missing from plan allocations");
            }

            CreatedResource createdRes;
            createdRes.resource = memberHandle;
            createdRes.kind = alloc->placedResourceKind;

            const auto debugName = policy.debugNamePrefix ? policy.debugNamePrefix
                                                          : "transient_placed";

            if (alloc->placedResourceKind == FrameGraphResourceKind::TransientTexture) {
                auto placedDesc = MakePlacedTextureDesc(compilePlan, group, *alloc,
                                                        created.backingBlock,
                                                        physicalAliasingForMembers);
                auto placed = device.CreatePlacedTexture(placedDesc);
                if (placed.IsErr()) {
                    for (auto& res : created.resources) {
                        if (res.allocation.IsValid()) {
                            (void)sink.Release(res.allocation, rhi::GpuRetirementToken{});
                        }
                        if (res.texture.IsValid()) {
                            device.DestroyTexture(res.texture);
                        }
                        if (res.buffer.IsValid()) {
                            device.DestroyBuffer(res.buffer);
                        }
                    }
                    device.ReleaseBackingBlock(created.backingBlock);
                    for (auto& prior : createdThisCall) {
                        for (auto& res : prior.resources) {
                            if (res.allocation.IsValid()) {
                                (void)sink.Release(res.allocation, rhi::GpuRetirementToken{});
                            }
                            if (res.texture.IsValid()) {
                                device.DestroyTexture(res.texture);
                            }
                            if (res.buffer.IsValid()) {
                                device.DestroyBuffer(res.buffer);
                            }
                        }
                        if (prior.backingBlock.IsValid()) {
                            device.ReleaseBackingBlock(prior.backingBlock);
                        }
                    }
                    return Result<PhysicalizeResult>::Err(
                        placed.GetError(),
                        "Physicalize: CreatePlacedTexture failed for resource " +
                            std::to_string(memberHandle) + ": " + std::string(placed.GetMessage()));
                }
                createdRes.texture = placed.Unwrap();
                result.physicalization.textureHandles[memberHandle] = placed.Unwrap();
            } else if (alloc->placedResourceKind == FrameGraphResourceKind::TransientBuffer) {
                auto placedDesc = MakePlacedBufferDesc(group, *alloc, created.backingBlock,
                                                       physicalAliasingForMembers);
                auto placed = device.CreatePlacedBuffer(placedDesc);
                if (placed.IsErr()) {
                    for (auto& res : created.resources) {
                        if (res.allocation.IsValid()) {
                            (void)sink.Release(res.allocation, rhi::GpuRetirementToken{});
                        }
                        if (res.texture.IsValid()) {
                            device.DestroyTexture(res.texture);
                        }
                        if (res.buffer.IsValid()) {
                            device.DestroyBuffer(res.buffer);
                        }
                    }
                    device.ReleaseBackingBlock(created.backingBlock);
                    for (auto& prior : createdThisCall) {
                        for (auto& res : prior.resources) {
                            if (res.allocation.IsValid()) {
                                (void)sink.Release(res.allocation, rhi::GpuRetirementToken{});
                            }
                            if (res.texture.IsValid()) {
                                device.DestroyTexture(res.texture);
                            }
                            if (res.buffer.IsValid()) {
                                device.DestroyBuffer(res.buffer);
                            }
                        }
                        if (prior.backingBlock.IsValid()) {
                            device.ReleaseBackingBlock(prior.backingBlock);
                        }
                    }
                    return Result<PhysicalizeResult>::Err(
                        placed.GetError(),
                        "Physicalize: CreatePlacedBuffer failed for resource " +
                            std::to_string(memberHandle) + ": " + std::string(placed.GetMessage()));
                }
                createdRes.buffer = placed.Unwrap();
                result.physicalization.bufferHandles[memberHandle] = placed.Unwrap();
            } else {
                // AS/scratch unsupported in Batch 3 — spec stop condition. Roll back and fail
                // with an explicit diagnostic.
                for (auto& res : created.resources) {
                    if (res.allocation.IsValid()) {
                        (void)sink.Release(res.allocation, rhi::GpuRetirementToken{});
                    }
                    if (res.texture.IsValid()) {
                        device.DestroyTexture(res.texture);
                    }
                    if (res.buffer.IsValid()) {
                        device.DestroyBuffer(res.buffer);
                    }
                }
                device.ReleaseBackingBlock(created.backingBlock);
                for (auto& prior : createdThisCall) {
                    for (auto& res : prior.resources) {
                        if (res.allocation.IsValid()) {
                            (void)sink.Release(res.allocation, rhi::GpuRetirementToken{});
                        }
                        if (res.texture.IsValid()) {
                            device.DestroyTexture(res.texture);
                        }
                        if (res.buffer.IsValid()) {
                            device.DestroyBuffer(res.buffer);
                        }
                    }
                    if (prior.backingBlock.IsValid()) {
                        device.ReleaseBackingBlock(prior.backingBlock);
                    }
                }
                return Result<PhysicalizeResult>::Err(
                    ErrorCode::InvalidData,
                    "Physicalize: placed kind " +
                        std::to_string(static_cast<unsigned>(alloc->placedResourceKind)) +
                        " for resource " + std::to_string(memberHandle) +
                        " is not supported in RF-11.2C Batch 3 (AS/scratch deferred)");
            }

            // Track in ledger.
            auto trackDesc = MakeGpuAllocationDesc(group, *alloc, created.backingBlock,
                                                   createdRes.kind, debugName);
            auto track = sink.Track(trackDesc);
            if (track.IsErr()) {
                if (createdRes.texture.IsValid()) {
                    device.DestroyTexture(createdRes.texture);
                }
                if (createdRes.buffer.IsValid()) {
                    device.DestroyBuffer(createdRes.buffer);
                }
                for (auto& res : created.resources) {
                    if (res.allocation.IsValid()) {
                        (void)sink.Release(res.allocation, rhi::GpuRetirementToken{});
                    }
                    if (res.texture.IsValid()) {
                        device.DestroyTexture(res.texture);
                    }
                    if (res.buffer.IsValid()) {
                        device.DestroyBuffer(res.buffer);
                    }
                }
                device.ReleaseBackingBlock(created.backingBlock);
                for (auto& prior : createdThisCall) {
                    for (auto& res : prior.resources) {
                        if (res.allocation.IsValid()) {
                            (void)sink.Release(res.allocation, rhi::GpuRetirementToken{});
                        }
                        if (res.texture.IsValid()) {
                            device.DestroyTexture(res.texture);
                        }
                        if (res.buffer.IsValid()) {
                            device.DestroyBuffer(res.buffer);
                        }
                    }
                    if (prior.backingBlock.IsValid()) {
                        device.ReleaseBackingBlock(prior.backingBlock);
                    }
                }
                return Result<PhysicalizeResult>::Err(
                    track.GetError(),
                    "Physicalize: ledger Track failed for resource " +
                        std::to_string(memberHandle) + ": " + std::string(track.GetMessage()));
            }
            createdRes.allocation = track.Unwrap();
            created.resources.push_back(createdRes);
            result.newlyCreatedPlacedResources++;
        }

        // Store the freshly created group into the pool slot for future reuse.
        std::vector<TransientPlacedResource> poolResources;
        poolResources.reserve(created.resources.size());
        for (const auto& res : created.resources) {
            poolResources.push_back(TransientPlacedResource{
                .resource = res.resource,
                .kind = res.kind,
                .texture = res.texture,
                .buffer = res.buffer,
                .allocation = res.allocation,
            });
        }
        auto store = pool.Store(slot, key, created.backingBlock, std::move(poolResources));
        if (store.IsErr()) {
            // Store failed (slot holds an incompatible cached entry). Roll back our new
            // resources and surface the error — caller must ReleaseSlotResources and retry.
            for (auto& res : created.resources) {
                if (res.allocation.IsValid()) {
                    (void)sink.Release(res.allocation, rhi::GpuRetirementToken{});
                }
                if (res.texture.IsValid()) {
                    device.DestroyTexture(res.texture);
                }
                if (res.buffer.IsValid()) {
                    device.DestroyBuffer(res.buffer);
                }
            }
            device.ReleaseBackingBlock(created.backingBlock);
            for (auto& prior : createdThisCall) {
                for (auto& res : prior.resources) {
                    if (res.allocation.IsValid()) {
                        (void)sink.Release(res.allocation, rhi::GpuRetirementToken{});
                    }
                    if (res.texture.IsValid()) {
                        device.DestroyTexture(res.texture);
                    }
                    if (res.buffer.IsValid()) {
                        device.DestroyBuffer(res.buffer);
                    }
                }
                if (prior.backingBlock.IsValid()) {
                    device.ReleaseBackingBlock(prior.backingBlock);
                }
            }
            return Result<PhysicalizeResult>::Err(store.GetError(), std::string(store.GetMessage()));
        }

        createdThisCall.push_back(std::move(created));

        // Record alias hazards for diagnostics if physical aliasing is enabled. The actual
        // barrier is emitted by Execute (Batch 4) — this record is for debug dump and failure
        // attribution.
        if (physicalAliasingForMembers && group.members.size() > 1) {
            // For each consecutive pair in member order, record an alias hazard.
            for (std::size_t mi = 1; mi < group.members.size(); ++mi) {
                frame_graph::FrameGraphAliasHazard hazard{
                    .aliasGroupIndex = gi,
                    .beforeResource = group.members[mi - 1],
                    .afterResource = group.members[mi],
                    .reason = "aliasing enabled: backing range reuse between group members",
                };
                result.physicalization.aliasHazards.push_back(hazard);
            }

            // Build ready-to-emit alias barriers. Each barrier covers the full backing range
            // (the group's merged backing size); D3D12 / Vulkan aliasing barriers operate on the
            // whole backing region between the before and after resources. The after-resource's
            // first-use pass index drives when Execute emits the barrier.
            for (std::size_t mi = 1; mi < group.members.size(); ++mi) {
                const auto beforeHandle = group.members[mi - 1];
                const auto afterHandle = group.members[mi];

                rhi::RhiAliasedResourceRef beforeRef;
                auto beforeTexIt = result.physicalization.textureHandles.find(beforeHandle);
                auto beforeBufIt = result.physicalization.bufferHandles.find(beforeHandle);
                if (beforeTexIt != result.physicalization.textureHandles.end()) {
                    beforeRef.kind = rhi::RhiAliasedResourceKind::Texture;
                    beforeRef.texture = beforeTexIt->second;
                } else if (beforeBufIt != result.physicalization.bufferHandles.end()) {
                    beforeRef.kind = rhi::RhiAliasedResourceKind::Buffer;
                    beforeRef.buffer = beforeBufIt->second;
                }

                rhi::RhiAliasedResourceRef afterRef;
                auto afterTexIt = result.physicalization.textureHandles.find(afterHandle);
                auto afterBufIt = result.physicalization.bufferHandles.find(afterHandle);
                if (afterTexIt != result.physicalization.textureHandles.end()) {
                    afterRef.kind = rhi::RhiAliasedResourceKind::Texture;
                    afterRef.texture = afterTexIt->second;
                } else if (afterBufIt != result.physicalization.bufferHandles.end()) {
                    afterRef.kind = rhi::RhiAliasedResourceKind::Buffer;
                    afterRef.buffer = afterBufIt->second;
                }
                if (!afterRef.IsValid()) {
                    // Without an after handle we cannot emit a real barrier; skip and rely on
                    // the hazard record for diagnostics.
                    continue;
                }

                std::uint32_t afterPassIndex = frame_graph::kInvalidPassIndex;
                const auto* firstUse = frame_graph::FindFirstUse(compilePlan, afterHandle);
                if (firstUse != nullptr) {
                    // FindFirstUse iterates live passes in execution order; locate the pass index.
                    for (const auto passIndex : compilePlan.execution.passes) {
                        if (passIndex >= compilePlan.passes.size()) {
                            continue;
                        }
                        const auto& pass = compilePlan.passes[passIndex];
                        for (const auto& use : pass.uses) {
                            if (use.resource == afterHandle) {
                                afterPassIndex = pass.passIndex;
                                break;
                            }
                        }
                        if (afterPassIndex != frame_graph::kInvalidPassIndex) {
                            break;
                        }
                    }
                }

                frame_graph::FrameGraphAliasBarrier barrier{
                    .aliasGroupIndex = gi,
                    .backingBlock = created.backingBlock,
                    .offset = 0,
                    .size = group.mergedBackingSize,
                    .before = beforeRef,
                    .after = afterRef,
                    .afterPassIndex = afterPassIndex,
                    .reason = "aliasing barrier: backing range reuse between group members",
                };
                result.physicalization.aliasBarriers.push_back(barrier);
            }
        }
    }

    (void)anyNewAllocation;
    return Result<PhysicalizeResult>::Ok(std::move(result));
}

} // namespace duct::render_transient_runtime
