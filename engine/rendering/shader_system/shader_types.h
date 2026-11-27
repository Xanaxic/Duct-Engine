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

struct Id {
    std::string value;

    [[nodiscard]] friend auto operator==(const Id&, const Id&) noexcept -> bool = default;
};

struct EntryPointId {
    std::string value = "main";

    [[nodiscard]] friend auto operator==(const EntryPointId&, const EntryPointId&) noexcept
        -> bool = default;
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
    SceneResources,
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

struct PackageVersion {
    std::uint32_t major = 1;
    std::uint32_t minor = 0;

    [[nodiscard]] friend auto operator==(const PackageVersion&, const PackageVersion&) noexcept
        -> bool = default;
};

struct VariantKey {
    Id shader;
    std::string variant = "default";
    EntryPointId entryPoint;

    [[nodiscard]] friend auto operator==(const VariantKey&, const VariantKey&) noexcept
        -> bool = default;
};

struct FeatureSet {
    bool vertexInput = true;
    bool rayTracing = false;
    bool meshShading = false;
    bool inlineRayQuery = false;
    bool indexedMaterialTable = false;

    [[nodiscard]] friend auto operator==(const FeatureSet&, const FeatureSet&) noexcept
        -> bool = default;
};

enum class Stage : std::uint8_t {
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

[[nodiscard]] auto ToRhiShaderStage(Stage stage) -> Result<rhi::ShaderStage>;
[[nodiscard]] auto ToRhiShaderStageMask(Stage stage) noexcept -> rhi::ShaderStageMask;

struct BytecodeArtifact {
    rhi::ShaderBytecodeFormat format = rhi::ShaderBytecodeFormat::Undefined;
    std::vector<std::byte> bytes;
    std::uint64_t contentHash = 0;
};

struct ResourceBinding {
    BindingGroupId group;
    std::string name;
    std::uint32_t slot = 0;
    rhi::BindingType type = rhi::BindingType::UniformBuffer;
    rhi::ShaderStageMask stages = rhi::ShaderStageMask::None;
    std::uint32_t count = 1;
    rhi::SampledViewClass sampledView = rhi::SampledViewClass::Unspecified;
    std::uint32_t stride = 0;

    [[nodiscard]] friend auto operator==(const ResourceBinding&, const ResourceBinding&) noexcept
        -> bool = default;
};

struct VertexAttribute {
    std::string semantic;
    std::uint32_t location = 0;
    rhi::VertexFormat format = rhi::VertexFormat::Undefined;
    std::uint32_t offset = 0;
    std::uint32_t binding = 0, stride = 0;
    rhi::VertexStepMode stepMode = rhi::VertexStepMode::PerVertex;

    [[nodiscard]] friend auto operator==(const VertexAttribute&, const VertexAttribute&) noexcept
        -> bool = default;
};

struct VertexInputSignature {
    std::uint32_t binding = 0;
    std::uint32_t stride = 0;
    std::vector<VertexAttribute> attributes;

    [[nodiscard]] friend auto operator==(const VertexInputSignature&,
                                         const VertexInputSignature&) noexcept -> bool = default;
};

struct PushConstantRange {
    std::string name;
    rhi::ShaderStageMask stages = rhi::ShaderStageMask::None;
    std::uint32_t offset = 0;
    std::uint32_t size = 0;

    [[nodiscard]] friend auto operator==(const PushConstantRange&,
                                         const PushConstantRange&) noexcept -> bool = default;
};

struct Reflection {
    std::vector<ResourceBinding> resources;
    VertexInputSignature vertexInput;
    std::vector<PushConstantRange> pushConstants;
};

struct PipelineLayoutGroup {
    BindingGroupId group;
    std::vector<ResourceBinding> resources;
};

[[nodiscard]] auto HasSceneResourcesAbi(std::span<const ResourceBinding> resources) -> bool;

struct PipelineLayoutDescriptor {
    std::vector<PipelineLayoutGroup> groups;
    std::vector<PushConstantRange> pushConstants;
};

struct PipelineCacheCompatibilityReport {
    bool compatible = true;
    std::vector<std::string> diagnostics;
};

struct Package {
    Id id;
    PackageVersion packageVersion;
    std::string variant;
    EntryPointId entryPoint;
    Stage stage = Stage::Vertex;
    FeatureSet featureSet;
    BytecodeArtifact bytecode;
    Reflection reflection;
    std::string sourcePath;
    std::string compilerVersion;
    std::string targetProfile;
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
    Id package;
    EntryPointId entryPoint;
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
[[nodiscard]] auto HashReflection(const Reflection& reflection) noexcept -> std::uint64_t;
[[nodiscard]] auto HashPipelineLayoutDescriptor(const PipelineLayoutDescriptor& layout) noexcept
    -> std::uint64_t;
[[nodiscard]] auto ExpectedBytecodeFormatForBackend(rhi::Backend backend) noexcept
    -> rhi::ShaderBytecodeFormat;
[[nodiscard]] auto ValidatePackageForBackend(const Package& package, rhi::Backend backend)
    -> Result<void>;
[[nodiscard]] auto BuildPipelineLayoutDescriptor(const Reflection& reflection)
    -> PipelineLayoutDescriptor;
[[nodiscard]] auto ValidatePipelineLayoutCompatibility(const Reflection& reflection,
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
                                                   FeatureSet supportedFeatures) -> Result<void>;

} // namespace duct::shader
