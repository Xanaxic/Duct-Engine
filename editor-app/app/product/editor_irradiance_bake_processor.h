#pragma once

#include "engine/core/math/double3.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace duct::render_runtime {
class RayBakeGpuScene;
}
namespace duct::shader {
struct Package;
}

namespace duct::editor {

// One in-flight batch; borrowed scene and containment data must outlive the processor.
class IrradianceBakeProcessor {
  public:
    using Contains = std::function<bool(math::float3)>;
    ~IrradianceBakeProcessor();

    [[nodiscard]] static auto WorkBytes() -> std::uint64_t;
    [[nodiscard]] static auto Create(render_runtime::RayBakeGpuScene& scene,
                                     const shader::Package& package, math::double3 origin,
                                     std::vector<resource::IrradianceVolumeResourceDesc> volumes,
                                     Contains contains, bool preview)
        -> Result<std::unique_ptr<IrradianceBakeProcessor>>;
    [[nodiscard]] auto Append(frame_graph::Graph& graph, rhi::FrameResourceContext frame)
        -> Result<void>;
    [[nodiscard]] auto FinishFrame(std::optional<rhi::GpuRetirementToken> submitted)
        -> Result<void>;
    [[nodiscard]] auto Poll() -> Result<void>;
    [[nodiscard]] auto IsComplete() const -> bool;
    [[nodiscard]] auto Total() const -> std::uint32_t;
    [[nodiscard]] auto Completed() const -> std::uint32_t;
    [[nodiscard]] auto TakeData() -> Result<std::vector<resource::IrradianceVolumeData>>;
    void Cancel() noexcept;
    void NotifyUntrackableSubmission() noexcept;
    [[nodiscard]] auto Shutdown() -> Result<void>;

  private:
    explicit IrradianceBakeProcessor(render_runtime::RayBakeGpuScene& scene);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
