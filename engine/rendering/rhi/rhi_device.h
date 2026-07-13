#pragma once

#include "rhi_adapter.h"
#include "rhi_bind_group.h"
#include "rhi_command_list.h"
#include "rhi_config.h"
#include "rhi_device_lost.h"
#include "rhi_gpu_diagnostics.h"
#include "rhi_pipeline.h"
#include "rhi_resource_desc.h"
#include "rhi_shader.h"
#include "rhi_types.h"

#include "engine/core/error/result.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <utility>
#include <variant>

namespace duct::platform {
class Window;
} // namespace duct::platform

namespace duct::rhi {

inline constexpr std::uint32_t kRhiApiVersion = 2;

class RHISwapchain;

// Backend-neutral device limits used by upload, readback, descriptor, and placed-resource
// contracts. Backends must fill these from the real device/API limits instead of hardcoding
// upload/readback alignment policy in higher layers.
struct RHIDeviceLimits {
    std::uint64_t nonCoherentAtomSize = 1;
    std::uint64_t dynamicUniformBufferOffsetAlignment = 1;
    std::uint64_t dynamicStorageBufferOffsetAlignment = 1;
    std::uint64_t bufferCopyOffsetAlignment = 4;
    std::uint64_t bufferCopyRowPitchAlignment = 1;
    std::uint64_t placedBufferAlignment = 1;
    std::uint64_t placedTextureAlignment = 1;
    std::uint64_t backingBlockAlignment = 1;
};

// Backend-neutral capability contract for features exposed through the public RHI API.
// Values describe what this RHIDevice implementation can actually execute, not every physical
// API/GPU capability discovered during backend probing.
struct RHIFeatureProfile {
    Backend backend = Backend::Vulkan;
    std::uint32_t maxPushConstantBytes = 0;
    std::uint32_t maxBindGroups = 0;
    bool supportsSeparateTextureSampler = false;
    bool supportsCombinedImageSampler = true;
    bool supportsDedicatedCopyQueue = false;
    bool supportsBindless = false;
    bool supportsDeviceLocalHostVisibleMemory = false;
    bool supportsBufferDeviceAddress = false;
    bool supportsAccelerationStructures = false;
    bool supportsSparseTiledResources = false;
    bool supportsTextureCompression = false;
    bool supportsDefragRelocation = false;
    bool supportsMemoryBudget = false;
    RHIDeviceLimits limits{};
};

// Frame-resource context: plain-value token valid only between a successful BeginFrame()
// and the matching SubmitAndPresent() or AbortFrame() call.
// Upper layers (e.g. imgui_backend) use this to index per-frame-slot resources without
// reading backend-private Vulkan state.
struct FrameResourceContext {
    // Index into the frames-in-flight ring [0, framesInFlight).
    // Identifies which per-frame slot's resources (buffers, bind groups, etc.) are
    // safe to write for the current frame.
    std::uint32_t frameSlot = 0;

    // Total number of frames-in-flight slots (matches the value negotiated at device creation).
    std::uint32_t framesInFlight = 0;

    // Monotonically increasing counter incremented on each successful BeginFrame().
    // Useful for detecting frame slot reuse and ordering per-frame work.
    std::uint64_t frameSerial = 0;
};

struct GpuProgressValue {
    std::uint64_t value = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value != 0; }
    [[nodiscard]] constexpr auto operator==(GpuProgressValue other) const noexcept -> bool {
        return value == other.value;
    }
    [[nodiscard]] constexpr auto operator!=(GpuProgressValue other) const noexcept -> bool {
        return !(*this == other);
    }
    [[nodiscard]] constexpr auto operator<(GpuProgressValue other) const noexcept -> bool {
        return value < other.value;
    }
    [[nodiscard]] constexpr auto operator>(GpuProgressValue other) const noexcept -> bool {
        return other < *this;
    }
    [[nodiscard]] constexpr auto operator<=(GpuProgressValue other) const noexcept -> bool {
        return !(other < *this);
    }
    [[nodiscard]] constexpr auto operator>=(GpuProgressValue other) const noexcept -> bool {
        return !(*this < other);
    }
};

