#include "editor_startup_gates.h"

#include "engine/application/startup_gates.h"

#include <array>
#include <cstddef>
#include <functional>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

enum class EditorRenderPathGateIndex : std::size_t {
    LoadShaderPackages,
    CreateRenderRuntime,
    InitializeDocumentServices,
    OpenStartupScene,
    InitializeWorkspaceModel,
    Count,
};

[[nodiscard]] auto MakeGate(std::string_view stableId) -> app::StartupGateSpec {
    return app::StartupGateSpec{.id = app::StartupGateId::Parse(stableId).Unwrap()};
}

[[nodiscard]] auto OrderedEditorRenderPathGates() -> const
    std::array<app::StartupGateSpec, static_cast<std::size_t>(EditorRenderPathGateIndex::Count)>& {
    static const std::array<app::StartupGateSpec,
                            static_cast<std::size_t>(EditorRenderPathGateIndex::Count)>
        gates{{
            MakeGate("editor.load_shader_packages"),
            MakeGate("editor.create_render_runtime"),
            MakeGate("editor.initialize_document_services"),
            MakeGate("editor.open_startup_scene"),
            MakeGate("editor.initialize_workspace_model"),
        }};
    return gates;
}

[[nodiscard]] auto EditorRenderPathGate(EditorRenderPathGateIndex index)
    -> const app::StartupGateSpec& {
    return OrderedEditorRenderPathGates()[static_cast<std::size_t>(index)];
}

