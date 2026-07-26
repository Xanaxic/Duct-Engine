#pragma once

#include "startup_transaction.h"

#include <span>

namespace duct::app {

// Application owns this contiguous creation segment. Product composition may copy the specs into
// a larger frozen plan, while execution sites use the named accessors below.
[[nodiscard]] auto ApplicationCreateStartupGates() -> std::span<const StartupGateSpec>;

[[nodiscard]] auto ApplicationLoadProjectSnapshotGate() -> const StartupGateSpec&;
[[nodiscard]] auto ApplicationLoadEngineConfigGate() -> const StartupGateSpec&;
[[nodiscard]] auto ApplicationResolveEngineResourcesGate() -> const StartupGateSpec&;
[[nodiscard]] auto ApplicationInitializeProfilerGate() -> const StartupGateSpec&;
[[nodiscard]] auto ApplicationInitializePlatformGate() -> const StartupGateSpec&;
[[nodiscard]] auto ApplicationCreateWorkspaceWindowGate() -> const StartupGateSpec&;
[[nodiscard]] auto ApplicationCreateRhiDeviceGate() -> const StartupGateSpec&;
[[nodiscard]] auto ApplicationMountEngineResourcesGate() -> const StartupGateSpec&;
[[nodiscard]] auto ApplicationMountProjectContentGate() -> const StartupGateSpec&;
[[nodiscard]] auto ApplicationInitializeRuntimeServicesGate() -> const StartupGateSpec&;
[[nodiscard]] auto ApplicationCreateGpuRuntimeGate() -> const StartupGateSpec&;

// The readiness owner claims this single gate separately because it crosses frame boundaries.
[[nodiscard]] auto ApplicationStartupHandoffGate() -> const StartupGateSpec&;

} // namespace duct::app