enum class GpuQueueClass : std::uint8_t {
    Graphics,
    Compute,
    Copy,
};

struct GpuRetirementToken {
    GpuQueueClass queue = GpuQueueClass::Graphics;
    GpuProgressValue progress{};
    std::uint64_t frameSerial = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return progress.IsValid(); }
};

class RhiPresentedSubmission {
  public:
    explicit RhiPresentedSubmission(GpuProgressValue progress) : progress_(progress) {
        if (!progress_.IsValid()) {
            Fatal("RHI", "Presented submission requires valid GPU progress");
        }
    }

    [[nodiscard]] auto Progress() const noexcept -> GpuProgressValue { return progress_; }

  private:
    GpuProgressValue progress_{};
};

class RhiSwapchainOutOfDateSubmission {
  public:
    explicit RhiSwapchainOutOfDateSubmission(GpuProgressValue progress) : progress_(progress) {
        if (!progress_.IsValid()) {
            Fatal("RHI", "Out-of-date submission requires valid GPU progress");
        }
    }

    [[nodiscard]] auto Progress() const noexcept -> GpuProgressValue { return progress_; }

  private:
    GpuProgressValue progress_{};
};

class RhiPresentFailedSubmission {
  public:
    RhiPresentFailedSubmission(GpuProgressValue progress, Error&& error)
        : progress_(progress), error_(std::move(error)) {
        if (!progress_.IsValid()) {
            Fatal("RHI", "Tracked present failure requires valid GPU progress");
        }
    }

    [[nodiscard]] auto Progress() const noexcept -> GpuProgressValue { return progress_; }
    [[nodiscard]] auto GetError() const noexcept -> const Error& { return error_; }
    [[nodiscard]] auto TakeError() && -> Error { return std::move(error_); }

  private:
    GpuProgressValue progress_{};
    Error error_;
};

class RhiUntrackableSubmission {
  public:
    explicit RhiUntrackableSubmission(Error&& terminalError)
        : terminalError_(std::move(terminalError)) {
        if (terminalError_.Code() != ErrorCode::DeviceLost) {
            Fatal("RHI", "Untrackable submission requires a terminal DeviceLost error");
        }
    }

    [[nodiscard]] auto GetError() const noexcept -> const Error& { return terminalError_; }
    [[nodiscard]] auto TakeError() && -> Error { return std::move(terminalError_); }

  private:
    Error terminalError_;
};

using RhiSubmitAndPresentOutcome =
    std::variant<RhiPresentedSubmission, RhiSwapchainOutOfDateSubmission,
                 RhiPresentFailedSubmission, RhiUntrackableSubmission>;

// RHIDevice is owned by the render thread unless a backend explicitly documents stronger
// guarantees. Frame lifecycle, command-list creation, resource creation/destruction, and transition
// ownership must all be driven from that owner thread. Higher layers may move ownership by
// serializing calls through their own scheduler, but the public RHI contract remains single-owner
// until an async queue backend defines its synchronization surface.
class RHIDevice {
  public:
    virtual ~RHIDevice() = default;

    [[nodiscard]] virtual Backend GetBackend() const noexcept = 0;
    [[nodiscard]] virtual auto GetFeatureProfile() const noexcept -> const RHIFeatureProfile& = 0;
    [[nodiscard]] virtual bool IsDeviceLost() const noexcept = 0;
    [[nodiscard]] virtual auto RegisterDeviceLostObserver(DeviceLostObserverCallback callback)
        -> Result<DeviceLostObserverId> = 0;
    virtual void UnregisterDeviceLostObserver(DeviceLostObserverId id) noexcept = 0;

    // Device capability queries.
    // Returns the negotiated depth attachment format for this device, ordered by
    // kPreferredDepthFormats. Format::Undefined means no preferred depth format was reported;
    // depth-capable callers must fail explicitly.
    [[nodiscard]] virtual auto GetPreferredDepthFormat() const noexcept -> Format = 0;

