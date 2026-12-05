#include "engine/rendering/gpu_runtime/gpu_runtime_internal.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"

#include <cstring>

namespace duct::gpu_runtime {

namespace {
template <class T> auto InvalidIndexed(const char* message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, message, ErrorSubsystem::Rendering);
}

auto FindSlot(auto& state, BindlessSlotHandle handle) -> decltype(&state.bindlessSlots[0][0]) {
    const auto kind = static_cast<std::size_t>(handle.kind);
    if (!handle.IsValid() || handle.deviceEpoch != state.deviceEpoch ||
        kind >= state.bindlessSlots.size())
        return nullptr;
    auto& table = state.bindlessSlots[kind];
    if (handle.index >= table.size() || table[handle.index].handle != handle)
        return nullptr;
    return &table[handle.index];
}

auto FindRow(auto& state, MaterialRowHandle handle) -> decltype(&state.indexedTable->rows[0]) {
    if (!state.indexedTable || !handle.IsValid() || handle.deviceEpoch != state.deviceEpoch ||
        handle.index >= state.indexedTable->rows.size())
        return nullptr;
    auto& row = state.indexedTable->rows[handle.index];
    return row.handle == handle ? &row : nullptr;
}

auto IsWritable(BindlessRecordState state) -> bool {
    return state == BindlessRecordState::Allocated || state == BindlessRecordState::Resident;
}

auto ValidContext(const auto& table, rhi::FrameResourceContext context) -> bool {
    return context.frameSerial != 0 && context.framesInFlight == table.versions.size() &&
           context.frameSlot < context.framesInFlight;
}

} // namespace

void Runtime::State::IndexedMaterialTable::RetireRow(Row& row) {
    if (row.state == BindlessRecordState::Resident) {
        for (auto& version : versions) {
            if (version.uploadedRows[row.handle.index] != row.revision)
                --version.dirtyRows;
        }
    }
    row.dependencies.clear();
    row.state = BindlessRecordState::Retired;
}

Runtime::State::IndexedMaterialTable::~IndexedMaterialTable() {
    if (device->IsDeviceLost())
        return;
    for (const auto& version : versions) {
        if (version.group.IsValid())
            device->FreeBindGroup(version.group);
        if (version.buffers.records.IsValid())
            device->DestroyBuffer(version.buffers.records);
        if (version.buffers.staging.IsValid())
            device->DestroyBuffer(version.buffers.staging);
    }
    if (selector.IsValid())
        device->DestroyBuffer(selector);
    if (layout.IsValid())
        device->DestroyBindGroupLayout(layout);
}

