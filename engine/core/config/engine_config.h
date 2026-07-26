#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/vec4.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace duct::config {

inline constexpr int kMinSimulationTickRate = 1;
inline constexpr int kMaxSimulationTickRate = 1000;

/// Product rendering backend selected by engine configuration.
/// Core owns the persisted vocabulary and intentionally does not depend on RHI types.
enum class RenderingBackend : std::uint8_t {
    Vulkan,
    D3D12,
};

/// Persisted validation policy. Core owns the config vocabulary without depending on RHI types.
enum class RenderingValidationPolicy : std::uint8_t {
    Disabled,
    Optional,
    Required,
};

/// Window configuration loaded from config/engine.toml.
/// Pure data struct — no dependency on Platform or SDL3.
struct WindowConfig {
    std::string title = "Duct Engine";
    int width = 1280;
    int height = 720;
    bool resizable = true;
    bool highDpi = true;
};

/// Rendering configuration loaded from config/engine.toml.
/// Pure data struct — no dependency on RHI or Vulkan.
struct RenderingConfig {
    duct::math::float4 clearColor = {0.05F, 0.08F, 0.12F, 1.0F};
    RenderingBackend backend = RenderingBackend::Vulkan;
    RenderingValidationPolicy validationPolicy = RenderingValidationPolicy::Optional;
    std::string vsync = "mailbox";     // "off", "on", "mailbox", "adaptive"
    std::string mode = "scene";        // production built-in render path
    std::string shaderDir = "shaders"; // relative to working dir or repo root
};

/// Simulation configuration loaded from config/engine.toml.
/// Governs the fixed-timestep game loop. Pure data struct.
struct SimulationConfig {
    /// Fixed simulation frequency in Hz. The game loop runs simulation systems
    /// at this rate independently of the variable render rate. The networking
    /// authoritative server tick reads this value.
    /// Config files must keep this in [kMinSimulationTickRate, kMaxSimulationTickRate].
    int tickRate = 60;
};

/// Engine-owned built-in resource configuration.
/// Empty engineResourceDir is valid for render paths that do not require
/// `/engine`; scene/editor paths must provide this or ApplicationDesc::engineResourceRoot.
struct ResourceConfig {
    std::string engineResourceDir;
};

/// Engine startup configuration.
/// Owns Window, Rendering, Simulation, and Resource config.
/// Defaults target the production scene render path.
struct EngineConfig {
    WindowConfig window{};
    RenderingConfig rendering{};
    SimulationConfig simulation{};
    ResourceConfig resources{};
};

/// Load EngineConfig from the TOML-compatible config file.
/// Missing files return default config; malformed supported keys return Err.
/// Unknown sections and keys are ignored for forward compatibility.
[[nodiscard]] auto LoadEngineConfig(const std::filesystem::path& filePath) -> Result<EngineConfig>;

/// Deprecated compatibility adapter retained for one migration cycle. filePath is UTF-8 text;
/// native filesystem paths should use the std::filesystem::path overload.
[[nodiscard]] auto LoadEngineConfig(const char* filePath) -> Result<EngineConfig>;

} // namespace duct::config