    // Whether the given format is usable as a depth attachment on this device.
    // Non-depth formats always return false.
    [[nodiscard]] virtual auto IsDepthFormatSupported(Format format) const noexcept -> bool = 0;

    // Begin a new frame — acquire the next swapchain image.
    virtual auto BeginFrame() -> Result<void> = 0;

    // Abort the current frame after a successful BeginFrame().
    // Must be called if BeginFrame() succeeded but SubmitAndPresent() will not happen.
    // Ensures the frame slot is recovered and the next frame won't deadlock.
    // Callers must NOT call both AbortFrame() and SubmitAndPresent() on the same frame.
    virtual auto AbortFrame() noexcept -> void = 0;

    // Wait for all GPU work to complete.
    virtual void WaitIdle() noexcept = 0;

    // Wait for the submitted GPU work associated with a previous frame-resource context.
    //
    // This is the public RHI completion boundary used by higher-level frame lifecycle owners.
    // SubmitAndPresent() makes a frame visible to the GPU; this call is the corresponding
    // backend-neutral proof that the frame slot's submitted work has completed and per-frame
    // resources for that context may be retired/reused. If the frame was already retired by an
    // earlier wait or slot reuse, this returns Ok. Current backends accept only contexts produced
    // by their present-capable frame ring; headless/no-swapchain frame completion is not part of
    // this contract yet.
    [[nodiscard]] virtual auto WaitForFrameCompletion(FrameResourceContext context)
        -> Result<void> = 0;