[[nodiscard]] auto CatalogError(std::string message) -> Error {
    return Error(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

} // namespace

auto BootstrapValidationGate() -> const app::StartupGateSpec& {
    static const app::StartupGateSpec gate = MakeGate("bootstrap.validate_workspace_request");
    return gate;
}

auto EditorRenderPathStartupGates() -> std::span<const app::StartupGateSpec> {
    return OrderedEditorRenderPathGates();
}

auto LoadShaderPackagesGate() -> const app::StartupGateSpec& {
    return EditorRenderPathGate(EditorRenderPathGateIndex::LoadShaderPackages);
}

auto CreateRenderRuntimeGate() -> const app::StartupGateSpec& {
    return EditorRenderPathGate(EditorRenderPathGateIndex::CreateRenderRuntime);
}

auto InitializeDocumentServicesGate() -> const app::StartupGateSpec& {
    return EditorRenderPathGate(EditorRenderPathGateIndex::InitializeDocumentServices);
}

auto OpenStartupSceneGate() -> const app::StartupGateSpec& {
    return EditorRenderPathGate(EditorRenderPathGateIndex::OpenStartupScene);
}

auto InitializeWorkspaceModelGate() -> const app::StartupGateSpec& {
    return EditorRenderPathGate(EditorRenderPathGateIndex::InitializeWorkspaceModel);
}

auto StartupTextCatalog() -> std::span<const StartupTextCatalogEntry> {
    static const std::array<StartupTextCatalogEntry, 18> catalog{{
        {std::cref(BootstrapValidationGate()), "Validating project request"},
        {std::cref(app::ApplicationLoadProjectSnapshotGate()), "Loading project manifest"},
        {std::cref(app::ApplicationLoadEngineConfigGate()), "Loading engine configuration"},
        {std::cref(app::ApplicationResolveEngineResourcesGate()), "Resolving engine resources"},
        {std::cref(app::ApplicationInitializeProfilerGate()), "Initializing diagnostics"},
        {std::cref(app::ApplicationInitializePlatformGate()), "Initializing platform services"},
        {std::cref(app::ApplicationCreateWorkspaceWindowGate()), "Creating workspace window"},
        {std::cref(app::ApplicationCreateRhiDeviceGate()), "Initializing render device"},
        {std::cref(app::ApplicationMountEngineResourcesGate()), "Mounting engine resources"},
        {std::cref(app::ApplicationMountProjectContentGate()), "Mounting project content"},
        {std::cref(app::ApplicationInitializeRuntimeServicesGate()), "Starting runtime services"},
        {std::cref(app::ApplicationCreateGpuRuntimeGate()), "Creating GPU runtime"},
        {std::cref(LoadShaderPackagesGate()), "Loading shader packages"},
        {std::cref(CreateRenderRuntimeGate()), "Creating render pipelines"},
        {std::cref(InitializeDocumentServicesGate()), "Initializing document services"},
        {std::cref(OpenStartupSceneGate()), "Opening startup scene"},
        {std::cref(InitializeWorkspaceModelGate()), "Initializing editor workspace"},
        {std::cref(app::ApplicationStartupHandoffGate()), "Preparing workspace"},
    }};
    return catalog;
}

auto FindStartupText(const app::StartupGateId& gateId) -> Result<std::string_view> {
    for (const StartupTextCatalogEntry& entry : StartupTextCatalog()) {
        if (entry.gate.get().id == gateId) {
            return Result<std::string_view>::Ok(entry.text);
        }
    }
    return Result<std::string_view>::Err(CatalogError(
        "Editor startup text catalog has no entry for gate '" + std::string(gateId.Value()) + "'"));
}

auto ValidateStartupTextCatalog(std::span<const app::StartupGateSpec> plan) -> Result<void> {
    if (plan.empty()) {
        return Result<void>::Err(CatalogError("Editor startup plan must not be empty"));
    }

    const auto catalog = StartupTextCatalog();
    for (std::size_t left = 0; left < catalog.size(); ++left) {
        if (catalog[left].text.empty()) {
            return Result<void>::Err(
                CatalogError("Editor startup text must not be empty for gate '" +
                             std::string(catalog[left].gate.get().id.Value()) + "'"));
        }
        for (std::size_t right = left + 1; right < catalog.size(); ++right) {
            if (catalog[left].gate.get().id == catalog[right].gate.get().id) {
                return Result<void>::Err(
                    CatalogError("Editor startup text catalog contains duplicate gate '" +
                                 std::string(catalog[left].gate.get().id.Value()) + "'"));
            }
        }
    }

    for (std::size_t left = 0; left < plan.size(); ++left) {
        for (std::size_t right = left + 1; right < plan.size(); ++right) {
            if (plan[left].id == plan[right].id) {
                return Result<void>::Err(
                    CatalogError("Editor startup plan contains duplicate gate '" +
                                 std::string(plan[left].id.Value()) + "'"));
            }
        }

        bool found = false;
        for (const StartupTextCatalogEntry& entry : catalog) {
            if (entry.gate.get().id == plan[left].id) {
                found = true;
                break;
            }
        }
        if (!found) {
            return Result<void>::Err(
                CatalogError("Editor startup text catalog does not cover frozen plan gate '" +
                             std::string(plan[left].id.Value()) + "'"));
        }
    }
    return Result<void>::Ok();
}

auto BuildProductStartupPlan() -> Result<std::vector<app::StartupGateSpec>> {
    const auto applicationGates = app::ApplicationCreateStartupGates();
    const auto editorGates = EditorRenderPathStartupGates();

    std::vector<app::StartupGateSpec> plan;
    plan.reserve(2 + applicationGates.size() + editorGates.size());
    plan.push_back(BootstrapValidationGate());
    plan.insert(plan.end(), applicationGates.begin(), applicationGates.end());
    plan.insert(plan.end(), editorGates.begin(), editorGates.end());
    plan.push_back(app::ApplicationStartupHandoffGate());

    auto validation = ValidateStartupTextCatalog(plan);
    if (validation.IsErr()) {
        return Result<std::vector<app::StartupGateSpec>>::Err(std::move(validation).TakeError());
    }
    return Result<std::vector<app::StartupGateSpec>>::Ok(std::move(plan));
}

} // namespace duct::editor
