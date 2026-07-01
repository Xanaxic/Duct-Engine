#include "frame_graph_physicalization_planner.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace duct::frame_graph {

namespace {

[[nodiscard]] auto IsPlacedAllocatableKind(FrameGraphResourceKind kind) noexcept -> bool {
    // Only textures and buffers have a placed-requirement query. Acceleration structures need
    // native AS ownership (not yet available) and are left as sole-occupant, non-aliased.
    return kind == FrameGraphResourceKind::TransientTexture ||
           kind == FrameGraphResourceKind::TransientBuffer ||
           kind == FrameGraphResourceKind::ScratchBuffer;
}

[[nodiscard]] auto RhiKindFor(FrameGraphResourceKind kind) noexcept -> rhi::RhiPlacedResourceKind {
    if (kind == FrameGraphResourceKind::TransientTexture) {
        return rhi::RhiPlacedResourceKind::Texture;
    }
    return rhi::RhiPlacedResourceKind::Buffer;
}

[[nodiscard]] auto MakeRhiTextureDesc(const FrameGraphResourceRecord& resource) -> rhi::TextureDesc {
    rhi::TextureDesc desc{};
    desc.width = resource.width;
    desc.height = resource.height;
    desc.format = resource.format;
    desc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::ColorAttachment;
    desc.debugName = resource.name.c_str();
    return desc;
}

[[nodiscard]] auto MakeRhiBufferDesc(const FrameGraphResourceRecord& resource) -> rhi::BufferDesc {
    rhi::BufferDesc desc{};
    desc.size = resource.sizeBytes;
    desc.usage = resource.bufferUsage;
    if (desc.usage == rhi::BufferUsage::None) {
        desc.usage = rhi::BufferUsage::Storage;
    }
    desc.memoryUsage = resource.memoryUsage;
    desc.debugName = resource.name.c_str();
    return desc;
}

[[nodiscard]] auto QueryPlacedRequirements(rhi::RHIDevice& device,
                                           const FrameGraphResourceRecord& resource)
    -> Result<rhi::RhiPlacedResourceRequirements> {
    const auto domain = rhi::GpuMemoryDomain::TransientFrame;
    if (resource.kind == FrameGraphResourceKind::TransientTexture) {
        return device.GetPlacedTextureRequirements(MakeRhiTextureDesc(resource), domain);
    }
    return device.GetPlacedBufferRequirements(MakeRhiBufferDesc(resource), domain);
}

// Determine the first-use initialization policy for a resource by inspecting its first live use.
// A resource aliasing a reused backing range must prove its first use fully overwrites, clears or
// discards the range; otherwise it cannot join an alias group.
[[nodiscard]] auto ComputeInitializationPolicy(const FrameGraphCompilePlan& plan,
                                               const FrameGraphResourceRecord& resource)
    -> FrameGraphTransientInitializationPolicy {
    const auto firstUse = FindFirstUse(plan, resource.handle);
    if (firstUse == nullptr) {
        return FrameGraphTransientInitializationPolicy::Uninitialized;
    }
    switch (firstUse->kind) {
    case FrameGraphUseKind::ColorAttachment:
        if (firstUse->loadOp == rhi::LoadOp::Clear) {
            return FrameGraphTransientInitializationPolicy::Clear;
        }
        if (firstUse->loadOp == rhi::LoadOp::DontCare) {
            return FrameGraphTransientInitializationPolicy::Discard;
        }
        return FrameGraphTransientInitializationPolicy::Uninitialized;
    case FrameGraphUseKind::DepthAttachment:
        if (firstUse->loadOp == rhi::LoadOp::Clear) {
            return FrameGraphTransientInitializationPolicy::Clear;
        }
        if (firstUse->loadOp == rhi::LoadOp::DontCare) {
            return FrameGraphTransientInitializationPolicy::Discard;
        }
        return FrameGraphTransientInitializationPolicy::Uninitialized;
    case FrameGraphUseKind::Write:
    case FrameGraphUseKind::AccelerationStructureBuild:
    case FrameGraphUseKind::AccelerationStructureUpdate:
        return FrameGraphTransientInitializationPolicy::FullOverwrite;
    default:
        return FrameGraphTransientInitializationPolicy::Uninitialized;
    }
}

struct PlannableResource {
    ResourceHandle handle = kInvalidResourceHandle;
    std::uint32_t resourceIndex = 0;
    rhi::RhiPlacedResourceRequirements requirements{};
    FrameGraphResourceLifetimeInterval interval{};
    FrameGraphTransientInitializationPolicy initPolicy =
        FrameGraphTransientInitializationPolicy::Uninitialized;
};

[[nodiscard]] auto IntervalsOverlap(const FrameGraphResourceLifetimeInterval& a,
                                    const FrameGraphResourceLifetimeInterval& b) noexcept -> bool {
    if (a.firstUsePassIndex == kInvalidPassIndex || b.firstUsePassIndex == kInvalidPassIndex) {
        return false;
    }
    return !(a.lastUsePassIndex < b.firstUsePassIndex || b.lastUsePassIndex < a.firstUsePassIndex);
}

// Check whether a candidate can join an existing alias group: intervals must not overlap with any
// current member, and the RHI must accept the merged requirements.
[[nodiscard]] auto
TryMergeIntoGroup(rhi::RHIDevice& device,
                  const std::vector<PlannableResource>& groupMembers,
                  const PlannableResource& candidate) -> std::optional<rhi::RhiMergedBackingRequirement> {
    for (const auto& member : groupMembers) {
        if (IntervalsOverlap(member.interval, candidate.interval)) {
            return std::nullopt;
        }
    }
    std::vector<rhi::RhiPlacedResourceRequirements> unionReqs;
    unionReqs.reserve(groupMembers.size() + 1);
    for (const auto& member : groupMembers) {
        unionReqs.push_back(member.requirements);
    }
    unionReqs.push_back(candidate.requirements);
    auto mergeResult = device.MergePlacedRequirements(unionReqs);
    if (mergeResult.IsErr() || !mergeResult.Unwrap().compatible) {
        return std::nullopt;
    }
    return mergeResult.Unwrap();
}

} // namespace

