#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/mat4.h"
#include "engine/rendering/render_core/object_mask.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace duct::frame_graph {
class FrameGraph;
} // namespace duct::frame_graph

namespace duct::rhi {
class RHIDevice;
} // namespace duct::rhi

namespace duct::shader {
class ShaderLibrary;
} // namespace duct::shader

namespace duct::render_pipeline_forward {

inline constexpr const char* kIndexedObjectMaskShaderId = "forward.indexed_object_mask";
inline constexpr const char* kIndexedObjectMaskShaderVariant = "default";
inline constexpr const char* kIndexedObjectMaskShaderEntryPoint = "main";
inline constexpr const char* kIndexedObjectMaskPassName = "indexed_object_mask";

enum class IndexedGeometryKind : std::uint8_t {
    StaticMesh,
    Other,
};

enum class IndexedGeometryCoverage : std::uint8_t {
    Opaque,
    AlphaTest,
    Transparent,
};

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // prepared geometry records carry aligned matrices
#endif

struct IndexedGeometryRecord {
    core::SceneEntityId sourceSceneEntity{};
    IndexedGeometryKind kind = IndexedGeometryKind::Other;
    IndexedGeometryCoverage coverage = IndexedGeometryCoverage::Opaque;
    rhi::BufferHandle vertexBuffer{};
    rhi::BufferHandle indexBuffer{};
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::int32_t vertexOffset = 0;
    math::float4x4 worldFromLocal = math::float4x4::Identity();
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

struct IndexedObjectMaskPassCreateDesc {
    rhi::RHIDevice* device = nullptr;
    const shader::ShaderLibrary* shaderLibrary = nullptr;
};

struct IndexedObjectMaskBuildDesc {
    frame_graph::FrameGraph* frameGraph = nullptr;
    render::RenderGraphBindingIdentity identity{};
    render::RenderExtent2D extent{};
    math::float4x4 viewProjection = math::float4x4::Identity();
    std::span<const IndexedGeometryRecord> preparedGeometry{};
    render::ObjectMaskRequest request{};
};

class IndexedObjectMaskPass final {
  public:
    [[nodiscard]] static auto Create(const IndexedObjectMaskPassCreateDesc& desc)
        -> Result<std::unique_ptr<IndexedObjectMaskPass>>;

    ~IndexedObjectMaskPass();

    IndexedObjectMaskPass(const IndexedObjectMaskPass&) = delete;
    auto operator=(const IndexedObjectMaskPass&) -> IndexedObjectMaskPass& = delete;

    [[nodiscard]] auto Build(const IndexedObjectMaskBuildDesc& desc)
        -> Result<render::ObjectMaskBindings>;
    [[nodiscard]] auto FrameDiagnostics() const noexcept -> const render::ObjectMaskFrameDiagnostics&;
    void ClearPublishedBindings() noexcept;
    void Shutdown() noexcept;

  private:
    IndexedObjectMaskPass() = default;

    [[nodiscard]] auto Initialize(const IndexedObjectMaskPassCreateDesc& desc) -> Result<void>;
    [[nodiscard]] auto EnsurePipeline(rhi::Format selectionDepthFormat,
                                      rhi::Format selectionClassFormat) -> Result<void>;
    void DestroyPipelines() noexcept;
    void DestroyResources() noexcept;

    rhi::RHIDevice* device_ = nullptr;
    rhi::ShaderHandle vertexShader_{};
    rhi::ShaderHandle fragmentShader_{};
    rhi::PipelineHandle pipelineLayout_{};
    rhi::PipelineHandle pipeline_{};
    rhi::Format pipelineSelectionDepthFormat_ = rhi::Format::Undefined;
    rhi::Format pipelineSelectionClassFormat_ = rhi::Format::Undefined;
    render::ObjectMaskBindings publishedBindings_{};
    render::ObjectMaskFrameDiagnostics diagnostics_{};
};

} // namespace duct::render_pipeline_forward
