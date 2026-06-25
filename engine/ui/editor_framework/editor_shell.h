#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_services.h"

#include <cstdint>
#include <functional>

namespace duct::editor_framework {

inline constexpr const char* kEditorMainDockspaceName = "duct.editor.main_dockspace";

struct EditorShellDrawDesc {
    EditorServices* services = nullptr;
    std::uint64_t viewportTextureRaw = 0;
    bool viewportTextureAvailable = false;
    std::function<void()> viewportOverlayDraw;
};

class EditorShell {
  public:
    [[nodiscard]] auto Draw(EditorShellDrawDesc desc) -> Result<void>;
    [[nodiscard]] auto LastDockspaceId() const noexcept -> std::uint32_t {
        return lastDockspaceId_;
    }

  private:
    std::uint32_t lastDockspaceId_ = 0;
};

} // namespace duct::editor_framework