auto BuildPhysicalizationPlan(const FrameGraphCompilePlan& plan, rhi::RHIDevice& device,
                              const FrameGraphTransientBudgetInput& budgetInput)
    -> Result<FrameGraphPhysicalizationPlan> {
    FrameGraphPhysicalizationPlan result;

    // Collect plannable resources with their RHI requirements and initialization proof.
    std::vector<PlannableResource> plannable;
    for (std::uint32_t resourceIdx = 0; resourceIdx < plan.resources.size(); ++resourceIdx) {
        const auto& resource = plan.resources[resourceIdx];
        if (!IsPlacedAllocatableKind(resource.kind)) {
            continue;
        }
        if (resource.lifetimeInterval.firstUsePassIndex == kInvalidPassIndex) {
            continue;
        }
        auto reqResult = QueryPlacedRequirements(device, resource);
        if (reqResult.IsErr()) {
            result.diagnostics.push_back("resource " + resource.name + " (" +
                                         std::to_string(resource.handle) +
                                         "): placed requirement query failed: " +
                                         std::string(reqResult.GetMessage()));
            continue;
        }
        plannable.push_back(PlannableResource{
            .handle = resource.handle,
            .resourceIndex = resourceIdx,
            .requirements = reqResult.Unwrap(),
            .interval = resource.lifetimeInterval,
            .initPolicy = ComputeInitializationPolicy(plan, resource),
        });
    }

    // Deterministic sort: first-use ascending, then required size descending, then handle ascending.
    std::sort(plannable.begin(), plannable.end(), [](const PlannableResource& a,
                                                      const PlannableResource& b) {
        if (a.interval.firstUsePassIndex != b.interval.firstUsePassIndex) {
            return a.interval.firstUsePassIndex < b.interval.firstUsePassIndex;
        }
        if (a.requirements.requiredAllocationSize != b.requirements.requiredAllocationSize) {
            return a.requirements.requiredAllocationSize > b.requirements.requiredAllocationSize;
        }
        return a.handle < b.handle;
    });

    // Greedy linear-scan placement. Each alias group holds non-overlapping resources whose merged
    // requirements the RHI accepts. A resource whose first-use initialization is Uninitialized
    // cannot join an alias group (its content would be undefined after aliasing).
    std::vector<std::vector<PlannableResource>> groupMembers;
    std::uint32_t nextGroupIndex = 0;

    for (const auto& candidate : plannable) {
        const bool canAlias = budgetInput.enableAliasing &&
                              candidate.initPolicy !=
                                  FrameGraphTransientInitializationPolicy::Uninitialized;

        std::uint32_t joinedGroupIndex = kInvalidResourceIndex;
        rhi::RhiMergedBackingRequirement merged{};

        if (canAlias) {
            for (std::size_t gi = 0; gi < groupMembers.size(); ++gi) {
                if (groupMembers[gi].empty()) {
                    continue;
                }
                const auto& firstMember = groupMembers[gi].front();
                if (firstMember.requirements.resourceKind != candidate.requirements.resourceKind) {
                    continue;
                }
                auto mergeOpt = TryMergeIntoGroup(device, groupMembers[gi], candidate);
                if (mergeOpt.has_value()) {
                    joinedGroupIndex = static_cast<std::uint32_t>(gi);
                    merged = mergeOpt.value();
                    break;
                }
            }
        }

        if (joinedGroupIndex == kInvalidResourceIndex) {
            FrameGraphAliasGroup newGroup{
                .groupIndex = nextGroupIndex++,
                .members = {candidate.handle},
                .mergedBackingSize = candidate.requirements.requiredAllocationSize,
                .mergedBackingAlignment = candidate.requirements.backingBlockAlignment,
                .mergedCompatibilityKey = candidate.requirements.memoryCompatibilityMask,
                .budgetClass = rhi::GpuMemoryBudgetClass::Transient,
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
            std::uint64_t memberSize = 0;
            std::uint64_t memberAlignment = 1;
            std::uint32_t compatKey = 0;
            for (const auto& p : plannable) {
                if (p.handle == memberHandle) {
                    memberSize = p.requirements.requiredAllocationSize;
                    memberAlignment = p.requirements.requiredAllocationAlignment;
                    compatKey = p.requirements.memoryCompatibilityMask;
                    break;
                }
            }
            // Align offset to member alignment.
            offset = (offset + memberAlignment - 1) & ~(memberAlignment - 1);
            const bool aliases = group.members.size() > 1;
            FrameGraphTransientAllocation allocation{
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
                .initializationPolicy =
                    aliases ? ComputeInitializationPolicy(plan, *resource)
                            : FrameGraphTransientInitializationPolicy::Uninitialized,
                .compatibilityKey = compatKey,
            };
            result.allocations.push_back(allocation);
            offset += memberSize;
        }
    }

    result.totalTransientBytes = totalBytes;
    result.budgetBytes = budgetInput.transientBudgetBytes;

    // Budget enforcement. When the budget is declared (non-zero) and exceeded, the planner fails
    // with a diagnostic. The advisory budget snapshot is not a hard gate — the authoritative
    // failure is the real RHI allocation failure at physicalization time.
    if (budgetInput.transientBudgetBytes > 0 && totalBytes > budgetInput.transientBudgetBytes) {
        result.budgetExceeded = true;
        std::ostringstream oss;
        oss << "transient budget exceeded: required=" << totalBytes
            << " budget=" << budgetInput.transientBudgetBytes << " bytes";
        result.diagnostics.push_back(oss.str());
        if (budgetInput.enableAliasing) {
            result.policy = FrameGraphAliasPolicy::AliasDisabledByCapabilityOrBudget;
            result.policyReason = "transient budget exceeded";
        } else {
            result.policy = FrameGraphAliasPolicy::ConservativeNoReuse;
            result.policyReason = "aliasing disabled by policy";
        }
        return Result<FrameGraphPhysicalizationPlan>::Err(ErrorCode::InvalidData, oss.str());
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
        result.policy = FrameGraphAliasPolicy::PhysicalAliasingEnabled;
        result.policyReason = "alias groups formed from non-overlapping lifetimes";
    } else if (budgetInput.enableAliasing) {
        result.policy = FrameGraphAliasPolicy::PhysicalAliasingEnabled;
        result.policyReason = "aliasing enabled but no non-overlapping candidates found";
    } else {
        result.policy = FrameGraphAliasPolicy::ConservativeNoReuse;
        result.policyReason = "aliasing disabled by policy";
    }

    return Result<FrameGraphPhysicalizationPlan>::Ok(std::move(result));
}

} // namespace duct::frame_graph
