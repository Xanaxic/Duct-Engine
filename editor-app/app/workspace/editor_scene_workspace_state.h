#pragma once

#include "editor_workspace_state.h"

#include <array>
#include <cstdint>
#include <optional>

namespace duct::editor {

enum class EditorBottomStripLeftBoundary : std::uint8_t {
    Workspace,
    Viewport,
};

enum class EditorBottomStripRightBoundary : std::uint8_t {
    Viewport,
    Workspace,
};

struct EditorBottomStripSpan {
    EditorBottomStripLeftBoundary left = EditorBottomStripLeftBoundary::Workspace;
    EditorBottomStripRightBoundary right = EditorBottomStripRightBoundary::Viewport;

    friend constexpr auto operator==(EditorBottomStripSpan, EditorBottomStripSpan) noexcept
        -> bool = default;
};

inline constexpr std::array kEditorBottomStripSpans{
    EditorBottomStripSpan{.left = EditorBottomStripLeftBoundary::Viewport,
                          .right = EditorBottomStripRightBoundary::Viewport},
    EditorBottomStripSpan{},
    EditorBottomStripSpan{.left = EditorBottomStripLeftBoundary::Viewport,
                          .right = EditorBottomStripRightBoundary::Workspace},
    EditorBottomStripSpan{.left = EditorBottomStripLeftBoundary::Workspace,
                          .right = EditorBottomStripRightBoundary::Workspace},
};

struct SceneWorkspaceBottomStrip {
    EditorWorkspaceNodeId root;
    EditorBottomStripSpan span{};
    bool collapsed = false;
    float rememberedHeight = 0.0F;
};

struct SceneWorkspaceAnchors {
    EditorWorkspaceNodeId viewportLeaf;
    EditorWorkspaceNodeId mainWorkAreaRoot;
    std::optional<SceneWorkspaceBottomStrip> bottomStrip;
};

} // namespace duct::editor
