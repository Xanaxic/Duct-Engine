#pragma once

#include "engine/core/error/result.h"

#include <memory>
#include <string>

namespace duct::rhi {
class RHIDevice;
} // namespace duct::rhi

namespace duct::frame_graph {
class FrameGraph;
} // namespace duct::frame_graph

namespace duct::scene_renderer {

class SceneRenderPath {
public:
    static auto Create(duct::rhi::RHIDevice& device, const std::string& shaderDir)
        -> duct::Result<std::unique_ptr<SceneRenderPath>>;

    ~SceneRenderPath();

    SceneRenderPath(const SceneRenderPath&) = delete;
    auto operator=(const SceneRenderPath&) -> SceneRenderPath& = delete;
    SceneRenderPath(SceneRenderPath&&) noexcept = default;
    auto operator=(SceneRenderPath&&) noexcept -> SceneRenderPath& = default;

    void BuildFrameGraph(duct::frame_graph::FrameGraph& graph);

    SceneRenderPath() noexcept;

private:
    struct Impl;
    static void DestroyImpl(Impl& impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace duct::scene_renderer
