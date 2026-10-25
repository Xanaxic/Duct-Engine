#pragma once

#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_assets/environment/cube_radiance.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace duct::render_runtime {

struct CubeCaptureView {
    render::OutputDesc output;
    ViewRequest request;
};

struct CubeCaptureSchedule {
    std::uint32_t viewsPerFrame = 1;
    bool captureIrradiance = false;
    std::shared_ptr<const scene_renderer::RenderIrradianceVolume> irradianceVolume;
    // Streaming consumers take ownership as soon as all six faces retire. They must finish
    // their jobs before Shutdown. Without a consumer, TakeCubes retains its existing contract.
    std::function<Result<void>(std::size_t, render_assets::CubeRadiance)> completedCube;
    // GPU consumer records each face's copy/processing in this graph. It owns scratch images
    // through capture retirement. Mutually exclusive with completedCube / TakeCubes.
    std::function<Result<void>(frame_graph::Graph&, rhi::FrameResourceContext,
                               rhi::GpuRetirementToken, std::size_t, std::uint32_t,
                               frame_graph::ResourceHandle)>
        gpuFace;
    // Owner-thread backpressure while a previous streaming batch is being convolved.
    std::function<bool()> readyForBatch;
};

// Owner-thread service. The caller owns the frozen world through Shutdown, includes NextViews in
// its ordinary runtime frame, appends readback after BuildFrameGraph, and calls FinishFrame on
// every submitted/aborted frame. CPU filtering never touches this service or the RHI.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // owner embeds an aligned projection matrix
#endif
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
                                     float farPlane = 1000.0F, CubeCaptureSchedule schedule = {})
        -> Result<std::unique_ptr<HdrCubeCapture>>;
    [[nodiscard]] auto NextViews(bool* waitingForBatch = nullptr) const
        -> Result<std::vector<CubeCaptureView>>;
    [[nodiscard]] auto FaceSize() const noexcept -> std::uint32_t { return size_; }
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
    [[nodiscard]] auto CompletedCubeCount() const noexcept -> std::uint32_t {
        return static_cast<std::uint32_t>(completed_ / 6);
    }
    [[nodiscard]] auto IsRetired() const noexcept -> bool;
    // Reflection prefiltering prepares the complete probe set together before dispatching faces.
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
    std::vector<std::shared_ptr<Readback>> planned_;
    std::vector<std::uint8_t> completedFaces_;
    CubeCaptureSchedule schedule_;
    [[nodiscard]] auto MakeView(std::size_t index) const -> Result<CubeCaptureView>;
    [[nodiscard]] auto AppendViewReadback(frame_graph::Graph& graph,
                                          rhi::FrameResourceContext frame,
                                          rhi::GpuRetirementToken rollback,
                                          const CubeCaptureView& view, std::size_t index)
        -> Result<void>;
    math::float4x4 projection_;
    std::uint32_t size_ = 0;
    std::size_t next_ = 0, completed_ = 0;
    bool cancelled_ = false;
};
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace duct::render_runtime
