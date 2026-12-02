#include "editor-app/app/render/editor_memory_sampling.h"
#include "tests/shared/editor/scene_document_test_support.h"

#include "engine/core/io/vfs.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/render_core/render_diagnostics.h"
#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/ui/editor_framework/editor_command_stack.h"

#include <gtest/gtest.h>

#include <memory>
#include <string_view>
#include <utility>

namespace duct::editor {
namespace {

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
    frameDiagnostics.residency.current.meshCount = 4;
    frameDiagnostics.residency.current.textureCount = 3;
    frameDiagnostics.residency.current.materialCount = 2;
    frameDiagnostics.residency.current.environmentCount = 1;
    frameDiagnostics.residency.current.residentBytes = 4096;
    frameDiagnostics.residency.current.uploadBytes = 512;
    frameDiagnostics.residency.cumulative.failedRequests = 6;
    frameDiagnostics.residency.cumulative.deviceLostInvalidationCount = 8;
    frameDiagnostics.residency.cumulative.evictionsPerformed = 9;
    frameDiagnostics.residency.cumulative.evictedBytes = 1024;
    frameDiagnostics.transientMemory = {.sampleRevision = 3,
                                        .growthBudgetBytes = 0,
                                        .requiredBackingBytes = 64,
                                        .reusedBackingBytes = 64,
                                        .newBackingBytes = 0,
                                        .trimmedCachedBytes = 16,
                                        .logicalRequirementBytes = 128,
                                        .plannedBlockBytes = 64,
                                        .occupiedUnionBytes = 48,
                                        .planCacheHitCount = 1};

    render::Diagnostics lifecycleDiagnostics;
    lifecycleDiagnostics.Add(render::DiagnosticSeverity::Warning, "render.back_pressure",
                             "unit-test diagnostic");
    jobs::JobSystem jobSystem;
    ASSERT_TRUE(jobSystem.Initialize(jobs::JobSystemDesc{.singleThread = true}).IsOk());
    auto submitted = jobSystem.Submit(jobs::JobDesc{.body = [](jobs::JobContext&) {}});
    ASSERT_TRUE(submitted.IsOk());
    ASSERT_TRUE(jobSystem.Wait(std::move(submitted).Unwrap()).IsOk());

    EditorMemorySampleSources sources{
        .commandStack = &commandStack,
        .resourceRegistry = &registry,
        .frameDiagnostics = &frameDiagnostics,
        .lifecycleDiagnostics = &lifecycleDiagnostics,
        .jobSystem = &jobSystem,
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
    ASSERT_TRUE(sample.residency.deviceLostInvalidationCount.has_value());
    EXPECT_EQ(*sample.residency.deviceLostInvalidationCount, 8U);
    ASSERT_TRUE(sample.residency.evictionsPerformed.has_value());
    EXPECT_EQ(*sample.residency.evictionsPerformed, 9U);
    ASSERT_TRUE(sample.residency.evictedBytes.has_value());
    EXPECT_EQ(*sample.residency.evictedBytes, 1024U);
    EXPECT_EQ(sample.transient.sampleRevision, 3u);
    EXPECT_EQ(sample.transient.growthBudgetBytes, 0u);
    EXPECT_EQ(sample.transient.requiredBackingBytes, 64u);
    EXPECT_EQ(sample.transient.reusedBackingBytes, 64u);
    EXPECT_EQ(sample.transient.newBackingBytes, 0u);
    EXPECT_EQ(sample.transient.trimmedCachedBytes, 16u);
    EXPECT_EQ(sample.transient.timeReusedBytes, 80u);
    EXPECT_EQ(sample.transient.blockHoleBytes, 16u);
    EXPECT_EQ(sample.transient.netOccupancyRatio, .5);
    EXPECT_EQ(sample.transient.netSavingsRatio, .5);
    EXPECT_EQ(sample.transient.planCacheHitCount, 1u);
    EXPECT_EQ(sample.transient.nativeRequirementQueryCount, 0u);

    ASSERT_TRUE(sample.diagnostics.entryCount.has_value());
    EXPECT_EQ(*sample.diagnostics.entryCount, 1U);
    ASSERT_TRUE(sample.diagnostics.droppedCount.has_value());
    EXPECT_EQ(*sample.diagnostics.droppedCount, 0U);

    ASSERT_TRUE(sample.jobs.slotCount.has_value());
    EXPECT_EQ(*sample.jobs.slotCount, 1U);
    ASSERT_TRUE(sample.jobs.freeSlotCount.has_value());
    EXPECT_EQ(*sample.jobs.freeSlotCount, 1U);
    ASSERT_TRUE(sample.jobs.failedSlotCount.has_value());
    EXPECT_EQ(*sample.jobs.failedSlotCount, 0U);

    ASSERT_TRUE(jobSystem.Shutdown().IsOk());
}

TEST(EditorMemorySampling, CommandStackCountsFollowHistoryUndoRedoAndMergeStaging) {
    editor_framework::CommandStack commandStack;
    tests::StubSceneCommandContext context;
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
    EXPECT_FALSE(sample.residency.deviceLostInvalidationCount.has_value());
    EXPECT_FALSE(sample.residency.evictionsPerformed.has_value());
    EXPECT_FALSE(sample.residency.evictedBytes.has_value());
    EXPECT_FALSE(sample.diagnostics.entryCount.has_value());
    EXPECT_FALSE(sample.diagnostics.droppedCount.has_value());
    EXPECT_FALSE(sample.jobs.slotCount.has_value());
    EXPECT_FALSE(sample.jobs.freeSlotCount.has_value());
    EXPECT_FALSE(sample.jobs.failedSlotCount.has_value());
}

} // namespace
} // namespace duct::editor
