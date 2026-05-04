#pragma once

// Internal header shared between application.cpp and game_loop.cpp.
// NOT part of the public API.

#include "application.h"

#include "engine/core/config/engine_config.h"
#include "engine/core/error/result.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/platform.h"
#include "engine/platform/timer.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <memory>
#include <string>

namespace duct::scene_renderer { class SceneRenderPath; }

namespace duct::app {

class TriangleRenderPath;
class TexturedQuadRenderPath;

struct Application::Impl {
    Impl(config::EngineConfig config, platform::Platform platform, platform::Window window,
         std::unique_ptr<rhi::RHIDevice> rhiDevice,
         std::unique_ptr<TriangleRenderPath> trianglePath,
         std::unique_ptr<TexturedQuadRenderPath> texturedQuadPath,
         std::unique_ptr<scene_renderer::SceneRenderPath> scenePath, bool renderingEnabled,
         bool useTrianglePath, bool useTexturedQuadPath, bool useScenePath);

    config::EngineConfig config_;
    platform::Platform platform_;
    platform::Window window_;
    platform::Input input_;
    platform::Timer timer_;
    std::unique_ptr<rhi::RHIDevice> rhiDevice_;
    std::unique_ptr<TriangleRenderPath> trianglePath_;
    std::unique_ptr<TexturedQuadRenderPath> texturedQuadPath_;
    std::unique_ptr<scene_renderer::SceneRenderPath> scenePath_;
    bool shouldQuit_ = false;
    bool renderingEnabled_ = true;
    bool useTrianglePath_ = false;
    bool useTexturedQuadPath_ = false;
    bool useScenePath_ = false;
};

} // namespace duct::app
