#pragma once

#include "editor_pane_identity.h"

namespace duct::editor {

struct SceneWorkspacePaneKeys {
    EditorPaneStableKey hierarchy;
    EditorPaneStableKey inspector;
    EditorPaneStableKey assetBrowser;
    EditorPaneStableKey console;
    EditorPaneStableKey output;
};

} // namespace duct::editor
