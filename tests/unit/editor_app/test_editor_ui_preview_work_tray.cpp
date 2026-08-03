#include "editor-app/app/preview/editor_ui_preview_asset_browser.h"
#include "editor-app/app/preview/editor_ui_preview_work_tray.h"

#include <gtest/gtest.h>

#include <limits>
#include <variant>

namespace {

using namespace duct::editor;

TEST(EditorUiPreviewWorkTray, ComputesTheSameDrawerTopConsumedByTheViewport) {
    EditorUiPreviewWorkspaceState state;
    EditorUiPreviewLayout layout;
    layout.viewport = {300.0F, 100.0F, 1800.0F, 800.0F};
    layout.workTray = {300.0F, 904.0F, 1800.0F, 29.0F};

    auto workTray = BuildEditorUiPreviewWorkTrayLayout(state, layout);

    ASSERT_TRUE(workTray.IsOk()) << workTray.GetError().Message();
    EXPECT_FLOAT_EQ(workTray.Unwrap().drawer.min.y, 633.0F);
    EXPECT_FLOAT_EQ(workTray.Unwrap().content.min.y, 662.0F);
}

TEST(EditorUiPreviewWorkTray, AppliesShellIntentsAtomically) {
    EditorUiPreviewWorkspaceState state;
    const auto original = state;
    EditorWorkTrayResult result;
    result.intents.emplace_back(EditorSetWorkTrayTabIntent{.tab = EditorWorkTrayTab::Console});
    result.intents.emplace_back(
        EditorSetWorkTrayDrawerHeightIntent{.height = std::numeric_limits<float>::quiet_NaN()});

    auto applied = ApplyEditorUiPreviewWorkTrayResult(state, result);

    EXPECT_TRUE(applied.IsErr());
    EXPECT_EQ(state.trayTab, original.trayTab);
    EXPECT_FLOAT_EQ(state.trayDrawerHeight, original.trayDrawerHeight);
}

TEST(EditorUiPreviewWorkTray, PreservesConsoleCompletionHistoryAndExecutionSemantics) {
    EditorUiPreviewWorkspaceState state;
    EditorConsoleResult completion;
    completion.intents.emplace_back(EditorSetConsoleDraftIntent{.draft = "rhi"});
    completion.intents.emplace_back(EditorRequestConsoleCompletionIntent{});
    ASSERT_TRUE(ApplyEditorUiPreviewConsoleResult(state, completion).IsOk());
    EXPECT_EQ(state.consoleCommand, "rhi.info");

    EditorConsoleResult execute;
    execute.intents.emplace_back(EditorExecuteConsoleCommandIntent{});
    ASSERT_TRUE(ApplyEditorUiPreviewConsoleResult(state, execute).IsOk());
    ASSERT_FALSE(state.consoleTranscript.empty());
    EXPECT_EQ(state.consoleTranscript.back().command, "rhi.info");
    EXPECT_EQ(state.consoleTranscript.back().response,
              "Vulkan 1.3 · D3D12 compatible · 144 Hz presentation");
    EXPECT_TRUE(state.consoleCommand.empty());

    EditorConsoleResult history;
    history.intents.emplace_back(EditorRequestConsoleHistoryIntent{.direction = -1});
    ASSERT_TRUE(ApplyEditorUiPreviewConsoleResult(state, history).IsOk());
    EXPECT_EQ(state.consoleCommand, "rhi.info");
}

TEST(EditorUiPreviewWorkTray, RejectsInvalidConsoleIntentWithoutPartialMutation) {
    EditorUiPreviewWorkspaceState state;
    EditorConsoleResult result;
    result.intents.emplace_back(EditorSetConsolePausedIntent{.paused = true});
    result.intents.emplace_back(EditorRequestConsoleHistoryIntent{.direction = 7});

    auto applied = ApplyEditorUiPreviewConsoleResult(state, result);

    EXPECT_TRUE(applied.IsErr());
    EXPECT_FALSE(state.consolePaused);
}

TEST(EditorUiPreviewWorkTray, ClosesOutputToAssetBrowserThroughValidNavigationState) {
    EditorUiPreviewWorkspaceState state;
    NavigateEditorUiPreviewAssetFolder(state.assetBrowser, 5);
    state.trayTab = 2;
    state.assetBrowser.selectedAsset = 0;
    state.assetBrowser.search = "duct";
    EditorOutputLogResult result;
    result.intents.emplace_back(EditorRequestOutputLogEntryActionIntent{
        .stableId = "preview.output.imported",
        .action = EditorOutputLogEntryAction::LocateAsset,
    });

    auto applied = ApplyEditorUiPreviewOutputLogResult(state, result);

    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_EQ(state.trayTab, 0U);
    EXPECT_EQ(state.assetBrowser.folder, 3U);
    EXPECT_EQ(state.assetBrowser.selectedAsset, 6U);
    EXPECT_TRUE(state.assetBrowser.search.empty());
    EXPECT_TRUE(BuildEditorUiPreviewAssetBrowserFrameModel(state.assetBrowser).IsOk());
}

TEST(EditorUiPreviewWorkTray, AppliesOutputIntentsAtomically) {
    EditorUiPreviewWorkspaceState state;
    EditorOutputLogResult result;
    result.intents.emplace_back(EditorSetOutputLogPausedIntent{.paused = true});
    result.intents.emplace_back(EditorRequestOutputLogEntryActionIntent{
        .stableId = "missing",
        .action = EditorOutputLogEntryAction::OpenSource,
    });

    auto applied = ApplyEditorUiPreviewOutputLogResult(state, result);

    EXPECT_TRUE(applied.IsErr());
    EXPECT_FALSE(state.outputPaused);
}

TEST(EditorUiPreviewWorkTray, RejectsInvalidOutputSeverityWithoutPartialMutation) {
    EditorUiPreviewWorkspaceState state;
    EditorOutputLogResult result;
    result.intents.emplace_back(EditorSetOutputLogPausedIntent{.paused = true});
    result.intents.emplace_back(EditorSetOutputLogSeverityIntent{
        .severity = static_cast<EditorOutputLogSeverity>(255),
    });

    auto applied = ApplyEditorUiPreviewOutputLogResult(state, result);

    EXPECT_TRUE(applied.IsErr());
    EXPECT_FALSE(state.outputPaused);
    EXPECT_EQ(state.outputSeverity, 0U);
}

} // namespace