auto Runtime::EnsureIndexedMaterialTable(std::uint32_t rowStride, std::uint32_t rowCapacity)
    -> Result<rhi::BindGroupLayoutHandle> {
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::EnsureIndexedMaterialTable"));
    const rhi::IndexedTableReservation abi;
    const auto& profile = state_->device->GetFeatureProfile();
    if (!profile.supportsIndexedMaterialTable || profile.limits.indexedTableVersions == 0 ||
        rowStride != MaterialRowHandle::kStride || rowCapacity != MaterialRowHandle::kCapacity)
        return InvalidIndexed<rhi::BindGroupLayoutHandle>(
            "GpuRuntime indexed material table: incompatible device or row ABI");
    {
        std::lock_guard lock(state_->mutex);
        if (state_->indexedTable) {
            DUCT_ASSERT(state_->indexedTable->stride == rowStride &&
                            state_->indexedTable->capacity == rowCapacity,
                        "Indexed material table must retain its configured row ABI");
            return Result<rhi::BindGroupLayoutHandle>::Ok(state_->indexedTable->layout);
        }
    }

    constexpr auto fragment = rhi::ShaderStageMask::Fragment;
    const std::array entries{
        rhi::BindGroupLayoutEntry{0, rhi::BindingType::ReadOnlyStorageBuffer, fragment, 1},
        rhi::BindGroupLayoutEntry{1, rhi::BindingType::SampledTexture, fragment,
                                  abi.sampledTextures, rhi::SampledViewClass::Float2D},
        rhi::BindGroupLayoutEntry{2, rhi::BindingType::Sampler, fragment, abi.samplers}};
    auto pending = std::make_unique<State::IndexedMaterialTable>();
    pending->device = state_->device;
    auto& device = *pending->device;
    pending->stride = rowStride;
    pending->capacity = rowCapacity;
    pending->bytes.resize(abi.storageBufferBytes);
    DUCT_TRY_ASSIGN(pending->layout,
                    device.CreateBindGroupLayout({.bindings = entries,
                                                  .debugName = "SceneResources",
                                                  .mode = rhi::DescriptorLayoutMode::Indexed}));
    const auto bytes = abi.storageBufferBytes;
    for (std::uint32_t i = 0; i < profile.limits.indexedTableVersions; ++i) {
        auto& v = pending->versions.emplace_back();
        DUCT_TRY_ASSIGN(v.group, device.AllocateIndexedBindGroup(pending->layout, i));
        DUCT_TRY_ASSIGN(
            v.buffers.records,
            device.CreateBuffer({.size = bytes,
                                 .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::TransferDst,
                                 .debugName = "indexed_material_records"}));
        DUCT_TRY_ASSIGN(v.buffers.staging,
                        device.CreateBuffer({.size = bytes,
                                             .usage = rhi::BufferUsage::TransferSrc,
                                             .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                             .debugName = "indexed_material_staging"}));
        v.buffers.bytes = bytes;
        v.uploadedRows.resize(rowCapacity);
        const rhi::BindGroupWrite write{
            .bindGroup = v.group,
            .type = rhi::BindingType::ReadOnlyStorageBuffer,
            .buffer = {.buffer = v.buffers.records, .range = bytes, .stride = rowStride}};
        DUCT_TRY(device.UpdateBindGroup(std::span{&write, 1}));
    }
    std::vector<std::uint32_t> identity(2u * rowCapacity);
    for (std::uint32_t i = 0; i < rowCapacity; ++i) {
        identity[i] = i;
        identity[rowCapacity + i] = i | 0x80000000u;
    }
    DUCT_TRY_ASSIGN(
        pending->selector,
        device.CreateBuffer({.size = identity.size() * sizeof(std::uint32_t),
                             .usage = rhi::BufferUsage::Vertex | rhi::BufferUsage::TransferDst,
                             .debugName = "indexed_material_selector"}));
    DUCT_TRY_ASSIGN(auto upload, UploadBuffer({.dst = pending->selector,
                                               .data = std::as_bytes(std::span{identity}),
                                               .debugName = "indexed_material_selector"}));
    DUCT_TRY(ConsumeUpload(upload));

    std::lock_guard lock(state_->mutex);
    state_->bindlessCapacities.sampledTextures = abi.sampledTextures;
    state_->bindlessCapacities.samplers = abi.samplers / 2;
    const auto layout = pending->layout;
    state_->indexedTable = std::move(pending);
    return Result<rhi::BindGroupLayoutHandle>::Ok(layout);
}

auto Runtime::IndexedSelectorBuffer() const noexcept -> rhi::BufferHandle {
    return state_->indexedTable ? state_->indexedTable->selector : rhi::BufferHandle{};
}

auto Runtime::GetIndexedVersionBuffers(rhi::FrameResourceContext context) const
    -> Result<IndexedVersionBuffers> {
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::GetIndexedVersionBuffers"));
    std::lock_guard lock(state_->mutex);
    if (!state_->indexedTable || !ValidContext(*state_->indexedTable, context))
        return InvalidIndexed<IndexedVersionBuffers>("Invalid indexed material frame context");
    const auto& version = state_->indexedTable->versions[context.frameSlot];
    auto result = version.buffers;
    result.hasDirtyRows = version.dirtyRows != 0;
    return Result<IndexedVersionBuffers>::Ok(result);
}

