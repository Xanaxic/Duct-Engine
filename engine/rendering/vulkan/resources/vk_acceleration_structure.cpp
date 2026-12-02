#include "engine/rendering/vulkan/vk_device_internal.h"

#include "engine/core/error/result_macros.h"

#include <algorithm>

namespace duct::rhi::vulkan {
namespace {

auto Invalid(const char* message) -> Error {
    return {ErrorCode::InvalidData, message, ErrorSubsystem::Rendering};
}

auto AsType(AccelerationStructureKind kind) -> VkAccelerationStructureTypeKHR {
    return kind == AccelerationStructureKind::TopLevel
               ? VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR
               : VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
}

} // namespace

auto Device::Impl::GetAccelerationStructure(AccelerationStructureHandle handle) const
    -> Result<std::reference_wrapper<const AccelerationStructure>> {
    if (!handle.IsValid() || handle.index >= accelerationStructures_.size())
        return Result<std::reference_wrapper<const AccelerationStructure>>::Err(
            Invalid("Invalid Vulkan AS handle"));
    const auto& structure = accelerationStructures_[handle.index];
    if (handle.generation != structure.generation || structure.native == VK_NULL_HANDLE)
        return Result<std::reference_wrapper<const AccelerationStructure>>::Err(
            Invalid("Stale or foreign Vulkan AS handle"));
    return Result<std::reference_wrapper<const AccelerationStructure>>::Ok(std::cref(structure));
}

auto Device::Impl::GetBufferAddress(BufferHandle handle) -> Result<VkDeviceAddress> {
    DUCT_TRY_ASSIGN(auto buffer, resourceManager_.GetBuffer(handle));
    const VkBufferDeviceAddressInfo info{.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
                                         .buffer = buffer.get().GetVkBuffer()};
    return Result<VkDeviceAddress>::Ok(vkGetBufferDeviceAddress(device_, &info));
}

auto Device::Impl::MakeAsInputs(const AccelerationStructureBuildInputs& input, bool sizesOnly)
    -> Result<VulkanAsInputs> {
    if (!featureProfile_.supportsInlineRayQuery)
        return Result<VulkanAsInputs>::Err(Invalid("Vulkan inline ray query is unavailable"));
    DUCT_TRY(ValidateAccelerationStructureBuildInputs(
        input, featureProfile_.limits,
        [&](BufferHandle handle) { return resourceManager_.GetBufferInfo(handle); }, sizesOnly));
    VulkanAsInputs out;
    out.info.type = AsType(input.kind);
    out.info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    if (input.flags == AccelerationStructureBuildFlags::PreferFastTrace)
        out.info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
    const auto append = [&](VkAccelerationStructureGeometryKHR geometry, std::uint32_t count) {
        out.geometries.push_back(geometry);
        out.counts.push_back(count);
        out.ranges.push_back({.primitiveCount = count});
    };
    if (input.kind == AccelerationStructureKind::TopLevel) {
        VkAccelerationStructureGeometryKHR geometry{
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
            .geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR};
        auto& instances = geometry.geometry.instances;
        instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
        if (input.instances.buffer.IsValid()) {
            DUCT_TRY_ASSIGN(const auto address, GetBufferAddress(input.instances.buffer));
            instances.data.deviceAddress = address + input.instances.offset;
        }
        append(geometry, input.instances.count);
    } else {
        out.geometries.reserve(input.triangles.size());
        out.counts.reserve(input.triangles.size());
        out.ranges.reserve(input.triangles.size());
        for (const auto& triangles : input.triangles) {
            DUCT_TRY_ASSIGN(const auto vertices, GetBufferAddress(triangles.vertices));
            DUCT_TRY_ASSIGN(const auto indices, GetBufferAddress(triangles.indices));
            VkAccelerationStructureGeometryKHR geometry{
                .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
                .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR};
            geometry.geometry.triangles = {
                .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
                .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT,
                .vertexData = {.deviceAddress = vertices + triangles.positionOffset},
                .vertexStride = triangles.vertexStride,
                .maxVertex = triangles.vertexCount - 1,
                .indexType = VK_INDEX_TYPE_UINT32,
                .indexData = {.deviceAddress = indices + triangles.indexOffset},
            };
            append(geometry, triangles.indexCount / 3);
        }
    }
    return Result<VulkanAsInputs>::Ok(std::move(out));
}

auto Device::Impl::AsBuildSizes(const VulkanAsInputs& inputs) const
    -> Result<AccelerationStructureBuildSizes> {
    const auto native = inputs.Native();
    VkAccelerationStructureBuildSizesInfoKHR sizes{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
    getAsSizes_(device_, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &native,
                inputs.counts.data(), &sizes);
    if (sizes.accelerationStructureSize == 0)
        return Result<AccelerationStructureBuildSizes>::Err(
            Invalid("Vulkan rejected acceleration structure inputs"));
    return Result<AccelerationStructureBuildSizes>::Ok(
        {sizes.accelerationStructureSize, sizes.buildScratchSize});
}

auto Device::QueryAccelerationStructureBuildSizes(const AccelerationStructureBuildInputs& inputs)
    const -> Result<AccelerationStructureBuildSizes> {
    if (!impl_)
        return Result<AccelerationStructureBuildSizes>::Err(
            Invalid("Vulkan device not initialized"));
    DUCT_TRY_ASSIGN(const auto native, impl_->MakeAsInputs(inputs, true));
    return impl_->AsBuildSizes(native);
}

auto Device::CreateAccelerationStructure(const AccelerationStructureDesc& desc)
    -> Result<AccelerationStructureHandle> {
    DUCT_TRY(Validate(desc));
    if (!impl_ || !GetFeatureProfile().supportsInlineRayQuery)
        return Result<AccelerationStructureHandle>::Err(
            Invalid("Vulkan inline ray query is unavailable"));
    DUCT_TRY_ASSIGN(auto backing, impl_->resourceManager_.CreateAccelerationStructureBacking(
                                      desc.sizeBytes, desc.debugName));
    const VkAccelerationStructureCreateInfoKHR info{
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR,
        .buffer = backing.GetVkBuffer(),
        .size = desc.sizeBytes,
        .type = AsType(desc.kind),
    };
    VkAccelerationStructureKHR native = VK_NULL_HANDLE;
    const auto result = impl_->createAs_(impl_->device_, &info, nullptr, &native);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkCreateAccelerationStructureKHR", result);
        return Result<AccelerationStructureHandle>::Err(
            ErrorCode::BackendFailure,
            BuildVkErrorMessage("vkCreateAccelerationStructureKHR", result),
            ErrorSubsystem::Rendering);
    }
    const auto generation = NextAccelerationStructureGeneration();
    auto& structures = impl_->accelerationStructures_;
    auto slot = std::ranges::find(structures, VkAccelerationStructureKHR{},
                                  &Impl::AccelerationStructure::native);
    const auto index = static_cast<std::uint32_t>(slot - structures.begin());
    Impl::AccelerationStructure record{
        .native = native,
        .backing = std::move(backing),
        .info = {desc.kind, desc.sizeBytes, desc.buildFlags, desc.memoryDomain},
        .generation = generation,
        .debugName = desc.debugName ? desc.debugName : ""};
    if (slot == structures.end())
        structures.push_back(std::move(record));
    else
        *slot = std::move(record);
    return Result<AccelerationStructureHandle>::Ok({index, generation});
}

void Device::DestroyAccelerationStructure(AccelerationStructureHandle handle) noexcept {
    if (!impl_)
        return;
    const auto lookup = impl_->GetAccelerationStructure(handle);
    if (lookup.IsErr())
        return;
    auto& structure = impl_->accelerationStructures_[handle.index];
    impl_->destroyAs_(impl_->device_, structure.native, nullptr);
    structure = {};
}

auto Device::GetAccelerationStructureInfo(AccelerationStructureHandle handle) const
    -> Result<AccelerationStructureInfo> {
    if (!impl_)
        return Result<AccelerationStructureInfo>::Err(Invalid("Vulkan device not initialized"));
    return impl_->GetAccelerationStructure(handle).Map(
        [](auto record) { return record.get().info; });
}

auto Device::WriteAccelerationStructureInstances(
    BufferHandle upload, std::uint64_t offset,
    std::span<const AccelerationStructureInstance> instances) -> Result<void> {
    if (!impl_ || !GetFeatureProfile().supportsInlineRayQuery)
        return Result<void>::Err(Invalid("Vulkan inline ray query is unavailable"));
    DUCT_TRY_ASSIGN(const auto buffer, GetBufferInfo(upload));
    if (offset % kAccelerationStructureInstanceAlignment != 0 || offset > buffer.size ||
        instances.size() > (buffer.size - offset) / kAccelerationStructureInstanceBytes ||
        instances.size() > GetFeatureProfile().limits.maxAccelerationStructureInstanceCount ||
        buffer.memoryUsage != MemoryUsage::CpuToGpu ||
        !HasAnyFlag(buffer.usage, BufferUsage::AccelerationStructureBuildInput))
        return Result<void>::Err(Invalid("Invalid Vulkan AS instance upload range"));
    if (instances.empty())
        return Result<void>::Ok();
    static_assert(sizeof(VkAccelerationStructureInstanceKHR) ==
                  kAccelerationStructureInstanceBytes);
    std::vector<VkAccelerationStructureInstanceKHR> native;
    native.reserve(instances.size());
    for (const auto& instance : instances) {
        DUCT_TRY(Validate(instance));
        DUCT_TRY_ASSIGN(const auto blas, impl_->GetAccelerationStructure(instance.blas));
        if (blas.get().info.kind != AccelerationStructureKind::BottomLevel)
            return Result<void>::Err(Invalid("Vulkan instance must reference a BLAS"));
        VkAccelerationStructureInstanceKHR entry{};
        for (std::size_t row = 0; row < 3; ++row)
            for (std::size_t col = 0; col < 4; ++col)
                entry.transform.matrix[row][col] = instance.objectToBake[4 * row + col];
        entry.instanceCustomIndex = instance.instanceCustomIndex;
        entry.mask = instance.mask;
        entry.flags = static_cast<std::uint8_t>(instance.flags);
        const VkAccelerationStructureDeviceAddressInfoKHR address{
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR,
            .accelerationStructure = blas.get().native};
        entry.accelerationStructureReference = impl_->getAsAddress_(impl_->device_, &address);
        native.push_back(entry);
    }
    return WriteBuffer(upload, offset, std::as_bytes(std::span{native}));
}

auto Device::RecordAccelerationStructureBuild(VkCommandBuffer commands,
                                              const AccelerationStructureBuildDesc& desc)
    -> Result<void> {
    DUCT_TRY_ASSIGN(const auto inputs, impl_->MakeAsInputs(desc.inputs));
    DUCT_TRY_ASSIGN(const auto sizes, impl_->AsBuildSizes(inputs));
    DUCT_TRY_ASSIGN(const auto result, impl_->GetAccelerationStructure(desc.result));
    DUCT_TRY_ASSIGN(const auto scratch, GetBufferInfo(desc.scratch));
    const auto alignment =
        GetFeatureProfile().limits.minAccelerationStructureScratchOffsetAlignment;
    if (result.get().info.kind != desc.inputs.kind ||
        result.get().info.buildFlags != desc.inputs.flags ||
        result.get().info.sizeBytes < sizes.resultBytes ||
        !HasAnyFlag(scratch.usage, BufferUsage::AccelerationStructureScratch) ||
        desc.scratchOffset % alignment != 0 || desc.scratchOffset > scratch.size)
        return Result<void>::Err(Invalid("Invalid Vulkan AS result or scratch range"));
    DUCT_TRY_ASSIGN(const auto address, impl_->GetBufferAddress(desc.scratch));
    const auto padding = sizes.scratchBytes ? (alignment - address % alignment) % alignment : 0;
    const auto offset = desc.scratchOffset + padding;
    if (offset < desc.scratchOffset || offset > scratch.size ||
        sizes.scratchBytes > scratch.size - offset)
        return Result<void>::Err(Invalid("Invalid Vulkan AS result or scratch range"));
    auto native = inputs.Native();
    native.dstAccelerationStructure = result.get().native;
    native.scratchData.deviceAddress = sizes.scratchBytes ? address + offset : 0;
    const auto* ranges = inputs.ranges.data();
    impl_->commandBuildAs_(commands, 1, &native, &ranges);
    return Result<void>::Ok();
}

} // namespace duct::rhi::vulkan
