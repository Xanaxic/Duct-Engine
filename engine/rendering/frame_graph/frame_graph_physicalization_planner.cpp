#include "frame_graph_physicalization_planner.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

namespace duct::frame_graph {

namespace {

[[nodiscard]] auto IsPlacedAllocatableKind(ResourceKind kind) noexcept -> bool {
    return kind == ResourceKind::TransientTexture || kind == ResourceKind::TransientBuffer ||
           kind == ResourceKind::ScratchBuffer;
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
    return desc;
}

[[nodiscard]] auto MakeRhiBufferDesc(const ResourceRecord& resource) -> rhi::BufferDesc {
    rhi::BufferDesc desc{};
    desc.size = resource.sizeBytes;
    desc.usage = resource.bufferUsage;
    desc.memoryUsage = resource.memoryUsage;
    return desc;
}

[[nodiscard]] auto QueryPlacedRequirements(rhi::Device& device, const ResourceRecord& resource)
    -> Result<rhi::PlacedResourceRequirements> {
    const auto domain = rhi::GpuMemoryDomain::TransientFrame;
    if (resource.kind == ResourceKind::TransientTexture) {
        auto desc = MakeRhiTextureDesc(resource);
        desc.debugName = resource.name.c_str();
        return device.GetPlacedTextureRequirements(desc, domain);
    }
    auto desc = MakeRhiBufferDesc(resource);
    desc.debugName = resource.name.c_str();
    return device.GetPlacedBufferRequirements(desc, domain);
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
    const auto first = resource.lifetimeInterval.firstUsePassIndex;
    if (first == kInvalidPassIndex) {
        return TransientInitializationPolicy::Uninitialized;
    }
    const auto& uses = plan.passes[first].uses;
    if (resource.kind == ResourceKind::ScratchBuffer) {
        for (const auto& use : uses) {
            if (use.resource == resource.handle)
                break;
            if (use.scratch == resource.handle)
                return use.kind == UseKind::AccelerationStructureBuild
                           ? TransientInitializationPolicy::Discard
                           : TransientInitializationPolicy::Uninitialized;
        }
        return TransientInitializationPolicy::Uninitialized;
    }
    const auto firstUse = std::ranges::find(uses, resource.handle, &ResourceUse::resource);
    if (firstUse == uses.end())
        return TransientInitializationPolicy::Uninitialized;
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
        return firstUse->fullOverwrite ? TransientInitializationPolicy::FullOverwrite
                                       : TransientInitializationPolicy::Uninitialized;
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
    std::uint64_t scratchWorkspaceCapacity = 0;
};

[[nodiscard]] auto WorkspaceCapacity(const ResourceRecord& resource) noexcept -> std::uint64_t {
    if (resource.kind == ResourceKind::ScratchBuffer)
        if (const auto workspace = resource.scratchWorkspace.lock())
            return workspace->capacityBytes;
    return 0;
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

constexpr std::uint64_t kPackedBlockLimit = 64ULL * 1024 * 1024;

[[nodiscard]] auto CheckedAdd(std::uint64_t a, std::uint64_t b) -> std::optional<std::uint64_t> {
    if (b > (std::numeric_limits<std::uint64_t>::max)() - a)
        return std::nullopt;
    return a + b;
}

[[nodiscard]] auto Align(std::uint64_t n, std::uint64_t alignment) -> std::optional<std::uint64_t> {
    return CheckedAdd(n, (alignment - n % alignment) % alignment);
}

[[nodiscard]] auto Overflow() -> Error {
    return Error(ErrorCode::InvalidData, "Transient placement byte arithmetic overflow",
                 ErrorSubsystem::Rendering);
}

struct PlacedMember {
    std::size_t index = 0;
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
};

struct WorkingBlock {
    rhi::MergedBackingRequirement requirements;
    std::uint64_t capacity = 0;
    std::uint64_t highWater = 0;
    std::vector<PlacedMember> members;
    const char* rejectionReason = nullptr;
};

[[nodiscard]] bool Precedes(const QueuePlan& queues, const PlannableResource& a,
                            const PlannableResource& b) {
    return queues.batches.empty() ? a.interval.lastUsePassIndex < b.interval.firstUsePassIndex
                                  : LifetimePrecedes(queues, a.handle, b.handle);
}

[[nodiscard]] bool CanReuse(const QueuePlan& queues, const PlannableResource& a,
                            const PlannableResource& b) {
    return a.initPolicy != TransientInitializationPolicy::Uninitialized &&
           b.initPolicy != TransientInitializationPolicy::Uninitialized &&
           (Precedes(queues, a, b) || Precedes(queues, b, a));
}

[[nodiscard]] auto Merge(rhi::Device& device, const WorkingBlock& block,
                         std::span<const PlannableResource> resources, std::size_t index)
    -> Result<rhi::MergedBackingRequirement> {
    std::vector<rhi::PlacedResourceRequirements> members;
    members.reserve(block.members.size() + 1);
    for (const auto& placed : block.members)
        members.push_back(resources[placed.index].requirements);
    members.push_back(resources[index].requirements);
    auto merged = device.MergePlacedRequirements(members);
    if (merged.IsErr())
        return duct::PropagateError(std::move(merged).TakeError(),
                                    "Transient backing compatibility for " +
                                        resources[index].debugName);
    DUCT_TRY(rhi::Validate(merged.Unwrap()));
    return merged;
}

[[nodiscard]] auto Pack(std::span<const PlannableResource> resources, const QueuePlan& queues,
                        rhi::Device& device, bool allowReuse, bool packOffsets,
                        std::uint64_t minimumFullOverwriteReuseBytes)
    -> Result<std::vector<WorkingBlock>> {
    std::vector<WorkingBlock> blocks;
    const WorkingBlock empty;
    const auto smallOverwrite = [&](const PlannableResource& resource) {
        return resource.initPolicy == TransientInitializationPolicy::FullOverwrite &&
               resource.requirements.requiredAllocationSize < minimumFullOverwriteReuseBytes;
    };
    const auto canOverlap = [&](const PlannableResource& a, const PlannableResource& b) {
        return !smallOverwrite(a) && !smallOverwrite(b) && CanReuse(queues, a, b);
    };
    for (std::size_t i = 0; i < resources.size(); ++i) {
        const auto& candidate = resources[i];
        const auto size = candidate.requirements.requiredAllocationSize;
        DUCT_TRY_ASSIGN(auto single, Merge(device, empty, resources, i));
        if (!single.compatible)
            return Result<std::vector<WorkingBlock>>::Err(
                ErrorCode::InvalidData, "Transient resource has no compatible backing",
                ErrorSubsystem::Rendering);
        // Start with its own size. Large blocks may host successors but must not grow.
        const auto singleton =
            Align(size, single.requiresDedicatedAllocation ? 1 : single.backingBlockAlignment);
        if (!singleton || !CheckedAdd(*singleton, single.backingBlockAlignment))
            return Result<std::vector<WorkingBlock>>::Err(Overflow());
        auto selected = std::tuple{*singleton, *singleton - size, blocks.size(), std::uint64_t{0}};
        auto selectedCapacity = *singleton;
        auto selectedRequirements = single;
        const char* rejectionReason = nullptr;
        if (allowReuse && !single.requiresDedicatedAllocation) {
            for (std::size_t b = 0; b < blocks.size(); ++b) {
                const auto& block = blocks[b];
                if (block.requirements.requiresDedicatedAllocation)
                    continue;
                if (!packOffsets && std::ranges::any_of(block.members, [&](const auto& other) {
                        const auto& member = resources[other.index];
                        return candidate.requirements.resourceKind !=
                                   member.requirements.resourceKind ||
                               !canOverlap(candidate, member);
                    }))
                    continue;
                DUCT_TRY_ASSIGN(auto merged, Merge(device, block, resources, i));
                if (!merged.compatible) {
                    rejectionReason = merged.rejectionReason;
                    continue;
                }
                std::vector<std::uint64_t> offsets{0};
                if (packOffsets) {
                    for (const auto& other : block.members) {
                        for (const auto alignment :
                             {candidate.requirements.requiredAllocationAlignment,
                              (std::max)(merged.linearOptimalGranularity,
                                         candidate.requirements.requiredAllocationAlignment)}) {
                            if (const auto offset = Align(other.end, alignment))
                                offsets.push_back(*offset);
                        }
                    }
                }
                std::ranges::sort(offsets);
                offsets.erase(std::unique(offsets.begin(), offsets.end()), offsets.end());
                for (const auto offset : offsets) {
                    const auto end = CheckedAdd(offset, size);
                    if (!end)
                        continue;
                    const auto highWater = (std::max)(block.highWater, *end);
                    const auto capacity = Align(highWater, merged.backingBlockAlignment);
                    const auto maxCapacity = (std::max)(kPackedBlockLimit, block.capacity);
                    if (!capacity || !CheckedAdd(*capacity, merged.backingBlockAlignment) ||
                        (candidate.scratchWorkspaceCapacity && *capacity > block.capacity) ||
                        (packOffsets && *capacity > maxCapacity))
                        continue;
                    const auto granularity = merged.linearOptimalGranularity;
                    const bool conflicts =
                        std::ranges::any_of(block.members, [&](const auto& other) {
                            const auto& member = resources[other.index];
                            if (offset < other.end && other.begin < *end)
                                return !canOverlap(candidate, member);
                            // Always separate unlike neighbors at page boundaries. This also
                            // keeps byte-disjoint placements free of hidden Vulkan page aliasing.
                            return granularity > 1 &&
                                   candidate.requirements.resourceKind !=
                                       member.requirements.resourceKind &&
                                   offset / granularity <= (other.end - 1) / granularity &&
                                   other.begin / granularity <= (*end - 1) / granularity;
                        });
                    if (conflicts)
                        continue;
                    const auto score =
                        std::tuple{*capacity - block.capacity, *capacity - highWater, b, offset};
                    if (!packOffsets || score < selected) {
                        selected = score;
                        selectedCapacity = *capacity;
                        selectedRequirements = merged;
                    }
                }
                if (!packOffsets && std::get<2>(selected) != blocks.size())
                    break;
            }
        }
        const auto blockIndex = std::get<2>(selected);
        const auto offset = std::get<3>(selected);
        if (blockIndex == blocks.size())
            blocks.emplace_back().rejectionReason = rejectionReason;
        auto& block = blocks[blockIndex];
        block.requirements = selectedRequirements;
        block.capacity = selectedCapacity;
        // Every candidate, including a new block at zero, was range-checked above.
        const auto end = offset + size;
        block.highWater = (std::max)(block.highWater, end);
        block.members.push_back({i, offset, end});
    }
    return Result<std::vector<WorkingBlock>>::Ok(std::move(blocks));
}

[[nodiscard]] auto TotalBytes(const std::vector<WorkingBlock>& blocks) -> Result<std::uint64_t> {
    std::uint64_t total = 0;
    for (const auto& block : blocks) {
        auto next = CheckedAdd(total, block.capacity);
        if (!next)
            return Result<std::uint64_t>::Err(Overflow());
        total = *next;
    }
    return Result<std::uint64_t>::Ok(total);
}

void AppendOwner(std::vector<TransientRangeOwner>& owners, ResourceHandle resource,
                 std::uint64_t offset, std::uint64_t size) {
    if (!owners.empty() && owners.back().resource == resource &&
        owners.back().offset + owners.back().size == offset) {
        owners.back().size += size;
        return;
    }
    owners.push_back({resource, offset, size});
}

void DescribeBlockKey(PhysicalBlockPlan& block, const PhysicalizationPlan& plan) {
    auto& key = block.key;
    key.mergedBackingSize = block.capacity;
    key.mergedBackingAlignment = block.requirements.backingBlockAlignment;
    key.mergedCompatibilityKey = block.requirements.memoryCompatibilityMask;
    key.budgetClass = block.requirements.budgetClass;
    key.domain = block.requirements.domain;
    key.heapClass = block.requirements.heapClass;
    key.dedicated = block.requirements.requiresDedicatedAllocation;
    key.sharedScratchWorkspace = block.sharedScratchWorkspace;

    key.aliasGroupMembers = block.members;
    key.members.reserve(block.members.size());
    for (const auto indices : block.memberIndices) {
        const auto& allocation = plan.placements[indices.placement];
        const auto& requirement = plan.placedResourceRequirements[indices.requirement];
        TransientPlanKey::MemberSignature signature{
            .kind = requirement.kind,
            .placedSize = requirement.requirements.requiredAllocationSize,
            .placedAlignment = requirement.requirements.requiredAllocationAlignment,
            .backingOffset = allocation.offset,
            .compatibilityKey = requirement.requirements.memoryCompatibilityMask,
        };
        if (requirement.kind == ResourceKind::TransientTexture) {
            signature.width = requirement.textureDesc.width;
            signature.height = requirement.textureDesc.height;
            signature.depth = requirement.textureDesc.depth;
            signature.mipLevels = requirement.textureDesc.mipLevels;
            signature.arrayLayers = requirement.textureDesc.arrayLayers;
            signature.dimension = requirement.textureDesc.dimension;
            signature.textureUsage = requirement.textureDesc.usage;
            signature.samples = requirement.textureDesc.samples;
            signature.format = requirement.textureDesc.format;
            signature.optimizedClearValue = requirement.textureDesc.optimizedClearValue;
        } else if (requirement.kind == ResourceKind::TransientBuffer ||
                   requirement.kind == ResourceKind::ScratchBuffer) {
            signature.bufferSize = requirement.bufferDesc.size;
            signature.bufferUsage = requirement.bufferDesc.usage;
            signature.memoryUsage = requirement.bufferDesc.memoryUsage;
        }
        key.members.push_back(signature);
    }
}

void DescribeBlock(PhysicalizationPlan& plan, const WorkingBlock& packed,
                   std::span<const PlannableResource> resources, const QueuePlan& queues) {
    const auto blockIndex = static_cast<std::uint32_t>(plan.blocks.size());
    auto& block = plan.blocks.emplace_back(PhysicalBlockPlan{
        .blockIndex = blockIndex,
        .capacity = packed.capacity,
        .requirements = packed.requirements,
        .rejectionReason = packed.rejectionReason,
        .sharedScratchWorkspace =
            packed.members.size() == 1 &&
            resources[packed.members.front().index].scratchWorkspaceCapacity != 0,
    });
    std::vector<std::uint64_t> endpoints;
    for (const auto& member : packed.members) {
        const auto& req = resources[member.index];
        block.memberIndices.push_back({plan.placements.size(), member.index});
        const bool alias = std::ranges::any_of(packed.members, [&](const auto& other) {
            return member.index != other.index && member.begin < other.end &&
                   other.begin < member.end;
        });
        plan.placements.push_back(
            {req.handle, blockIndex, member.begin, req.requirements.requiredAllocationSize,
             req.requirements.requiredAllocationAlignment, req.initPolicy, alias});
        endpoints.push_back(member.begin);
        endpoints.push_back(member.end);
    }
    std::ranges::sort(block.memberIndices, {}, [&](const auto& indices) {
        return plan.placements[indices.placement].resource;
    });
    block.members.reserve(block.memberIndices.size());
    for (const auto indices : block.memberIndices)
        block.members.push_back(plan.placements[indices.placement].resource);
    DescribeBlockKey(block, plan);

    std::ranges::sort(endpoints);
    endpoints.erase(std::unique(endpoints.begin(), endpoints.end()), endpoints.end());
    std::vector<const PlannableResource*> users;
    for (std::size_t i = 1; i < endpoints.size(); ++i) {
        const auto begin = endpoints[i - 1];
        const auto end = endpoints[i];
        users.clear();
        for (const auto& member : packed.members)
            if (member.begin <= begin && end <= member.end)
                users.push_back(&resources[member.index]);
        if (users.empty())
            continue;
        plan.occupiedBytes += end - begin;
        // All users of this byte segment are strictly ordered by the placement proof.
        std::ranges::sort(users,
                          [&](const auto* a, const auto* b) { return Precedes(queues, *a, *b); });
        AppendOwner(block.firstOwners, users.front()->handle, begin, end - begin);
        AppendOwner(block.lastOwners, users.back()->handle, begin, end - begin);
        for (std::size_t u = 1; u < users.size(); ++u) {
            const auto before = users[u - 1]->handle;
            const auto after = users[u]->handle;
            auto previous = std::ranges::find_if(plan.handoffs, [&](const auto& h) {
                return h.blockIndex == blockIndex && h.afterResource == after &&
                       h.beforeResources.front() == before &&
                       h.overlapOffset + h.overlapSize == begin;
            });
            if (previous != plan.handoffs.end())
                previous->overlapSize += end - begin;
            else
                plan.handoffs.push_back({{before},
                                         after,
                                         blockIndex,
                                         begin,
                                         end - begin,
                                         users[u]->interval.firstUsePassIndex});
        }
    }
}

[[nodiscard]] auto PlanPhysicalization(const CompilePlan& plan, rhi::Device& device,
                                       const TransientBudgetInput& budgetInput,
                                       std::uint64_t minimumFullOverwriteReuseBytes)
    -> Result<PhysicalizationPlan> {
    PhysicalizationPlan result;

    // Collect plannable resources with their RHI requirements and initialization proof.
    std::vector<PlannableResource> plannable;
    for (std::uint32_t resourceIdx = 0; resourceIdx < plan.resources.size(); ++resourceIdx) {
        const auto& resource = plan.resources[resourceIdx];
        if (resource.lifetimeInterval.firstUsePassIndex == kInvalidPassIndex) {
            continue;
        }
        if (resource.kind == ResourceKind::AccelerationStructure &&
            !resource.accelerationStructure.IsValid()) {
            return Result<PhysicalizationPlan>::Err(
                ErrorCode::InvalidData,
                "BuildPhysicalizationPlan: resource " + resource.name + " (" +
                    std::to_string(resource.handle) +
                    ") requires unsupported transient acceleration structure result storage",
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
            .scratchWorkspaceCapacity = WorkspaceCapacity(resource),
        });
    }

    // Deterministic sort: first-use ascending, then required size descending, then handle
    // ascending.
    std::sort(plannable.begin(), plannable.end(),
              [](const PlannableResource& a, const PlannableResource& b) {
                  // Consider bake scratch only after the ordinary frame layout exists.
                  if ((a.scratchWorkspaceCapacity != 0) != (b.scratchWorkspaceCapacity != 0))
                      return a.scratchWorkspaceCapacity == 0;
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

    for (const auto& item : plannable)
        DUCT_TRY(rhi::Validate(item.requirements));
    DUCT_TRY_ASSIGN(auto reference,
                    Pack(plannable, plan.queuePlan, device, budgetInput.enableAliasing, false,
                         minimumFullOverwriteReuseBytes));
    DUCT_TRY_ASSIGN(result.zeroOffsetReferenceBytes, TotalBytes(reference));
    if (budgetInput.enableAliasing && budgetInput.packOffsets) {
        DUCT_TRY_ASSIGN(auto packed, Pack(plannable, plan.queuePlan, device, true, true,
                                          minimumFullOverwriteReuseBytes));
        DUCT_TRY_ASSIGN(const auto bytes, TotalBytes(packed));
        if (bytes <= result.zeroOffsetReferenceBytes)
            reference = std::move(packed);
    }
    for (auto& block : reference) {
        if (block.members.size() != 1)
            continue;
        auto& member = block.members.front();
        auto& item = plannable[member.index];
        if (!item.scratchWorkspaceCapacity)
            continue;
        if (result.sharedScratchResource != kInvalidResourceHandle)
            return Result<PhysicalizationPlan>::Err(ErrorCode::InvalidData,
                                                    "A frame cannot lease two bake workspaces",
                                                    ErrorSubsystem::Rendering);
        result.sharedScratchResource = item.handle;
        if (item.scratchWorkspaceCapacity > item.bufferDesc.size) {
            item.bufferDesc.size = item.scratchWorkspaceCapacity;
            DUCT_TRY_ASSIGN(item.requirements,
                            device.GetPlacedBufferRequirements(
                                item.bufferDesc, rhi::GpuMemoryDomain::TransientFrame));
            ++result.additionalRequirementQueries;
            DUCT_TRY_ASSIGN(block.requirements, Merge(device, {}, plannable, member.index));
        }
        if (!block.requirements.compatible || block.requirements.requiresDedicatedAllocation)
            return Result<PhysicalizationPlan>::Err(ErrorCode::InvalidData,
                                                    "Bake scratch requires a placeable workspace",
                                                    ErrorSubsystem::Rendering);
        member.end = block.highWater = item.requirements.requiredAllocationSize;
        const auto capacity = Align(member.end, block.requirements.backingBlockAlignment);
        if (!capacity)
            return Result<PhysicalizationPlan>::Err(Overflow());
        block.capacity = *capacity;
    }
    for (const auto& item : plannable) {
        const auto& resource = plan.resources[item.resourceIndex];
        const auto sum = CheckedAdd(result.logicalBytes, item.requirements.requiredAllocationSize);
        if (!sum)
            return Result<PhysicalizationPlan>::Err(Overflow());
        result.logicalBytes = *sum;
        if (resource.kind == ResourceKind::ScratchBuffer) {
            const auto requested = CheckedAdd(result.scratchRequestedBytes, resource.sizeBytes);
            if (!requested)
                return Result<PhysicalizationPlan>::Err(Overflow());
            result.scratchRequestedBytes = *requested;
        }
        result.placedResourceRequirements.push_back(
            {item.handle, resource.kind, item.requirements, item.interval, item.initPolicy,
             item.textureDesc, item.bufferDesc, item.debugName,
             resource.kind == ResourceKind::ScratchBuffer ? resource.sizeBytes : 0,
             item.scratchWorkspaceCapacity});
    }
    DUCT_TRY_ASSIGN(result.backingBytes, TotalBytes(reference));
    for (const auto& block : reference)
        DescribeBlock(result, block, plannable, plan.queuePlan);

    // Zero leaves the dedicated ceiling unconfigured. Real RHI allocation can still fail after
    // this admission check succeeds.
    if (budgetInput.transientBudgetBytes > 0 &&
        result.backingBytes > budgetInput.transientBudgetBytes) {
        std::ostringstream oss;
        oss << "transient budget exceeded: required=" << result.backingBytes
            << " budget=" << budgetInput.transientBudgetBytes << " bytes";
        return Result<PhysicalizationPlan>::Err(ErrorCode::InvalidData, oss.str(),
                                                duct::ErrorSubsystem::Rendering);
    }

    result.policy = budgetInput.enableAliasing ? AliasPolicy::PhysicalAliasingEnabled
                                               : AliasPolicy::ConservativeNoReuse;
    result.policyReason = budgetInput.enableAliasing ? "lifetime and byte-range placement"
                                                     : "aliasing disabled by policy";
    return Result<PhysicalizationPlan>::Ok(std::move(result));
}

[[nodiscard]] bool SameResourceShape(const ResourceRecord& r, const PlacedResourceRequirement& p) {
    if (r.kind != p.kind || r.lifetimeInterval != p.lifetimeInterval)
        return false;
    if (r.kind == ResourceKind::TransientBuffer || r.kind == ResourceKind::ScratchBuffer) {
        const auto& b = p.bufferDesc;
        const auto size = r.kind == ResourceKind::ScratchBuffer ? p.scratchRequestedBytes : b.size;
        return r.sizeBytes == size && r.bufferUsage == b.usage && r.memoryUsage == b.memoryUsage &&
               WorkspaceCapacity(r) == p.scratchWorkspaceCapacity;
    }
    const auto& t = p.textureDesc;
    return r.width == t.width && r.height == t.height && r.depth == t.depth &&
           r.mipLevels == t.mipLevels && r.arrayLayers == t.arrayLayers &&
           r.dimension == t.dimension && r.format == t.format && r.samples == t.samples &&
           r.textureUsage == t.usage && r.optimizedClearValue == t.optimizedClearValue;
}

[[nodiscard]] auto QueueRanges(const QueuePlan& plan, ResourceHandle handle)
    -> const std::array<ResourceLifetimeInterval, rhi::kGpuQueueCount>& {
    return std::ranges::lower_bound(plan.resources, handle, {}, &QueueResourceUse::resource)
        ->ranges;
}

} // namespace

auto BuildPhysicalizationPlan(const CompilePlan& plan, rhi::Device& device,
                              const TransientBudgetInput& budgetInput)
    -> Result<PhysicalizationPlan> {
    return PlanPhysicalization(plan, device, budgetInput, 0);
}

auto PhysicalizationLayoutCache::Resolve(const CompilePlan& compile, rhi::Device& device,
                                         std::uint64_t deviceGeneration,
                                         TransientMemoryDiagnostics& stats)
    -> Result<std::reference_wrapper<const PhysicalizationPlan>> {
    const auto& order = compile.queuePlan;
    const auto& placed = layout_.placedResourceRequirements;
    const bool sameOrder =
        batches_.size() == order.batches.size() && passBatches_ == order.passBatches &&
        std::ranges::equal(batches_, order.batches, [](const BatchOrder& a, const QueueBatch& b) {
            return a.queue == b.queue && a.precedesThrough == b.precedesThrough;
        });
    using LayoutRef = std::reference_wrapper<const PhysicalizationPlan>;
    if (device_ == &device && generation_ == deviceGeneration && sameOrder &&
        placed.size() == compile.aliasPlan.allocations.size()) {
        bool matches = true;
        for (std::size_t i = 0; matches && i < placed.size(); ++i) {
            const auto& previous = placed[i];
            const auto* resource = FindResourceRecord(compile, previous.resource);
            matches =
                resource && SameResourceShape(*resource, previous) &&
                ComputeInitializationPolicy(compile, *resource) == previous.initializationPolicy &&
                (batches_.empty() || ranges_[i] == QueueRanges(order, previous.resource));
        }
        if (matches) {
            ++stats.planCacheHitCount;
            return Result<LayoutRef>::Ok(std::cref(layout_));
        }
    }

    ++stats.planRebuildCount;
    // Keep small Vulkan postprocess tails spatially disjoint: their savings do not
    // pay for the memory dependency plus image layout activation. D3D12's native
    // alias barrier keeps the byte-first packing policy.
    constexpr std::uint64_t kVulkanMinFullOverwriteReuseBytes = 1024ULL * 1024;
    const auto minimumReuse =
        device.GetBackend() == rhi::Backend::Vulkan ? kVulkanMinFullOverwriteReuseBytes : 0;
    DUCT_TRY_ASSIGN(auto layout, PlanPhysicalization(compile, device, {}, minimumReuse));
    stats.nativeRequirementQueryCount +=
        layout.placedResourceRequirements.size() + layout.additionalRequirementQueries;
    batches_.clear();
    for (const auto& batch : order.batches)
        batches_.push_back({batch.queue, batch.precedesThrough});
    passBatches_ = order.passBatches;
    ranges_.clear();
    if (!batches_.empty())
        for (const auto& resource : layout.placedResourceRequirements)
            ranges_.push_back(QueueRanges(order, resource.resource));
    device_ = &device;
    generation_ = deviceGeneration;
    layout_ = std::move(layout);
    return Result<LayoutRef>::Ok(std::cref(layout_));
}

} // namespace duct::frame_graph
