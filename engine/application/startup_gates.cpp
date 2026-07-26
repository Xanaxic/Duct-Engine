#include "startup_gates.h"

#include <array>
#include <cstddef>
#include <string_view>
#include <utility>

namespace duct::app {

namespace {

enum class ApplicationCreateGateIndex : std::size_t {
    LoadProjectSnapshot,
    LoadEngineConfig,
    ResolveEngineResources,
    InitializeProfiler,
    InitializePlatform,
    CreateWorkspaceWindow,
    CreateRhiDevice,
    MountEngineResources,
    MountProjectContent,
    InitializeRuntimeServices,
    CreateGpuRuntime,
    Count,
};

[[nodiscard]] auto MakeGate(std::string_view stableId) -> StartupGateSpec {
    // These are source-controlled product constants. An invalid literal is a programming error;
    // Result::Unwrap preserves that fail-loud contract in every build configuration.
    return StartupGateSpec{.id = StartupGateId::Parse(stableId).Unwrap()};
}

[[nodiscard]] auto OrderedApplicationCreateGates() -> const
    std::array<StartupGateSpec, static_cast<std::size_t>(ApplicationCreateGateIndex::Count)>& {
    static const std::array<StartupGateSpec,
                            static_cast<std::size_t>(ApplicationCreateGateIndex::Count)>
        gates{{
            MakeGate("app.load_project_snapshot"),
            MakeGate("app.load_engine_config"),
            MakeGate("app.resolve_engine_resources"),
            MakeGate("app.initialize_profiler"),
            MakeGate("app.initialize_platform"),
            MakeGate("app.create_workspace_window"),
            MakeGate("app.create_rhi_device"),
            MakeGate("app.mount_engine_resources"),
            MakeGate("app.mount_project_content"),
            MakeGate("app.initialize_runtime_services"),
            MakeGate("app.create_gpu_runtime"),
        }};
    return gates;
}

[[nodiscard]] auto ApplicationCreateGate(ApplicationCreateGateIndex index)
    -> const StartupGateSpec& {
    return OrderedApplicationCreateGates()[static_cast<std::size_t>(index)];
}

} // namespace

auto ApplicationCreateStartupGates() -> std::span<const StartupGateSpec> {
    return OrderedApplicationCreateGates();
}

auto ApplicationLoadProjectSnapshotGate() -> const StartupGateSpec& {
    return ApplicationCreateGate(ApplicationCreateGateIndex::LoadProjectSnapshot);
}

auto ApplicationLoadEngineConfigGate() -> const StartupGateSpec& {
    return ApplicationCreateGate(ApplicationCreateGateIndex::LoadEngineConfig);
}

auto ApplicationResolveEngineResourcesGate() -> const StartupGateSpec& {
    return ApplicationCreateGate(ApplicationCreateGateIndex::ResolveEngineResources);
}

auto ApplicationInitializeProfilerGate() -> const StartupGateSpec& {
    return ApplicationCreateGate(ApplicationCreateGateIndex::InitializeProfiler);
}

auto ApplicationInitializePlatformGate() -> const StartupGateSpec& {
    return ApplicationCreateGate(ApplicationCreateGateIndex::InitializePlatform);
}

auto ApplicationCreateWorkspaceWindowGate() -> const StartupGateSpec& {
    return ApplicationCreateGate(ApplicationCreateGateIndex::CreateWorkspaceWindow);
}

auto ApplicationCreateRhiDeviceGate() -> const StartupGateSpec& {
    return ApplicationCreateGate(ApplicationCreateGateIndex::CreateRhiDevice);
}

auto ApplicationMountEngineResourcesGate() -> const StartupGateSpec& {
    return ApplicationCreateGate(ApplicationCreateGateIndex::MountEngineResources);
}

auto ApplicationMountProjectContentGate() -> const StartupGateSpec& {
    return ApplicationCreateGate(ApplicationCreateGateIndex::MountProjectContent);
}

auto ApplicationInitializeRuntimeServicesGate() -> const StartupGateSpec& {
    return ApplicationCreateGate(ApplicationCreateGateIndex::InitializeRuntimeServices);
}

auto ApplicationCreateGpuRuntimeGate() -> const StartupGateSpec& {
    return ApplicationCreateGate(ApplicationCreateGateIndex::CreateGpuRuntime);
}

auto ApplicationStartupHandoffGate() -> const StartupGateSpec& {
    static const StartupGateSpec gate = MakeGate("workspace.complete_startup_handoff");
    return gate;
}

} // namespace duct::app
