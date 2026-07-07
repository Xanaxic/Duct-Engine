#pragma once

// Lab harness for the real editor_framework::EditorShell. It owns fixture
// services and borrows the UI runtime state needed for each draw.

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_framework/editor_shell.h"

#include <memory>

namespace duct::imgui_theme {
class EditorThemeRuntimeStore;
} // namespace duct::imgui_theme

namespace duct::ui_runtime {
struct UiDrawContext;
} // namespace duct::ui_runtime

namespace duct::dgui {
struct DguiContext;
} // namespace duct::dgui

namespace duct::ui_lab {

struct UiLabWorkspaceState;

class EditorShellLabHost {
  public:
    EditorShellLabHost();
    ~EditorShellLabHost();

    EditorShellLabHost(const EditorShellLabHost&) = delete;
    auto operator=(const EditorShellLabHost&) -> EditorShellLabHost& = delete;
    EditorShellLabHost(EditorShellLabHost&&) noexcept;
    auto operator=(EditorShellLabHost&&) noexcept -> EditorShellLabHost&;

    /// Must be called before Initialize().
    void SetThemeStore(imgui_theme::EditorThemeRuntimeStore& theme) noexcept;

    [[nodiscard]] auto Initialize() -> Result<void>;

    [[nodiscard]] auto Draw(UiLabWorkspaceState& state, const ui_runtime::UiDrawContext& ui)
        -> Result<void>;

    void Reset();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::ui_lab
