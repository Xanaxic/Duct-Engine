#pragma once

// Internal header shared between application.cpp and game_loop.cpp.
// NOT part of the public API.

#include "engine/core/config/engine_config.h"
#include "engine/core/error/result.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/platform.h"
#include "engine/platform/timer.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <memory>

namespace duct {
namespace app {

struct Application::Impl {
    config::EngineConfig config_;
    platform::Platform platform_;
    platform::Window window_;
    platform::Input input_;
    platform::Timer timer_;
    std::unique_ptr<rhi::RHIDevice> rhiDevice_;
    bool shouldQuit_ = false;
    bool renderingEnabled_ = true;
};

} // namespace app
} // namespace duct
