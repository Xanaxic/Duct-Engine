#pragma once

// EditorToolManager (PR 9 — batch-e6-pr9)
//
// Minimum viable implementation per spec §5 / §20.3:
//   - Register tools.
//   - Activate a tool by name.
//   - Tick() the active tool each frame.
//   - Consume W/E/R/Q tool-switch actions from EditorInputSystem.
//
// One EditorTransaction is owned here (not per-tool) because transactions are
// document-scoped and only one gizmo drag can be active at a time.

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_transaction.h"
#include "engine/ui/editor_tools/editor_tool.h"

#include <memory>
#include <string_view>
#include <vector>

namespace duct::editor_framework {
struct EditorActionId;
} // namespace duct::editor_framework

namespace duct::editor {

/// Pre-resolved action IDs for tool switching.
/// Fill once at startup via EditorActionRegistry::Find.
struct EditorToolActionIds {
    editor_framework::EditorActionId selectTool{};
    editor_framework::EditorActionId translateTool{};
    editor_framework::EditorActionId rotateTool{};
    editor_framework::EditorActionId scaleTool{};
};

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

    /// Consume tool-switch actions and tick the active tool.
    /// toolActionIds must be pre-resolved at startup (pass to the manager once
    /// via SetToolActionIds()).
    [[nodiscard]] auto Tick(const EditorToolFrameDesc& desc) -> Result<void>;

    /// Store pre-resolved tool action IDs (call once after action registry is
    /// populated).
    void SetToolActionIds(EditorToolActionIds ids) noexcept { toolActionIds_ = ids; }

    // ---- Direct access to the owned transaction ----------------------------
    // Exposed so EditorHost can call Cancel() on document close.
    [[nodiscard]] auto Transaction() noexcept -> editor_framework::EditorTransaction& {
        return transaction_;
    }

private:
    struct Entry {
        std::unique_ptr<IEditorTool> tool;
        std::string name;
    };

    std::vector<Entry> tools_;
    std::size_t        activeIndex_ = std::size_t(-1); // -1 = none

    editor_framework::EditorTransaction transaction_;
    EditorToolActionIds                  toolActionIds_{};
};

} // namespace duct::editor
