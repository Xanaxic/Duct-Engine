#include "frame_graph_physicalization_planner.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace duct::frame_graph {

namespace {

[[nodiscard]] auto IsPlacedAllocatableKind(ResourceKind kind) noexcept -> bool {
    return kind == ResourceKind::TransientTexture || kind == ResourceKind::TransientBuffer;
}

[[nodiscard]] auto IsUnsupportedTransientKind(ResourceKind kind) noexcept -> bool {
    return kind == ResourceKind::ScratchBuffer || kind == ResourceKind::AccelerationStructure;
}

[[nodiscard]] auto MakeRhiTextureDesc(const ResourceRecord& resource) -> rhi::TextureDesc {
    rhi::TextureDesc desc{};
    desc.width = resource.width;
    desc.height = resource.height;
    desc.depth = resource.depth;
    desc.mipLevels = resource.mipLevels;
    desc.arrayLayers = resource.arrayLayers;
    desc.format = resource.format;
    desc.dimension = resource.dimension;
    desc.usage = resource.textureUsage;
    desc.samples = resource.samples;
    desc.optimizedClearValue = resource.optimizedClearValue;
    desc.debugName = resource.name.c_str();
    return desc;
}

[[nodiscard]] auto MakeRhiBufferDesc(const ResourceRecord& resource) -> rhi::BufferDesc {
    rhi::BufferDesc desc{};
    desc.size = resource.sizeBytes;
    desc.usage = resource.bufferUsage;
    desc.memoryUsage = resource.memoryUsage;
    desc.debugName = resource.name.c_str();
    return desc;
}

[[nodiscard]] auto QueryPlacedRequirements(rhi::Device& device, const ResourceRecord& resource)
    -> Result<rhi::PlacedResourceRequirements> {
    const auto domain = rhi::GpuMemoryDomain::TransientFrame;
    if (resource.kind == ResourceKind::TransientTexture) {
        return device.GetPlacedTextureRequirements(MakeRhiTextureDesc(resource), domain);
    }
    return device.GetPlacedBufferRequirements(MakeRhiBufferDesc(resource), domain);
}

// Check whether a format has a stencil aspect in addition to depth. The current RHI Format enum
// only has depth-only formats (D32_SFloat, D16_UNorm), so this always returns false today.
// The rule exists so that when packed depth-stencil formats (e.g. D24_UNorm_S8_UInt) are added,
// aliasing cannot silently approve a depth-only clear on a dual-aspect resource.
[[nodiscard]] auto FormatHasStencilAspect(rhi::Format format) noexcept -> bool {
    // No current Format has a stencil aspect. When one is added, list it here.
    (void)format;
    return false;
}

// Determine the first-use initialization policy for a resource by inspecting its first live use.
// A resource aliasing a reused backing range must prove its first use fully overwrites, clears or
// discards the range; otherwise it cannot join an alias group.
[[nodiscard]] auto ComputeInitializationPolicy(const CompilePlan& plan,
                                               const ResourceRecord& resource)
    -> TransientInitializationPolicy {
    const auto firstUse = FindFirstUse(plan, resource.handle);
    if (firstUse == nullptr) {
        return TransientInitializationPolicy::Uninitialized;
    }
    switch (firstUse->kind) {
    case UseKind::ColorAttachment:
        if (firstUse->loadOp == rhi::LoadOp::Clear) {
            return TransientInitializationPolicy::Clear;
        }
        if (firstUse->loadOp == rhi::LoadOp::DontCare) {
            return TransientInitializationPolicy::Discard;
        }
        return TransientInitializationPolicy::Uninitialized;
    case UseKind::DepthAttachment:
        if (firstUse->loadOp == rhi::LoadOp::Clear) {
            // Depth-stencil dual-aspect rule: a clear on a depth-stencil format must cover BOTH
            // aspects. The current FrameGraph LoadOp/StoreOp model has no separate stencil
            // loadOp, so a Clear on a dual-aspect format is only safe if the format has no
            // stencil aspect. When stencil-bearing formats are added, a Clear that does not also
            // clear stencil must return Uninitialized (rejecting aliasing).
            if (FormatHasStencilAspect(resource.format)) {
                return TransientInitializationPolicy::Uninitialized;
            }
            return TransientInitializationPolicy::Clear;
        }
        if (firstUse->loadOp == rhi::LoadOp::DontCare) {
            if (FormatHasStencilAspect(resource.format)) {
                return TransientInitializationPolicy::Uninitialized;
            }
            return TransientInitializationPolicy::Discard;
        }
        return TransientInitializationPolicy::Uninitialized;
    case UseKind::Write:
    case UseKind::AccelerationStructureBuild:
    case UseKind::AccelerationStructureUpdate:
        // A generic Write/ASBuild/ASUpdate is only a safe aliasing initialization if the plan can
        // prove it fully overwrites the entire backing range. The current FrameGraph use record
        // does not carry a "full overwrite" proof flag, so we cannot prove full coverage and
        // must reject aliasing. When a FullOverwrite proof is added to ResourceUse
        // (e.g. a bool flag set by Copy/write-during-pass that covers the whole resource), this
        // branch can return FullOverwrite for proven cases.
        return TransientInitializationPolicy::Uninitialized;
    default:
        return TransientInitializationPolicy::Uninitialized;
    }
}

struct PlannableResource {
    ResourceHandle handle = kInvalidResourceHandle;
    std::uint32_t resourceIndex = 0;
    rhi::PlacedResourceRequirements requirements{};
    rhi::TextureDesc textureDesc{};
    rhi::BufferDesc bufferDesc{};
    std::string debugName;
    ResourceLifetimeInterval interval{};
    TransientInitializationPolicy initPolicy = TransientInitializationPolicy::Uninitialized;
};

[[nodiscard]] auto IntervalsOverlap(const ResourceLifetimeInterval& a,
                                    const ResourceLifetimeInterval& b) noexcept -> bool {
    if (a.firstUsePassIndex == kInvalidPassIndex || b.firstUsePassIndex == kInvalidPassIndex) {
        return false;
    }
    return !(a.lastUsePassIndex < b.firstUsePassIndex || b.lastUsePassIndex < a.firstUsePassIndex);
}

[[nodiscard]] auto LifetimePrecedes(const QueuePlan& plan, ResourceHandle a, ResourceHandle b)
    -> bool {
    const auto lookup = [&](auto handle) -> const QueueResourceUse& {
        return *std::ranges::lower_bound(plan.resources, handle, {}, &QueueResourceUse::resource);
    };
    for (const auto& last : lookup(a).ranges) {
        if (last.lastUsePassIndex == kInvalidPassIndex)
            continue;
        for (const auto& first : lookup(b).ranges) {
            if (first.firstUsePassIndex != kInvalidPassIndex &&
                !HappensBefore(plan, last.lastUsePassIndex, first.firstUsePassIndex))
                return false;
        }
    }
    return true;
}

[[nodiscard]] auto CanAliasBackingRange(const PlannableResource& resource) noexcept -> bool {
    return resource.initPolicy != TransientInitializationPolicy::Uninitialized;
}

struct MergeAttempt {
    std::optional<rhi::MergedBackingRequirement> merged = std::nullopt;
    // Non-empty only when the RHI rejected the union. Lifetime overlap and unprovable
    // initialization are ordinary "not this group" outcomes and leave this empty.
    std::string rhiRejectionReason{};
};

// Check whether a candidate can join an existing alias group: intervals must not overlap with any
// current member, and the RHI must accept the merged requirements. An RHI rejection carries the
// device's reason so the sole-occupant group created for the candidate can explain why.
[[nodiscard]] auto TryMergeIntoGroup(rhi::Device& device,
                                     const std::vector<PlannableResource>& groupMembers,
                                     const PlannableResource& candidate, const QueuePlan& schedule)
    -> MergeAttempt {
    if (!CanAliasBackingRange(candidate)) {
        return {};
    }
    for (const auto& member : groupMembers) {
        if (!CanAliasBackingRange(member)) {
            return {};
        }
        if (schedule.batches.empty()
                ? IntervalsOverlap(member.interval, candidate.interval)
                : !LifetimePrecedes(schedule, member.handle, candidate.handle)) {
            return {};
        }
    }
    std::vector<rhi::PlacedResourceRequirements> unionReqs;
    unionReqs.reserve(groupMembers.size() + 1);
    for (const auto& member : groupMembers) {
        unionReqs.push_back(member.requirements);
    }
    unionReqs.push_back(candidate.requirements);
    auto mergeResult = device.MergePlacedRequirements(unionReqs);
    if (mergeResult.IsErr()) {
        return MergeAttempt{.rhiRejectionReason = std::string(mergeResult.GetError().Message())};
    }
    auto merged = std::move(mergeResult).Unwrap();
    if (!merged.compatible) {
        return MergeAttempt{
            .rhiRejectionReason = merged.rejectionReason != nullptr
                                      ? std::string(merged.rejectionReason)
                                      : "RHI rejected the merged backing requirement",
        };
    }
    return MergeAttempt{.merged = std::move(merged)};
}

} // namespace

