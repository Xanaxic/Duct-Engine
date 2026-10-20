#pragma once
#include "engine/core/error/result.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_presentation.h"
#include "engine/rendering/scene_renderer/render_scene_frame.h"
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace duct::gpu_runtime {
class Runtime;
}
namespace duct::render_residency {
class Manager;
class UploadTransaction;
} // namespace duct::render_residency
namespace duct::resource {
class Registry;
} // namespace duct::resource
namespace duct::shader {
class Library;
}
namespace duct::rhi {
class Device;
class CommandList;
} // namespace duct::rhi
namespace duct::render_pipeline_forward {
struct ReflectionProbePreviewDraw {
    math::float4 centerRadius{};
    math::float4 bounds{};
    math::float4 options{}; // x: sample this probe's cubemap; zero: smooth metal placeholder.
    rhi::CombinedImageSamplerBinding image{};
    rhi::BindGroupHandle binding{};
};
class ReflectionProbePreviewPass final {
  public:
    [[nodiscard]] static auto
    Create(rhi::Device& device, gpu_runtime::Runtime& gpu, const shader::Library& shaders,
           rhi::BindGroupLayoutHandle frameLayout, rhi::Format color, rhi::Format depth)
        -> Result<std::unique_ptr<ReflectionProbePreviewPass>>;
    ~ReflectionProbePreviewPass();
    ReflectionProbePreviewPass(const ReflectionProbePreviewPass&) = delete;
    auto operator=(const ReflectionProbePreviewPass&) -> ReflectionProbePreviewPass& = delete;
    [[nodiscard]] auto Prepare(std::span<const core::SceneEntityId> requested,
                               const scene_renderer::RenderSceneFrame& scene,
                               resource::Registry& resources, render_residency::Manager& residency,
                               render_residency::UploadTransaction& upload)
        -> Result<std::vector<ReflectionProbePreviewDraw>>;
    [[nodiscard]] auto BindDraws(const render::OutputId& output, rhi::FrameResourceContext frame,
                                 std::span<ReflectionProbePreviewDraw> draws,
                                 std::optional<rhi::GpuRetirementToken> previous) -> Result<void>;
    [[nodiscard]] auto Record(rhi::CommandList& commands, rhi::BindGroupHandle frame,
                              std::span<const ReflectionProbePreviewDraw> draws) -> Result<void>;
    [[nodiscard]] auto RetireView(const render::OutputId& output, rhi::GpuRetirementToken token)
        -> Result<void>;

  private:
    ReflectionProbePreviewPass() = default;
    struct Binding {
        rhi::BindGroupHandle group{};
        rhi::CombinedImageSamplerBinding image{};
    };
    rhi::Device* device_ = nullptr;
    gpu_runtime::Runtime* gpu_ = nullptr;
    rhi::BindGroupLayoutHandle cubeLayout_{};
    rhi::PipelineHandle layout_{};
    rhi::PipelineHandle pipeline_{};
    rhi::ShaderHandle vertex_{}, fragment_{};
    std::unordered_map<std::string, std::vector<std::vector<Binding>>> bindings_;
};
} // namespace duct::render_pipeline_forward
