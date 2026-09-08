#pragma once

// ToolManager owns viewport tool activation. Keyboard tool shortcuts are
// consumed by the product session before overlay tick. Scene mutation is not
// owned here.

#include "engine/core/error/result.h"
#include "engine/ui/editor_tools/editor_tool.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor {

class ToolManager {
  public:
    ToolManager() = default;
    ~ToolManager() = default;

    ToolManager(const ToolManager&) = delete;
    auto operator=(const ToolManager&) -> ToolManager& = delete;
    ToolManager(ToolManager&&) = default;
    auto operator=(ToolManager&&) -> ToolManager& = default;

    // ---- Registration -------------------------------------------------------

    /// Register a tool.  Ownership transfers to the manager.
    /// Returns Err if a tool with the same Name() is already registered.
    [[nodiscard]] auto Register(std::unique_ptr<ITool> tool) -> Result<void>;

    /// Activate a registered tool by name.
    /// Returns Err if the name is not registered.
    [[nodiscard]] auto Activate(std::string_view name) -> Result<void>;

    /// Return the currently active tool name, or "" if none.
    [[nodiscard]] auto ActiveToolName() const noexcept -> std::string_view;

    // ---- Per-frame ----------------------------------------------------------

    /// Tick the active tool. Keyboard tool switching is not consumed here.
    [[nodiscard]] auto Tick(const ToolFrameDesc& desc) -> Result<void>;

    /// Gizmo hover/active recorded by the active tool during the last Tick.
    [[nodiscard]] auto ViewportGizmoClaim() const noexcept -> ::duct::editor::ViewportGizmoClaim {
        return gizmoClaim_;
    }

    /// Gizmo observation recorded by the active tool during the last Tick.
    [[nodiscard]] auto LastGizmoObservation() const noexcept -> const GizmoObservation& {
        return gizmoObservation_;
    }

  private:
    struct Entry {
        std::unique_ptr<ITool> tool;
        std::string name;
    };

    std::vector<Entry> tools_;
    std::size_t activeIndex_ = std::size_t(-1); // -1 = none
    ::duct::editor::ViewportGizmoClaim gizmoClaim_{};
    GizmoObservation gizmoObservation_{};
};

} // namespace duct::editor
