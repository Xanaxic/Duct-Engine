#include "editor-app/app/product/diagnostics/editor_output_log_store.h"

#include "engine/core/log/log.h"
#include "engine/core/log/recent_log.h"

#include <gtest/gtest.h>

#include <chrono>
#include <string>

namespace duct::editor {
namespace {

[[nodiscard]] auto MakeLog(std::uint64_t sequence, log::Level level, std::string category,
                           std::string message) -> log::RecentEntry {
    return {.sequence = sequence,
            .entry = {.level = level,
                      .category = std::move(category),
                      .message = std::move(message),
                      .timestamp = std::chrono::system_clock::time_point{std::chrono::milliseconds{
                          sequence * 1000}},
                      .file = "source.cpp",
                      .line = static_cast<int>(sequence)}};
}

} // namespace

TEST(EditorOutputLogStore, IdleSyncReusesProjectionWithoutCopyOrFilterRebuild) {
    log::RecentSnapshot source{
        .entries = {MakeLog(1, log::Level::Info, "Editor", "opened scene"),
                    MakeLog(2, log::Level::Warn, "Resource", "missing thumbnail")},
        .capacity = 8,
        .nextSequence = 3,
    };
    OutputLogUiState state;
    OutputLogStore store;
    ASSERT_TRUE(store.ApplySnapshot(source, state, true).IsOk());
    EXPECT_TRUE(store.LastSyncStats().copiedDelta);
    EXPECT_TRUE(store.LastSyncStats().formattedEntries);
    EXPECT_TRUE(store.LastSyncStats().rebuiltFilter);

    (void)log::Shutdown();
    ASSERT_TRUE(
        log::Init({.enableConsoleSink = false, .enableFileSink = false, .recentEntryCapacity = 8})
            .IsOk());
    log::SetLevel(log::Level::Verbose);
    OutputLogStore live;
    ASSERT_TRUE(live.Sync(state, true).IsOk());
    ASSERT_TRUE(live.Sync(state, true).IsOk());
    const auto idle = live.LastSyncStats();
    EXPECT_TRUE(idle.reusedIdle);
    EXPECT_FALSE(idle.copiedDelta);
    EXPECT_FALSE(idle.formattedEntries);
    EXPECT_FALSE(idle.rebuiltFilter);

    const auto quietSequence = log::SnapshotRecentEntries().nextSequence;
    for (int frame = 0; frame < 600; ++frame) {
        ASSERT_TRUE(live.Sync(state, true).IsOk());
        EXPECT_TRUE(live.LastSyncStats().reusedIdle);
    }
    EXPECT_EQ(log::SnapshotRecentEntries().nextSequence, quietSequence);
    EXPECT_TRUE(log::Shutdown().IsOk());
}

TEST(EditorOutputLogStore, DeltaAppendRebuildsFilterAndClosedPaneSkipsFilter) {
    (void)log::Shutdown();
    ASSERT_TRUE(
        log::Init({.enableConsoleSink = false, .enableFileSink = false, .recentEntryCapacity = 8})
            .IsOk());
    log::SetLevel(log::Level::Verbose);
    const log::Category category{"Editor"};
    OutputLogUiState state;
    OutputLogStore store;
    ASSERT_TRUE(store.Sync(state, false).IsOk());
    EXPECT_TRUE(store.LastSyncStats().copiedDelta);
    EXPECT_FALSE(store.LastSyncStats().rebuiltFilter);

    log::Write(log::Level::Warn, category, "missing thumbnail");
    ASSERT_TRUE(store.Sync(state, false).IsOk());
    EXPECT_TRUE(store.LastSyncStats().copiedDelta);
    EXPECT_TRUE(store.LastSyncStats().formattedEntries);
    EXPECT_FALSE(store.LastSyncStats().rebuiltFilter);
    EXPECT_TRUE(store.Projection().Model().entries.empty());

    ASSERT_TRUE(store.Sync(state, true).IsOk());
    EXPECT_TRUE(store.LastSyncStats().rebuiltFilter);
    ASSERT_EQ(store.Projection().Model().entries.size(), 1U);
    EXPECT_EQ(store.Projection().Model().entries.front().channelLabel, "Editor");

    state.search = "missing";
    ASSERT_TRUE(store.Sync(state, true).IsOk());
    EXPECT_TRUE(store.LastSyncStats().rebuiltFilter);
    EXPECT_FALSE(store.LastSyncStats().copiedDelta);
    EXPECT_EQ(store.Projection().Model().entries.size(), 1U);

    state.search = "viewport";
    ASSERT_TRUE(store.Sync(state, true).IsOk());
    EXPECT_TRUE(store.Projection().Model().entries.empty());
    EXPECT_TRUE(log::Shutdown().IsOk());
}

TEST(EditorOutputLogStore, EvictionTrimsPrefixWithoutDroppingLiveEntries) {
    log::RecentSnapshot source{
        .entries = {MakeLog(1, log::Level::Info, "Editor", "first"),
                    MakeLog(2, log::Level::Info, "Editor", "second")},
        .capacity = 2,
        .evictedEntryCount = 0,
        .nextSequence = 3,
    };
    OutputLogUiState state;
    OutputLogStore store;
    ASSERT_TRUE(store.ApplySnapshot(source, state, true).IsOk());
    ASSERT_EQ(store.Projection().Model().entries.size(), 2U);

    source.entries = {MakeLog(2, log::Level::Info, "Editor", "second"),
                      MakeLog(3, log::Level::Error, "Editor", "third")};
    source.evictedEntryCount = 1;
    source.nextSequence = 4;
    ASSERT_TRUE(store.ApplySnapshot(source, state, true).IsOk());
    ASSERT_EQ(store.Projection().Model().entries.size(), 2U);
    EXPECT_EQ(store.Projection().Model().entries.front().message, "second");
    EXPECT_EQ(store.Projection().Model().entries.back().message, "third");
    EXPECT_EQ(store.Projection().Model().counts.errors, 1U);
}

TEST(EditorOutputLogStore, RepeatedLiveSyncKeepsEntriesWithinRecentLogCapacity) {
    (void)log::Shutdown();
    ASSERT_TRUE(
        log::Init({.enableConsoleSink = false, .enableFileSink = false, .recentEntryCapacity = 32})
            .IsOk());
    log::SetLevel(log::Level::Verbose);
    const log::Category category{"Editor"};
    OutputLogUiState state;
    OutputLogStore store;
    for (int message = 0; message < 10000; ++message) {
        log::Write(log::Level::Info, category, "bounded history");
        if (message % 100 == 0) {
            ASSERT_TRUE(store.Sync(state, true).IsOk());
            ASSERT_LE(store.Projection().Model().entries.size(), 32U);
        }
    }
    ASSERT_TRUE(store.Sync(state, true).IsOk());
    EXPECT_EQ(store.Projection().Model().entries.size(), 32U);
    EXPECT_EQ(log::SnapshotRecentEntries().entries.size(), 32U);
    EXPECT_TRUE(log::Shutdown().IsOk());
}

TEST(EditorOutputLogStore, RejectedDeltaDoesNotAppendAPrefixOrAdvanceTheRevision) {
    (void)log::Shutdown();
    ASSERT_TRUE(
        log::Init({.enableConsoleSink = false, .enableFileSink = false, .recentEntryCapacity = 3})
            .IsOk());
    log::SetLevel(log::Level::Verbose);
    const log::Category category{"AssetBrowser"};
    OutputLogUiState state;
    OutputLogStore store;
    log::Write(log::Level::Info, category, "initial");
    ASSERT_TRUE(store.Sync(state, true).IsOk());
    log::Write(log::Level::Info, category, "published");
    log::Write(log::Level::Info, category, "");
    for (int attempt = 0; attempt < 2; ++attempt) {
        auto rejected = store.Sync(state, true);
        ASSERT_TRUE(rejected.IsErr());
        EXPECT_EQ(rejected.GetError().Message(),
                  "Recent log entries require a category and message");
        EXPECT_FALSE(store.LastSyncStats().formattedEntries);
        ASSERT_EQ(store.Projection().Model().entries.size(), 1U);
        EXPECT_EQ(store.Projection().Model().entries.front().message, "initial");
    }
    for (int entry = 0; entry < 3; ++entry)
        log::Write(log::Level::Info, category, "retained %d", entry);
    ASSERT_TRUE(store.Sync(state, true).IsOk());
    ASSERT_EQ(store.Projection().Model().entries.size(), 3U);
    EXPECT_EQ(store.Projection().Model().entries.front().message, "retained 0");
    EXPECT_TRUE(log::Shutdown().IsOk());
}

} // namespace duct::editor
