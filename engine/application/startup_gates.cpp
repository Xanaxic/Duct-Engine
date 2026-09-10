#include "startup_gates.h"

#include <array>
#include <cstddef>
#include <string_view>
#include <utility>

namespace duct::app {

namespace {

enum class CreateGateIndex : std::size_t {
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

[[nodiscard]] auto OrderedCreateGates() -> const
    std::array<StartupGateSpec, static_cast<std::size_t>(CreateGateIndex::Count)>& {
    static const std::array<StartupGateSpec,
                            static_cast<std::size_t>(CreateGateIndex::Count)>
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

[[nodiscard]] auto CreateGate(CreateGateIndex index)
    -> const StartupGateSpec& {
    return OrderedCreateGates()[static_cast<std::size_t>(index)];
}

} // namespace

auto CreateStartupGates() -> std::span<const StartupGateSpec> {
    return OrderedCreateGates();
}

auto LoadProjectSnapshotGate() -> const StartupGateSpec& {
    return CreateGate(CreateGateIndex::LoadProjectSnapshot);
}

auto LoadEngineConfigGate() -> const StartupGateSpec& {
    return CreateGate(CreateGateIndex::LoadEngineConfig);
}

auto ResolveEngineResourcesGate() -> const StartupGateSpec& {
    return CreateGate(CreateGateIndex::ResolveEngineResources);
}

auto InitializeProfilerGate() -> const StartupGateSpec& {
    return CreateGate(CreateGateIndex::InitializeProfiler);
}

auto InitializePlatformGate() -> const StartupGateSpec& {
    return CreateGate(CreateGateIndex::InitializePlatform);
}

auto CreateWorkspaceWindowGate() -> const StartupGateSpec& {
    return CreateGate(CreateGateIndex::CreateWorkspaceWindow);
}

auto CreateRhiDeviceGate() -> const StartupGateSpec& {
    return CreateGate(CreateGateIndex::CreateRhiDevice);
}

auto MountEngineResourcesGate() -> const StartupGateSpec& {
    return CreateGate(CreateGateIndex::MountEngineResources);
}

auto MountProjectContentGate() -> const StartupGateSpec& {
    return CreateGate(CreateGateIndex::MountProjectContent);
}

auto InitializeRuntimeServicesGate() -> const StartupGateSpec& {
    return CreateGate(CreateGateIndex::InitializeRuntimeServices);
}

auto CreateGpuRuntimeGate() -> const StartupGateSpec& {
    return CreateGate(CreateGateIndex::CreateGpuRuntime);
}

auto StartupHandoffGate() -> const StartupGateSpec& {
    static const StartupGateSpec gate = MakeGate("workspace.complete_startup_handoff");
    return gate;
}

} // namespace duct::app
