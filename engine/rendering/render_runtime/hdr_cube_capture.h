#pragma once

#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_assets/environment/cube_radiance.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"

#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace duct::render_runtime {

struct CubeCaptureView {
    render::OutputDesc output;
    ViewRequest request;
};

// Owner-thread service. The caller owns the frozen world through Shutdown, includes NextView in
// its ordinary runtime frame, appends readback after BuildFrameGraph, and calls FinishFrame on
// every submitted/aborted frame. CPU filtering never touches this service or the RHI.
class HdrCubeCapture final {
  public:
    HdrCubeCapture(gpu_runtime::Runtime& gpu, Instance& renderer);
    ~HdrCubeCapture();
    HdrCubeCapture(const HdrCubeCapture&) = delete;
    auto operator=(const HdrCubeCapture&) -> HdrCubeCapture& = delete;
    [[nodiscard]] static auto Create(gpu_runtime::Runtime& gpu, Instance& renderer,
                                     const scene_renderer::RenderSceneWorldDesc& frozenWorld,
                                     std::span<const math::float3> positions, std::uint32_t size,
                                     const render::OutputId& outputPrefix, float nearPlane = 0.05F,
                                     float farPlane = 1000.0F)
        -> Result<std::unique_ptr<HdrCubeCapture>>;
    [[nodiscard]] auto NextView() const -> Result<std::optional<CubeCaptureView>>;
    // The frame owner supplies its pre-batch rollback proof before any readback allocation.
    [[nodiscard]] auto AppendReadback(frame_graph::Graph& graph, rhi::FrameResourceContext frame,
                                      rhi::GpuRetirementToken unsubmittedRetirementToken)
        -> Result<void>;
    [[nodiscard]] auto FinishFrame(std::optional<rhi::GpuRetirementToken> submitted)
        -> Result<void>;
    void NotifyUntrackableSubmission() noexcept;
    [[nodiscard]] auto Poll() -> Result<void>;
    void Cancel() noexcept { cancelled_ = true; }
    [[nodiscard]] auto IsComplete() const noexcept -> bool;
    [[nodiscard]] auto IsRetired() const noexcept -> bool;
    [[nodiscard]] auto TakeCubes() -> std::optional<std::vector<render_assets::CubeRadiance>>;
    // Outside an active renderer frame, before destroying the renderer/GPU runtime. Waits only
    // submitted capture frame slots; ordinary Cancel/Poll never waits.
    [[nodiscard]] auto Shutdown() -> Result<void>;

  private:
    struct Readback;
    gpu_runtime::Runtime& gpu_;
    Instance& renderer_;
    render::WorldId world_{};
    render::OutputId prefix_;
    std::vector<math::float3> positions_;
    std::vector<render_assets::CubeRadiance> cubes_;
    std::vector<std::shared_ptr<Readback>> pending_;
    std::shared_ptr<Readback> planned_;
    math::float4x4 projection_;
    std::uint32_t size_ = 0;
    std::size_t next_ = 0, completed_ = 0;
    bool cancelled_ = false;
};

} // namespace duct::render_runtime
