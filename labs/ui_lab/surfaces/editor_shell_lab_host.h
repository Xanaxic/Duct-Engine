#pragma once

// EditorShellLabHost — Lab-owned harness that drives the real
// editor_framework::EditorShell with mock services, so the UI Lab can validate
// the EditorShell dockspace/toolbar/menu/panel path without a real workbench,
// document, or project session.
//
// The host owns mock registries (panels, menus, commands, layout, tools,
// documents, reflection, edit context, input) and borrows the theme store +
// per-frame UiDrawContext from the Lab's UI runtime. It records toolbar/menu
// command dispatches into the Lab action recorder.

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

    /// Borrow the theme store that the Lab's UI runtime has already
    /// initialized. Must be called before Initialize().
    void SetThemeStore(imgui_theme::EditorThemeRuntimeStore& theme) noexcept;

    /// Create all mock registries, register panels/menus/commands, and
    /// activate the default tool. Returns Err if any registration fails.
    [[nodiscard]] auto Initialize() -> Result<void>;

    /// Draw the real EditorShell for one frame. Borrows the per-frame
    /// UiDrawContext and feeds the fixture viewport texture availability.
    /// Records toolbar/menu command dispatches into the workspace action
    /// recorder.
    [[nodiscard]] auto Draw(UiLabWorkspaceState& state, const ui_runtime::UiDrawContext& ui)
        -> Result<void>;

    /// Drop all mock registries and reset the shell. After Reset(),
    /// Initialize() must be called again before Draw().
    void Reset();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::ui_lab
