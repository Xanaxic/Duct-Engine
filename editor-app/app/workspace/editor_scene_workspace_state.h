#pragma once

#include "editor_workspace_state.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace duct::editor {

enum class BottomStripCoverage : std::uint8_t {
    Main,
    LeftAndMain,
    MainAndRight,
    Full,
};

inline constexpr std::array kBottomStripCoverages{
    BottomStripCoverage::Main,
    BottomStripCoverage::LeftAndMain,
    BottomStripCoverage::MainAndRight,
    BottomStripCoverage::Full,
};

[[nodiscard]] constexpr auto IsBottomStripCoverage(BottomStripCoverage coverage) noexcept
    -> bool {
    return coverage == BottomStripCoverage::Main ||
           coverage == BottomStripCoverage::LeftAndMain ||
           coverage == BottomStripCoverage::MainAndRight ||
           coverage == BottomStripCoverage::Full;
}

struct SceneWorkspaceBottomStrip {
    std::optional<workspace::NodeId> root{};
    BottomStripCoverage coverage = BottomStripCoverage::LeftAndMain;
    bool collapsed = false;
    float rememberedHeight = 0.0F;
};

struct SceneWorkspaceAnchors {
    workspace::NodeId viewportLeaf{};
    workspace::NodeId mainWorkAreaRoot{};
    std::optional<workspace::NodeId> leftSideRoot{};
    std::optional<workspace::NodeId> rightSideRoot{};
    float leftSideRememberedWidth = 0.0F;
    float rightSideRememberedWidth = 0.0F;
    SceneWorkspaceBottomStrip bottomStrip{};
};

[[nodiscard]] inline auto SceneWorkspaceProductRoots(const SceneWorkspaceAnchors& anchors)
    -> std::vector<workspace::NodeId> {
    std::vector<workspace::NodeId> roots{anchors.mainWorkAreaRoot};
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
