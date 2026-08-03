#include "engine/ui/editor_surfaces/editor_console_surface.h"
#include "engine/ui/editor_surfaces/editor_output_log_surface.h"
#include "engine/ui/editor_surfaces/editor_work_tray_layout.h"
#include "engine/ui/editor_surfaces/editor_work_tray_surface.h"

#include <gtest/gtest.h>

#include <array>
#include <limits>

namespace {

using namespace duct::editor;

TEST(EditorWorkTrayLayout, ComputesOneDrawerGeometryForShellAndViewportOcclusion) {
    auto layout = ComputeEditorWorkTrayLayout({
        .viewport = {.min = {.x = 300.0F, .y = 100.0F}, .max = {.x = 2100.0F, .y = 900.0F}},
        .strip = {.min = {.x = 300.0F, .y = 904.0F}, .max = {.x = 2100.0F, .y = 933.0F}},
        .preferredDrawerHeight = 300.0F,
    });

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_TRUE(layout.Unwrap().open);
    EXPECT_FLOAT_EQ(layout.Unwrap().drawerHeight, 300.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().drawer.min.y, 633.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().header.max.y, 662.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().content.min.y, 662.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().content.max.y, 933.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().resizeHandle.min.y, 630.0F);
}

TEST(EditorWorkTrayLayout, ClampsDrawerAndKeepsClosedStripIndependent) {
    constexpr duct::dgui::DguiRect kViewport{.min = {.x = 10.0F, .y = 20.0F},
                                             .max = {.x = 1010.0F, .y = 620.0F}};
    constexpr duct::dgui::DguiRect kStrip{.min = {.x = 10.0F, .y = 624.0F},
                                          .max = {.x = 1010.0F, .y = 653.0F}};
    auto minimum = ComputeEditorWorkTrayLayout(
        {.viewport = kViewport, .strip = kStrip, .preferredDrawerHeight = 1.0F});
    auto maximum = ComputeEditorWorkTrayLayout(
        {.viewport = kViewport, .strip = kStrip, .preferredDrawerHeight = 900.0F});
    auto closed = ComputeEditorWorkTrayLayout(
        {.viewport = kViewport, .strip = kStrip, .preferredDrawerHeight = 300.0F, .open = false});

    ASSERT_TRUE(minimum.IsOk());
    ASSERT_TRUE(maximum.IsOk());
    ASSERT_TRUE(closed.IsOk());
    EXPECT_FLOAT_EQ(minimum.Unwrap().drawerHeight, 220.0F);
    EXPECT_FLOAT_EQ(maximum.Unwrap().drawerHeight, 504.0F);
    EXPECT_FALSE(closed.Unwrap().open);
    EXPECT_FLOAT_EQ(closed.Unwrap().drawerHeight, 0.0F);
    EXPECT_FLOAT_EQ(closed.Unwrap().strip.Width(), kStrip.Width());
}

TEST(EditorWorkTrayLayout, RejectsAStripThatOverlapsTheViewport) {
    EXPECT_TRUE(
        ComputeEditorWorkTrayLayout(
            {
                .viewport = {.min = {.x = 10.0F, .y = 20.0F}, .max = {.x = 1010.0F, .y = 620.0F}},
                .strip = {.min = {.x = 10.0F, .y = 619.0F}, .max = {.x = 1010.0F, .y = 648.0F}},
                .preferredDrawerHeight = 300.0F,
            })
            .IsErr());
}

TEST(EditorWorkTrayLayout, ReservesANonOverlayGutterOnlyForOverflow) {
    auto fitting = ComputeEditorWorkTrayScrollMetrics(180.0F, 180.0F, 1.25F);
    auto overflowing = ComputeEditorWorkTrayScrollMetrics(180.0F, 224.0F, 1.25F);

    ASSERT_TRUE(fitting.IsOk());
    ASSERT_TRUE(overflowing.IsOk());
    EXPECT_FALSE(fitting.Unwrap().visible);
    EXPECT_FLOAT_EQ(fitting.Unwrap().gutterWidth, 0.0F);
    EXPECT_TRUE(overflowing.Unwrap().visible);
    EXPECT_FLOAT_EQ(overflowing.Unwrap().gutterWidth, 13.75F);
    EXPECT_FLOAT_EQ(overflowing.Unwrap().maximumOffset, 44.0F);
    EXPECT_TRUE(ComputeEditorWorkTrayScrollMetrics(0.0F, 10.0F, 1.0F).IsErr());
}

TEST(EditorWorkTrayContract, RejectsInvalidTabAndDrawerHeight) {
    EXPECT_TRUE(ValidateEditorWorkTrayModel({}).IsOk());
    EXPECT_TRUE(
        ValidateEditorWorkTrayModel({.activeTab = static_cast<EditorWorkTrayTab>(255)}).IsErr());
    EXPECT_TRUE(ValidateEditorWorkTrayModel(
                    {.preferredDrawerHeight = std::numeric_limits<float>::quiet_NaN()})
                    .IsErr());
}

TEST(EditorConsoleContract, RequiresStableUniqueContextsAndTranscriptEntries) {
    constexpr std::array contexts{EditorConsoleContextModel{"editor", "Editor"},
                                  EditorConsoleContextModel{"game", "Game"}};
    constexpr std::array transcript{
        EditorConsoleTranscriptEntryModel{"entry-1", "Editor", "stat fps", "FPS: 117.3"}};
    const EditorConsoleModel valid{
        .contexts = contexts, .transcript = transcript, .activeContextId = "editor"};
    EXPECT_TRUE(ValidateEditorConsoleModel(valid).IsOk());

    auto missingActive = valid;
    missingActive.activeContextId = "script";
    EXPECT_TRUE(ValidateEditorConsoleModel(missingActive).IsErr());
    constexpr std::array duplicateContexts{EditorConsoleContextModel{"editor", "Editor"},
                                           EditorConsoleContextModel{"editor", "Game"}};
    auto duplicate = valid;
    duplicate.contexts = duplicateContexts;
    EXPECT_TRUE(ValidateEditorConsoleModel(duplicate).IsErr());
}

TEST(EditorOutputLogContract, RequiresStableFiltersEntriesAndExpansionTargets) {
    constexpr std::array channels{EditorOutputLogChannelModel{"all", "All Channels", true},
                                  EditorOutputLogChannelModel{"compiler", "Compiler"}};
    constexpr std::array entries{
        EditorOutputLogEntryModel{"shader", "22:41:06", EditorOutputLogSeverity::Error, "compiler",
                                  "Shader compilation failed", "duct_surface.glsl:128",
                                  EditorOutputLogEntryAction::OpenSource}};
    const EditorOutputLogModel valid{.channels = channels,
                                     .entries = entries,
                                     .activeChannelId = "all",
                                     .expandedEntryId = "shader"};
    EXPECT_TRUE(ValidateEditorOutputLogModel(valid).IsOk());

    auto missingChannel = valid;
    missingChannel.activeChannelId = "renderer";
    EXPECT_TRUE(ValidateEditorOutputLogModel(missingChannel).IsErr());
    auto missingExpansion = valid;
    missingExpansion.expandedEntryId = "missing";
    EXPECT_TRUE(ValidateEditorOutputLogModel(missingExpansion).IsErr());
    constexpr std::array missingEntryChannel{
        EditorOutputLogEntryModel{"shader", "22:41:06", EditorOutputLogSeverity::Error, "renderer",
                                  "Shader compilation failed", "duct_surface.glsl:128",
                                  EditorOutputLogEntryAction::OpenSource}};
    auto invalidEntryChannel = valid;
    invalidEntryChannel.entries = missingEntryChannel;
    EXPECT_TRUE(ValidateEditorOutputLogModel(invalidEntryChannel).IsErr());
    constexpr std::array duplicateAggregate{
        EditorOutputLogChannelModel{"all", "All Channels", true},
        EditorOutputLogChannelModel{"everything", "Everything", true},
        EditorOutputLogChannelModel{"compiler", "Compiler"}};
    auto invalidAggregate = valid;
    invalidAggregate.channels = duplicateAggregate;
    EXPECT_TRUE(ValidateEditorOutputLogModel(invalidAggregate).IsErr());
    constexpr std::array nonSourceEntries{
        EditorOutputLogEntryModel{"script", "22:41:06", EditorOutputLogSeverity::Warning,
                                  "compiler", "Deprecated API used", "script.lua:14"}};
    auto invalidExpansionTarget = valid;
    invalidExpansionTarget.entries = nonSourceEntries;
    invalidExpansionTarget.expandedEntryId = "script";
    EXPECT_TRUE(ValidateEditorOutputLogModel(invalidExpansionTarget).IsErr());
    auto invalidOpenedTarget = invalidExpansionTarget;
    invalidOpenedTarget.expandedEntryId = {};
    invalidOpenedTarget.openedEntryId = "script";
    EXPECT_TRUE(ValidateEditorOutputLogModel(invalidOpenedTarget).IsErr());
    auto invalidSeverity = valid;
    invalidSeverity.severity = static_cast<EditorOutputLogSeverity>(255);
    EXPECT_TRUE(ValidateEditorOutputLogModel(invalidSeverity).IsErr());
}

} // namespace
