#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/rendering/pipelines/forward/forward_pipeline_diagnostics.h"
#include "engine/rendering/pipelines/forward/indexed_object_mask_pass.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/rendering/scene_renderer/render_item.h"
#include "engine/rendering/shader_system/shader_types.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace duct::render_residency {
class Manager;
class UploadTransaction;
} // namespace duct::render_residency

namespace duct::resource {
class AssetRegistry;
class Registry;
} // namespace duct::resource

namespace duct::rhi {
class CommandList;
class Device;
} // namespace duct::rhi

namespace duct::render_pipeline_forward {

struct DrawQueuePipelineState {
    rhi::DepthStencilState depthStencil{};
    rhi::ColorBlendState colorBlend{};
};

[[nodiscard]] auto MakeDrawQueuePipelineState(scene_renderer::RenderQueue queue,
                                              rhi::Format depthFormat)
    -> Result<DrawQueuePipelineState>;

[[nodiscard]] auto SortTransparentRenderItems(std::span<const scene_renderer::RenderItem> items,
                                              const math::float4x4& viewMatrix)
    -> Result<std::vector<std::size_t>>;

class GeometryPass final {
  public:
    static auto
    Create(rhi::Device& device, const shader::Package& vertexPackage,
           const shader::Package& fragmentPackage, rhi::BindGroupLayoutHandle frameLayout,
           rhi::BindGroupLayoutHandle materialLayout, rhi::BindGroupLayoutHandle environmentLayout,
           rhi::Format colorFormat, rhi::Format depthFormat,
           std::span<const shader::PushConstantRange> pushConstants)
        -> Result<std::unique_ptr<GeometryPass>>;

    ~GeometryPass();

    GeometryPass(const GeometryPass&) = delete;
    auto operator=(const GeometryPass&) -> GeometryPass& = delete;
    GeometryPass(GeometryPass&&) = delete;
    auto operator=(GeometryPass&&) -> GeometryPass& = delete;

    [[nodiscard]] auto PipelineLayout() const noexcept -> rhi::PipelineHandle {
        return pipelineLayout_;
    }
    [[nodiscard]] auto HasTransparentDraws() const noexcept -> bool {
        return !transparentDrawCommands_.empty();
    }
    [[nodiscard]] auto PreparedGeometry() const noexcept
        -> std::span<const IndexedGeometryRecord> {
        return preparedGeometry_;
    }

    [[nodiscard]] auto Prepare(std::span<const scene_renderer::RenderItem> items,
                               const math::float4x4& viewMatrix, resource::AssetRegistry& assets,
                               resource::Registry& resources, render_residency::Manager& residency,
                               PipelineFrameDiagnostics& diagnostics,
                               render_residency::UploadTransaction* upload) -> Result<void>;

    [[nodiscard]] auto RecordOpaqueAndAlphaTest(rhi::CommandList& commandList,
                                                rhi::BindGroupHandle frameBindGroup,
                                                rhi::BindGroupHandle environmentBindGroup)
        -> Result<void>;
    [[nodiscard]] auto RecordTransparent(rhi::CommandList& commandList,
                                         rhi::BindGroupHandle frameBindGroup,
                                         rhi::BindGroupHandle environmentBindGroup) -> Result<void>;

    void InvalidatePreparedDraws() noexcept;

  private:
    GeometryPass() noexcept = default;
    void Destroy() noexcept;

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // frame-local draw payload contains aligned math values
#endif
    struct DrawCommand {
        rhi::BufferHandle vertexBuffer{};
        rhi::BufferHandle indexBuffer{};
        std::uint32_t firstIndex = 0;
        std::uint32_t indexCount = 0;
        std::int32_t vertexOffset = 0;
        math::float4x4 model = math::float4x4::Identity();
        rhi::BindGroupHandle materialBindGroup{};
    };
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

    [[nodiscard]] static auto DrawCommands(rhi::CommandList& commandList,
                                           rhi::PipelineHandle pipelineLayout,
                                           std::span<const DrawCommand> draws) -> Result<void>;

    rhi::Device* device_ = nullptr;
    rhi::ShaderHandle vertexShader_{};
    rhi::ShaderHandle fragmentShader_{};
    rhi::PipelineHandle pipelineLayout_{};
    rhi::PipelineHandle opaquePipeline_{};
    rhi::PipelineHandle transparentPipeline_{};
    std::vector<DrawCommand> opaqueDrawCommands_{};
    std::vector<DrawCommand> alphaTestDrawCommands_{};
    std::vector<DrawCommand> transparentDrawCommands_{};
    std::vector<IndexedGeometryRecord> preparedGeometry_{};
};

} // namespace duct::render_pipeline_forward