auto Runtime::AllocateBindlessSlot(const BindlessSlotDesc& desc) -> Result<BindlessSlotHandle> {
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::AllocateBindlessSlot"));
    if (desc.kind != BindlessResourceKind::SampledTexture &&
        desc.kind != BindlessResourceKind::Sampler)
        return InvalidIndexed<BindlessSlotHandle>(
            "Only indexed Float2D and sampler slots support typed descriptors");
    std::lock_guard lock(state_->mutex);
    const auto kind = static_cast<std::size_t>(desc.kind);
    auto& table = state_->bindlessSlots[kind];
    auto& free = state_->freeBindlessSlots[kind];
    const auto capacity = BindlessCapacityFor(state_->bindlessCapacities, desc.kind);
    if (free.empty() && table.size() >= capacity)
        return Result<BindlessSlotHandle>::Err(
            ErrorCode::DescriptorPoolExhausted,
            BindlessExhaustedMessage(
                desc.kind, capacity,
                BindlessCapacityFor(state_->bindlessHighWaterMarks, desc.kind)),
            ErrorSubsystem::Rendering);
    const auto index = free.empty() ? static_cast<std::uint32_t>(table.size()) : free.back();
    if (free.empty())
        table.emplace_back().handle = {index, 1, desc.kind, state_->deviceEpoch};
    else
        free.pop_back();
    auto& slot = table[index];
    slot.state = BindlessRecordState::Allocated;
    slot.debugName = desc.debugName;
    ++state_->indexedRevision;
    SetBindlessHighWater(state_->bindlessHighWaterMarks, desc.kind,
                         static_cast<std::uint32_t>(table.size() - free.size()));
    return Result<BindlessSlotHandle>::Ok(slot.handle);
}

auto Runtime::UpdateBindlessSlot(BindlessSlotHandle handle, rhi::SampledTextureBinding texture)
    -> Result<void> {
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::UpdateBindlessSlot"));
    std::lock_guard lock(state_->mutex);
    auto* slot = FindSlot(*state_, handle);
    if (!slot || !IsWritable(slot->state) || handle.kind != BindlessResourceKind::SampledTexture)
        return MakeInvalidDataHandle("BindlessSlotHandle");
    DUCT_TRY_ASSIGN(const auto info, state_->device->GetTextureInfo(texture.texture));
    DUCT_TRY(rhi::ValidateSampledView(info, rhi::SampledViewClass::Float2D));
    if (slot->state != BindlessRecordState::Resident || slot->texture != texture.texture) {
        slot->texture = texture.texture;
        slot->revision = ++state_->indexedRevision;
        slot->state = BindlessRecordState::Resident;
    }
    return Result<void>::Ok();
}

auto Runtime::UpdateSamplerPair(BindlessSlotHandle handle, rhi::SamplerHandle base,
                                rhi::SamplerHandle biased) -> Result<void> {
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::UpdateSamplerPair"));
    std::lock_guard lock(state_->mutex);
    auto* slot = FindSlot(*state_, handle);
    if (!slot || !IsWritable(slot->state) || handle.kind != BindlessResourceKind::Sampler)
        return MakeInvalidDataHandle("BindlessSlotHandle");
    for (auto sampler : {base, biased}) {
        if (std::ranges::none_of(state_->samplers, [sampler](const auto& entry) {
                return sampler == entry.handle && entry.state == SamplerCacheRecordState::Live &&
                       !entry.desc.enableCompare;
            }))
            return MakeInvalidData(
                "Indexed sampler must be a live, non-comparison runtime sampler");
    }
    const std::array pair{base, biased};
    if (slot->state != BindlessRecordState::Resident || slot->samplers != pair) {
        slot->samplers = pair;
        slot->revision = ++state_->indexedRevision;
        slot->state = BindlessRecordState::Resident;
    }
    return Result<void>::Ok();
}

