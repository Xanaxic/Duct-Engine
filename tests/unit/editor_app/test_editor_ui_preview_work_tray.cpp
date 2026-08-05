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

TEST(EditorUiPreviewWorkTray, FrameFixtureOwnsEveryBorrowedTabModel) {
    EditorUiPreviewWorkspaceState state;

    auto frame = BuildEditorUiPreviewWorkTrayFrameModel(state);

    ASSERT_TRUE(frame.IsOk()) << frame.GetError().Message();
    auto model = frame.Unwrap().Model(state);
    ASSERT_TRUE(model.IsOk()) << model.GetError().Message();
    const auto& region = model.Unwrap();
    EXPECT_EQ(region.assetBrowser.currentFolderId, "preview.folder.test-chamber");
    EXPECT_EQ(region.console.transcript.size(), state.consoleTranscript.size());
    EXPECT_TRUE(region.console.transcript.front().stableId.starts_with("preview.console"));
    EXPECT_EQ(region.outputLog.entries.size(), 6U);
    EXPECT_TRUE(
        ValidateEditorWorkTrayRegion({.layout = {.open = state.trayOpen}, .model = region}).IsOk());
}

TEST(EditorUiPreviewWorkTray, AppliesShellIntentsAtomically) {
    EditorUiPreviewWorkspaceState state;
    const auto original = state;
    EditorWorkTrayRegionResult result;
    result.intents.emplace_back(
        EditorWorkTrayIntent{EditorSetWorkTrayTabIntent{.tab = EditorWorkTrayTab::Console}});
    result.intents.emplace_back(EditorWorkTrayIntent{
        EditorSetWorkTrayDrawerHeightIntent{.height = std::numeric_limits<float>::quiet_NaN()}});

    auto applied = ApplyEditorUiPreviewWorkTrayRegionResult(state, result);

    EXPECT_TRUE(applied.IsErr());
    EXPECT_EQ(state.trayTab, original.trayTab);
    EXPECT_FLOAT_EQ(state.trayDrawerHeight, original.trayDrawerHeight);
}

TEST(EditorUiPreviewWorkTray, PreservesConsoleCompletionHistoryAndExecutionSemantics) {
    EditorUiPreviewWorkspaceState state;
    EditorWorkTrayRegionResult completion;
    completion.intents.emplace_back(
        EditorConsoleIntent{EditorSetConsoleDraftIntent{.draft = "rhi"}});
    completion.intents.emplace_back(EditorConsoleIntent{EditorRequestConsoleCompletionIntent{}});
    ASSERT_TRUE(ApplyEditorUiPreviewWorkTrayRegionResult(state, completion).IsOk());
    EXPECT_EQ(state.consoleCommand, "rhi.info");

    EditorWorkTrayRegionResult execute;
    execute.intents.emplace_back(EditorConsoleIntent{EditorExecuteConsoleCommandIntent{}});
    ASSERT_TRUE(ApplyEditorUiPreviewWorkTrayRegionResult(state, execute).IsOk());
    ASSERT_FALSE(state.consoleTranscript.empty());
    EXPECT_EQ(state.consoleTranscript.back().command, "rhi.info");
    EXPECT_EQ(state.consoleTranscript.back().response,
              "Vulkan 1.3 · D3D12 compatible · 144 Hz presentation");
    EXPECT_TRUE(state.consoleCommand.empty());

    EditorWorkTrayRegionResult history;
    history.intents.emplace_back(
        EditorConsoleIntent{EditorRequestConsoleHistoryIntent{.direction = -1}});
    ASSERT_TRUE(ApplyEditorUiPreviewWorkTrayRegionResult(state, history).IsOk());
    EXPECT_EQ(state.consoleCommand, "rhi.info");
}

TEST(EditorUiPreviewWorkTray, RejectsInvalidConsoleIntentWithoutPartialMutation) {
    EditorUiPreviewWorkspaceState state;
    EditorWorkTrayRegionResult result;
    result.intents.emplace_back(
        EditorWorkTrayIntent{EditorSetWorkTrayTabIntent{.tab = EditorWorkTrayTab::Console}});
    result.intents.emplace_back(EditorConsoleIntent{EditorSetConsolePausedIntent{.paused = true}});
    result.intents.emplace_back(
        EditorConsoleIntent{EditorRequestConsoleHistoryIntent{.direction = 7}});

    auto applied = ApplyEditorUiPreviewWorkTrayRegionResult(state, result);

    EXPECT_TRUE(applied.IsErr());
    EXPECT_EQ(state.trayTab, 0U);
    EXPECT_FALSE(state.consolePaused);
}

TEST(EditorUiPreviewWorkTray, ClosesOutputToAssetBrowserThroughValidNavigationState) {
    EditorUiPreviewWorkspaceState state;
    NavigateEditorUiPreviewAssetFolder(state.assetBrowser, 5);
    state.trayTab = 2;
    state.assetBrowser.selectedAsset = 0;
    state.assetBrowser.search = "duct";
    EditorWorkTrayRegionResult result;
    result.intents.emplace_back(EditorOutputLogIntent{EditorRequestOutputLogEntryActionIntent{
        .stableId = "preview.output.imported",
        .action = EditorOutputLogEntryAction::LocateAsset,
    }});

    auto applied = ApplyEditorUiPreviewWorkTrayRegionResult(state, result);

    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_EQ(state.trayTab, 0U);
    EXPECT_EQ(state.assetBrowser.folder, 3U);
    EXPECT_EQ(state.assetBrowser.selectedAsset, 6U);
    EXPECT_TRUE(state.assetBrowser.search.empty());
    EXPECT_TRUE(BuildEditorUiPreviewAssetBrowserFrameModel(state.assetBrowser).IsOk());
}

TEST(EditorUiPreviewWorkTray, AppliesOutputIntentsAtomically) {
    EditorUiPreviewWorkspaceState state;
    EditorWorkTrayRegionResult result;
    result.intents.emplace_back(
        EditorOutputLogIntent{EditorSetOutputLogPausedIntent{.paused = true}});
    result.intents.emplace_back(EditorOutputLogIntent{EditorRequestOutputLogEntryActionIntent{
        .stableId = "missing",
        .action = EditorOutputLogEntryAction::OpenSource,
    }});

    auto applied = ApplyEditorUiPreviewWorkTrayRegionResult(state, result);

    EXPECT_TRUE(applied.IsErr());
    EXPECT_FALSE(state.outputPaused);
}

TEST(EditorUiPreviewWorkTray, RejectsInvalidOutputSeverityWithoutPartialMutation) {
    EditorUiPreviewWorkspaceState state;
    EditorWorkTrayRegionResult result;
    result.intents.emplace_back(
        EditorOutputLogIntent{EditorSetOutputLogPausedIntent{.paused = true}});
    result.intents.emplace_back(EditorOutputLogIntent{EditorSetOutputLogSeverityIntent{
        .severity = static_cast<EditorOutputLogSeverity>(255),
    }});

    auto applied = ApplyEditorUiPreviewWorkTrayRegionResult(state, result);

    EXPECT_TRUE(applied.IsErr());
    EXPECT_FALSE(state.outputPaused);
    EXPECT_EQ(state.outputSeverity, 0U);
}

} // namespace
