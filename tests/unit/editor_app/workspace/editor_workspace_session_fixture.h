#pragma once

#include "editor-app/app/workspace/editor_workspace_session.h"
#include "editor_workspace_test_fixture.h"
#include "tests/support/ui_layout_scale_test_support.h"

namespace duct::editor::workspace_session_test {

using duct::Result;
using namespace duct::editor;
using namespace duct::editor::test;

[[nodiscard]] auto
SolveGeometry(const ::duct::editor::workspace::AcceptedState& state,
              const FrozenPaneRegistry& registry,
              ::duct::editor::workspace::LogicalRect workspaceRect = {.x = 0.0F,
                                                                      .y = 0.0F,
                                                                      .width = 1600.0F,
                                                                      .height = 900.0F},
              duct::ui_runtime::LayoutScale uiScale = duct::test::MakeLayoutScale(),
              workspace::SizeTier sizeTier = workspace::SizeTier::UsableMinimum)
    -> Result<::duct::editor::workspace::Geometry>;

[[nodiscard]] auto Center(const ::duct::editor::workspace::LogicalRect& rect)
    -> ::duct::editor::workspace::LogicalPoint;

[[nodiscard]] auto EdgeTargetPoint(const ::duct::editor::workspace::Geometry& geometry,
                                   SceneDockScope scope, SceneDockEdge edge)
    -> ::duct::editor::workspace::LogicalPoint;

[[nodiscard]] auto LocalTargetPoint(const ::duct::editor::workspace::Geometry& geometry,
                                    SceneDockPlacement placement)
    -> ::duct::editor::workspace::LogicalPoint;

[[nodiscard]] auto PaneTargetPoint(const ::duct::editor::workspace::Geometry& geometry,
                                   ::duct::editor::workspace::NodeId paneGroup,
                                   SceneDockPlacement placement)
    -> ::duct::editor::workspace::LogicalPoint;

[[nodiscard]] auto NodeRect(const ::duct::editor::workspace::Geometry& geometry,
                            ::duct::editor::workspace::NodeId nodeId)
    -> ::duct::editor::workspace::LogicalRect;

[[nodiscard]] auto FindPaneGroupContaining(const ::duct::editor::workspace::Layout& layout,
                                           const PaneStableKey& pane)
    -> std::optional<::duct::editor::workspace::NodeId>;

[[nodiscard]] auto BuildUtilityWorkspace() -> ::duct::editor::workspace::AcceptedState;

[[nodiscard]] auto BuildConcurrentRightWorkspace() -> ::duct::editor::workspace::AcceptedState;

[[nodiscard]] auto SplitterRect(const ::duct::editor::workspace::Geometry& geometry,
                                ::duct::editor::workspace::NodeId splitNode)
    -> ::duct::editor::workspace::LogicalRect;

[[nodiscard]] auto MakeProductSizedRegistry() -> FrozenPaneRegistry;

void ExpectSameRect(const ::duct::editor::workspace::LogicalRect& actual,
                    const ::duct::editor::workspace::LogicalRect& expected);

} // namespace duct::editor::workspace_session_test
