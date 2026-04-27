#pragma once

#include "engine/core/error/result.h"

#include <memory>

namespace duct {
namespace app {

class Application;

/// Descriptor for Application creation.
struct ApplicationDesc {
    const char* configPath = "config/engine.toml";
    bool enableRendering = true;
};

namespace game_loop {
auto Run(Application& app) -> Result<void>;
} // namespace game_loop

/// Top-level engine lifecycle manager.
/// Owns Platform, Window, RHI Device, and drives the game loop.
/// Move-only — cannot be copied.
class Application {
public:
    static auto Create(const ApplicationDesc& desc) -> Result<Application>;

    Application(Application&& other) noexcept;
    auto operator=(Application&& other) noexcept -> Application&;

    Application(const Application&) = delete;
    auto operator=(const Application&) -> Application& = delete;

    ~Application();

    /// Run the main loop. Blocks until quit is requested.
    auto Run() -> Result<void>;

    /// Signal the game loop to exit after the current frame.
    void RequestQuit();

private:
    struct Impl;
    explicit Application(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> impl_;

    friend auto game_loop::Run(Application& app) -> Result<void>;
};

} // namespace app
} // namespace duct