auto BuildPhysicalizationPlan(const CompilePlan& plan, rhi::Device& device,
                              const TransientBudgetInput& budgetInput)
    -> Result<PhysicalizationPlan> {
    PhysicalizationPlan result;
    result.localGrowthBudgetBytes = budgetInput.localGrowthBudgetBytes;
    result.sampleRevision = budgetInput.sampleRevision;

    // Collect plannable resources with their RHI requirements and initialization proof.
    std::vector<PlannableResource> plannable;
    for (std::uint32_t resourceIdx = 0; resourceIdx < plan.resources.size(); ++resourceIdx) {
        const auto& resource = plan.resources[resourceIdx];
        if (resource.lifetimeInterval.firstUsePassIndex == kInvalidPassIndex) {
            continue;
        }
        if (IsUnsupportedTransientKind(resource.kind) &&
            !resource.accelerationStructure.IsValid()) {
            return Result<PhysicalizationPlan>::Err(
                ErrorCode::InvalidData,
                "BuildPhysicalizationPlan: resource " + resource.name + " (" +
                    std::to_string(resource.handle) +
                    ") requires transient physicalization for unsupported scratch/acceleration "
                    "structure storage",
                duct::ErrorSubsystem::Rendering);
        }
        if (!IsPlacedAllocatableKind(resource.kind)) {
            continue;
        }
        auto reqResult = QueryPlacedRequirements(device, resource);
        if (reqResult.IsErr()) {
            return duct::PropagateError(std::move(reqResult).TakeError(),
                                        "BuildPhysicalizationPlan: resource " + resource.name +
                                            " (" + std::to_string(resource.handle) +
                                            ") placed requirement query failed");
        }
        const auto initPolicy = ComputeInitializationPolicy(plan, resource);
        rhi::TextureDesc textureDesc{};
        rhi::BufferDesc bufferDesc{};
        if (resource.kind == ResourceKind::TransientTexture) {
            textureDesc = MakeRhiTextureDesc(resource);
        } else {
            bufferDesc = MakeRhiBufferDesc(resource);
        }
        plannable.push_back(PlannableResource{
            .handle = resource.handle,
            .resourceIndex = resourceIdx,
            .requirements = reqResult.Unwrap(),
            .textureDesc = textureDesc,
            .bufferDesc = bufferDesc,
            .debugName = resource.name,
            .interval = resource.lifetimeInterval,
            .initPolicy = initPolicy,
        });
    }

    // Deterministic sort: first-use ascending, then required size descending, then handle
    // ascending.
    std::sort(plannable.begin(), plannable.end(),
              [](const PlannableResource& a, const PlannableResource& b) {
                  if (a.interval.firstUsePassIndex != b.interval.firstUsePassIndex) {
                      return a.interval.firstUsePassIndex < b.interval.firstUsePassIndex;
                  }
                  if (a.requirements.requiredAllocationSize !=
                      b.requirements.requiredAllocationSize) {
                      return a.requirements.requiredAllocationSize >
                             b.requirements.requiredAllocationSize;
                  }
                  return a.handle < b.handle;
              });

    // Greedy linear-scan placement. Each alias group holds non-overlapping resources whose merged
    // requirements the RHI accepts. A resource whose first-use initialization is Uninitialized
    // cannot join an alias group (its content would be undefined after aliasing).
    std::vector<std::vector<PlannableResource>> groupMembers;
    std::uint32_t nextGroupIndex = 0;

    for (const auto& candidate : plannable) {
        const bool canAlias = budgetInput.enableAliasing && CanAliasBackingRange(candidate);

        std::uint32_t joinedGroupIndex = kInvalidResourceIndex;
        rhi::MergedBackingRequirement merged{};
        std::string rhiRejectionReason;

        if (canAlias) {
            for (std::size_t gi = 0; gi < groupMembers.size(); ++gi) {
                if (groupMembers[gi].empty()) {
                    continue;
                }
                const auto& firstMember = groupMembers[gi].front();
                if (firstMember.requirements.resourceKind != candidate.requirements.resourceKind) {
                    continue;
                }
                auto attempt =
                    TryMergeIntoGroup(device, groupMembers[gi], candidate, plan.queuePlan);
                if (attempt.merged.has_value()) {
                    joinedGroupIndex = static_cast<std::uint32_t>(gi);
                    merged = std::move(attempt.merged).value();
                    break;
                }
                if (!attempt.rhiRejectionReason.empty()) {
                    rhiRejectionReason = std::move(attempt.rhiRejectionReason);
                }
            }
        }

        if (joinedGroupIndex == kInvalidResourceIndex) {
            AliasGroup newGroup{
                .groupIndex = nextGroupIndex++,
                .members = {candidate.handle},
                .mergedBackingSize = candidate.requirements.requiredAllocationSize,
                .mergedBackingAlignment = candidate.requirements.backingBlockAlignment,
                .mergedCompatibilityKey = candidate.requirements.memoryCompatibilityMask,
                .budgetClass = rhi::GpuMemoryBudgetClass::Transient,
                .rejectionReason = std::move(rhiRejectionReason),
            };
            result.aliasGroups.push_back(newGroup);
            groupMembers.push_back({candidate});
        } else {
            auto& group = result.aliasGroups[joinedGroupIndex];
            group.members.push_back(candidate.handle);
            group.mergedBackingSize = merged.requiredAllocationSize;
            group.mergedBackingAlignment = merged.backingBlockAlignment;
            group.mergedCompatibilityKey = merged.memoryCompatibilityMask;
            groupMembers[joinedGroupIndex].push_back(candidate);
        }
    }

    // Build per-resource allocations from the alias groups.
    std::uint32_t allocIndex = 0;
    std::uint64_t totalBytes = 0;
    for (std::size_t gi = 0; gi < result.aliasGroups.size(); ++gi) {
        const auto& group = result.aliasGroups[gi];
        totalBytes += group.mergedBackingSize;
        std::uint64_t offset = 0;
        for (const auto memberHandle : group.members) {
            const auto* resource = FindResourceRecord(plan, memberHandle);
            if (resource == nullptr) {
                continue;
            }
            // Find this member's requirements for the offset/alignment.
            const PlannableResource* member = nullptr;
            for (const auto& p : plannable) {
                if (p.handle == memberHandle) {
                    member = &p;
                    break;
                }
            }
            if (member == nullptr) {
                return Result<PhysicalizationPlan>::Err(
                    ErrorCode::InvalidData,
                    "BuildPhysicalizationPlan: group " + std::to_string(group.groupIndex) +
                        " member " + std::to_string(memberHandle) +
                        " has no placed requirement record",
                    duct::ErrorSubsystem::Rendering);
            }
            const bool aliases = group.members.size() > 1;
            if (aliases) {
                // Aliasing: all members share the same backing range starting at offset 0.
                // They do NOT sub-allocate sequential offsets — the whole point of aliasing is
                // that their lifetimes don't overlap, so they reuse the same physical bytes.
                offset = 0;
            } else {
                // Sole-occupant: align and advance for any future sole-occupant member (though
                // a sole-occupant group has only one member, this keeps the loop generic).
                const auto memberAlignment = member->requirements.requiredAllocationAlignment;
                offset = (offset + memberAlignment - 1) & ~(memberAlignment - 1);
            }
            TransientAllocation allocation{
                .resource = memberHandle,
                .allocationIndex = allocIndex++,
                .lifetimeInterval = resource->lifetimeInterval,
                .aliasesPhysicalMemory = aliases,
                .aliasGroupIndex = static_cast<std::uint32_t>(gi),
                .backingBlockSize = group.mergedBackingSize,
                .backingBlockAlignment = group.mergedBackingAlignment,
                .backingBlockOffset = offset,
                .placedResourceKind = resource->kind,
                .budgetClass = rhi::GpuMemoryBudgetClass::Transient,
                .initializationPolicy = member->initPolicy,
                .compatibilityKey = member->requirements.memoryCompatibilityMask,
            };
            result.allocations.push_back(allocation);
            result.placedResourceRequirements.push_back(PlacedResourceRequirement{
                .resource = memberHandle,
                .kind = resource->kind,
                .requirements = member->requirements,
                .lifetimeInterval = member->interval,
                .initializationPolicy = member->initPolicy,
                .textureDesc = member->textureDesc,
                .bufferDesc = member->bufferDesc,
                .debugName = member->debugName,
            });
            if (!aliases) {
                offset += member->requirements.requiredAllocationSize;
            }
        }
    }

    // Zero leaves the dedicated ceiling unconfigured. Real RHI allocation can still fail after
    // this admission check succeeds.
    if (budgetInput.transientBudgetBytes > 0 && totalBytes > budgetInput.transientBudgetBytes) {
        std::ostringstream oss;
        oss << "transient budget exceeded: required=" << totalBytes
            << " budget=" << budgetInput.transientBudgetBytes << " bytes";
        return Result<PhysicalizationPlan>::Err(ErrorCode::InvalidData, oss.str(),
                                                duct::ErrorSubsystem::Rendering);
    }

    // Set the policy based on whether aliasing was attempted.
    bool anyAliased = false;
    for (const auto& group : result.aliasGroups) {
        if (group.members.size() > 1) {
            anyAliased = true;
            break;
        }
    }
    if (budgetInput.enableAliasing && anyAliased) {
        result.policy = AliasPolicy::PhysicalAliasingEnabled;
        result.policyReason = "alias groups formed from non-overlapping lifetimes";
    } else if (budgetInput.enableAliasing) {
        result.policy = AliasPolicy::PhysicalAliasingEnabled;
        result.policyReason = "aliasing enabled but no non-overlapping candidates found";
    } else {
        result.policy = AliasPolicy::ConservativeNoReuse;
        result.policyReason = "aliasing disabled by policy";
    }

    return Result<PhysicalizationPlan>::Ok(std::move(result));
}

} // namespace duct::frame_graph