auto Runtime::FreeBindlessSlot(BindlessSlotHandle handle, rhi::GpuRetirementToken token)
    -> Result<void> {
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::FreeBindlessSlot"));
    std::lock_guard lock(state_->mutex);
    auto* slot = FindSlot(*state_, handle);
    if (!slot || !IsWritable(slot->state))
        return MakeInvalidDataHandle("BindlessSlotHandle");
    if (state_->indexedTable &&
        std::ranges::any_of(state_->indexedTable->rows, [handle](const auto& row) {
            return row.state == BindlessRecordState::Resident &&
                   std::ranges::find(row.dependencies, handle) != row.dependencies.end();
        }))
        return MakeInvalidData("Cannot retire a descriptor still referenced by a material row");
    slot->state = BindlessRecordState::Retired;
    slot->retireToken = token;
    ++state_->indexedRevision;
    return Result<void>::Ok();
}

auto Runtime::HasRecordingIndexedReaders() const -> bool {
    std::lock_guard lock(state_->mutex);
    return state_->indexedTable &&
           std::ranges::any_of(state_->indexedTable->versions,
                               [](const auto& version) { return version.readers != 0; });
}

auto Runtime::RetireResidency(const ResidencyRetirement& records, rhi::GpuRetirementToken token)
    -> Result<void> {
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::RetireResidency"));
    if (!token.IsValid() ||
        token.frontier.deviceGeneration != state_->device->QueueDeviceGeneration())
        return MakeInvalidData("Residency retirement requires a token from this GPU device");

    std::lock_guard lock(state_->mutex);
    auto* row = records.row.IsValid() ? FindRow(*state_, records.row) : nullptr;
    if (records.row.IsValid() && (!row || !IsWritable(row->state)))
        return MakeInvalidDataHandle("MaterialRowHandle");
    for (const auto handle : records.slots) {
        const auto* slot = FindSlot(*state_, handle);
        if (!slot || !IsWritable(slot->state))
            return MakeInvalidDataHandle("BindlessSlotHandle");
        if (state_->indexedTable &&
            std::ranges::any_of(state_->indexedTable->rows, [&](const auto& other) {
                return &other != row && other.state == BindlessRecordState::Resident &&
                       std::ranges::find(other.dependencies, handle) != other.dependencies.end();
            }))
            return MakeInvalidData("Cannot retire a descriptor still referenced by a material row");
    }

    // Validate all ownership before touching any record. A failed group cannot leave a
    // residency cache entry referring to a partially retired set of native resources.
    const auto find = [](auto& list, auto handle) {
        return std::ranges::find_if(
            list, [handle](const auto& record) { return record.handle == handle; });
    };
    const auto validate = [&](auto& list, auto handles, const char* name) -> Result<void> {
        for (const auto handle : handles) {
            if (!handle.IsValid())
                continue;
            const auto record = find(list, handle);
            if (record == list.end() || record->state != RhiRecordState::Live)
                return MakeInvalidDataHandle(name);
        }
        return Result<void>::Ok();
    };
    DUCT_TRY(validate(state_->buffers, records.buffers, "BufferHandle"));
    DUCT_TRY(validate(state_->textures, records.textures, "TextureHandle"));
    DUCT_TRY(validate(state_->bindGroups, records.groups, "BindGroupHandle"));
    for (const auto handle : records.samplers) {
        if (!handle.IsValid())
            continue;
        const auto sampler = find(state_->samplers, handle);
        if (sampler == state_->samplers.end() ||
            sampler->refCount < std::ranges::count(records.samplers, handle))
            return MakeInvalidDataHandle("SamplerHandle");
    }

    if (row)
        state_->indexedTable->RetireRow(*row);
    for (const auto handle : records.slots) {
        auto* slot = FindSlot(*state_, handle);
        slot->state = BindlessRecordState::Retired;
        slot->retireToken = token;
    }
    if (row || !records.slots.empty())
        ++state_->indexedRevision;
    const auto retire = [&](auto& list, auto handles) {
        for (const auto handle : handles) {
            if (!handle.IsValid())
                continue;
            auto record = find(list, handle);
            record->state = RhiRecordState::Retiring;
            record->retireToken = token;
        }
    };
    retire(state_->bindGroups, records.groups);
    retire(state_->buffers, records.buffers);
    retire(state_->textures, records.textures);
    for (const auto handle : records.samplers) {
        if (!handle.IsValid())
            continue;
        auto sampler = find(state_->samplers, handle);
        if (--sampler->refCount == 0) {
            sampler->state = SamplerCacheRecordState::Retiring;
            sampler->retireToken = token;
        }
    }
    return Result<void>::Ok();
}

