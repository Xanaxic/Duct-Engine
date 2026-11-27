#include "engine/rendering/shader_system/shader_types.h"

#include "engine/core/error/error_code.h"
#include "engine/core/hash/fnv1a.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace duct::shader {

namespace {

[[nodiscard]] auto IsRayTracingStage(RayTracingStageKind stage,
                                     RayTracingStageKind expected) noexcept -> bool {
    return stage == expected;
}

// Single source of truth for the pipeline layout group roles: name, shader-visible
// descriptor table numbering, and bindless/conventional fallback shape. Material and
// Scene are semantic roles resolved from reflection but never exposed as a
// shader-visible table.
struct GroupRoleDescriptor {
    PipelineLayoutGroupRole role = PipelineLayoutGroupRole::GlobalFrame;
    const char* name = "";
    bool shaderVisible = false;
    std::uint32_t vulkanSet = 0;
    std::uint32_t d3d12RegisterSpace = 0;
    bool bindlessTable = false;
    bool conventionallyBound = false;
};

constexpr std::array<GroupRoleDescriptor, 6> kGroupRoles{{
    {PipelineLayoutGroupRole::GlobalFrame, "GlobalFrame", true, 0, 0, false, true},
    {PipelineLayoutGroupRole::SamplerHeap, "SamplerHeap", true, 1, 1, false, true},
    {PipelineLayoutGroupRole::EditorOverlay, "EditorOverlay", true, 2, 2, false, true},
    {PipelineLayoutGroupRole::SceneResources, "SceneResources", true, 1, 1, true, false},
    {PipelineLayoutGroupRole::Material, "Material", false, 0, 0, false, false},
    {PipelineLayoutGroupRole::Scene, "Scene", false, 0, 0, false, false},
}};

[[nodiscard]] auto FindGroupRole(PipelineLayoutGroupRole role) noexcept
    -> const GroupRoleDescriptor* {
    const auto it = std::find_if(
        kGroupRoles.begin(), kGroupRoles.end(),
        [role](const GroupRoleDescriptor& descriptor) { return descriptor.role == role; });
    return it == kGroupRoles.end() ? nullptr : &*it;
}

[[nodiscard]] auto FindGroupRole(const BindingGroupId& group) noexcept
    -> const GroupRoleDescriptor* {
    const auto it = std::find_if(kGroupRoles.begin(), kGroupRoles.end(),
                                 [&group](const GroupRoleDescriptor& descriptor) {
                                     return std::strcmp(descriptor.name, group.value.c_str()) == 0;
                                 });
    return it == kGroupRoles.end() ? nullptr : &*it;
}

[[nodiscard]] auto RoleName(PipelineLayoutGroupRole role) noexcept -> const char* {
    const GroupRoleDescriptor* descriptor = FindGroupRole(role);
    return descriptor == nullptr ? "Unknown" : descriptor->name;
}

} // namespace

auto ToRhiShaderStage(Stage stage) -> Result<rhi::ShaderStage> {
    switch (stage) {
    case Stage::Vertex:
        return Result<rhi::ShaderStage>::Ok(rhi::ShaderStage::Vertex);
    case Stage::Fragment:
        return Result<rhi::ShaderStage>::Ok(rhi::ShaderStage::Fragment);
    case Stage::Compute:
        return Result<rhi::ShaderStage>::Ok(rhi::ShaderStage::Compute);
    case Stage::RayGeneration:
    case Stage::Miss:
    case Stage::ClosestHit:
    case Stage::AnyHit:
    case Stage::Intersection:
    case Stage::Callable:
        break;
    }
    return Result<rhi::ShaderStage>::Err(ErrorCode::InvalidData,
                                         "ray tracing shader stage has no graphics RHI stage",
                                         duct::ErrorSubsystem::Rendering);
}

