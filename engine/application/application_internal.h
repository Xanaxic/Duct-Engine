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
    config::EngineConfig config;
    platform::Platform platform;
    platform::Window window;
    platform::Input input;
    platform::Timer timer;
    std::unique_ptr<rhi::RHIDevice> rhiDevice;
    bool shouldQuit = false;
    bool renderingEnabled = true;
};

} // namespace app
} // namespace duct