auto Runtime::AllocateIndexedRow() -> Result<MaterialRowHandle> {
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::AllocateIndexedRow"));
    std::lock_guard lock(state_->mutex);
    if (!state_->indexedTable)
        return InvalidIndexed<MaterialRowHandle>("GPU material table has not been initialized");
    auto& table = *state_->indexedTable;
    if (table.freeRows.empty() && table.rows.size() == table.capacity)
        return Result<MaterialRowHandle>::Err(ErrorCode::DescriptorPoolExhausted,
                                              "Indexed GPU material row capacity exhausted",
                                              ErrorSubsystem::Rendering);
    const auto index = table.freeRows.empty() ? static_cast<std::uint32_t>(table.rows.size())
                                              : table.freeRows.back();
    if (table.freeRows.empty())
        table.rows.emplace_back().handle = {index, 1, state_->deviceEpoch};
    else
        table.freeRows.pop_back();
    auto& row = table.rows[index];
    row.state = BindlessRecordState::Allocated;
    ++state_->indexedRevision;
    return Result<MaterialRowHandle>::Ok(row.handle);
}

auto Runtime::WriteIndexedRow(MaterialRowHandle handle, std::span<const std::byte> bytes,
                              std::span<const BindlessSlotHandle> dependencies) -> Result<void> {
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::WriteIndexedRow"));
    std::lock_guard lock(state_->mutex);
    auto* row = FindRow(*state_, handle);
    if (!row || !IsWritable(row->state) || bytes.size() != state_->indexedTable->stride)
        return MakeInvalidData("Indexed GPU material row is stale or has the wrong stride");
    for (const auto& dependency : dependencies) {
        const auto* slot = FindSlot(*state_, dependency);
        if (!slot || slot->state != BindlessRecordState::Resident)
            return MakeInvalidData("Indexed GPU material row references an unwritten descriptor");
    }
    auto& table = *state_->indexedTable;
    for (auto& version : table.versions) {
        if (row->state != BindlessRecordState::Resident ||
            version.uploadedRows[handle.index] == row->revision)
            ++version.dirtyRows;
    }
    auto* dst = table.bytes.data() + std::size_t{handle.index} * bytes.size();
    std::memcpy(dst, bytes.data(), bytes.size());
    row->dependencies.assign(dependencies.begin(), dependencies.end());
    row->revision = ++state_->indexedRevision;
    row->state = BindlessRecordState::Resident;
    return Result<void>::Ok();
}

auto Runtime::FreeIndexedRow(MaterialRowHandle handle) -> Result<void> {
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::FreeIndexedRow"));
    std::lock_guard lock(state_->mutex);
    auto* row = FindRow(*state_, handle);
    if (!row || !IsWritable(row->state))
        return MakeInvalidData("Indexed GPU material row is stale");
    state_->indexedTable->RetireRow(*row);
    ++state_->indexedRevision;
    return Result<void>::Ok();
}

