#include "engine/rendering/shader_system/shader_types.h"

#include "engine/core/error/error_code.h"
#include "engine/core/hash/fnv1a.h"

#include <algorithm>

namespace duct::shader {

namespace {

[[nodiscard]] auto IsRayTracingStage(RayTracingStageKind stage,
                                     RayTracingStageKind expected) noexcept -> bool {
    return stage == expected;
}

[[nodiscard]] auto RoleName(PipelineLayoutGroupRole role) noexcept -> const char* {
    switch (role) {
    case PipelineLayoutGroupRole::GlobalFrame:
        return "GlobalFrame";
    case PipelineLayoutGroupRole::SamplerHeap:
        return "SamplerHeap";
    case PipelineLayoutGroupRole::EditorOverlay:
        return "EditorOverlay";
    case PipelineLayoutGroupRole::Material:
        return "Material";
    case PipelineLayoutGroupRole::Scene:
        return "Scene";
    case PipelineLayoutGroupRole::BindlessSampledTextures:
        return "BindlessSampledTextures";
    case PipelineLayoutGroupRole::BindlessStorageTextures:
        return "BindlessStorageTextures";
    case PipelineLayoutGroupRole::BindlessBuffers:
        return "BindlessBuffers";
    case PipelineLayoutGroupRole::BindlessSamplers:
        return "BindlessSamplers";
    }
    return "Unknown";
}

[[nodiscard]] auto IsMaterialSceneFallbackRole(PipelineLayoutGroupRole role) noexcept -> bool {
    return role == PipelineLayoutGroupRole::Material || role == PipelineLayoutGroupRole::Scene;
}

[[nodiscard]] auto IsBindlessRole(PipelineLayoutGroupRole role) noexcept -> bool {
    return role == PipelineLayoutGroupRole::BindlessSampledTextures ||
           role == PipelineLayoutGroupRole::BindlessStorageTextures ||
           role == PipelineLayoutGroupRole::BindlessBuffers ||
           role == PipelineLayoutGroupRole::BindlessSamplers;
}

} // namespace

auto ToRhiShaderStage(ShaderStage stage) -> Result<rhi::ShaderStage> {
    switch (stage) {
    case ShaderStage::Vertex:
        return Result<rhi::ShaderStage>::Ok(rhi::ShaderStage::Vertex);
    case ShaderStage::Fragment:
        return Result<rhi::ShaderStage>::Ok(rhi::ShaderStage::Fragment);
    case ShaderStage::Compute:
        return Result<rhi::ShaderStage>::Ok(rhi::ShaderStage::Compute);
    case ShaderStage::RayGeneration:
    case ShaderStage::Miss:
    case ShaderStage::ClosestHit:
    case ShaderStage::AnyHit:
    case ShaderStage::Intersection:
    case ShaderStage::Callable:
        break;
    }
    return Result<rhi::ShaderStage>::Err(ErrorCode::InvalidData,
                                         "ray tracing shader stage has no graphics RHI stage",
                                         duct::ErrorSubsystem::Rendering);
}

auto ToRhiShaderStageMask(ShaderStage stage) noexcept -> rhi::ShaderStageMask {
    switch (stage) {
    case ShaderStage::Vertex:
        return rhi::ShaderStageMask::Vertex;
    case ShaderStage::Fragment:
        return rhi::ShaderStageMask::Fragment;
    case ShaderStage::Compute:
        return rhi::ShaderStageMask::Compute;
    case ShaderStage::RayGeneration:
    case ShaderStage::Miss:
    case ShaderStage::ClosestHit:
    case ShaderStage::AnyHit:
    case ShaderStage::Intersection:
    case ShaderStage::Callable:
        return rhi::ShaderStageMask::None;
    }
    return rhi::ShaderStageMask::None;
}

auto HashBytes(std::span<const std::byte> bytes) noexcept -> std::uint64_t {
    return core::Fnv1a64HashBytes(bytes);
}

auto HashReflection(const ShaderReflection& reflection) noexcept -> std::uint64_t {
    std::uint64_t hash = core::Fnv1a64Init();
    for (const ShaderResourceBinding& resource : reflection.resources) {
        hash = core::Fnv1a64AppendLengthPrefixedString(hash, resource.group.value);
        hash = core::Fnv1a64AppendLengthPrefixedString(hash, resource.name);
        hash = core::Fnv1a64AppendU64LE(hash, resource.slot);
        hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(resource.type));
        hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(resource.stages));
        hash = core::Fnv1a64AppendU64LE(hash, resource.count);
    }
    for (const ShaderPushConstantRange& range : reflection.pushConstants) {
        hash = core::Fnv1a64AppendLengthPrefixedString(hash, range.name);
        hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(range.stages));
        hash = core::Fnv1a64AppendU64LE(hash, range.offset);
        hash = core::Fnv1a64AppendU64LE(hash, range.size);
    }
    for (const ShaderVertexAttribute& attribute : reflection.vertexInput.attributes) {
        hash = core::Fnv1a64AppendLengthPrefixedString(hash, attribute.semantic);
        hash = core::Fnv1a64AppendU64LE(hash, attribute.location);
        hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(attribute.format));
        hash = core::Fnv1a64AppendU64LE(hash, attribute.offset);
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
        for (const ShaderResourceBinding& resource : group.resources) {
            hash = core::Fnv1a64AppendLengthPrefixedString(hash, resource.name);
            hash = core::Fnv1a64AppendU64LE(hash, resource.slot);
            hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(resource.type));
            hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(resource.stages));
            hash = core::Fnv1a64AppendU64LE(hash, resource.count);
        }
    }
    for (const ShaderPushConstantRange& range : layout.pushConstants) {
        hash = core::Fnv1a64AppendLengthPrefixedString(hash, range.name);
        hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(range.stages));
        hash = core::Fnv1a64AppendU64LE(hash, range.offset);
        hash = core::Fnv1a64AppendU64LE(hash, range.size);
    }
    return hash;
}

