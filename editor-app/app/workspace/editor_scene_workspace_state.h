#pragma once

#include "editor_workspace_state.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace duct::editor {

enum class EditorBottomStripCoverage : std::uint8_t {
    Main,
    LeftAndMain,
    MainAndRight,
    Full,
};

inline constexpr std::array kEditorBottomStripCoverages{
    EditorBottomStripCoverage::Main,
    EditorBottomStripCoverage::LeftAndMain,
    EditorBottomStripCoverage::MainAndRight,
    EditorBottomStripCoverage::Full,
};

[[nodiscard]] constexpr auto IsBottomStripCoverage(EditorBottomStripCoverage coverage) noexcept
    -> bool {
    return coverage == EditorBottomStripCoverage::Main ||
           coverage == EditorBottomStripCoverage::LeftAndMain ||
           coverage == EditorBottomStripCoverage::MainAndRight ||
           coverage == EditorBottomStripCoverage::Full;
}

struct SceneWorkspaceBottomStrip {
    std::optional<EditorWorkspaceNodeId> root{};
    EditorBottomStripCoverage coverage = EditorBottomStripCoverage::LeftAndMain;
    bool collapsed = false;
    float rememberedHeight = 0.0F;
};

struct SceneWorkspaceAnchors {
    EditorWorkspaceNodeId viewportLeaf{};
    EditorWorkspaceNodeId mainWorkAreaRoot{};
    std::optional<EditorWorkspaceNodeId> leftSideRoot{};
    std::optional<EditorWorkspaceNodeId> rightSideRoot{};
    float leftSideRememberedWidth = 0.0F;
    float rightSideRememberedWidth = 0.0F;
    SceneWorkspaceBottomStrip bottomStrip{};
};

[[nodiscard]] inline auto SceneWorkspaceProductRoots(const SceneWorkspaceAnchors& anchors)
    -> std::vector<EditorWorkspaceNodeId> {
    std::vector<EditorWorkspaceNodeId> roots{anchors.mainWorkAreaRoot};
    if (anchors.leftSideRoot.has_value()) {
        roots.push_back(*anchors.leftSideRoot);
    }
    if (anchors.rightSideRoot.has_value()) {
        roots.push_back(*anchors.rightSideRoot);
    }
    if (anchors.bottomStrip.root.has_value()) {
        roots.push_back(*anchors.bottomStrip.root);
    }
    return roots;
}

} // namespace duct::editor
