#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_shader.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace duct::shader {

struct ShaderId {
    std::string value;

    [[nodiscard]] friend auto operator==(const ShaderId&, const ShaderId&) noexcept
        -> bool = default;
};

struct ShaderEntryPointId {
    std::string value = "main";

    [[nodiscard]] friend auto operator==(const ShaderEntryPointId&,
                                         const ShaderEntryPointId&) noexcept -> bool = default;
};

struct BindingGroupId {
    std::string value;

    [[nodiscard]] friend auto operator==(const BindingGroupId&, const BindingGroupId&) noexcept
        -> bool = default;
};

enum class PipelineLayoutGroupRole : std::uint8_t {
    GlobalFrame,
    SamplerHeap,
    EditorOverlay,
    Material,
    Scene,
    BindlessSampledTextures,
    BindlessStorageTextures,
    BindlessBuffers,
    BindlessSamplers,
};

struct ShaderVisibleLayoutNumbering {
    PipelineLayoutGroupRole role = PipelineLayoutGroupRole::GlobalFrame;
    BindingGroupId group;
    std::uint32_t vulkanSet = 0;
    std::uint32_t binding = 0;
    std::uint32_t d3d12RegisterSpace = 0;
    std::uint32_t d3d12BaseRegister = 0;
    bool bindlessTable = false;
    bool conventionallyBound = false;
};

struct ShaderPackageVersion {
    std::uint32_t major = 1;
    std::uint32_t minor = 0;

    [[nodiscard]] friend auto operator==(const ShaderPackageVersion&,
                                         const ShaderPackageVersion&) noexcept -> bool = default;
};

struct ShaderVariantKey {
    ShaderId shader;
    std::string variant = "default";
    ShaderEntryPointId entryPoint;

    [[nodiscard]] friend auto operator==(const ShaderVariantKey&, const ShaderVariantKey&) noexcept
        -> bool = default;
};

struct ShaderFeatureSet {
    bool vertexInput = true;
    bool rayTracing = false;
    bool meshShading = false;

    [[nodiscard]] friend auto operator==(const ShaderFeatureSet&, const ShaderFeatureSet&) noexcept
        -> bool = default;
};

enum class ShaderStage : std::uint8_t {
    Vertex,
    Fragment,
    Compute,
    RayGeneration,
    Miss,
    ClosestHit,
    AnyHit,
    Intersection,
    Callable,
};

[[nodiscard]] auto ToRhiShaderStage(ShaderStage stage) -> Result<rhi::ShaderStage>;
[[nodiscard]] auto ToRhiShaderStageMask(ShaderStage stage) noexcept -> rhi::ShaderStageMask;

struct ShaderBytecodeArtifact {
    rhi::ShaderBytecodeFormat format = rhi::ShaderBytecodeFormat::Undefined;
    std::vector<std::byte> bytes;
    std::uint64_t contentHash = 0;
};

struct ShaderResourceBinding {
    BindingGroupId group;
    std::string name;
    std::uint32_t slot = 0;
    rhi::BindingType type = rhi::BindingType::UniformBuffer;
    rhi::ShaderStageMask stages = rhi::ShaderStageMask::None;
    std::uint32_t count = 1;

    [[nodiscard]] friend auto operator==(const ShaderResourceBinding&,
                                         const ShaderResourceBinding&) noexcept -> bool = default;
};

struct ShaderVertexAttribute {
    std::string semantic;
    std::uint32_t location = 0;
    rhi::VertexFormat format = rhi::VertexFormat::Undefined;
    std::uint32_t offset = 0;

    [[nodiscard]] friend auto operator==(const ShaderVertexAttribute&,
                                         const ShaderVertexAttribute&) noexcept -> bool = default;
};

struct ShaderVertexInputSignature {
    std::uint32_t binding = 0;
    std::uint32_t stride = 0;
    std::vector<ShaderVertexAttribute> attributes;