auto ValidatePackageForBackend(const ShaderPackage& package, rhi::Backend backend) -> Result<void> {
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
    switch (backend) {
    case rhi::Backend::Vulkan:
        if (package.bytecode.format != rhi::ShaderBytecodeFormat::Spirv) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "unsupported bytecode format for Vulkan shader package",
                                     duct::ErrorSubsystem::Rendering);
        }
        return Result<void>::Ok();
    case rhi::Backend::D3D12:
        if (package.bytecode.format != rhi::ShaderBytecodeFormat::Dxil) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "unsupported bytecode format for D3D12 shader package",
                                     duct::ErrorSubsystem::Rendering);
        }
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "unsupported RHI backend for shader package",
                             duct::ErrorSubsystem::Rendering);
}

auto BuildPipelineLayoutDescriptor(const ShaderReflection& reflection) -> PipelineLayoutDescriptor {
    PipelineLayoutDescriptor layout;
    for (const ShaderResourceBinding& resource : reflection.resources) {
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

auto ValidatePipelineLayoutCompatibility(const ShaderReflection& reflection,
                                         const PipelineLayoutDescriptor& layout)
    -> PipelineCacheCompatibilityReport {
    PipelineCacheCompatibilityReport report;
    for (const ShaderResourceBinding& reflected : reflection.resources) {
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
                                             [&reflected](const ShaderResourceBinding& resource) {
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
            !rhi::HasAllFlags(resourceIt->stages, reflected.stages)) {
            report.compatible = false;
            report.diagnostics.push_back("reflection/resource binding mismatch: " + reflected.name);
        }
    }
    for (const ShaderPushConstantRange& reflected : reflection.pushConstants) {
        const auto rangeIt = std::find_if(layout.pushConstants.begin(), layout.pushConstants.end(),
                                          [&reflected](const ShaderPushConstantRange& range) {
                                              return range.name == reflected.name;
                                          });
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
    if (group.value == "GlobalFrame") {
        return Result<PipelineLayoutGroupRole>::Ok(PipelineLayoutGroupRole::GlobalFrame);
    }
    if (group.value == "SamplerHeap") {
        return Result<PipelineLayoutGroupRole>::Ok(PipelineLayoutGroupRole::SamplerHeap);
    }
    if (group.value == "EditorOverlay") {
        return Result<PipelineLayoutGroupRole>::Ok(PipelineLayoutGroupRole::EditorOverlay);
    }
    if (group.value == "Material") {
        return Result<PipelineLayoutGroupRole>::Ok(PipelineLayoutGroupRole::Material);
    }
    if (group.value == "Scene") {
        return Result<PipelineLayoutGroupRole>::Ok(PipelineLayoutGroupRole::Scene);
    }
    if (group.value == "BindlessSampledTextures") {
        return Result<PipelineLayoutGroupRole>::Ok(
            PipelineLayoutGroupRole::BindlessSampledTextures);
    }
    if (group.value == "BindlessStorageTextures") {
        return Result<PipelineLayoutGroupRole>::Ok(
            PipelineLayoutGroupRole::BindlessStorageTextures);
    }
    if (group.value == "BindlessBuffers") {
        return Result<PipelineLayoutGroupRole>::Ok(PipelineLayoutGroupRole::BindlessBuffers);
    }
    if (group.value == "BindlessSamplers") {
        return Result<PipelineLayoutGroupRole>::Ok(PipelineLayoutGroupRole::BindlessSamplers);
    }
    return Result<PipelineLayoutGroupRole>::Err(
        ErrorCode::InvalidData, "unknown pipeline layout group role: " + group.value,
        duct::ErrorSubsystem::Rendering);
}

auto ResolveShaderVisibleLayoutNumbering(PipelineLayoutGroupRole role)
    -> Result<ShaderVisibleLayoutNumbering> {
    switch (role) {
    case PipelineLayoutGroupRole::GlobalFrame:
        return Result<ShaderVisibleLayoutNumbering>::Ok(ShaderVisibleLayoutNumbering{
            .role = role,
            .group = BindingGroupId{"GlobalFrame"},
            .vulkanSet = 0,
            .binding = 0,
            .d3d12RegisterSpace = 0,
            .d3d12BaseRegister = 0,
            .conventionallyBound = true,
        });
    case PipelineLayoutGroupRole::SamplerHeap:
        return Result<ShaderVisibleLayoutNumbering>::Ok(ShaderVisibleLayoutNumbering{
            .role = role,
            .group = BindingGroupId{"SamplerHeap"},
            .vulkanSet = 1,
            .binding = 0,
            .d3d12RegisterSpace = 1,
            .d3d12BaseRegister = 0,
            .conventionallyBound = true,
        });
    case PipelineLayoutGroupRole::EditorOverlay:
        return Result<ShaderVisibleLayoutNumbering>::Ok(ShaderVisibleLayoutNumbering{
            .role = role,
            .group = BindingGroupId{"EditorOverlay"},
            .vulkanSet = 2,
            .binding = 0,
            .d3d12RegisterSpace = 2,
            .d3d12BaseRegister = 0,
            .conventionallyBound = true,
        });
    case PipelineLayoutGroupRole::BindlessSampledTextures:
        return Result<ShaderVisibleLayoutNumbering>::Ok(ShaderVisibleLayoutNumbering{
            .role = role,
            .group = BindingGroupId{"BindlessSampledTextures"},
            .vulkanSet = 4,
            .binding = 0,
            .d3d12RegisterSpace = 4,
            .d3d12BaseRegister = 0,
            .bindlessTable = true,
        });
    case PipelineLayoutGroupRole::BindlessStorageTextures:
        return Result<ShaderVisibleLayoutNumbering>::Ok(ShaderVisibleLayoutNumbering{
            .role = role,
            .group = BindingGroupId{"BindlessStorageTextures"},
            .vulkanSet = 5,
            .binding = 0,
            .d3d12RegisterSpace = 5,
            .d3d12BaseRegister = 0,
            .bindlessTable = true,
        });
    case PipelineLayoutGroupRole::BindlessBuffers:
        return Result<ShaderVisibleLayoutNumbering>::Ok(ShaderVisibleLayoutNumbering{
            .role = role,
            .group = BindingGroupId{"BindlessBuffers"},
            .vulkanSet = 6,
            .binding = 0,
            .d3d12RegisterSpace = 6,
            .d3d12BaseRegister = 0,
            .bindlessTable = true,
        });
    case PipelineLayoutGroupRole::BindlessSamplers:
        return Result<ShaderVisibleLayoutNumbering>::Ok(ShaderVisibleLayoutNumbering{
            .role = role,
            .group = BindingGroupId{"BindlessSamplers"},
            .vulkanSet = 7,
            .binding = 0,
            .d3d12RegisterSpace = 7,
            .d3d12BaseRegister = 0,
            .bindlessTable = true,
        });
    case PipelineLayoutGroupRole::Material:
    case PipelineLayoutGroupRole::Scene:
        break;
    }
    return Result<ShaderVisibleLayoutNumbering>::Err(
        ErrorCode::InvalidData,
        std::string(RoleName(role)) +
            " is a material/scene semantic role, not a shader-visible descriptor table",
        duct::ErrorSubsystem::Rendering);
}

auto ValidatePipelineLayoutRoles(const PipelineLayoutDescriptor& layout)
    -> PipelineCacheCompatibilityReport {
    PipelineCacheCompatibilityReport report;
    std::vector<PipelineLayoutGroupRole> seenRoles;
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

        if (IsMaterialSceneFallbackRole(role)) {
            report.compatible = false;
            report.diagnostics.push_back(
                "material/scene descriptor roles cannot use conventionally-bound fallback; use a "
                "named bindless table role");
            continue;
        }

        auto numbering = ResolveShaderVisibleLayoutNumbering(role);
        if (numbering.IsErr()) {
            report.compatible = false;
            report.diagnostics.push_back(std::string(numbering.GetError().Message()));
            continue;
        }
        if (group.resources.empty()) {
            report.compatible = false;
            report.diagnostics.push_back(std::string("pipeline layout role has no resources: ") +
                                         RoleName(role));
            continue;
        }

        for (const ShaderResourceBinding& resource : group.resources) {
            if (!(resource.group == group.group)) {
                report.compatible = false;
                report.diagnostics.push_back("pipeline layout resource group does not match role " +
                                             group.group.value);
            }
            if (IsBindlessRole(role) && resource.count <= 1) {
                report.compatible = false;
                report.diagnostics.push_back(std::string("bindless table role requires fixed "
                                                         "preallocated capacity > 1: ") +
                                             RoleName(role));
            }
        }
    }
    return report;
}

auto ValidateRayTracingPipelineSetup(const RayTracingPipelineDescriptor& desc, rhi::Backend,
                                     ShaderFeatureSet supportedFeatures) -> Result<void> {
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
