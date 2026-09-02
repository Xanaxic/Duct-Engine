#pragma once

// EditorToolManager owns viewport tool activation and one shared document
// transaction. A tool switch cancels any active transaction before deactivation
// so previews cannot leak across tools. Keyboard tool shortcuts are consumed by
// the product session before overlay tick.

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_transaction.h"
#include "engine/ui/editor_tools/editor_tool.h"

#include <memory>
#include <string_view>
#include <vector>

namespace duct::editor {

class EditorToolManager {
  public:
    EditorToolManager() = default;
    ~EditorToolManager() = default;

    EditorToolManager(const EditorToolManager&) = delete;
    auto operator=(const EditorToolManager&) -> EditorToolManager& = delete;
    EditorToolManager(EditorToolManager&&) = default;
    auto operator=(EditorToolManager&&) -> EditorToolManager& = default;

    // ---- Registration -------------------------------------------------------

    /// Register a tool.  Ownership transfers to the manager.
    /// Returns Err if a tool with the same Name() is already registered.
    [[nodiscard]] auto Register(std::unique_ptr<IEditorTool> tool) -> Result<void>;

    /// Activate a registered tool by name.
    /// Returns Err if the name is not registered.
    [[nodiscard]] auto Activate(std::string_view name) -> Result<void>;

    /// Return the currently active tool name, or "" if none.
    [[nodiscard]] auto ActiveToolName() const noexcept -> std::string_view;

    // ---- Per-frame ----------------------------------------------------------

    /// Tick the active tool. Keyboard tool switching is not consumed here.
    [[nodiscard]] auto Tick(const EditorToolFrameDesc& desc) -> Result<void>;

    /// Gizmo hover/active recorded by the active tool during the last Tick.
    [[nodiscard]] auto ViewportGizmoClaim() const noexcept -> EditorViewportGizmoClaim {
        return gizmoClaim_;
    }

    // ---- Direct access to the owned transaction ----------------------------
    // Exposed so EditorWorkbench can call Cancel() on document close.
    [[nodiscard]] auto Transaction() noexcept -> editor_framework::EditorTransaction& {
        return transaction_;
    }

  private:
    struct Entry {
        std::unique_ptr<IEditorTool> tool;
        std::string name;
    };

    std::vector<Entry> tools_;
    std::size_t activeIndex_ = std::size_t(-1); // -1 = none
    EditorViewportGizmoClaim gizmoClaim_{};

    editor_framework::EditorTransaction transaction_;
};

} // namespace duct::editor
