#pragma once

#include "engine/core/error/result.h"

#include <functional>
#include <memory>
#include <string>

namespace duct::app {

struct EngineContext;
class IRenderPath;

class Application;

/// Optional factory for injecting a custom render path from outside
/// duct_application.  When set, Application::Create calls the factory with
/// a borrowed EngineContext and the resolved shader directory.
///
/// Semantics:
///   - factory returns Err  -> Application::Create propagates the error; init
///                             fails visibly.
///   - factory returns Ok(nullptr) -> Application::Create returns InvalidData;
///                             no silent fallback to a clear-only window.
///   - factory is empty (default) -> built-in config-driven mode selection
///             (clear/triangle/textured_quad/scene).  Unknown modes return an
///             explicit error; they no longer silently fall back to nullptr.
///   - "clear" remains a valid explicit built-in mode when factory is empty.
using RenderPathFactory = std::function<Result<std::unique_ptr<IRenderPath>>(
    EngineContext& context, const std::string& shaderDir)>;

/// Descriptor for Application creation.
struct ApplicationDesc {
    const char* configPath = "config/engine.toml";
    const char* projectPath = nullptr;
    const char* engineResourceRoot = nullptr;
    bool enableRendering = true;
    bool renderPathRequiresEngineResources = false;

    /// Optional render-path factory injected by the caller.
    /// When null the built-in config-driven mode is used.
    ///
    /// When non-null, set renderPathRequiresEngineResources=true if the custom
    /// path needs engine-owned built-in assets mounted at /engine. Built-in
    /// modes declare their requirements internally.
    RenderPathFactory renderPathFactory;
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

} // namespace duct::app
