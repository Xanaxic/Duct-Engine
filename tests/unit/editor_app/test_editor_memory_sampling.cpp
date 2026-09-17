#include "editor-app/app/render/editor_memory_sampling.h"

#include "engine/core/io/vfs.h"
#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/ui/editor_framework/editor_command_stack.h"

#include <gtest/gtest.h>

#include <memory>
#include <string_view>

namespace duct::editor {
namespace {

class MockCommandContext final : public editor_framework::ICommandContext {
  public:
    auto DocumentType() const noexcept -> editor_framework::DocumentType override {
        return editor_framework::DocumentType::Scene;
    }
};

class ValueCommand final : public editor_framework::ICommand {
  public:
    auto Apply(editor_framework::ICommandContext&) -> Result<void> override {
        return Result<void>::Ok();
    }

    auto Revert(editor_framework::ICommandContext&) -> Result<void> override {
        return Result<void>::Ok();
    }

    [[nodiscard]] auto Label() const -> std::string_view override { return "Value"; }
};

TEST(EditorMemorySampling, FillsEditorOwnedGroupsFromLiveOwners) {
    editor_framework::CommandStack commandStack;
    io::VFS vfs;
    resource::Registry registry{vfs};
    render_runtime::FrameDiagnostics frameDiagnostics;
    frameDiagnostics.residency.residentMeshCount = 4;
    frameDiagnostics.residency.residentTextureCount = 3;
    frameDiagnostics.residency.residentMaterialCount = 2;
    frameDiagnostics.residency.residentEnvironmentCount = 1;
    frameDiagnostics.residency.residentBytes = 4096;
    frameDiagnostics.residency.uploadBytes = 512;
    frameDiagnostics.residency.failedRequests = 6;
    frameDiagnostics.residency.evictionRequests = 7;
    frameDiagnostics.residency.deviceLostInvalidationCount = 8;

    EditorMemorySampleSources sources{
        .commandStack = &commandStack,
        .resourceRegistry = &registry,
        .frameDiagnostics = &frameDiagnostics,
        .deviceLost = true,
    };
    app::memory_sampling::Sample sample;
    FillEditorMemorySample(sources, sample);

    ASSERT_TRUE(sample.deviceLost.has_value());
    EXPECT_TRUE(*sample.deviceLost);

    ASSERT_TRUE(sample.commandStack.historyEntries.has_value());
    EXPECT_EQ(*sample.commandStack.historyEntries, 0U);
    ASSERT_TRUE(sample.commandStack.undoEntries.has_value());
    EXPECT_EQ(*sample.commandStack.undoEntries, 0U);
    ASSERT_TRUE(sample.commandStack.redoEntries.has_value());
    EXPECT_EQ(*sample.commandStack.redoEntries, 0U);
    ASSERT_TRUE(sample.commandStack.mergeStagedRedoEntries.has_value());
    EXPECT_EQ(*sample.commandStack.mergeStagedRedoEntries, 0U);

    ASSERT_TRUE(sample.resourceRegistry.loadedRecords.has_value());
    EXPECT_EQ(*sample.resourceRegistry.loadedRecords, 0U);
    ASSERT_TRUE(sample.resourceRegistry.slotCount.has_value());
    EXPECT_EQ(*sample.resourceRegistry.slotCount, 0U);
    ASSERT_TRUE(sample.resourceRegistry.referenceCountSum.has_value());
    EXPECT_EQ(*sample.resourceRegistry.referenceCountSum, 0U);

    ASSERT_TRUE(sample.residency.residentMeshCount.has_value());
    EXPECT_EQ(*sample.residency.residentMeshCount, 4U);
    ASSERT_TRUE(sample.residency.residentTextureCount.has_value());
    EXPECT_EQ(*sample.residency.residentTextureCount, 3U);
    ASSERT_TRUE(sample.residency.residentMaterialCount.has_value());
    EXPECT_EQ(*sample.residency.residentMaterialCount, 2U);
    ASSERT_TRUE(sample.residency.residentEnvironmentCount.has_value());
    EXPECT_EQ(*sample.residency.residentEnvironmentCount, 1U);
    ASSERT_TRUE(sample.residency.residentBytes.has_value());
    EXPECT_EQ(*sample.residency.residentBytes, 4096U);
    ASSERT_TRUE(sample.residency.uploadBytes.has_value());
    EXPECT_EQ(*sample.residency.uploadBytes, 512U);
    ASSERT_TRUE(sample.residency.failedRequests.has_value());
    EXPECT_EQ(*sample.residency.failedRequests, 6U);
    ASSERT_TRUE(sample.residency.evictionRequests.has_value());
    EXPECT_EQ(*sample.residency.evictionRequests, 7U);
    ASSERT_TRUE(sample.residency.deviceLostInvalidationCount.has_value());
    EXPECT_EQ(*sample.residency.deviceLostInvalidationCount, 8U);
}

TEST(EditorMemorySampling, CommandStackCountsFollowHistoryUndoRedoAndMergeStaging) {
    editor_framework::CommandStack commandStack;
    MockCommandContext context;
    for (int execute = 0; execute < 3; ++execute) {
        ASSERT_TRUE(commandStack.Execute(std::make_unique<ValueCommand>(), context).IsOk());
    }
    ASSERT_TRUE(commandStack.Undo(context).IsOk());

    EditorMemorySampleSources sources{.commandStack = &commandStack};
    app::memory_sampling::Sample sample;
    FillEditorMemorySample(sources, sample);

    ASSERT_TRUE(sample.commandStack.historyEntries.has_value());
    EXPECT_EQ(*sample.commandStack.historyEntries, 3U);
    ASSERT_TRUE(sample.commandStack.undoEntries.has_value());
    EXPECT_EQ(*sample.commandStack.undoEntries, 2U);
    ASSERT_TRUE(sample.commandStack.redoEntries.has_value());
    EXPECT_EQ(*sample.commandStack.redoEntries, 1U);
    ASSERT_TRUE(sample.commandStack.mergeStagedRedoEntries.has_value());
    EXPECT_EQ(*sample.commandStack.mergeStagedRedoEntries, 0U);

    const editor_framework::CommandMergeKey mergeKey{.gestureId = 7};
    ASSERT_TRUE(commandStack.BeginMergeGesture(mergeKey).IsOk());
    ASSERT_TRUE(commandStack.Execute(std::make_unique<ValueCommand>(), context, mergeKey).IsOk());

    FillEditorMemorySample(sources, sample);
    ASSERT_TRUE(sample.commandStack.historyEntries.has_value());
    EXPECT_EQ(*sample.commandStack.historyEntries, 3U);
    ASSERT_TRUE(sample.commandStack.undoEntries.has_value());
    EXPECT_EQ(*sample.commandStack.undoEntries, 3U);
    ASSERT_TRUE(sample.commandStack.redoEntries.has_value());
    EXPECT_EQ(*sample.commandStack.redoEntries, 0U);
    ASSERT_TRUE(sample.commandStack.mergeStagedRedoEntries.has_value());
    EXPECT_EQ(*sample.commandStack.mergeStagedRedoEntries, 1U);
}

TEST(EditorMemorySampling, AbsentSourcesStayUnavailable) {
    EditorMemorySampleSources sources;
    app::memory_sampling::Sample sample;
    FillEditorMemorySample(sources, sample);

    EXPECT_FALSE(sample.deviceLost.has_value());
    EXPECT_FALSE(sample.commandStack.historyEntries.has_value());
    EXPECT_FALSE(sample.commandStack.undoEntries.has_value());
    EXPECT_FALSE(sample.commandStack.redoEntries.has_value());
    EXPECT_FALSE(sample.commandStack.mergeStagedRedoEntries.has_value());
    EXPECT_FALSE(sample.resourceRegistry.loadedRecords.has_value());
    EXPECT_FALSE(sample.resourceRegistry.slotCount.has_value());
    EXPECT_FALSE(sample.resourceRegistry.referenceCountSum.has_value());
    EXPECT_FALSE(sample.residency.residentMeshCount.has_value());
    EXPECT_FALSE(sample.residency.residentTextureCount.has_value());
    EXPECT_FALSE(sample.residency.residentMaterialCount.has_value());
    EXPECT_FALSE(sample.residency.residentEnvironmentCount.has_value());
    EXPECT_FALSE(sample.residency.residentBytes.has_value());
    EXPECT_FALSE(sample.residency.uploadBytes.has_value());
    EXPECT_FALSE(sample.residency.failedRequests.has_value());
    EXPECT_FALSE(sample.residency.evictionRequests.has_value());
    EXPECT_FALSE(sample.residency.deviceLostInvalidationCount.has_value());
}

} // namespace
} // namespace duct::editor
