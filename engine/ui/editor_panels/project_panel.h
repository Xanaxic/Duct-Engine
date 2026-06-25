#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"

namespace duct::editor_framework {
struct EditorPanelContext;
} // namespace duct::editor_framework

namespace duct::editor {

/// Project Panel — shows current project metadata and scene save state.
///
/// Reads from EditorProjectSession and EditorDocumentRegistry (both accessed
/// via EditorPanelContext::services). If neither service is connected the panel
/// shows an empty project state. Does not mutate project or scene state.
///
/// Displayed fields (plan §10.5):
///   Project name / ProjectId / Project file / Project root / Content root /
///   Default scene / Engine config / Scene save state / Layout path / Keymap path.
class ProjectPanel final : public editor_framework::IEditorPanel {
  public:
    [[nodiscard]] auto Desc() const noexcept -> const editor_framework::EditorPanelDesc& override;
    auto Draw(editor_framework::EditorPanelContext& ctx) -> Result<void>;
};

} // namespace duct::editor
