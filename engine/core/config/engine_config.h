#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/vec4.h"
#include "engine/core/time/fixed_step_accumulator.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace duct::config {

// The fixed-step time contract owns the supported tick-rate range; the parser's
// integer bounds are derived from that single Hz source so they cannot drift.
inline constexpr int kMinSimulationTickRate = static_cast<int>(time::kMinTickRateHz);
inline constexpr int kMaxSimulationTickRate = static_cast<int>(time::kMaxTickRateHz);

/// Product rendering backend selected by engine configuration.
/// Core owns the persisted vocabulary and intentionally does not depend on RHI types.
enum class RenderingBackend : std::uint8_t {
    Vulkan,
    D3D12,
};

enum class AntiAliasingMode : std::uint8_t { Off = 0, TAA = 1 };

/// The project rendering settings that can change at a frame boundary.
struct TemporalAntiAliasingConfig {
    AntiAliasingMode antiAliasing = AntiAliasingMode::Off;
    float taaSharpness = 0.30F;
    float textureMipBias = -0.50F;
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
    // Independent of validationPolicy's Disabled/Optional/Required choice, except that
    // Disabled validation never enables GPU-based validation. Absent config keeps this true.
    bool gpuBasedValidation = true;
    std::string vsync = "mailbox"; // "off", "on", "mailbox", "adaptive"
    std::string mode = "scene";    // production built-in render path
    // Empty selects the compile-time DUCT_SHADER_DIR root. A non-empty value is resolved
    // relative to the loaded config file, matching [resources] engine_resource_dir.
    std::string shaderDir;
    AntiAliasingMode antiAliasing = AntiAliasingMode::Off;
    float taaSharpness = 0.30F;
    float textureMipBias = -0.50F;

    [[nodiscard]] auto TemporalAntiAliasing() const noexcept -> TemporalAntiAliasingConfig {
        return {antiAliasing, taaSharpness, textureMipBias};
    }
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

struct RuntimeProjectConfig {
    core::SceneEntityId startupCamera;
    std::string assetManifest; // relative to the project content root
    float fovYDegrees = 0;
    float nearPlane = 0;
    float farPlane = 0;
};

/// Engine startup configuration.
/// Owns Window, Rendering, Simulation, and Resource config.
/// Defaults target the production scene render path.
struct EngineConfig {
    WindowConfig window{};
    RenderingConfig rendering{};
    SimulationConfig simulation{};
    ResourceConfig resources{};
    RuntimeProjectConfig runtime{};
};

/// Load EngineConfig from the TOML-compatible config file.
/// A missing or unopenable file is not an error: the defaults below are returned with a warning.
/// A malformed supported key or an explicitly unsupported value returns Err. Unknown sections and
/// keys are ignored for forward compatibility.
/// Boolean values accept only the literal tokens `true` and `false`.
[[nodiscard]] auto LoadEngineConfig(const std::filesystem::path& filePath) -> Result<EngineConfig>;

[[nodiscard]] auto ValidateTemporalAntiAliasing(TemporalAntiAliasingConfig config) -> Result<void>;

/// Atomically replace only backend, vsync and the three AA keys, preserving all other text.
[[nodiscard]] auto UpdateEngineConfigRenderingAtomic(const std::filesystem::path& filePath,
                                                     const RenderingConfig& rendering)
    -> Result<void>;

} // namespace duct::config
