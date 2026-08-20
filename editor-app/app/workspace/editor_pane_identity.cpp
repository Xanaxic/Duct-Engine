#include "editor_pane_identity.h"

#include "engine/core/error/error_code.h"

#include <cmath>
#include <utility>

namespace duct::editor {

auto MakeEditorPaneStableKey(std::string_view value) -> EditorPaneStableKey {
    return EditorPaneStableKey{std::string{value}};
}

auto IsEditorSceneViewportStableKey(const EditorPaneStableKey& key) noexcept -> bool {
    return key.View() == kEditorSceneViewportStableKey;
}

auto IsEditorToolStationStableKey(const EditorPaneStableKey& key) noexcept -> bool {
    return key.View() == kEditorToolStationStableKey;
}

auto IsReservedEditorPaneStableKey(const EditorPaneStableKey& key) noexcept -> bool {
    return IsEditorSceneViewportStableKey(key) || IsEditorToolStationStableKey(key);
}

auto IsValidEditorPaneCategory(EditorPaneCategory category) noexcept -> bool {
    return category == EditorPaneCategory::Utility || category == EditorPaneCategory::Panel;
}

auto EditorPaneCategoryRegion(EditorPaneCategory category) -> Result<EditorDockRegion> {
    switch (category) {
    case EditorPaneCategory::Utility:
        return Result<EditorDockRegion>::Ok(EditorDockRegion::Utilities);
    case EditorPaneCategory::Panel:
        return Result<EditorDockRegion>::Ok(EditorDockRegion::Panels);
    }
    return Result<EditorDockRegion>::Err(ErrorCode::InvalidData,
                                         "Editor pane category is not Utility or Panel",
                                         ErrorSubsystem::Editor);
}

auto SceneViewportLayoutContract() -> EditorPaneLayoutContract {
    return {
        .stableKey = MakeEditorPaneStableKey(kEditorSceneViewportStableKey),
        .title = "Scene Viewport",
        .icon = ui_theme::EditorIconRole::EditorScene,
        .region = EditorDockRegion::Documents,
        .multiplicity = EditorPaneMultiplicity::MultiplePerWorkspace,
        .canClose = false,
        .canFloat = false,
        .ownsContentScrolling = true,
        .defaultPlacement = {.workspace = EditorWorkspaceKind::Scene,
                             .region = EditorDockRegion::Documents,
                             .semanticNode = scene_preset_nodes::Documents,
                             .tabIndex = 0},
        .returnAnchorPolicy = EditorPaneReturnAnchorPolicy::PreviousDockOrPreset,
    };
}

auto LayoutContractFromDescriptor(const EditorPaneDescriptor& descriptor)
    -> EditorPaneLayoutContract {
    return {
        .stableKey = descriptor.stableKey,
        .title = descriptor.title,
        .icon = descriptor.icon,
        .region = descriptor.defaultPlacement.region,
        .multiplicity = descriptor.multiplicity,
        .canClose = descriptor.capabilities.canClose,
        .canFloat = descriptor.capabilities.canFloat,
        .ownsContentScrolling = descriptor.ownsContentScrolling,
        .defaultPlacement = descriptor.defaultPlacement,
        .returnAnchorPolicy = descriptor.returnAnchorPolicy,
    };
}

} // namespace duct::editor
