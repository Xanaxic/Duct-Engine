#pragma once

#include "engine/application/startup_transaction.h"

#include <functional>
#include <span>
#include <string_view>
#include <vector>

namespace duct::editor {

[[nodiscard]] auto EditorBootstrapValidationGate() -> const app::StartupGateSpec&;

// EditorRenderPath creation receives exactly this contiguous owner segment.
[[nodiscard]] auto EditorRenderPathStartupGates() -> std::span<const app::StartupGateSpec>;
[[nodiscard]] auto EditorLoadShaderPackagesGate() -> const app::StartupGateSpec&;
[[nodiscard]] auto EditorCreateRenderRuntimeGate() -> const app::StartupGateSpec&;
[[nodiscard]] auto EditorInitializeDocumentServicesGate() -> const app::StartupGateSpec&;
[[nodiscard]] auto EditorOpenStartupSceneGate() -> const app::StartupGateSpec&;
[[nodiscard]] auto EditorInitializeWorkspaceModelGate() -> const app::StartupGateSpec&;

struct EditorStartupTextCatalogEntry {
    std::reference_wrapper<const app::StartupGateSpec> gate;
    std::string_view text;
};

[[nodiscard]] auto EditorStartupTextCatalog() -> std::span<const EditorStartupTextCatalogEntry>;
[[nodiscard]] auto FindEditorStartupText(const app::StartupGateId& gateId)
    -> Result<std::string_view>;
[[nodiscard]] auto ValidateEditorStartupTextCatalog(std::span<const app::StartupGateSpec> plan)
    -> Result<void>;

// The only Editor Workspace product plan builder. StartupTransaction::Create remains the frozen
// plan boundary; this function verifies product text coverage before returning the data-only plan.
[[nodiscard]] auto BuildEditorProductStartupPlan() -> Result<std::vector<app::StartupGateSpec>>;

} // namespace duct::editor
