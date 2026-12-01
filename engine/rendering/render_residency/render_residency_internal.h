#pragma once

#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::render_residency {

struct UploadTransaction::Impl {
    Manager* owner = nullptr;
    gpu_runtime::UploadBatch batch;
    gpu_runtime::FrameUploadPlan framePlan;
    gpu_runtime::FrameUploadPlan copyPlan;
    UploadTransactionState state = UploadTransactionState::Open;
    std::optional<std::uint64_t> frameBudget;
    bool allowOversizeRow = true;
    bool queueBatches = false;
    std::uint64_t overlapBytes = 0;
    std::vector<MaterialMipCopy> overlapCopies;
    std::vector<FrameQueueUpload> copyTargets;
    std::vector<std::function<void(rhi::QueuePoint)>> copyActions;
    std::vector<std::function<void(rhi::GpuRetirementToken)>> submittedActions;
    std::vector<std::function<void()>> commitActions{};
    std::vector<std::function<void()>> rollbackActions{};

    Impl(Manager& manager, gpu_runtime::UploadBatch&& uploadBatch)
        : owner(&manager), batch(std::move(uploadBatch)) {}

    [[nodiscard]] auto CanStreamImagesOnCopy(const rhi::Device& device) const noexcept -> bool {
        if (!queueBatches)
            return false;
        const auto topology = device.GetQueueTopology();
        return topology.Resolve(rhi::GpuQueueClass::Copy) == rhi::GpuQueueClass::Copy &&
               (device.GetBackend() != rhi::Backend::Vulkan ||
                topology.channels[rhi::QueueIndex(rhi::GpuQueueClass::Copy)]
                        .imageTransferGranularity == std::array<std::uint32_t, 3>{1, 1, 1});
    }
};

template <typename Map, typename Key>
void Manager::RegisterTransactionEntryActions(
    UploadTransaction& transaction, Map& map, Key key,
    void (Manager::*destroy)(typename Map::mapped_type&) noexcept) {
    transaction.impl_->commitActions.emplace_back([&map, key]() {
        if (auto entry = map.find(key); entry != map.end()) {
            entry->second.state = State::Resident;
        }
    });
    transaction.impl_->rollbackActions.emplace_back([this, &map, key, destroy]() {
        if (auto entry = map.find(key); entry != map.end()) {
            (this->*destroy)(entry->second);
            map.erase(entry);
        }
    });
}

namespace detail {

auto PackEnvironmentLut(const resource::TextureResource* brdf, std::uint32_t maxDimension)
    -> Result<resource::TextureResource>;
[[nodiscard]] auto AttachCleanupFailure(Error error, Result<void>&& cleanup,
                                        std::string_view cleanupContext) -> Error;
[[nodiscard]] auto AlignUniformBindingRange(const gpu_runtime::Runtime& gpuRuntime,
                                            std::uint64_t byteSize) noexcept -> std::uint64_t;
[[nodiscard]] auto CombineHash(std::size_t seed, std::size_t value) noexcept -> std::size_t;
[[nodiscard]] auto TextureFormatToRhi(resource::TextureFormat format) -> Result<rhi::Format>;
[[nodiscard]] auto ReadyVector(std::uint32_t count) -> std::vector<TextureSubresourceReadiness>;
void RetireOrFatal(gpu_runtime::Runtime& gpuRuntime, rhi::BufferHandle handle,
                   const char* debugName) noexcept;
void RetireOrFatal(gpu_runtime::Runtime& gpuRuntime, rhi::TextureHandle handle,
                   const char* debugName) noexcept;
void RetireOrFatal(gpu_runtime::Runtime& gpuRuntime, rhi::SamplerHandle handle,
                   const char* debugName) noexcept;
void RetireOrFatal(gpu_runtime::Runtime& gpuRuntime, rhi::BindGroupHandle handle,
                   const char* debugName) noexcept;

} // namespace detail

} // namespace duct::render_residency