auto Runtime::PrepareIndexedVersion(rhi::FrameResourceContext context)
    -> Result<IndexedVersionLease> {
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::PrepareIndexedVersion"));
    std::lock_guard lock(state_->mutex);
    if (!state_->indexedTable || !ValidContext(*state_->indexedTable, context))
        return InvalidIndexed<IndexedVersionLease>("Invalid indexed material frame context");
    auto& table = *state_->indexedTable;
    auto& v = table.versions[context.frameSlot];
    IndexedVersionLease lease;
    lease.group_ = v.group;
    lease.context_ = context;
    lease.epoch_ = state_->deviceEpoch;
    if (v.serial == context.frameSerial && v.readers > 0) {
        ++v.readers;
        return Result<IndexedVersionLease>::Ok(std::move(lease));
    }
    if (v.readers != 0 ||
        (v.lastUse.IsValid() && !state_->device->IsFrontierRetired(v.lastUse.frontier)))
        return InvalidIndexed<IndexedVersionLease>(
            "Indexed material version is still referenced by recorded or submitted work");
    v.lastUse = {};
    // Any logical row/slot edit invalidates the validated descriptor and resource references.
    if (v.submittedRevision == state_->indexedRevision && v.dirtyRows == 0 && v.copies.empty() &&
        v.stagedRows.empty()) {
        v.serial = context.frameSerial;
        v.readers = 1;
        return Result<IndexedVersionLease>::Ok(std::move(lease));
    }
    v.submittedRevision = 0;
    DUCT_TRY(state_->device->SetIndexedBindGroupPublished(v.group, false));

    ++table.snapshotBuilds;
    v.copies.clear();
    v.stagedRows.clear();
    v.visibleRows.clear();
    v.slots.clear();
    v.textures.clear();
    v.samplers.clear();
    auto& writes = table.writes;
    writes.clear();
    auto& seen = table.seen;
    for (std::size_t i = 0; i < seen.size(); ++i) {
        seen[i].assign(state_->bindlessSlots[i].size(), false);
        v.descriptorRevisions[i].resize(seen[i].size());
    }
    for (const auto& row : table.rows) {
        if (row.state != BindlessRecordState::Resident)
            continue;
        v.visibleRows.push_back(row.handle);
        for (const auto dependency : row.dependencies) {
            const auto* slot = FindSlot(*state_, dependency);
            if (!slot || slot->state != BindlessRecordState::Resident)
                return InvalidIndexed<IndexedVersionLease>(
                    "Indexed material row references an unavailable descriptor");
            const auto kind = static_cast<std::size_t>(dependency.kind);
            if (seen[kind][dependency.index])
                continue;
            seen[kind][dependency.index] = true;
            v.slots.push_back(dependency);
            const bool dirty = slot->revision != v.descriptorRevisions[kind][dependency.index];
            if (dependency.kind == BindlessResourceKind::SampledTexture) {
                v.textures.push_back(slot->texture);
                if (dirty)
                    writes.push_back({.bindGroup = v.group,
                                      .binding = 1,
                                      .arrayElement = dependency.index,
                                      .type = rhi::BindingType::SampledTexture,
                                      .sampledTexture = {slot->texture}});
            } else {
                for (std::uint32_t bank = 0; bank < 2; ++bank) {
                    v.samplers.push_back(slot->samplers[bank]);
                    if (dirty)
                        writes.push_back(
                            {.bindGroup = v.group,
                             .binding = 2,
                             .arrayElement =
                                 dependency.index + bank * state_->bindlessCapacities.samplers,
                             .type = rhi::BindingType::Sampler,
                             .sampler = {slot->samplers[bank]}});
                }
            }
        }
        if (v.uploadedRows[row.handle.index] == row.revision)
            continue;
        v.stagedRows.emplace_back(row.handle.index, row.revision);
        const std::uint64_t offset = std::uint64_t{table.stride} * row.handle.index;
        if (!v.copies.empty() && v.copies.back().offset + v.copies.back().size == offset)
            v.copies.back().size += table.stride;
        else
            v.copies.push_back({offset, table.stride});
    }
    if (!writes.empty()) {
        DUCT_TRY(state_->device->UpdateBindGroup(writes));
        table.descriptorWrites += writes.size();
    }
    for (const auto& range : v.copies) {
        DUCT_TRY(state_->device->WriteBuffer(
            v.buffers.staging, range.offset,
            std::span<const std::byte>{table.bytes}.subspan(static_cast<std::size_t>(range.offset),
                                                            static_cast<std::size_t>(range.size))));
    }
    DUCT_TRY(state_->device->SetIndexedBindGroupPublished(v.group, true));
    for (auto slot : v.slots)
        v.descriptorRevisions[static_cast<std::size_t>(slot.kind)][slot.index] =
            FindSlot(*state_, slot)->revision;
    v.serial = context.frameSerial;
    v.preparedRevision = state_->indexedRevision;
    v.readers = 1;
    return Result<IndexedVersionLease>::Ok(std::move(lease));
}