auto ToRhiShaderStageMask(Stage stage) noexcept -> rhi::ShaderStageMask {
    switch (stage) {
    case Stage::Vertex:
        return rhi::ShaderStageMask::Vertex;
    case Stage::Fragment:
        return rhi::ShaderStageMask::Fragment;
    case Stage::Compute:
        return rhi::ShaderStageMask::Compute;
    case Stage::RayGeneration:
    case Stage::Miss:
    case Stage::ClosestHit:
    case Stage::AnyHit:
    case Stage::Intersection:
    case Stage::Callable:
        return rhi::ShaderStageMask::None;
    }
    return rhi::ShaderStageMask::None;
}

auto HashBytes(std::span<const std::byte> bytes) noexcept -> std::uint64_t {
    return core::Fnv1a64HashBytes(bytes);
}

auto HashReflection(const Reflection& reflection) noexcept -> std::uint64_t {
    std::uint64_t hash = core::Fnv1a64Init();
    for (const ResourceBinding& resource : reflection.resources) {
        hash = core::Fnv1a64AppendLengthPrefixedString(hash, resource.group.value);
        hash = core::Fnv1a64AppendLengthPrefixedString(hash, resource.name);
        hash = core::Fnv1a64AppendU64LE(hash, resource.slot);
        hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(resource.type));
        hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(resource.stages));
        hash = core::Fnv1a64AppendU64LE(hash, resource.count);
        if (resource.group.value == "SceneResources") {
            hash = core::Fnv1a64AppendU64LE(
                hash, static_cast<std::uint64_t>(rhi::DescriptorLayoutMode::Indexed));
            hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(resource.sampledView));
            hash = core::Fnv1a64AppendU64LE(hash, resource.stride);
        }
    }
    for (const PushConstantRange& range : reflection.pushConstants) {
        hash = core::Fnv1a64AppendLengthPrefixedString(hash, range.name);
        hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(range.stages));
        hash = core::Fnv1a64AppendU64LE(hash, range.offset);
        hash = core::Fnv1a64AppendU64LE(hash, range.size);
    }
    for (const VertexAttribute& attribute : reflection.vertexInput.attributes) {
        hash = core::Fnv1a64AppendLengthPrefixedString(hash, attribute.semantic);
        hash = core::Fnv1a64AppendU64LE(hash, attribute.location);
        hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(attribute.format));
        hash = core::Fnv1a64AppendU64LE(hash, attribute.offset);
        if (attribute.binding != 0 || attribute.stepMode != rhi::VertexStepMode::PerVertex) {
            hash = core::Fnv1a64AppendU64LE(hash, attribute.binding);
            hash = core::Fnv1a64AppendU64LE(hash, attribute.stride);
            hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(attribute.stepMode));
        }
    }
    hash = core::Fnv1a64AppendU64LE(hash, reflection.vertexInput.binding);
    hash = core::Fnv1a64AppendU64LE(hash, reflection.vertexInput.stride);
    return hash;
}

auto HashPipelineLayoutDescriptor(const PipelineLayoutDescriptor& layout) noexcept
    -> std::uint64_t {
    std::uint64_t hash = core::Fnv1a64Init();
    for (const PipelineLayoutGroup& group : layout.groups) {
        hash = core::Fnv1a64AppendLengthPrefixedString(hash, group.group.value);
        for (const ResourceBinding& resource : group.resources) {
            hash = core::Fnv1a64AppendLengthPrefixedString(hash, resource.name);
            hash = core::Fnv1a64AppendU64LE(hash, resource.slot);
            hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(resource.type));
            hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(resource.stages));
            hash = core::Fnv1a64AppendU64LE(hash, resource.count);
            if (group.group.value == "SceneResources") {
                hash = core::Fnv1a64AppendU64LE(
                    hash, static_cast<std::uint64_t>(rhi::DescriptorLayoutMode::Indexed));
                hash = core::Fnv1a64AppendU64LE(hash,
                                                static_cast<std::uint64_t>(resource.sampledView));
                hash = core::Fnv1a64AppendU64LE(hash, resource.stride);
            }
        }
    }
    for (const PushConstantRange& range : layout.pushConstants) {
        hash = core::Fnv1a64AppendLengthPrefixedString(hash, range.name);
        hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(range.stages));
        hash = core::Fnv1a64AppendU64LE(hash, range.offset);
        hash = core::Fnv1a64AppendU64LE(hash, range.size);
    }
    return hash;
}

