#pragma once

#include "startup_transaction.h"

#include <span>

namespace duct::app {

// Application owns this contiguous creation segment. Product composition may copy the specs into
// a larger frozen plan, while execution sites use the named accessors below.
[[nodiscard]] auto CreateStartupGates() -> std::span<const StartupGateSpec>;

[[nodiscard]] auto LoadProjectSnapshotGate() -> const StartupGateSpec&;
[[nodiscard]] auto LoadEngineConfigGate() -> const StartupGateSpec&;
[[nodiscard]] auto ResolveEngineResourcesGate() -> const StartupGateSpec&;
[[nodiscard]] auto InitializeProfilerGate() -> const StartupGateSpec&;
[[nodiscard]] auto InitializePlatformGate() -> const StartupGateSpec&;
[[nodiscard]] auto CreateWorkspaceWindowGate() -> const StartupGateSpec&;
[[nodiscard]] auto CreateRhiDeviceGate() -> const StartupGateSpec&;
[[nodiscard]] auto MountEngineResourcesGate() -> const StartupGateSpec&;
[[nodiscard]] auto MountProjectContentGate() -> const StartupGateSpec&;
[[nodiscard]] auto InitializeRuntimeServicesGate() -> const StartupGateSpec&;
[[nodiscard]] auto CreateGpuRuntimeGate() -> const StartupGateSpec&;

// The readiness owner claims this single gate separately because it crosses frame boundaries.
[[nodiscard]] auto StartupHandoffGate() -> const StartupGateSpec&;

} // namespace duct::app
