#include "engine/ui/editor_surfaces/editor_work_tray_region_surface.h"

#include <gtest/gtest.h>

#include <array>
#include <limits>
#include <variant>

namespace {

using namespace duct::editor;

constexpr std::array kFolders{
    EditorAssetBrowserFolderModel{.stableId = "content", .label = "Content"},
};
constexpr std::array kConsoleContexts{
    EditorConsoleContextModel{.stableId = "editor", .label = "Editor"},
};
constexpr std::array kOutputChannels{
    EditorOutputLogChannelModel{.stableId = "all", .label = "All", .allChannels = true},
};

[[nodiscard]] auto ValidDesc() -> EditorWorkTrayRegionDesc {
    return {
        .layout = {.open = false},
        .model = {.tray = {.activeTab = EditorWorkTrayTab::AssetBrowser, .open = false},
                  .assetBrowser = {.folders = kFolders, .currentFolderId = "content"},
                  .console = {.contexts = kConsoleContexts, .activeContextId = "editor"},
                  .outputLog = {.channels = kOutputChannels, .activeChannelId = "all"}},
    };
}

TEST(EditorWorkTrayRegionContract, AcceptsOneTypedModelForEveryStableTab) {
    auto desc = ValidDesc();

    EXPECT_TRUE(ValidateEditorWorkTrayRegion(desc).IsOk());

    desc.model.console.activeContextId = "missing";
    EXPECT_TRUE(ValidateEditorWorkTrayRegion(desc).IsErr());
}

TEST(EditorWorkTrayRegionContract, RejectsIncoherentShellAndUiState) {
    auto desc = ValidDesc();
    desc.layout.open = true;
    EXPECT_TRUE(ValidateEditorWorkTrayRegion(desc).IsErr());

    desc = ValidDesc();
    desc.model.assetBrowserUiState.contentScroll = std::numeric_limits<float>::quiet_NaN();
    EXPECT_TRUE(ValidateEditorWorkTrayRegion(desc).IsErr());
}

TEST(EditorWorkTrayRegionContract, AggregatesOwningChildIntentsWithoutPreviewTypes) {
    EditorWorkTrayRegionResult result{
        .intents = {
            EditorWorkTrayIntent{EditorSetWorkTrayTabIntent{EditorWorkTrayTab::Console}},
            EditorConsoleIntent{EditorSetConsoleSearchIntent{.search = "shader"}},
            EditorOutputLogIntent{EditorRequestOutputLogEntryActionIntent{
                .stableId = "compiler.error", .action = EditorOutputLogEntryAction::OpenSource}},
        }};

    ASSERT_EQ(result.intents.size(), 3U);
    EXPECT_TRUE(std::holds_alternative<EditorWorkTrayIntent>(result.intents[0]));
    const auto& console = std::get<EditorConsoleIntent>(result.intents[1]);
    EXPECT_EQ(std::get<EditorSetConsoleSearchIntent>(console).search, "shader");
    const auto& output = std::get<EditorOutputLogIntent>(result.intents[2]);
    EXPECT_EQ(std::get<EditorRequestOutputLogEntryActionIntent>(output).stableId, "compiler.error");
}

} // namespace
