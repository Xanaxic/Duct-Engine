#include "editor-app/app/workspace/editor_pane_context.h"
#include "editor-app/app/workspace/editor_workspace_composition.h"

#include <gtest/gtest.h>

#include <concepts>
#include <type_traits>
#include <variant>

namespace duct::editor {
namespace {

static_assert(
    std::same_as<decltype(EditorPaneDrawContext::contentRect), EditorWorkspaceLogicalRect>);
static_assert(std::same_as<decltype(EditorPaneDrawContext::canvas), dgui::DguiCanvas&>);
static_assert(std::same_as<decltype(EditorPaneDrawContext::foregroundCanvas), dgui::DguiCanvas&>);
static_assert(std::same_as<decltype(EditorPaneDrawContext::dguiContext), const dgui::DguiContext&>);

static_assert(std::same_as<decltype(EditorWorkspaceFrameDesc::paneRegistry),
                           const FrozenEditorPaneRegistry&>);
static_assert(std::same_as<decltype(EditorWorkspaceFrameDesc::acceptedState),
                           const EditorWorkspaceAcceptedState&>);
static_assert(
    std::same_as<decltype(EditorWorkspaceFrameDesc::geometry), const EditorWorkspaceGeometry&>);
static_assert(std::same_as<decltype(EditorWorkspaceFrameDesc::dockFeedback),
                           EditorWorkspaceDockFeedbackView>);

TEST(EditorWorkspaceCompositionContract, PaneProviderReceivesProductContentGeometry) {
    EXPECT_TRUE((std::is_aggregate_v<EditorPaneDrawContext>));
}

TEST(EditorWorkspaceCompositionContract, FrameInputKeepsProductStateReadOnly) {
    EXPECT_TRUE((std::is_aggregate_v<EditorWorkspaceFrameDesc>));
}

TEST(EditorWorkspaceCompositionContract, FrameResultCarriesTypedWorkspaceIntents) {
    EditorWorkspaceFrameResult result;
    result.intents.emplace_back(EditorCancelPaneDockIntent{});

    ASSERT_EQ(result.intents.size(), 1U);
    EXPECT_NE(std::get_if<EditorCancelPaneDockIntent>(&result.intents.front()), nullptr);
}

} // namespace
} // namespace duct::editor
