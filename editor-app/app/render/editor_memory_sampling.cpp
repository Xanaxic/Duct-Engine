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
        sample.residency.residentMeshCount = residency.residentMeshCount;
        sample.residency.residentTextureCount = residency.residentTextureCount;
        sample.residency.residentMaterialCount = residency.residentMaterialCount;
        sample.residency.residentEnvironmentCount = residency.residentEnvironmentCount;
        sample.residency.residentBytes = residency.residentBytes;
        sample.residency.uploadBytes = residency.uploadBytes;
        sample.residency.failedRequests = residency.failedRequests;
        sample.residency.evictionRequests = residency.evictionRequests;
        sample.residency.deviceLostInvalidationCount = residency.deviceLostInvalidationCount;
        sample.residency.evictionsPerformed = residency.evictionsPerformed;
        sample.residency.evictedBytes = residency.evictedBytes;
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
