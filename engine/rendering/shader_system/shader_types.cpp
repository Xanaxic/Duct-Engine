#include "engine/rendering/shader_system/shader_types.h"

#include "engine/core/error/error_code.h"

#include <algorithm>

namespace duct::shader {

namespace {

constexpr std::uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

[[nodiscard]] auto HashAppend(std::uint64_t hash, std::uint64_t value) noexcept -> std::uint64_t {
    for (std::uint32_t shift = 0; shift < 64; shift += 8) {
        hash ^= (value >> shift) & 0xffU;
        hash *= kFnvPrime;
    }
    return hash;
}

[[nodiscard]] auto HashAppendString(std::uint64_t hash, const std::string& value) noexcept
    -> std::uint64_t {
    for (const char c : value) {
        hash ^= static_cast<unsigned char>(c);
        hash *= kFnvPrime;
    }
    return HashAppend(hash, value.size());
}

[[nodiscard]] auto IsRayTracingStage(RayTracingStageKind stage,
                                     RayTracingStageKind expected) noexcept -> bool {
    return stage == expected;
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
                                         "ray tracing shader stage has no graphics RHI stage");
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
    std::uint64_t hash = kFnvOffsetBasis;
    for (const std::byte byte : bytes) {
        hash ^= static_cast<std::uint8_t>(byte);
        hash *= kFnvPrime;
    }
    return hash;
}

auto HashReflection(const ShaderReflection& reflection) noexcept -> std::uint64_t {
    std::uint64_t hash = kFnvOffsetBasis;
    for (const ShaderResourceBinding& resource : reflection.resources) {
        hash = HashAppendString(hash, resource.group.value);
        hash = HashAppendString(hash, resource.name);
        hash = HashAppend(hash, resource.slot);
        hash = HashAppend(hash, static_cast<std::uint64_t>(resource.type));
        hash = HashAppend(hash, static_cast<std::uint64_t>(resource.stages));
        hash = HashAppend(hash, resource.count);
    }
    for (const ShaderPushConstantRange& range : reflection.pushConstants) {
        hash = HashAppendString(hash, range.name);
        hash = HashAppend(hash, static_cast<std::uint64_t>(range.stages));
        hash = HashAppend(hash, range.offset);
        hash = HashAppend(hash, range.size);
    }
    for (const ShaderVertexAttribute& attribute : reflection.vertexInput.attributes) {
        hash = HashAppendString(hash, attribute.semantic);
        hash = HashAppend(hash, attribute.location);
        hash = HashAppend(hash, static_cast<std::uint64_t>(attribute.format));
        hash = HashAppend(hash, attribute.offset);
    }
    hash = HashAppend(hash, reflection.vertexInput.binding);
    hash = HashAppend(hash, reflection.vertexInput.stride);
    return hash;
}

auto HashPipelineLayoutDescriptor(const PipelineLayoutDescriptor& layout) noexcept
    -> std::uint64_t {
    std::uint64_t hash = kFnvOffsetBasis;
    for (const PipelineLayoutGroup& group : layout.groups) {
        hash = HashAppendString(hash, group.group.value);
        for (const ShaderResourceBinding& resource : group.resources) {
            hash = HashAppendString(hash, resource.name);
            hash = HashAppend(hash, resource.slot);
            hash = HashAppend(hash, static_cast<std::uint64_t>(resource.type));
            hash = HashAppend(hash, static_cast<std::uint64_t>(resource.stages));
            hash = HashAppend(hash, resource.count);
        }
    }
    for (const ShaderPushConstantRange& range : layout.pushConstants) {
        hash = HashAppendString(hash, range.name);
        hash = HashAppend(hash, static_cast<std::uint64_t>(range.stages));
        hash = HashAppend(hash, range.offset);
        hash = HashAppend(hash, range.size);
    }
    return hash;
}

auto ValidatePackageForBackend(const ShaderPackage& package, rhi::Backend backend) -> Result<void> {
    if (package.id.value.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "shader package id must not be empty");
    }
    if (package.variant.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "shader package variant must not be empty");
    }
    if (package.bytecode.bytes.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "shader package bytecode is empty");
    }
    if (backend == rhi::Backend::Vulkan &&
        package.bytecode.format != rhi::ShaderBytecodeFormat::Spirv) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "unsupported bytecode format for Vulkan shader package");
    }
    if (backend == rhi::Backend::D3D12 &&
        package.bytecode.format != rhi::ShaderBytecodeFormat::Dxil) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "unsupported bytecode format for D3D12 shader package");
    }
    return Result<void>::Ok();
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

auto ValidateRayTracingPipelineSetup(const RayTracingPipelineDescriptor& desc, rhi::Backend,
                                     ShaderFeatureSet supportedFeatures) -> Result<void> {
    if (!supportedFeatures.rayTracing) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ray tracing unsupported by selected backend feature set");
    }
    if (desc.stages.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ray tracing pipeline requires shader stages");
    }
    const bool hasRayGen =
        std::any_of(desc.stages.begin(), desc.stages.end(), [](const RayTracingShaderStage& stage) {
            return IsRayTracingStage(stage.stage, RayTracingStageKind::RayGeneration);
        });
    if (!hasRayGen || desc.sbt.rayGenerationRecordCount == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ray tracing pipeline requires ray generation stage and SBT record");
    }
    const bool hasMiss =
        std::any_of(desc.stages.begin(), desc.stages.end(), [](const RayTracingShaderStage& stage) {
            return IsRayTracingStage(stage.stage, RayTracingStageKind::Miss);
        });
    if (hasMiss && desc.sbt.missRecordCount == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ray tracing miss stage requires SBT miss records");
    }
    const bool hasHit =
        std::any_of(desc.stages.begin(), desc.stages.end(), [](const RayTracingShaderStage& stage) {
            return IsRayTracingStage(stage.stage, RayTracingStageKind::ClosestHit) ||
                   IsRayTracingStage(stage.stage, RayTracingStageKind::AnyHit) ||
                   IsRayTracingStage(stage.stage, RayTracingStageKind::Intersection);
        });
    if (hasHit && desc.sbt.hitGroupRecordCount == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ray tracing hit stages require SBT hit records");
    }
    return Result<void>::Ok();
}

} // namespace duct::shader
