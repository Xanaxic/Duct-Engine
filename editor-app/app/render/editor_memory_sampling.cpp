#include "editor_memory_sampling.h"

#include "engine/jobs/job_system.h"
#include "engine/rendering/render_core/render_diagnostics.h"
#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/ui/editor_framework/editor_command_stack.h"

#include <cstdint>

namespace duct::editor {

void FillEditorMemorySample(const EditorMemorySampleSources& sources,
                            app::memory_sampling::Sample& sample) {
    sample.deviceLost = sources.deviceLost;

    if (sources.commandStack != nullptr) {
        const auto& stack = *sources.commandStack;
        sample.commandStack.historyEntries = static_cast<std::uint32_t>(stack.GetHistoryCount());
        sample.commandStack.undoEntries = static_cast<std::uint32_t>(stack.GetUndoCursor());
        sample.commandStack.redoEntries = static_cast<std::uint32_t>(stack.GetRedoCount());
        sample.commandStack.mergeStagedRedoEntries =
            static_cast<std::uint32_t>(stack.GetMergeDisplacedRedoCount());
    }
    if (sources.resourceRegistry != nullptr) {
        const auto& registry = *sources.resourceRegistry;
        sample.resourceRegistry.loadedRecords =
            static_cast<std::uint32_t>(registry.GetLoadedCount());
        sample.resourceRegistry.slotCount = static_cast<std::uint32_t>(registry.GetSlotCount());
        sample.resourceRegistry.referenceCountSum =
            static_cast<std::uint64_t>(registry.GetHeldRefCountTotal());
    }
    if (sources.frameDiagnostics != nullptr) {
        const auto& residency = sources.frameDiagnostics->residency;
        sample.residency.residentMeshCount = residency.current.meshCount;
        sample.residency.residentTextureCount = residency.current.textureCount;
        sample.residency.residentMaterialCount = residency.current.materialCount;
        sample.residency.residentEnvironmentCount = residency.current.environmentCount;
        sample.residency.residentBytes = residency.current.residentBytes;
        sample.residency.uploadBytes = residency.current.uploadBytes;
        sample.residency.failedRequests = residency.cumulative.failedRequests;
        sample.residency.deviceLostInvalidationCount =
            residency.cumulative.deviceLostInvalidationCount;
        sample.residency.evictionsPerformed = residency.cumulative.evictionsPerformed;
        sample.residency.evictedBytes = residency.cumulative.evictedBytes;
        if (const auto& transient = sources.frameDiagnostics->transientMemory) {
            sample.transient = {
                .sampleRevision = transient->sampleRevision,
                .growthBudgetBytes = transient->growthBudgetBytes,
                .requiredBackingBytes = transient->requiredBackingBytes,
                .reusedBackingBytes = transient->reusedBackingBytes,
                .newBackingBytes = transient->newBackingBytes,
                .trimmedCachedBytes = transient->trimmedCachedBytes,
                .logicalRequirementBytes = transient->logicalRequirementBytes,
                .plannedBlockBytes = transient->plannedBlockBytes,
                .occupiedUnionBytes = transient->occupiedUnionBytes,
                .freshBlockBytes = transient->freshBlockBytes,
                .reusedBlockBytes = transient->reusedBlockBytes,
                .retiringBlockBytes = transient->retiringBlockBytes,
                .timeReusedBytes = transient->TimeReusedBytes(),
                .blockHoleBytes = transient->BlockHoleBytes(),
                .plannedBlockCount = transient->plannedBlockCount,
                .placedCount = transient->placedCount,
                .aliasHandoffCount = transient->aliasHandoffCount,
                .planCacheHitCount = transient->planCacheHitCount,
                .planRebuildCount = transient->planRebuildCount,
                .nativeRequirementQueryCount = transient->nativeRequirementQueryCount,
                .netOccupancyRatio = transient->NetOccupancyRatio(),
                .netSavingsRatio = transient->NetSavingsRatio(),
            };
        }
    }
    if (sources.lifecycleDiagnostics != nullptr) {
        sample.diagnostics.entryCount =
            static_cast<std::uint32_t>(sources.lifecycleDiagnostics->EntryCount());
        sample.diagnostics.droppedCount =
            static_cast<std::uint32_t>(sources.lifecycleDiagnostics->DroppedCount());
    }
    if (sources.jobSystem != nullptr) {
        sample.jobs.slotCount = static_cast<std::uint32_t>(sources.jobSystem->SlotCount());
        sample.jobs.freeSlotCount = static_cast<std::uint32_t>(sources.jobSystem->FreeSlotCount());
        sample.jobs.failedSlotCount =
            static_cast<std::uint32_t>(sources.jobSystem->FailedSlotCount());
    }
}

} // namespace duct::editor
