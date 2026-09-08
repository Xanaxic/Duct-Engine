#pragma once

#include "editor_pane_identity.h"

namespace duct::editor {

struct SceneWorkspacePaneKeys {
    PaneStableKey hierarchy;
    PaneStableKey inspector;
    PaneStableKey assetBrowser;
    PaneStableKey console;
    PaneStableKey output;
};

} // namespace duct::editor