    [[nodiscard]] friend auto operator==(const ShaderVertexInputSignature&,
                                         const ShaderVertexInputSignature&) noexcept
        -> bool = default;
};

struct ShaderPushConstantRange {
    std::string name;
    rhi::ShaderStageMask stages = rhi::ShaderStageMask::None;
    std::uint32_t offset = 0;
    std::uint32_t size = 0;

    [[nodiscard]] friend auto operator==(const ShaderPushConstantRange&,
                                         const ShaderPushConstantRange&) noexcept -> bool = default;
};

struct ShaderReflection {
    std::vector<ShaderResourceBinding> resources;
    ShaderVertexInputSignature vertexInput;
    std::vector<ShaderPushConstantRange> pushConstants;
};

struct PipelineLayoutGroup {
    BindingGroupId group;
    std::vector<ShaderResourceBinding> resources;
};

struct PipelineLayoutDescriptor {
    std::vector<PipelineLayoutGroup> groups;
    std::vector<ShaderPushConstantRange> pushConstants;
};

struct PipelineCacheCompatibilityReport {
    bool compatible = true;
    std::vector<std::string> diagnostics;
};

struct ShaderPackage {
    ShaderId id;
    ShaderPackageVersion packageVersion;
    std::string variant;
    ShaderEntryPointId entryPoint;
    ShaderStage stage = ShaderStage::Vertex;
    ShaderFeatureSet featureSet;
    ShaderBytecodeArtifact bytecode;
    ShaderReflection reflection;
    std::string sourcePath;
    std::string compilerVersion;
};

enum class RayTracingStageKind : std::uint8_t {
    RayGeneration,
    Miss,
    ClosestHit,
    AnyHit,
    Intersection,
    Callable,
};

struct RayTracingShaderStage {
    ShaderId package;
    ShaderEntryPointId entryPoint;
    RayTracingStageKind stage = RayTracingStageKind::RayGeneration;
};

struct ShaderBindingTableLayout {
    std::uint32_t rayGenerationRecordCount = 0;
    std::uint32_t missRecordCount = 0;
    std::uint32_t hitGroupRecordCount = 0;
    std::uint32_t callableRecordCount = 0;
};

struct RayTracingPipelineDescriptor {
    std::string pipelineName;
    std::vector<RayTracingShaderStage> stages;
    ShaderBindingTableLayout sbt;
};

[[nodiscard]] auto HashBytes(std::span<const std::byte> bytes) noexcept -> std::uint64_t;
[[nodiscard]] auto HashReflection(const ShaderReflection& reflection) noexcept -> std::uint64_t;
[[nodiscard]] auto HashPipelineLayoutDescriptor(const PipelineLayoutDescriptor& layout) noexcept
    -> std::uint64_t;
[[nodiscard]] auto ValidatePackageForBackend(const ShaderPackage& package, rhi::Backend backend)
    -> Result<void>;
[[nodiscard]] auto BuildPipelineLayoutDescriptor(const ShaderReflection& reflection)
    -> PipelineLayoutDescriptor;
[[nodiscard]] auto ValidatePipelineLayoutCompatibility(const ShaderReflection& reflection,
                                                       const PipelineLayoutDescriptor& layout)
    -> PipelineCacheCompatibilityReport;
[[nodiscard]] auto ResolvePipelineLayoutGroupRole(const BindingGroupId& group)
    -> Result<PipelineLayoutGroupRole>;
[[nodiscard]] auto ResolveShaderVisibleLayoutNumbering(PipelineLayoutGroupRole role)
    -> Result<ShaderVisibleLayoutNumbering>;
[[nodiscard]] auto ValidatePipelineLayoutRoles(const PipelineLayoutDescriptor& layout)
    -> PipelineCacheCompatibilityReport;
[[nodiscard]] auto ValidateRayTracingPipelineSetup(const RayTracingPipelineDescriptor& desc,
                                                   rhi::Backend backend,
                                                   ShaderFeatureSet supportedFeatures)
    -> Result<void>;

} // namespace duct::shader
