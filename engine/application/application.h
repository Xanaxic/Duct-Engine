#pragma once

#include "engine/application/render_path_runtime_contract.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/project_id.h"
#include "engine/platform/platform.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace duct::app {

struct EngineContext;

class Application;

/// Optional factory for injecting a custom render path from outside
/// duct_application.  When set, Application::Create calls the factory with
/// a borrowed EngineContext and the resolved shader directory.
///
/// Semantics:
///   - factory returns Err  -> Application::Create propagates the error; init
///                             fails visibly.
///   - invalid/null owned paths cannot form a RenderPathRuntimeContract.
///   - factory is empty (default) -> built-in config-driven mode selection.
///             "scene" is the only production built-in mode; unknown modes return
///             an explicit error.
using RenderPathFactory = std::function<Result<RenderPathRuntimeContract>(
    EngineContext& context, const std::string& shaderDir)>;

/// Descriptor for Application creation.
struct ApplicationDesc {
    const char* configPath = "config/engine.toml";
    std::optional<std::filesystem::path> projectPath;
    // When present, Application's independent manifest reload must resolve this exact identity.
    // Non-workspace callers may omit it; an expected ID without projectPath is invalid.
    std::optional<core::ProjectId> expectedProjectId;
    std::optional<std::filesystem::path> engineResourceRoot;
    bool enableRendering = true;
    bool renderPathRequiresEngineResources = false;
    platform::WindowChromeMode windowChromeMode = platform::WindowChromeMode::NativeDecorated;
    platform::WindowSystemPreference windowSystemPreference =
        platform::WindowSystemPreference::Automatic;
    platform::WindowSizeConstraints windowSizeConstraints{};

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

namespace product_render_runtime {
auto RenderOneFrame(Application& app) -> Result<void>;
} // namespace product_render_runtime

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
    friend auto product_render_runtime::RenderOneFrame(Application& app) -> Result<void>;
};

} // namespace duct::app
