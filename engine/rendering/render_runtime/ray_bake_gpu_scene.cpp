#include "ray_bake_gpu_scene.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <format>
#include <limits>

namespace duct::render_runtime {
namespace {

constexpr auto kSceneUsage = rhi::BufferUsage::Storage | rhi::BufferUsage::TransferDst;

} // namespace

RayBakeGpuScene::~RayBakeGpuScene() {
    const auto result = Shutdown();
    if (result.IsErr())
        Fatal("RayBakeGpuScene", result.GetError());
}

auto RayBakeGpuScene::Create(gpu_runtime::Runtime& gpu, std::span<const BakeUint4> packed)
    -> Result<std::unique_ptr<RayBakeGpuScene>> {
    if (packed.size_bytes() < sizeof(SceneHeader))
        return Result<std::unique_ptr<RayBakeGpuScene>>::Err(ErrorCode::InvalidData,
                                                             "Missing packed ray bake scene header",
                                                             ErrorSubsystem::Rendering);

    const auto [nodeOffset, nodes, triangleOffset, triangles] = packed.front();
    const std::uint64_t bytes = std::uint64_t{packed.size()} * sizeof(BakeUint4);
    const auto& device = gpu.GetDevice();
    const auto deviceLimit = device.GetFeatureProfile().limits.maxStorageBufferRange;
    constexpr auto addressLimit =
        std::uint64_t{std::numeric_limits<std::uint32_t>::max()} * sizeof(BakeUint4);
    const auto details = [&] {
        return std::format(
            "triangles={}, nodes={}, required={} bytes, maxStorageBufferRange={} bytes", triangles,
            nodes, bytes, deviceLimit);
    };
    if (bytes > std::min(deviceLimit, addressLimit))
        return Result<std::unique_ptr<RayBakeGpuScene>>::Err(
            ErrorCode::InvalidData,
            "Ray bake scene exceeds the single storage-buffer limit: " + details(),
            ErrorSubsystem::Rendering);
    if (std::uint64_t{nodeOffset} * sizeof(BakeUint4) + std::uint64_t{nodes} * sizeof(GpuBvhNode) >
            bytes ||
        std::uint64_t{triangleOffset} * sizeof(BakeUint4) +
                std::uint64_t{triangles} * sizeof(GpuBakeTriangle) >
            bytes)
        return Result<std::unique_ptr<RayBakeGpuScene>>::Err(
            ErrorCode::InvalidData, "Packed ray bake geometry exceeds its buffer: " + details(),
            ErrorSubsystem::Rendering);

    std::optional<std::uint64_t> available;
    for (const auto& heap : device.CaptureMemoryBudget().heaps) {
        if (!heap.budgetSupported || (heap.domain != rhi::GpuMemoryDomain::DeviceLocal &&
                                      heap.domain != rhi::GpuMemoryDomain::DeviceLocalHostVisible))
            continue;
        const auto headroom = heap.budgetBytes - std::min(heap.usageBytes, heap.budgetBytes);
        available = std::max(available.value_or(0), headroom);
    }
    if (available && bytes > *available)
        return Result<std::unique_ptr<RayBakeGpuScene>>::Err(
            ErrorCode::OutOfGPUMemory,
            std::format("Ray bake scene exceeds remaining device-local budget ({} bytes): {}",
                        *available, details()),
            ErrorSubsystem::Rendering);

    auto scene = std::unique_ptr<RayBakeGpuScene>(new RayBakeGpuScene(gpu, bytes));
    DUCT_TRY_ASSIGN(
        scene->buffer_,
        gpu.CreateBuffer({.size = bytes, .usage = kSceneUsage, .debugName = "ray_bake_scene"}),
        details());
    DUCT_TRY_ASSIGN(
        const auto upload,
        gpu.UploadBuffer(
            {.dst = scene->buffer_, .data = std::as_bytes(packed), .debugName = "ray_bake_scene"}),
        details());
    DUCT_TRY(gpu.ConsumeUpload(upload));
    return Result<std::unique_ptr<RayBakeGpuScene>>::Ok(std::move(scene));
}

auto RayBakeGpuScene::Import(frame_graph::Builder& graph) const -> frame_graph::ResourceHandle {
    for (const auto& resource : graph.GetResourceDeclarations())
        if (resource.kind == frame_graph::ResourceKind::ImportedBuffer &&
            resource.buffer == buffer_)
            return resource.handle;
    return graph.ImportBuffer(
        "Ray bake scene", buffer_,
        {.sizeBytes = bytes_,
         .usage = kSceneUsage,
         .initialState = lastUse_ ? rhi::ResourceState::ShaderWrite : rhi::ResourceState::Common,
         .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner});
}

void RayBakeGpuScene::RecordSubmission(rhi::GpuRetirementToken submitted) noexcept {
    if (!lastUse_ || lastUse_->progress < submitted.progress)
        lastUse_ = submitted;
}

void RayBakeGpuScene::NotifyUntrackableSubmission() noexcept {
    untrackable_ = true;
}

auto RayBakeGpuScene::Shutdown() -> Result<void> {
    if (!buffer_.IsValid())
        return Result<void>::Ok();
    auto& device = gpu_.GetDevice();
    if (!device.IsDeviceLost()) {
        if (untrackable_)
            device.WaitIdle();
        auto token = lastUse_;
        if (!token) {
            DUCT_TRY_ASSIGN(token, device.IssueCompletedRetirementToken(
                                       rhi::GpuQueueClass::Graphics, "ray_bake_scene_unused"));
        }
        DUCT_TRY(gpu_.RetireBuffer(buffer_, *token));
    }
    buffer_.Reset();
    return Result<void>::Ok();
}

} // namespace duct::render_runtime
