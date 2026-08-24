#pragma once

#include "editor_workspace_geometry.h"
#include "editor_workspace_intent.h"

#include <optional>
#include <span>

namespace duct::editor {

class EditorWorkspaceSession;

class EditorWorkspaceDockFeedbackView final {
  public:
    [[nodiscard]] auto IsPaneDockActive() const noexcept -> bool { return paneDockActive_; }
    [[nodiscard]] auto ActiveScope() const noexcept
        -> const std::optional<EditorWorkspaceDockScope>& {
        return activeScope_;
    }
    [[nodiscard]] auto Targets() const noexcept
        -> std::span<const EditorWorkspaceDockTargetGeometry> {
        return targets_;
    }
    [[nodiscard]] auto HighlightedTarget() const noexcept -> const std::optional<SceneDockTarget>& {
        return highlightedTarget_;
    }
    [[nodiscard]] auto PreviewRect() const noexcept
        -> const std::optional<EditorWorkspaceLogicalRect>& {
        return previewRect_;
    }

  private:
    friend class EditorWorkspaceSession;

    EditorWorkspaceDockFeedbackView(
        bool paneDockActive, const std::optional<EditorWorkspaceDockScope>& activeScope,
        std::span<const EditorWorkspaceDockTargetGeometry> targets,
        const std::optional<SceneDockTarget>& highlightedTarget,
        const std::optional<EditorWorkspaceLogicalRect>& previewRect) noexcept
        : paneDockActive_(paneDockActive), activeScope_(activeScope), targets_(targets),
          highlightedTarget_(highlightedTarget), previewRect_(previewRect) {}

    bool paneDockActive_ = false;
    std::optional<EditorWorkspaceDockScope> activeScope_;
    std::span<const EditorWorkspaceDockTargetGeometry> targets_;
    std::optional<SceneDockTarget> highlightedTarget_;
    std::optional<EditorWorkspaceLogicalRect> previewRect_;
};

} // namespace duct::editor
