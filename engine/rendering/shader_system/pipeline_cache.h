#pragma once

#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/shader_system/shader_types.h"

namespace duct::shader {

struct PipelineCacheSchemaVersion {
    std::uint32_t value = 2;

    [[nodiscard]] friend auto operator==(const PipelineCacheSchemaVersion&,
                                         const PipelineCacheSchemaVersion&) noexcept
        -> bool = default;
};

struct PipelineCacheShaderStage {
    Stage stage = Stage::Vertex;
    std::uint64_t bytecodeHash = 0;
    EntryPointId entryPoint;

    [[nodiscard]] friend auto operator==(const PipelineCacheShaderStage&,
                                         const PipelineCacheShaderStage&) noexcept
        -> bool = default;
};

struct PipelineCacheKey {
    PipelineCacheSchemaVersion schemaVersion;
    rhi::Backend backend = rhi::Backend::Vulkan;
    std::uint32_t deviceVendorId = 0;
    std::uint32_t deviceId = 0;
    std::uint64_t driverVersion = 0;
    std::string shaderCompilerVersion;
    std::uint64_t layoutHash = 0;
    rhi::Format colorAttachmentFormat = rhi::Format::Undefined;
    rhi::Format depthAttachmentFormat = rhi::Format::Undefined;
    rhi::PrimitiveTopology topology = rhi::PrimitiveTopology::TriangleList;
    rhi::CullMode cullMode = rhi::CullMode::None;
    rhi::FrontFace frontFace = rhi::FrontFace::CounterClockwise;
    std::vector<PipelineCacheShaderStage> stages;

    [[nodiscard]] friend auto operator==(const PipelineCacheKey&, const PipelineCacheKey&) noexcept
        -> bool = default;
};

[[nodiscard]] auto HashPipelineCacheKey(const PipelineCacheKey& key) noexcept -> std::uint64_t;
[[nodiscard]] auto CheckPipelineCacheCompatibility(const PipelineCacheKey& stored,
                                                   const PipelineCacheKey& requested)
    -> PipelineCacheCompatibilityReport;

} // namespace duct::shader
