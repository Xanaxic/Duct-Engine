#pragma once

#include "engine/application/startup_transaction.h"

#include <functional>
#include <span>
#include <string_view>
#include <vector>

namespace duct::editor {

[[nodiscard]] auto BootstrapValidationGate() -> const app::StartupGateSpec&;

// EditorRenderPath creation receives exactly this contiguous owner segment.
[[nodiscard]] auto EditorRenderPathStartupGates() -> std::span<const app::StartupGateSpec>;
[[nodiscard]] auto LoadShaderPackagesGate() -> const app::StartupGateSpec&;
[[nodiscard]] auto CreateRenderRuntimeGate() -> const app::StartupGateSpec&;
[[nodiscard]] auto InitializeDocumentServicesGate() -> const app::StartupGateSpec&;
[[nodiscard]] auto OpenStartupSceneGate() -> const app::StartupGateSpec&;
[[nodiscard]] auto InitializeWorkspaceModelGate() -> const app::StartupGateSpec&;

struct StartupTextCatalogEntry {
    std::reference_wrapper<const app::StartupGateSpec> gate;
    std::string_view text;
};

[[nodiscard]] auto StartupTextCatalog() -> std::span<const StartupTextCatalogEntry>;
[[nodiscard]] auto FindStartupText(const app::StartupGateId& gateId)
    -> Result<std::string_view>;
[[nodiscard]] auto ValidateStartupTextCatalog(std::span<const app::StartupGateSpec> plan)
    -> Result<void>;

// The only Editor Workspace product plan builder. StartupTransaction::Create remains the frozen
// plan boundary; this function verifies product text coverage before returning the data-only plan.
[[nodiscard]] auto BuildProductStartupPlan() -> Result<std::vector<app::StartupGateSpec>>;

} // namespace duct::editor