auto ExpectedBytecodeFormatForBackend(rhi::Backend backend) noexcept -> rhi::ShaderBytecodeFormat {
    switch (backend) {
    case rhi::Backend::Vulkan:
        return rhi::ShaderBytecodeFormat::Spirv;
    case rhi::Backend::D3D12:
        return rhi::ShaderBytecodeFormat::Dxil;
    }
    return rhi::ShaderBytecodeFormat::Undefined;
}

auto ValidatePackageForBackend(const Package& package, rhi::Backend backend) -> Result<void> {
    if (package.id.value.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "shader package id must not be empty",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (package.variant.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "shader package variant must not be empty",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (package.bytecode.bytes.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "shader package bytecode is empty",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (package.bytecode.format == rhi::ShaderBytecodeFormat::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "shader package bytecode format must be explicit",
                                 duct::ErrorSubsystem::Rendering);
    }
    const rhi::ShaderBytecodeFormat expectedFormat = ExpectedBytecodeFormatForBackend(backend);
    if (expectedFormat == rhi::ShaderBytecodeFormat::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "unsupported RHI backend for shader package",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (package.bytecode.format != expectedFormat) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string("unsupported bytecode format for ") +
                                     rhi::BackendName(backend) + " shader package",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto BuildPipelineLayoutDescriptor(const Reflection& reflection) -> PipelineLayoutDescriptor {
    PipelineLayoutDescriptor layout;
    for (const ResourceBinding& resource : reflection.resources) {
        auto groupIt = std::find_if(layout.groups.begin(), layout.groups.end(),
                                    [&resource](const PipelineLayoutGroup& group) {
                                        return group.group == resource.group;
                                    });
        if (groupIt == layout.groups.end()) {
            PipelineLayoutGroup group;
            group.group = resource.group;
            group.resources.push_back(resource);
            layout.groups.push_back(std::move(group));
        } else {
            groupIt->resources.push_back(resource);
        }
    }
    layout.pushConstants = reflection.pushConstants;
    return layout;
}

auto ValidatePipelineLayoutCompatibility(const Reflection& reflection,
                                         const PipelineLayoutDescriptor& layout)
    -> PipelineCacheCompatibilityReport {
    PipelineCacheCompatibilityReport report;
    for (const ResourceBinding& reflected : reflection.resources) {
        const auto groupIt = std::find_if(layout.groups.begin(), layout.groups.end(),
                                          [&reflected](const PipelineLayoutGroup& group) {
                                              return group.group == reflected.group;
                                          });
        if (groupIt == layout.groups.end()) {
            report.compatible = false;
            report.diagnostics.push_back("reflection/resource binding mismatch: missing group " +
                                         reflected.group.value);
            continue;
        }
        const auto resourceIt = std::find_if(groupIt->resources.begin(), groupIt->resources.end(),
                                             [&reflected](const ResourceBinding& resource) {
                                                 return resource.slot == reflected.slot &&
                                                        resource.name == reflected.name;
                                             });
        if (resourceIt == groupIt->resources.end()) {
            report.compatible = false;
            report.diagnostics.push_back("reflection/resource binding mismatch: missing resource " +
                                         reflected.name);
            continue;
        }
        if (resourceIt->type != reflected.type || resourceIt->count != reflected.count ||
            resourceIt->sampledView != reflected.sampledView ||
            resourceIt->stride != reflected.stride ||
            !rhi::HasAllFlags(resourceIt->stages, reflected.stages)) {
            report.compatible = false;
            report.diagnostics.push_back("reflection/resource binding mismatch: " + reflected.name);
        }
    }
    for (const PushConstantRange& reflected : reflection.pushConstants) {
        const auto rangeIt = std::find_if(
            layout.pushConstants.begin(), layout.pushConstants.end(),
            [&reflected](const PushConstantRange& range) { return range.name == reflected.name; });
        if (rangeIt == layout.pushConstants.end() || rangeIt->offset != reflected.offset ||
            rangeIt->size != reflected.size ||
            !rhi::HasAllFlags(rangeIt->stages, reflected.stages)) {
            report.compatible = false;
            report.diagnostics.push_back("reflection/push constant mismatch: " + reflected.name);
        }
    }
    return report;
}

auto ResolvePipelineLayoutGroupRole(const BindingGroupId& group)
    -> Result<PipelineLayoutGroupRole> {
    const GroupRoleDescriptor* descriptor = FindGroupRole(group);
    if (descriptor == nullptr) {
        return Result<PipelineLayoutGroupRole>::Err(
            ErrorCode::InvalidData, "unknown pipeline layout group role: " + group.value,
            duct::ErrorSubsystem::Rendering);
    }
    return Result<PipelineLayoutGroupRole>::Ok(descriptor->role);
}

auto ResolveShaderVisibleLayoutNumbering(PipelineLayoutGroupRole role)
    -> Result<ShaderVisibleLayoutNumbering> {
    const GroupRoleDescriptor* descriptor = FindGroupRole(role);
    if (descriptor == nullptr || !descriptor->shaderVisible) {
        return Result<ShaderVisibleLayoutNumbering>::Err(
            ErrorCode::InvalidData,
            std::string(RoleName(role)) +
                " is a material/scene semantic role, not a shader-visible descriptor table",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<ShaderVisibleLayoutNumbering>::Ok(ShaderVisibleLayoutNumbering{
        .role = role,
        .group = BindingGroupId{descriptor->name},
        .vulkanSet = descriptor->vulkanSet,
        .binding = 0,
        .d3d12RegisterSpace = descriptor->d3d12RegisterSpace,
        .d3d12BaseRegister = 0,
        .bindlessTable = descriptor->bindlessTable,
        .conventionallyBound = descriptor->conventionallyBound,
    });
}

auto HasSceneResourcesAbi(std::span<const ResourceBinding> resources) -> bool {
    const rhi::IndexedTableReservation abi;
    std::size_t seen = 0;
    unsigned slots = 0;
    for (const auto& resource : resources) {
        if (resource.group.value != "SceneResources")
            continue;
        if (resource.stages != rhi::ShaderStageMask::Fragment)
            return false;
        const bool matched =
            (resource.slot == 0 && resource.name == "MaterialRecords" &&
             resource.type == rhi::BindingType::ReadOnlyStorageBuffer && resource.count == 1 &&
             resource.sampledView == rhi::SampledViewClass::Unspecified &&
             resource.stride == 272) ||
            (resource.slot == 1 && resource.name == "MaterialTextures" &&
             resource.type == rhi::BindingType::SampledTexture &&
             resource.count == abi.sampledTextures &&
             resource.sampledView == rhi::SampledViewClass::Float2D && resource.stride == 0) ||
            (resource.slot == 2 && resource.name == "MaterialSamplers" &&
             resource.type == rhi::BindingType::Sampler && resource.count == abi.samplers &&
             resource.sampledView == rhi::SampledViewClass::Unspecified && resource.stride == 0);
        if (!matched)
            return false;
        ++seen;
        slots |= 1u << resource.slot;
    }
    return seen == 3 && slots == 7;
}

auto ValidatePipelineLayoutRoles(const PipelineLayoutDescriptor& layout)
    -> PipelineCacheCompatibilityReport {
    PipelineCacheCompatibilityReport report;
    std::vector<PipelineLayoutGroupRole> seenRoles;
    std::vector<std::uint32_t> occupiedSets;
    for (const PipelineLayoutGroup& group : layout.groups) {
        auto roleResult = ResolvePipelineLayoutGroupRole(group.group);
        if (roleResult.IsErr()) {
            report.compatible = false;
            report.diagnostics.push_back(std::string(roleResult.GetError().Message()));
            continue;
        }

        const PipelineLayoutGroupRole role = roleResult.Unwrap();
        if (std::find(seenRoles.begin(), seenRoles.end(), role) != seenRoles.end()) {
            report.compatible = false;
            report.diagnostics.push_back(std::string("duplicate pipeline layout role: ") +
                                         RoleName(role));
            continue;
        }
        seenRoles.push_back(role);

        const GroupRoleDescriptor* descriptor = FindGroupRole(role);
        if (descriptor == nullptr || !descriptor->shaderVisible) {
            report.compatible = false;
            report.diagnostics.push_back(
                "material/scene descriptor roles cannot use conventionally-bound fallback; use a "
                "named bindless table role");
            continue;
        }
        if (group.resources.empty()) {
            report.compatible = false;
            report.diagnostics.push_back(std::string("pipeline layout role has no resources: ") +
                                         RoleName(role));
            continue;
        }
        if (std::ranges::find(occupiedSets, descriptor->vulkanSet) != occupiedSets.end()) {
            report.compatible = false;
            report.diagnostics.push_back("pipeline layout descriptor set is already in use: " +
                                         std::to_string(descriptor->vulkanSet));
        }
        occupiedSets.push_back(descriptor->vulkanSet);
        if (role == PipelineLayoutGroupRole::SceneResources &&
            !HasSceneResourcesAbi(group.resources)) {
            report.compatible = false;
            report.diagnostics.push_back("SceneResources does not match the indexed material ABI");
        }

        for (const ResourceBinding& resource : group.resources) {
            if (!(resource.group == group.group)) {
                report.compatible = false;
                report.diagnostics.push_back("pipeline layout resource group does not match role " +
                                             group.group.value);
            }
        }
    }
    return report;
}

auto ValidateRayTracingPipelineSetup(const RayTracingPipelineDescriptor& desc, rhi::Backend,
                                     FeatureSet supportedFeatures) -> Result<void> {
    if (!supportedFeatures.rayTracing) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ray tracing unsupported by selected backend feature set",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.stages.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ray tracing pipeline requires shader stages",
                                 duct::ErrorSubsystem::Rendering);
    }
    const bool hasRayGen =
        std::any_of(desc.stages.begin(), desc.stages.end(), [](const RayTracingShaderStage& stage) {
            return IsRayTracingStage(stage.stage, RayTracingStageKind::RayGeneration);
        });
    if (!hasRayGen || desc.sbt.rayGenerationRecordCount == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ray tracing pipeline requires ray generation stage and SBT record",
            duct::ErrorSubsystem::Rendering);
    }
    const bool hasMiss =
        std::any_of(desc.stages.begin(), desc.stages.end(), [](const RayTracingShaderStage& stage) {
            return IsRayTracingStage(stage.stage, RayTracingStageKind::Miss);
        });
    if (hasMiss && desc.sbt.missRecordCount == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ray tracing miss stage requires SBT miss records",
                                 duct::ErrorSubsystem::Rendering);
    }
    const bool hasHit =
        std::any_of(desc.stages.begin(), desc.stages.end(), [](const RayTracingShaderStage& stage) {
            return IsRayTracingStage(stage.stage, RayTracingStageKind::ClosestHit) ||
                   IsRayTracingStage(stage.stage, RayTracingStageKind::AnyHit) ||
                   IsRayTracingStage(stage.stage, RayTracingStageKind::Intersection);
        });
    if (hasHit && desc.sbt.hitGroupRecordCount == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ray tracing hit stages require SBT hit records",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

} // namespace duct::shader