    // Backend-neutral monotonic GPU progress bridge.
    //
    // Allows existing single-queue frame fences to feed this value. Backends that do not
    // yet expose timeline-semaphore precision must still return a monotonic value and keep
    // async/multi-queue retirement unsupported until timeline precision is implemented.
    [[nodiscard]] virtual auto GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue = 0;
    [[nodiscard]] virtual auto GetCompletedGpuProgress() const noexcept -> GpuProgressValue = 0;
    [[nodiscard]] virtual auto IsGpuProgressRetired(GpuProgressValue value) const noexcept
        -> bool = 0;
    // Issue a completed retirement token only when the caller has explicit proof that all relevant
    // GPU work is already complete: device idle, a synchronous path that already waited, or a test
    // fake. Backends must reject this while a frame is in progress, because the current command
    // recording may already reference runtime-owned resources before submit/fence progress exists.
    // This is not a substitute for real last-use frame/submit progress.
    [[nodiscard]] virtual auto IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
        GpuQueueClass queue, const char* debugName) -> Result<GpuRetirementToken> = 0;
    [[nodiscard]] virtual auto CaptureResourceLeakReport() const -> RhiResourceLeakReport {
        return {};
    }
    [[nodiscard]] virtual auto CaptureDescriptorHeapDiagnostics() const
        -> RhiDescriptorHeapDiagnostics = 0;

    // Notify the device that the framebuffer has been resized.
    // Triggers swapchain recreation on next frame.
    virtual void OnFramebufferResize(std::uint32_t width, std::uint32_t height) = 0;

    // Access the swapchain (for querying properties).
    [[nodiscard]] virtual auto GetSwapchain() const
        -> Result<std::reference_wrapper<const RHISwapchain>> = 0;

    // Query the current frame-resource context.
    // Valid ONLY between a successful BeginFrame() and the matching SubmitAndPresent() or
    // AbortFrame(). Returns Err if called outside that window.
    [[nodiscard]] virtual auto GetFrameResourceContext() const -> Result<FrameResourceContext> = 0;

    // Create a command list for the current frame.
    // The command list borrows the current frame's command buffer.
    // Only valid for the current frame — must not be stored across frames.
    [[nodiscard]] virtual auto BeginCommandList() -> Result<RHICommandList*> = 0;

    // ── Resource creation / destruction (RHI public API) ─────────────

    [[nodiscard]] virtual auto CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> = 0;
    virtual void DestroyBuffer(BufferHandle handle) noexcept = 0;

    [[nodiscard]] virtual auto GetPlacedBufferRequirements(const BufferDesc& desc,
                                                           GpuMemoryDomain domain) const
        -> Result<RhiPlacedResourceRequirements> = 0;
    [[nodiscard]] virtual auto GetPlacedTextureRequirements(const TextureDesc& desc,
                                                            GpuMemoryDomain domain) const
        -> Result<RhiPlacedResourceRequirements> = 0;
    // Merge a group of placed-resource requirements and answer whether they can share one backing
    // block. Backend-specific memoryCompatibilityMask semantics stay inside the RHI: Vulkan
    // intersects hardware memoryTypeBits (AND; empty intersection rejects the group), D3D12
    // requires the synthetic domain/family key to match exactly. FrameGraph must consume only the
    // merged result and never interpret mask bits. Per-resource `mask & mask != 0` is insufficient
    // (Vulkan intersection trap) and must not be used as the aliasing safety gate.
    [[nodiscard]] virtual auto
    MergePlacedRequirements(std::span<const RhiPlacedResourceRequirements> requirements) const
        -> Result<RhiMergedBackingRequirement> = 0;
    [[nodiscard]] virtual auto AllocateBackingBlock(const RhiBackingBlockDesc& desc)
        -> Result<RhiBackingBlockHandle> = 0;
    virtual void ReleaseBackingBlock(RhiBackingBlockHandle handle) noexcept = 0;
    [[nodiscard]] virtual auto CreatePlacedBuffer(const RhiPlacedBufferDesc& desc)
        -> Result<BufferHandle> = 0;
    [[nodiscard]] virtual auto CreatePlacedTexture(const RhiPlacedTextureDesc& desc)
        -> Result<TextureHandle> = 0;

    // Query buffer info (size, usage, memory type).
    [[nodiscard]] virtual auto GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo> = 0;

    // Write data to a CPU-visible buffer. GPU-only buffer write returns an error.
    [[nodiscard]] virtual auto WriteBuffer(BufferHandle handle, std::uint64_t offset,
                                           std::span<const std::byte> data) -> Result<void> = 0;

    // Copy buffer contents. src must have TransferSrc, dst must have TransferDst.
    // Blocking setup/tooling/offline helper: submits copy work and waits internally. Product frame
    // work must be recorded through the command list / FrameGraph path instead.
    [[nodiscard]] virtual auto CopyBuffer(BufferHandle src, BufferHandle dst,
                                          std::uint64_t srcOffset, std::uint64_t dstOffset,
                                          std::uint64_t size) -> Result<void> = 0;

    // Copy buffer contents to a texture subresource.
    // src must have TransferSrc, dst must have TransferDst.
    // Blocking setup/tooling/offline helper: submits copy work and waits internally. Row padding is
    // described by BufferTextureCopyRegion::bufferRowLength and must satisfy device limits.
    [[nodiscard]] virtual auto CopyBufferToTexture(BufferHandle src, TextureHandle dst,
                                                   const BufferTextureCopyRegion& region)
        -> Result<void> = 0;

    // Read bytes back from a CPU-visible buffer into a caller-owned span.
    // The buffer must be MemoryUsage::GpuToCpu; GPU-only buffer read returns an error.
    // Blocking setup/tooling/offline helper. NOT for per-frame readback; product frame work must
    // use the command list / FrameGraph path and async readback ownership when that path lands.
    [[nodiscard]] virtual auto ReadBuffer(BufferHandle handle, std::uint64_t offset,
                                          std::span<std::byte> dst) -> Result<void> = 0;

    // Copy a texture subresource region into a buffer (texture -> buffer).
    // src must have TextureUsage::TransferSrc, dst must have BufferUsage::TransferDst.
    // Reuses BufferTextureCopyRegion to describe the buffer layout + texture subresource/region.
    // Blocking setup/tooling/offline helper. Row padding is described by
    // BufferTextureCopyRegion::bufferRowLength and must satisfy device limits.
    [[nodiscard]] virtual auto CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
                                                   const BufferTextureCopyRegion& region)
        -> Result<void> = 0;

    [[nodiscard]] virtual auto CreateShaderModule(const ShaderModuleDesc& desc)
        -> Result<ShaderHandle> = 0;
    virtual void DestroyShaderModule(ShaderHandle handle) noexcept = 0;

    [[nodiscard]] virtual auto CreatePipelineLayout(const PipelineLayoutDesc& desc)
        -> Result<PipelineHandle> = 0;
    virtual void DestroyPipelineLayout(PipelineHandle handle) noexcept = 0;

    [[nodiscard]] virtual auto CreateGraphicsPipeline(const GraphicsPipelineDesc& desc)
        -> Result<PipelineHandle> = 0;
    virtual void DestroyGraphicsPipeline(PipelineHandle handle) noexcept = 0;

    // ── Texture ─────────────────────────────────────────────────────
    [[nodiscard]] virtual auto CreateTexture(const TextureDesc& desc) -> Result<TextureHandle> = 0;
    virtual void DestroyTexture(TextureHandle handle) noexcept = 0;
    [[nodiscard]] virtual auto GetTextureInfo(TextureHandle handle) const
        -> Result<TextureInfo> = 0;

    // ── Acceleration structures ─────────────────────────────────
    [[nodiscard]] virtual auto CreateAccelerationStructure(const AccelerationStructureDesc& desc)
        -> Result<AccelerationStructureHandle> = 0;
    virtual void DestroyAccelerationStructure(AccelerationStructureHandle handle) noexcept = 0;
    [[nodiscard]] virtual auto
    GetAccelerationStructureInfo(AccelerationStructureHandle handle) const
        -> Result<AccelerationStructureInfo> = 0;

    // ── Sampler ─────────────────────────────────────────────────────
    [[nodiscard]] virtual auto CreateSampler(const SamplerDesc& desc) -> Result<SamplerHandle> = 0;
    virtual void DestroySampler(SamplerHandle handle) noexcept = 0;

    // ── Bind groups ─────────────────────────────────────────────────
    [[nodiscard]] virtual auto CreateBindGroupLayout(const BindGroupLayoutDesc& desc)
        -> Result<BindGroupLayoutHandle> = 0;
    virtual void DestroyBindGroupLayout(BindGroupLayoutHandle handle) noexcept = 0;

    [[nodiscard]] virtual auto AllocateBindGroup(BindGroupLayoutHandle layout)
        -> Result<BindGroupHandle> = 0;
    virtual void FreeBindGroup(BindGroupHandle set) noexcept = 0;

    [[nodiscard]] virtual auto UpdateBindGroup(std::span<const BindGroupWrite> writes)
        -> Result<void> = 0;

    // Submit a recorded command list and present. Err means GPU submission definitely did not
    // occur. Ok always carries an explicit submitted disposition; callers must never infer
    // submission from progress queries. After this call, the frame is advanced and the command
    // list is invalidated.
    [[nodiscard]] virtual auto SubmitAndPresent(RHICommandList& cmdList)
        -> Result<RhiSubmitAndPresentOutcome> = 0;
};

// Canonical present-capable factory. Adapter enumeration is window-independent;
// presentation support is queried separately for the adapter/window pair.
auto CreateRHIDevice(const RHIConfig& config, const AdapterInfo& adapter,
                     const platform::Window& window) -> Result<std::unique_ptr<RHIDevice>>;

// Compatibility convenience: enumerate config.preferredBackend, select the default adapter for
// this window, then delegate to the canonical adapter-explicit factory.
auto CreateRHIDevice(const RHIConfig& config, const platform::Window& window)
    -> Result<std::unique_ptr<RHIDevice>>;

[[nodiscard]] const char* BackendName(Backend backend) noexcept;

} // namespace duct::rhi
