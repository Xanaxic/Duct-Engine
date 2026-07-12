#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_services.h"

namespace duct::editor_framework {

inline constexpr const char* kEditorMainDockspaceName = "duct.editor.main_dockspace";

struct EditorShellDrawDesc {
    EditorServices* services = nullptr;
    ui_runtime::UiTextureHandle viewportTexture{};
    bool viewportTextureAvailable = false;
};

class EditorShell {
  public:
    [[nodiscard]] auto Draw(EditorShellDrawDesc desc) -> Result<void>;
};

} // namespace duct::editor_framework