auto Runtime::EncodeIndexedCopies(const IndexedVersionLease& lease, rhi::CommandList& commands)
    -> Result<void> {
    std::lock_guard lock(state_->mutex);
    if (lease.epoch_ != state_->deviceEpoch || !state_->indexedTable ||
        !ValidContext(*state_->indexedTable, lease.context_))
        return MakeInvalidData("Indexed material lease does not belong to this runtime");
    const auto& v = state_->indexedTable->versions[lease.context_.frameSlot];
    if (v.serial != lease.context_.frameSerial || !v.readers)
        return MakeInvalidData("Indexed material lease is no longer recording");
    for (const auto& copy : v.copies)
        DUCT_TRY(commands.CopyBufferRegion(v.buffers.staging, copy.offset, v.buffers.records,
                                           copy.offset, copy.size));
    return Result<void>::Ok();
}

auto Runtime::SubmitIndexedVersion(IndexedVersionLease&& lease, rhi::GpuRetirementToken token)
    -> Result<void> {
    std::lock_guard lock(state_->mutex);
    if (lease.epoch_ != state_->deviceEpoch || !state_->indexedTable ||
        !ValidContext(*state_->indexedTable, lease.context_) || !token.IsValid() ||
        token.frontier.deviceGeneration != state_->device->QueueDeviceGeneration() ||
        token.frameSerial != lease.context_.frameSerial)
        return MakeInvalidData(
            "Indexed material submission has an invalid retirement token or lease");
    auto& table = *state_->indexedTable;
    auto& v = table.versions[lease.context_.frameSlot];
    if (v.serial != lease.context_.frameSerial || !v.readers)
        return MakeInvalidData("Indexed material lease is no longer recording");
    v.lastUse.Include(token);
    --v.readers;
    v.buffers.recordsInitialized = true;
    // The CPU can edit a logical row after Prepare. Only publish the revision copied by this lease.
    for (const auto& [index, revision] : v.stagedRows) {
        if (v.uploadedRows[index] != revision) {
            const auto& row = table.rows[index];
            if (row.state == BindlessRecordState::Resident && row.revision == revision)
                --v.dirtyRows;
            v.uploadedRows[index] = revision;
            ++table.submittedRowCopies;
        }
    }
    v.submittedRevision = v.preparedRevision;
    v.ClearSubmittedCopies();
    lease.group_.Reset();
    lease.epoch_ = 0;
    return Result<void>::Ok();
}

void Runtime::CancelIndexedVersion(IndexedVersionLease&& lease) noexcept {
    std::lock_guard lock(state_->mutex);
    if (lease.epoch_ == state_->deviceEpoch && state_->indexedTable &&
        ValidContext(*state_->indexedTable, lease.context_)) {
        auto& v = state_->indexedTable->versions[lease.context_.frameSlot];
        if (v.serial == lease.context_.frameSerial && v.readers > 0) {
            --v.readers;
            v.ClearSubmittedCopies();
        }
    }
    lease.group_.Reset();
    lease.epoch_ = 0;
}

} // namespace duct::gpu_runtime
