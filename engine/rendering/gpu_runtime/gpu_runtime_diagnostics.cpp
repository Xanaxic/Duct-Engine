#include "engine/rendering/gpu_runtime/gpu_runtime_internal.h"

namespace duct::gpu_runtime {

auto Runtime::CountNamedBindings(std::string_view bufferName,
                                 std::string_view bindGroupName) const noexcept
    -> std::pair<std::size_t, std::size_t> {
    assert(state_ && state_->device != nullptr);
    std::lock_guard lock(state_->mutex);
    const auto buffers = std::ranges::count_if(
        state_->buffers, [&](const auto& buffer) { return buffer.debugName == bufferName; });
    const auto groups = std::ranges::count_if(
        state_->bindGroups, [&](const auto& group) { return group.debugName == bindGroupName; });
    return {static_cast<std::size_t>(buffers), static_cast<std::size_t>(groups)};
}

auto Runtime::CaptureLedgerSnapshot() const -> LedgerSnapshot {
    assert(state_ && state_->device != nullptr);
    std::lock_guard lock(state_->mutex);
    LedgerSnapshot snapshot;
    snapshot.descriptorCapacities = state_->descriptorCapacities;
    snapshot.descriptorHighWaterMarks = state_->descriptorHighWaterMarks;
    snapshot.bindlessCapacities = state_->bindlessCapacities;
    snapshot.bindlessHighWaterMarks = state_->bindlessHighWaterMarks;
    if (const auto* indexed = state_->indexedTable.get()) {
        snapshot.indexedMaterialVersionCount = static_cast<std::uint32_t>(indexed->versions.size());
        snapshot.indexedSelectorUploads = indexed->selector.IsValid() ? 1 : 0;
        snapshot.indexedMaterialRowCopies = indexed->submittedRowCopies;
        snapshot.indexedMaterialDescriptorWrites = indexed->descriptorWrites;
        snapshot.indexedMaterialSnapshotBuilds = indexed->snapshotBuilds;
    }
    snapshot.stagingRingCapacityBytes = state_->stagingRingCapacityBytes;
    snapshot.stagingRingInFlightBytes = StagingRingInFlightBytes(*state_);
    snapshot.stagingRing = state_->stagingDiagnostics;
    for (const auto& range : state_->stagingRingRecords) {
        (range.submitted ? snapshot.stagingRing.submittedBytes
                         : snapshot.stagingRing.reservedBytes) += range.size;
    }
    snapshot.stagingRing.occupiedBytes = snapshot.stagingRingInFlightBytes;
    snapshot.stagingRingRecordCount = static_cast<std::uint32_t>(state_->stagingRingRecords.size());
    snapshot.stagingRingRecordCapacity =
        static_cast<std::uint32_t>(state_->stagingRingRecords.capacity());
    snapshot.readbackQueueInFlightBytes = ReadbackQueueInFlightBytes(*state_);
    snapshot.pressureLevel = state_->pressureLevel;

    snapshot.committedRhiResourceMirrorCount = static_cast<std::uint32_t>(
        state_->buffers.size() + state_->textures.size() + state_->bindGroups.size());
    for (const auto& record : state_->buffers) {
        snapshot.committedRhiMirrorBytes += record.bytes;
    }
    for (const auto& record : state_->textures) {
        snapshot.committedRhiMirrorBytes += record.bytes;
    }

    for (const auto& record : state_->allocations) {
        if (record.state == AllocationRecordState::Free) {
            continue;
        }
        ++snapshot.runtimeAllocationCount;
        snapshot.liveRuntimeAllocationBytes += record.desc.size;
        if (record.state == AllocationRecordState::Live) {
            ++snapshot.runtimeAllocationLiveCount;
        } else {
            ++snapshot.runtimeAllocationRetiringCount;
        }
    }
    for (const auto& record : state_->descriptors) {
        if (record.state == DescriptorRecordState::Retired) {
            ++snapshot.descriptorRetiredCount;
        } else if (record.state != DescriptorRecordState::Free) {
            ++snapshot.descriptorLiveCount;
        }
    }
    for (const auto& table : state_->bindlessSlots) {
        for (const auto& record : table) {
            if (record.state == BindlessRecordState::Retired) {
                ++snapshot.bindlessRetiredCount;
            } else if (record.state != BindlessRecordState::Free) {
                ++snapshot.bindlessLiveCount;
            }
        }
    }
    for (const auto& record : state_->uploads) {
        if (record.state != TicketState::Consumed && record.state != TicketState::Failed) {
            ++snapshot.uploadTicketCount;
        }
    }
    for (const auto& record : state_->readbacks) {
        if (record.state != TicketState::Consumed && record.state != TicketState::Failed) {
            ++snapshot.readbackTicketCount;
        }
    }
    return snapshot;
}

auto Runtime::CaptureUploadSubmissionDiagnostics() const -> UploadSubmissionDiagnostics {
    assert(state_ && state_->device != nullptr);
    std::lock_guard lock(state_->mutex);
    return state_->uploadSubmissionDiagnostics;
}

void Runtime::RefreshMemoryBudgetIfDue(std::chrono::steady_clock::time_point now) {
    RefreshMemoryBudget(now, false);
}

void Runtime::RefreshMemoryBudget(std::chrono::steady_clock::time_point now,
                                  bool initialOnly) const {
    assert(state_ && state_->device != nullptr);
    const auto publishDeviceLost = [&] {
        if (!state_->memoryBudgetDeviceLost) {
            state_->memoryBudgetDeviceLost = true;
            state_->memoryBudget = rhi::MakeUnsupportedMemoryBudgetSnapshot(
                "GpuRuntime", "Memory budget unavailable after device loss");
            state_->localVramBudget = {.revision = state_->localVramBudget.revision + 1};
            state_->localGrowthBytesSinceBudgetSample = 0;
            state_->pendingBudgetAllocationReleases.clear();
        }
    };
    {
        std::lock_guard lock(state_->mutex);
        if (state_->device->IsDeviceLost()) {
            publishDeviceLost();
            return;
        }
        if (state_->samplingMemoryBudget ||
            (state_->localVramBudget.revision != 0 &&
             (initialOnly || now < state_->nextMemoryBudgetSample))) {
            return;
        }
        state_->samplingMemoryBudget = true;
        state_->nextMemoryBudgetSample = now + std::chrono::seconds(1);
    }

    auto snapshot = state_->budgetProvider ? state_->budgetProvider()
                                           : rhi::MakeUnsupportedMemoryBudgetSnapshot(
                                                 "GpuRuntime", "No RHI memory budget provider");
    rhi::FinalizeBudgetSnapshot(snapshot);
    LocalVramBudget local;
    for (const auto& heap : snapshot.heaps) {
        if (heap.domain != rhi::GpuMemoryDomain::DeviceLocal || !heap.budgetSupported ||
            heap.budgetBytes == 0)
            continue;
        const auto headroom = heap.budgetBytes - std::min(heap.usageBytes, heap.budgetBytes);
        if (!local.available || headroom < local.growthHeadroomBytes) {
            local.available = true;
            local.usageBytes = heap.usageBytes;
            local.budgetBytes = heap.budgetBytes;
            local.growthHeadroomBytes = headroom;
        }
        local.pressure = rhi::MaxPressure(
            local.pressure, rhi::EvaluateGpuMemoryPressure(heap.usageBytes, heap.budgetBytes));
    }
    if (!local.available && snapshot.diagnostics.empty()) {
        snapshot.diagnostics = rhi::MakeUnsupportedMemoryBudgetSnapshot(
                                   "GpuRuntime", "No usable device-local memory budget")
                                   .diagnostics;
    }

    std::lock_guard lock(state_->mutex);
    state_->samplingMemoryBudget = false;
    if (state_->device->IsDeviceLost()) {
        publishDeviceLost();
        return;
    }
    local.revision = state_->localVramBudget.revision + 1;
    state_->memoryBudget = std::move(snapshot);
    state_->localVramBudget = local;
    state_->localGrowthBytesSinceBudgetSample = 0;
    state_->pendingBudgetAllocationReleases.clear();
}

auto Runtime::GetLocalVramBudget() const -> LocalVramBudget {
    RefreshMemoryBudget(std::chrono::steady_clock::now(), true);
    std::lock_guard lock(state_->mutex);
    return state_->localVramBudget;
}

auto Runtime::RemainingTransientGrowth(std::uint64_t sampleRevision) const
    -> std::optional<std::uint64_t> {
    std::lock_guard lock(state_->mutex);
    const auto& local = state_->localVramBudget;
    if (!local.available || local.revision != sampleRevision || state_->device->IsDeviceLost())
        return std::nullopt;
    std::erase_if(state_->pendingBudgetAllocationReleases, [&](const auto& release) {
        const auto& device = *state_->device;
        const bool retired = std::visit(
            [&](auto handle) {
                if constexpr (std::is_same_v<decltype(handle), rhi::BackingBlockHandle>)
                    return device.IsBackingBlockReleased(handle);
                else if constexpr (std::is_same_v<decltype(handle), rhi::TextureHandle>)
                    return device.IsTextureReleased(handle);
                else
                    return device.IsBufferReleased(handle);
            },
            release.handle);
        if (!retired)
            return false;
        auto& charged = state_->localGrowthBytesSinceBudgetSample;
        charged -= std::min(release.bytes, charged);
        return true;
    });
    return local.growthHeadroomBytes - state_->localGrowthBytesSinceBudgetSample;
}

void Runtime::AccountTransientBacking(std::uint64_t sampleRevision, std::uint64_t newBytes) {
    std::lock_guard lock(state_->mutex);
    const auto& local = state_->localVramBudget;
    if (local.available && local.revision == sampleRevision) {
        const auto remaining =
            local.growthHeadroomBytes - state_->localGrowthBytesSinceBudgetSample;
        state_->localGrowthBytesSinceBudgetSample += std::min(newBytes, remaining);
    }
}

void Runtime::TrackBudgetAllocationRelease(BudgetAllocationHandle handle,
                                           std::uint64_t sampleRevision, std::uint64_t bytes) {
    std::lock_guard lock(state_->mutex);
    const auto& local = state_->localVramBudget;
    if (local.available && local.revision == sampleRevision) {
        state_->pendingBudgetAllocationReleases.push_back({handle, bytes});
    }
}

auto Runtime::CaptureMemoryBudgetSnapshot() const -> rhi::GpuMemoryBudgetSnapshot {
    RefreshMemoryBudget(std::chrono::steady_clock::now(), true);
    std::lock_guard lock(state_->mutex);
    return state_->memoryBudget;
}

auto Runtime::CapturePressureDiagnostics() const -> PressureDiagnostics {
    assert(state_ && state_->device != nullptr);
    PressureDiagnostics diagnostics;
    diagnostics.memoryBudget = CaptureMemoryBudgetSnapshot();

    std::lock_guard lock(state_->mutex);
    const auto addDescriptorDiagnostic = [&](DescriptorScope scope, std::uint32_t live,
                                             std::uint32_t capacity) {
        if (capacity == 0 || live * 100U < capacity * 80U) {
            return;
        }
        const bool critical = live >= capacity;
        diagnostics.descriptorDiagnostics.push_back(rhi::GpuPressureDiagnostic{
            .kind = rhi::GpuPressureDiagnosticKind::Descriptor,
            .severity =
                critical ? rhi::GpuDiagnosticSeverity::Error : rhi::GpuDiagnosticSeverity::Warning,
            .pressureLevel =
                critical ? MemoryPressureLevel::Critical : MemoryPressureLevel::Warning,
            .owner = "GpuRuntime",
            .handleKind = "DescriptorPool",
            .debugName = DescriptorScopeName(scope),
            .message = "descriptor pool usage crossed pressure threshold",
            .bytes = live,
            .handleIndex = capacity,
        });
    };

    DescriptorPoolCapacities liveByScope{};
    for (const auto& record : state_->descriptors) {
        if (record.state == DescriptorRecordState::Free) {
            continue;
        }
        switch (record.allocation.scope) {
        case DescriptorScope::Global:
            ++liveByScope.global;
            break;
        case DescriptorScope::Frame:
            ++liveByScope.frame;
            break;
        case DescriptorScope::Transient:
            ++liveByScope.transient;
            break;
        case DescriptorScope::BindlessTable:
            ++liveByScope.bindlessTable;
            break;
        case DescriptorScope::SamplerCache:
            ++liveByScope.samplerCache;
            break;
        }
    }
    addDescriptorDiagnostic(DescriptorScope::Global, liveByScope.global,
                            state_->descriptorCapacities.global);
    addDescriptorDiagnostic(DescriptorScope::Frame, liveByScope.frame,
                            state_->descriptorCapacities.frame);
    addDescriptorDiagnostic(DescriptorScope::Transient, liveByScope.transient,
                            state_->descriptorCapacities.transient);
    addDescriptorDiagnostic(DescriptorScope::BindlessTable, liveByScope.bindlessTable,
                            state_->descriptorCapacities.bindlessTable);
    addDescriptorDiagnostic(DescriptorScope::SamplerCache, liveByScope.samplerCache,
                            state_->descriptorCapacities.samplerCache);

    const std::uint64_t stagingInFlight = StagingRingInFlightBytes(*state_);
    if (state_->stagingRingCapacityBytes != 0 &&
        stagingInFlight * 100U >= state_->stagingRingCapacityBytes * 80U) {
        const bool critical = stagingInFlight >= state_->stagingRingCapacityBytes;
        diagnostics.uploadDiagnostics.push_back(rhi::GpuPressureDiagnostic{
            .kind = rhi::GpuPressureDiagnosticKind::Upload,
            .severity =
                critical ? rhi::GpuDiagnosticSeverity::Error : rhi::GpuDiagnosticSeverity::Warning,
            .pressureLevel =
                critical ? MemoryPressureLevel::Critical : MemoryPressureLevel::Warning,
            .owner = "GpuRuntime",
            .handleKind = "StagingRing",
            .debugName = "upload staging ring",
            .message = "staging ring usage crossed pressure threshold",
            .bytes = stagingInFlight,
        });
    }
    return diagnostics;
}

auto Runtime::CaptureSetupDiagnostics() const -> std::vector<SetupDiagnostic> {
    assert(state_ && state_->device != nullptr);
    const auto& profile = state_->device->GetFeatureProfile();
    const std::string owner = std::string("GpuRuntime/") + rhi::BackendName(profile.backend);

    std::vector<SetupDiagnostic> diagnostics;
    diagnostics.push_back(MakeSetupDiagnostic(
        SetupFeature::BufferDeviceAddress, profile.supportsBufferDeviceAddress, owner,
        profile.supportsBufferDeviceAddress
            ? "buffer-device-address / GPU virtual address capability is available"
            : "DeviceAddressable buffers require buffer-device-address / GPU virtual address "
              "capability; current backend setup reports unsupported"));
    diagnostics.push_back(MakeSetupDiagnostic(
        SetupFeature::AccelerationStructure, profile.supportsAccelerationStructures, owner,
        profile.supportsAccelerationStructures
            ? "acceleration-structure allocation domains are available"
            : "acceleration-structure BLAS/TLAS and scratch paths are unsupported by current "
              "backend setup"));
    diagnostics.push_back(MakeSetupDiagnostic(
        SetupFeature::SparseTiledBinding, profile.supportsSparseTiledResources, owner,
        profile.supportsSparseTiledResources
            ? "sparse/tiled texture binding is available as an independent allocation strategy"
            : "sparse/tiled binding remains an independent allocation strategy and is unsupported "
              "by current backend setup"));
    diagnostics.push_back(MakeSetupDiagnostic(
        SetupFeature::TextureCompression, profile.supportsTextureCompression, owner,
        profile.supportsTextureCompression
            ? "texture compression profile/block layout capability is available"
            : "compressed texture residency requires explicit texture compression profile and "
              "block layout support; current backend setup reports unsupported"));
    diagnostics.push_back(MakeSetupDiagnostic(
        SetupFeature::DefragRelocation, profile.supportsDefragRelocation, owner,
        profile.supportsDefragRelocation
            ? "backing-block defrag relocation with descriptor rebind is available"
            : "backing-block relocation/descriptor-rebind defrag seam is defined but unsupported "
              "by current backend setup"));
    return diagnostics;
}

auto Runtime::CaptureLeakReport() const -> LeakReport {
    assert(state_ && state_->device != nullptr);
    std::lock_guard lock(state_->mutex);
    LeakReport report;

    for (const auto& record : state_->samplers) {
        report.poolAllocations.push_back(LiveRecord{
            .owner = "GpuRuntime",
            .handleKind = "Sampler",
            .debugName = record.debugName,
            .handleIndex = record.handle.index,
            .handleGeneration = record.handle.generation,
        });
    }
    for (const auto& record : state_->buffers) {
        report.poolAllocations.push_back(LiveRecord{
            .owner = "GpuRuntime",
            .handleKind = "Buffer",
            .debugName = record.debugName,
            .bytes = record.bytes,
            .handleIndex = record.handle.index,
            .handleGeneration = record.handle.generation,
        });
    }
    for (const auto& record : state_->textures) {
        report.poolAllocations.push_back(LiveRecord{
            .owner = "GpuRuntime",
            .handleKind = "Texture",
            .debugName = record.debugName,
            .bytes = record.bytes,
            .handleIndex = record.handle.index,
            .handleGeneration = record.handle.generation,
        });
    }

    for (const auto& record : state_->allocations) {
        if (record.state == AllocationRecordState::Free) {
            continue;
        }
        LiveRecord live{
            .owner = "GpuRuntime",
            .handleKind = AllocationResourceKindName(record.handle.kind),
            .debugName = DebugNameOrEmpty(record.desc.debugName),
            .bytes = record.desc.size,
            .handleIndex = record.handle.index,
            .handleGeneration = record.handle.generation,
        };
        if (IsTransientSuballocation(record.handle.kind)) {
            report.transientSuballocations.push_back(std::move(live));
        } else {
            report.poolAllocations.push_back(std::move(live));
        }
    }

    for (const auto& record : state_->descriptors) {
        if (record.state == DescriptorRecordState::Free) {
            continue;
        }
        report.descriptorAllocations.push_back(LiveRecord{
            .owner = "GpuRuntime",
            .handleKind = "Descriptor",
            .debugName = record.debugName,
            .handleIndex = record.allocation.index,
            .handleGeneration = record.allocation.generation,
        });
    }
    for (const auto& table : state_->bindlessSlots) {
        for (const auto& record : table) {
            if (record.state == BindlessRecordState::Free) {
                continue;
            }
            report.bindlessSlots.push_back(LiveRecord{
                .owner = "GpuRuntime",
                .handleKind = BindlessKindName(record.handle.kind),
                .debugName = DebugNameOrEmpty(record.debugName),
                .handleIndex = record.handle.index,
                .handleGeneration = record.handle.generation,
            });
        }
    }
    for (const auto& record : state_->uploads) {
        if (record.state == TicketState::Consumed || record.state == TicketState::Failed) {
            continue;
        }
        report.uploadTickets.push_back(LiveRecord{
            .owner = "GpuRuntime",
            .handleKind = "UploadTicket",
            .debugName = DebugNameOrEmpty(record.debugName),
            .bytes = record.size,
            .handleIndex = record.ticket.index,
            .handleGeneration = record.ticket.generation,
        });
    }
    for (const auto& record : state_->readbacks) {
        if (record.state == TicketState::Consumed || record.state == TicketState::Failed) {
            continue;
        }
        report.readbackTickets.push_back(LiveRecord{
            .owner = "GpuRuntime",
            .handleKind = "ReadbackTicket",
            .debugName = DebugNameOrEmpty(record.debugName),
            .bytes = record.size,
            .handleIndex = record.ticket.index,
            .handleGeneration = record.ticket.generation,
        });
    }
    return report;
}

} // namespace duct::gpu_runtime
