#pragma once

#include "engine/core/math/mat4.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_output_surface.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_presentation.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace duct::gpu_runtime {
class Runtime;
}
namespace duct::scene_renderer {
struct RenderViewData;
}
namespace duct::shader {
class Library;
}
namespace duct::render_pipeline_forward {
struct ShadowUniforms;

struct FroxelGrid {
    render::Extent2D viewExtent{};
    std::uint32_t width{}, height{};
    float depthScale{}, distance{};
    auto operator==(const FroxelGrid& other) const noexcept -> bool {
        return width == other.width && height == other.height &&
               viewExtent.width == other.viewExtent.width &&
               viewExtent.height == other.viewExtent.height && depthScale == other.depthScale &&
               distance == other.distance;
    }
};

inline constexpr std::uint32_t kFroxelDepth = 128;
[[nodiscard]] auto BuildFroxelGrid(render::Extent2D extent, const math::float4x4& projection,
                                   float distance) -> std::optional<FroxelGrid>;
[[nodiscard]] auto FroxelBoundary(std::uint32_t boundary, const FroxelGrid& grid) noexcept -> float;
[[nodiscard]] auto FroxelCoordinate(float distance, const FroxelGrid& grid) noexcept -> float;

struct alignas(16) VolumetricFogUniforms {
    math::float4x4 inverseViewProjection, previousViewProjection;
    math::float4 eyeNear, previousEyeNear; // xyz: eye position, w: radial distribution scale
    math::float4 distanceAnisotropyExtinction;
    std::array<std::uint32_t, 4> gridHistory{};
    math::float4 jitterHistoryWeight;
    math::float4 sunDirectionScattering;
    math::float4 sunIrradianceInscattering;
    math::float4 ambientScale; // sky scale, fog start, radial depth log, static-camera history
};
static_assert(sizeof(VolumetricFogUniforms) == 256);
static_assert(offsetof(VolumetricFogUniforms, eyeNear) == 128);
static_assert(offsetof(VolumetricFogUniforms, gridHistory) == 176);
static_assert(offsetof(VolumetricFogUniforms, ambientScale) == 240);

struct FroxelHistory {
    math::float4x4 viewProjection, projection;
    math::float4 eyeNear;
    math::float4 sunDirectionScattering, sunIrradianceInscattering, medium, tint;
    std::array<rhi::TextureHandle, 4> irradiance{};
    float anisotropy{}, extinction{};
    render::WorldId world{};
    std::uint64_t localLights{};
    std::uint64_t serial{};
    bool directionalShadows{};
};

struct VolumetricFogInputs {
    std::array<frame_graph::ResourceHandle, 4> cascades{};
    frame_graph::ResourceHandle atlas{}, shadowMetadata{}, lightTable{}, irradiance{};
    rhi::CombinedImageSamplerBinding ambient;
    std::array<frame_graph::ResourceHandle, 3> irradianceAtlases{};
    std::array<rhi::CombinedImageSamplerBinding, 3> probeAtlases{};
    std::array<rhi::TextureHandle, 5> importedTextures{};
    std::array<rhi::BufferHandle, 2> importedBuffers{};
};

struct VolumetricFogView {
    struct Slot {
        rhi::BufferHandle constants{};
        rhi::BindGroupHandle injection{};
        std::array<std::array<rhi::BindGroupHandle, 2>, 4> parityGroups{};
        std::array<bool, 4> bound{};
        rhi::BufferBinding frameBinding{}, irradianceBinding{};
        std::array<rhi::CombinedImageSamplerBinding, 3> probeAtlases{};
        std::array<rhi::TextureHandle, 6> inputTextures{};
        std::array<rhi::BufferHandle, 2> inputBuffers{};
        rhi::SamplerHandle ambientSampler{};
    };
    std::vector<Slot> slots;
    std::optional<FroxelGrid> allocated;
    std::array<rhi::TextureHandle, 2> historyTextures{};
    rhi::TextureHandle source{}, integrated{};
    std::optional<FroxelHistory> history, pending;
    VolumetricFogUniforms uniforms{};
    VolumetricFogInputs inputs{};
    std::array<bool, 2> populated{};
    std::uint32_t readIndex{}, phase{}, activeSlot{};
    [[nodiscard]] auto HistoryMode() const noexcept -> std::uint32_t {
        return readIndex + (historyValid ? 0U : 2U);
    }
    bool initialized = false;
    bool historyValid = false;
    void EndFrame(bool submitted) noexcept;
};

class VolumetricFogPass {
  public:
    [[nodiscard]] bool IsPrepared() const noexcept { return gpu_ != nullptr; }
    [[nodiscard]] auto Sampled(const VolumetricFogView& view) const
        -> rhi::CombinedImageSamplerBinding {
        return {view.integrated, linear_};
    }
    auto Ensure(gpu_runtime::Runtime& gpu, const shader::Library& shaders) -> Result<void>;
    auto Append(frame_graph::Builder& graph, VolumetricFogView& view, const FroxelGrid& grid,
                const FroxelHistory& current, bool cut, const render::OutputId& output,
                rhi::FrameResourceContext frame, rhi::GpuRetirementToken lastUse)
        -> Result<frame_graph::ResourceHandle>;
    auto Bind(const frame_graph::Physicalization& graph, VolumetricFogView& view,
              rhi::FrameResourceContext frame, rhi::BufferBinding uniforms,
              rhi::BufferBinding irradianceUniforms, const ShadowUniforms& shadows) -> Result<void>;
    auto RetireView(VolumetricFogView& view, rhi::GpuRetirementToken lastUse) -> Result<void>;
    auto Destroy(rhi::GpuRetirementToken lastUse) -> Result<void>;

  private:
    struct Program {
        rhi::ShaderHandle shader{};
        rhi::BindGroupLayoutHandle group{};
        rhi::PipelineHandle layout{}, pipeline{};
    };
    std::array<Program, 3> programs_;
    gpu_runtime::Runtime* gpu_{};
    rhi::SamplerHandle nearest_{}, linear_{};
};

} // namespace duct::render_pipeline_forward
