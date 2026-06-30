#include "vk_device.h"

#include "vk_buffer.h"
#include "vk_command_list.h"
#include "vk_common.h"
#include "vk_descriptor.h"
#include "vk_descriptor_pool_manager.h"
#include "vk_frame.h"
#include "vk_gpu_allocator.h"
#include "vk_instance.h"
#include "vk_physical_device.h"
#include "vk_pipeline.h"
#include "vk_sampler.h"
#include "vk_shader.h"
#include "vk_swapchain.h"
#include "vk_sync.h"
#include "vk_texture.h"

#include "engine/core/log/log.h"
#include "engine/platform/vulkan_surface.h"
#include "engine/rendering/rhi/rhi_swapchain.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace duct::rhi::vulkan {

namespace {

[[nodiscard]] auto VulkanDeviceExtensionSupported(VkPhysicalDevice device,
                                                  const char* extensionName) -> bool {
    std::uint32_t extensionCount = 0;
    const VkResult countResult =
        vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, nullptr);
    if (countResult != VK_SUCCESS) {
        return false;
    }
    std::vector<VkExtensionProperties> extensions(extensionCount);
    const VkResult fillResult =
        vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, extensions.data());
    if (fillResult != VK_SUCCESS) {
        return false;
    }
    return std::any_of(extensions.begin(), extensions.end(), [extensionName](const auto& ext) {
        return std::strcmp(ext.extensionName, extensionName) == 0;
    });
}

[[nodiscard]] auto FromVkSwapchainFormat(VkFormat format) noexcept -> Format {
    switch (format) {
    case VK_FORMAT_B8G8R8A8_UNORM:
        return Format::B8G8R8A8_UNorm;
    case VK_FORMAT_R8G8B8A8_UNORM:
        return Format::R8G8B8A8_UNorm;
    case VK_FORMAT_B8G8R8A8_SRGB:
        return Format::B8G8R8A8_SRGB;
    case VK_FORMAT_R8G8B8A8_SRGB:
        return Format::R8G8B8A8_SRGB;
    case VK_FORMAT_R16G16B16A16_SFLOAT:
        return Format::R16G16B16A16_SFloat;
    case VK_FORMAT_R16G16_SFLOAT:
        return Format::R16G16_SFloat;
    default:
        return Format::Undefined;
    }
}

[[nodiscard]] auto TextureCopyBytesPerPixel(Format format) -> Result<std::uint32_t> {
    switch (format) {
    case Format::B8G8R8A8_UNorm:
    case Format::R8G8B8A8_UNorm:
    case Format::B8G8R8A8_SRGB:
    case Format::R8G8B8A8_SRGB:
    case Format::R16G16_SFloat:
        return Result<std::uint32_t>::Ok(4);
    case Format::R16G16B16A16_SFloat:
        return Result<std::uint32_t>::Ok(8);
    case Format::Undefined:
    case Format::D32_SFloat:
    case Format::D16_UNorm:
        break;
    }
    return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                      "CopyBufferToTexture: unsupported destination format");
}

// Bytes-per-pixel for the formats supported by texture readback v0 (spec §5.2):
// RGBA8/BGRA8 = R8G8B8A8/B8G8R8A8 UNorm/SRGB, RGBA16F = R16G16B16A16_SFloat,
// R16G16F = R16G16_SFloat.
// Depth/stencil and compressed formats use a different aspect mask / layout and are an explicit
// follow-up gap — they return an error rather than being silently mishandled.
[[nodiscard]] auto ReadbackBytesPerPixel(Format format) -> Result<std::uint32_t> {
    switch (format) {
    case Format::R8G8B8A8_UNorm:
    case Format::R8G8B8A8_SRGB:
    case Format::B8G8R8A8_UNorm:
    case Format::B8G8R8A8_SRGB:
    case Format::R16G16_SFloat:
        return Result<std::uint32_t>::Ok(4);
    case Format::R16G16B16A16_SFloat:
        return Result<std::uint32_t>::Ok(8);
    case Format::Undefined:
    case Format::D32_SFloat:
    case Format::D16_UNorm:
        break;
    }
    return Result<std::uint32_t>::Err(
        ErrorCode::InvalidData, "CopyTextureToBuffer: unsupported source format for readback");
}

[[nodiscard]] auto MipExtent(std::uint32_t baseExtent, std::uint32_t mipLevel) noexcept
    -> std::uint32_t {
    return std::max(1u, baseExtent >> mipLevel);
}

[[nodiscard]] auto ApproxTextureBytes(const TextureDesc& desc) noexcept -> std::uint64_t {
    std::uint64_t bytesPerTexel = 0;
    switch (desc.format) {
    case Format::B8G8R8A8_UNorm:
    case Format::R8G8B8A8_UNorm:
    case Format::B8G8R8A8_SRGB:
    case Format::R8G8B8A8_SRGB:
    case Format::R16G16_SFloat:
    case Format::D32_SFloat:
        bytesPerTexel = 4;
        break;
    case Format::D16_UNorm:
        bytesPerTexel = 2;
        break;
    case Format::R16G16B16A16_SFloat:
        bytesPerTexel = 8;
        break;
    case Format::Undefined:
        return 0;
    }

    std::uint64_t total = 0;
    for (std::uint32_t mip = 0; mip < desc.mipLevels; ++mip) {
        total += static_cast<std::uint64_t>(MipExtent(desc.width, mip)) *
                 static_cast<std::uint64_t>(MipExtent(desc.height, mip)) *
                 static_cast<std::uint64_t>(desc.depth) *
                 static_cast<std::uint64_t>(desc.arrayLayers) * bytesPerTexel;
    }
    return total * static_cast<std::uint64_t>(desc.samples);
}

[[nodiscard]] auto ToVkWriteDescriptorType(BindingType type) noexcept -> VkDescriptorType {
    switch (type) {
    case BindingType::UniformBuffer:
        return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    case BindingType::CombinedImageSampler:
        return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    }
    return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
}

[[nodiscard]] auto FindBindingEntry(const std::vector<BindGroupLayoutEntry>& bindings,
                                    std::uint32_t binding) noexcept -> const BindGroupLayoutEntry* {
    for (const auto& entry : bindings) {
        if (entry.binding == binding) {
            return &entry;
        }
    }
    return nullptr;
}

[[nodiscard]] auto BuildBindlessFeatureSupport(const PhysicalDeviceInfo& info) noexcept
    -> VulkanBindlessFeatureSupport {
    const auto& features12 = info.features12;
    const auto& properties = info.descriptorIndexingProperties;
    return VulkanBindlessFeatureSupport{
        .descriptorIndexingFeatureSet = info.properties.apiVersion >= VK_API_VERSION_1_2,
        .runtimeDescriptorArray = features12.runtimeDescriptorArray == VK_TRUE,
        .descriptorBindingPartiallyBound = features12.descriptorBindingPartiallyBound == VK_TRUE,
        .descriptorBindingSampledImageUpdateAfterBind =
            features12.descriptorBindingSampledImageUpdateAfterBind == VK_TRUE,
        .descriptorBindingStorageBufferUpdateAfterBind =
            features12.descriptorBindingStorageBufferUpdateAfterBind == VK_TRUE,
        .descriptorBindingStorageImageUpdateAfterBind =
            features12.descriptorBindingStorageImageUpdateAfterBind == VK_TRUE,
        .descriptorBindingVariableDescriptorCount =
            features12.descriptorBindingVariableDescriptorCount == VK_TRUE,
        .descriptorBindingUpdateUnusedWhilePending =
            features12.descriptorBindingUpdateUnusedWhilePending == VK_TRUE,
        .shaderSampledImageArrayNonUniformIndexing =
            features12.shaderSampledImageArrayNonUniformIndexing == VK_TRUE,
        .shaderStorageBufferArrayNonUniformIndexing =
            features12.shaderStorageBufferArrayNonUniformIndexing == VK_TRUE,
        .shaderStorageImageArrayNonUniformIndexing =
            features12.shaderStorageImageArrayNonUniformIndexing == VK_TRUE,
        .maxUpdateAfterBindSampledImages = properties.maxDescriptorSetUpdateAfterBindSampledImages,
        .maxUpdateAfterBindStorageImages = properties.maxDescriptorSetUpdateAfterBindStorageImages,
        .maxUpdateAfterBindStorageBuffers =
            properties.maxDescriptorSetUpdateAfterBindStorageBuffers,
        .maxUpdateAfterBindSamplers = properties.maxDescriptorSetUpdateAfterBindSamplers,
    };
}

[[nodiscard]] auto SupportsVulkanBindlessBaseline(const VulkanBindlessFeatureSupport& support)
    -> bool {
    constexpr std::array<VulkanBindlessRequirement, 4> kBaselineRequirements = {{
        {.tableRole = "BindlessSampledTextures",
         .tableKind = VulkanBindlessTableKind::SampledImage,
         .capacity = 1},
        {.tableRole = "BindlessStorageTextures",
         .tableKind = VulkanBindlessTableKind::StorageImage,
         .capacity = 1},
        {.tableRole = "BindlessBuffers",
         .tableKind = VulkanBindlessTableKind::StorageBuffer,
         .capacity = 1},
        {.tableRole = "BindlessSamplers",
         .tableKind = VulkanBindlessTableKind::Sampler,
         .capacity = 1},
    }};

    return std::all_of(kBaselineRequirements.begin(), kBaselineRequirements.end(),
                       [&support](const VulkanBindlessRequirement& requirement) {
                           return ValidateVulkanBindlessBaseline(support, requirement).IsOk();
                       });
}

} // namespace

// ── Vulkan RHISwapchain wrapper (maps to VulkanSwapchain) ──────

class VulkanRHISwapchain final : public RHISwapchain {
  public:
    explicit VulkanRHISwapchain(const VulkanSwapchain& swapchain) : swapchain_(&swapchain) {}

    [[nodiscard]] std::uint32_t GetImageCount() const noexcept override {
        return swapchain_->GetImageCount();
    }
    [[nodiscard]] std::uint32_t GetWidth() const noexcept override {
        return swapchain_->GetExtent().width;
    }
    [[nodiscard]] std::uint32_t GetHeight() const noexcept override {
        return swapchain_->GetExtent().height;
    }
    [[nodiscard]] Format GetFormat() const noexcept override {
        return FromVkSwapchainFormat(swapchain_->GetFormat());
    }
    [[nodiscard]] PresentMode GetPresentMode() const noexcept override {
        switch (swapchain_->GetPresentMode()) {
        case VK_PRESENT_MODE_MAILBOX_KHR:
            return PresentMode::Mailbox;
        case VK_PRESENT_MODE_IMMEDIATE_KHR:
            return PresentMode::Immediate;
        case VK_PRESENT_MODE_FIFO_KHR:
        default:
            return PresentMode::Fifo;
        }
    }

  private:
    const VulkanSwapchain* swapchain_;
};

// ── VulkanDevice::Impl ──────────────────────────────────────────

struct VulkanDevice::Impl {
    ~Impl() { Destroy(); }

    void Destroy() noexcept {
        if (device_ != VK_NULL_HANDLE) {
            const VkResult waitResult = vkDeviceWaitIdle(device_);
            RecordVkFailure("vkDeviceWaitIdle", waitResult);
            gpuIdle_ = true;
        }

        currentCommandList_.reset();
        frameInProgress_ = false;
        FlushAllRetiredObjects();

        // 1. Destroy pipelines BEFORE pipeline layouts
        for (auto& entry : pipelines_) {
            entry.pipeline = VulkanGraphicsPipeline{};
        }
        pipelines_.clear();
        freePipelineIndices_.clear();

        // 2. Destroy pipeline layouts BEFORE shaders
        for (auto& entry : pipelineLayouts_) {
            entry.layout = VulkanPipelineLayout{};
        }
        pipelineLayouts_.clear();
        freePipelineLayoutIndices_.clear();

        // 3. Destroy bind group layouts
        for (auto& entry : bindGroupLayouts_) {
            entry.layout = VulkanDescriptorLayout{};
        }
        bindGroupLayouts_.clear();
        freeDescriptorLayoutIndices_.clear();

        // 4. Destroy descriptor pools (frees all allocated bind groups)
        descriptorSets_.clear();
        freeDescriptorSetIndices_.clear();
        descriptorPoolManager_ = VulkanDescriptorPoolManager{};

        // 5. Destroy shaders
        for (auto& entry : shaders_) {
            entry.shader = VulkanShaderModule{};
        }
        shaders_.clear();
        freeShaderIndices_.clear();

        // 6. Destroy buffers
        for (std::uint32_t index = 0; index < buffers_.size(); ++index) {
            DestroyBufferNow(index);
        }
        buffers_.clear();
        freeBufferIndices_.clear();

        // 7. Destroy textures
        for (std::uint32_t index = 0; index < textures_.size(); ++index) {
            DestroyTextureNow(index);
        }
        textures_.clear();
        freeTextureIndices_.clear();
        for (auto& entry : backingBlocks_) {
            if (entry.inUse) {
                gpuAllocator_.Release(entry.allocation);
                entry.inUse = false;
                entry.livePlacedResourceCount = 0;
            }
        }
        backingBlocks_.clear();
        freeBackingBlockIndices_.clear();
        auto allocatorReset = gpuAllocator_.Reset();
        if (allocatorReset.IsErr()) {
            DUCT_LOG_ERROR(log::Category{"Vulkan"},
                           "GPU allocator reset failed during shutdown: %.*s",
                           static_cast<int>(allocatorReset.GetMessage().size()),
                           allocatorReset.GetMessage().data());
        }

        // 8. Destroy samplers
        for (std::uint32_t index = 0; index < samplers_.size(); ++index) {
            DestroySamplerNow(index);
        }
        samplers_.clear();
        freeSamplerIndices_.clear();
        retirementBuckets_.clear();
        submittedFrameSerials_.clear();

        // 9. Destroy transient resources (pool + fence for CopyBuffer)
        DestroyTransientResources();

        // 10. Destroy swapchain
        rhiSwapchain_.reset();
        swapchain_.reset();

        // 11. Destroy device
        if (device_ != VK_NULL_HANDLE) {
            vkDestroyDevice(device_, nullptr);
            device_ = VK_NULL_HANDLE;
        }

        // 12. Destroy surface
        if (surface_ != VK_NULL_HANDLE && instance_.Get() != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance_.Get(), surface_, nullptr);
            surface_ = VK_NULL_HANDLE;
        }
    }

    VulkanInstance instance_;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    VkQueue presentQueue_ = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily_ = 0;
    std::uint32_t presentQueueFamily_ = 0;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;

    // Depth attachment format selected during physical device probing.
    Format preferredDepthFormat_ = Format::Undefined;

    RHIFeatureProfile featureProfile_{};
    DeviceLostObserverRegistry deviceLostObservers_{};

    std::unique_ptr<VulkanSwapchain> swapchain_;
    std::unique_ptr<VulkanRHISwapchain> rhiSwapchain_;

    // Buffer registry — maps Handle index → VulkanBuffer + generation
    struct BufferEntry {
        VulkanBuffer buffer;
        std::uint32_t generation = 0;
        BufferDesc desc;
        RhiBackingBlockHandle backingBlock{};
        bool inUse = false;
        bool retiring = false;
    };
    std::vector<BufferEntry> buffers_;
    std::vector<std::uint32_t> freeBufferIndices_;

    // Shader registry
    struct ShaderEntry {
        VulkanShaderModule shader;
        std::uint32_t generation = 0;
    };
    std::vector<ShaderEntry> shaders_;
    std::vector<std::uint32_t> freeShaderIndices_;

    // Pipeline layout registry
    struct PipelineLayoutEntry {
        VulkanPipelineLayout layout;
        std::vector<BindGroupLayoutHandle> bindGroupLayouts;
        std::uint32_t generation = 0;
    };
    std::vector<PipelineLayoutEntry> pipelineLayouts_;
    std::vector<std::uint32_t> freePipelineLayoutIndices_;

    // Graphics pipeline registry
    struct PipelineEntry {
        VulkanGraphicsPipeline pipeline;
        std::uint32_t generation = 0;
    };
    std::vector<PipelineEntry> pipelines_;
    std::vector<std::uint32_t> freePipelineIndices_;

    // Texture registry
    struct TextureEntry {
        VulkanTexture texture;
        std::uint32_t generation = 0;
        TextureDesc desc;
        std::string debugName;
        RhiBackingBlockHandle backingBlock{};
        VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
        bool inUse = false;
        bool retiring = false;
    };
    std::vector<TextureEntry> textures_;
    std::vector<std::uint32_t> freeTextureIndices_;

    struct BackingBlockEntry {
        VulkanGpuAllocation allocation;
        RhiBackingBlockDesc desc;
        std::string debugName;
        std::uint32_t generation = 0;
        std::uint32_t livePlacedResourceCount = 0;
        bool inUse = false;
    };
    std::vector<BackingBlockEntry> backingBlocks_;
    std::vector<std::uint32_t> freeBackingBlockIndices_;

    // Sampler registry
    struct SamplerEntry {
        VulkanSampler sampler;
        std::uint32_t generation = 0;
        bool inUse = false;
        bool retiring = false;
    };
    std::vector<SamplerEntry> samplers_;
    std::vector<std::uint32_t> freeSamplerIndices_;

    // Bind group layout registry
    struct DescriptorLayoutEntry {
        VulkanDescriptorLayout layout;
        std::vector<BindGroupLayoutEntry> bindings;
        std::uint32_t generation = 0;
        bool inUse = false;
    };
    std::vector<DescriptorLayoutEntry> bindGroupLayouts_;
    std::vector<std::uint32_t> freeDescriptorLayoutIndices_;

    // Bind group registry
    struct DescriptorSetEntry {
        VkDescriptorSet vkSet = VK_NULL_HANDLE;
        std::uint32_t descriptorPoolIndex = 0;
        BindGroupLayoutHandle layout;
        std::uint32_t generation = 0;
        bool inUse = false;
    };
    std::vector<DescriptorSetEntry> descriptorSets_;
    std::vector<std::uint32_t> freeDescriptorSetIndices_;

    // Growable descriptor pools owned by the Vulkan backend.
    VulkanDescriptorPoolManager descriptorPoolManager_;

    // Backend-private GPU allocation boundary. Buffer/texture wrappers own Vulkan resource
    // objects, while allocation policy and stats are centralized here.
    VulkanGpuAllocator gpuAllocator_;

    bool framebufferResized_ = false;
    std::uint32_t pendingWidth_ = 0;
    std::uint32_t pendingHeight_ = 0;
    std::uint32_t maxFramesInFlight_ = 2;
    std::uint32_t currentFrameSlot_ = 0;
    std::uint32_t lastSubmittedFrameSlot_ = 0;
    bool frameInProgress_ = false;
    std::vector<std::uint64_t> submittedFrameSerials_;
    std::vector<GpuProgressValue> submittedFrameProgress_;
    GpuProgressValue lastSubmittedGpuProgress_{};
    GpuProgressValue completedGpuProgress_{};
    std::uint64_t gpuProgressCounter_ = 0;
    // Monotonically increasing counter. Incremented on each successful BeginFrame().
    // Never reset; wraps at 2^64 (no practical concern).
    std::uint64_t frameSerial_ = 0;
    bool gpuIdle_ = true;

    std::unique_ptr<VulkanCommandList> currentCommandList_;

    void RecordDeviceLost(std::string message) {
        if (deviceLostObservers_.HasDeviceLost()) {
            return;
        }
        DUCT_LOG_ERROR(log::Category{"Vulkan"}, "%s", message.c_str());
        deviceLostObservers_.NotifyOnce(DeviceLostInfo{
            .error = ErrorCode::DeviceLost,
            .message = std::move(message),
        });
    }

    void RecordVkFailure(const char* operation, VkResult result) {
        if (result == VK_ERROR_DEVICE_LOST) {
            RecordDeviceLost(BuildVkErrorMessage(operation, result));
        }
    }

    [[nodiscard]] auto DeviceLostMessage(const char* operation) const -> std::string {
        std::string message = operation;
        message += ": Vulkan device is lost";
        const auto& lostInfo = deviceLostObservers_.GetDeviceLostInfo();
        if (!lostInfo.message.empty()) {
            message += " (";
            message += lostInfo.message;
            message += ")";
        }
        return message;
    }

    enum class RetiredObjectKind : std::uint8_t {
        Buffer,
        Texture,
        Sampler,
    };

    struct RetiredObject {
        RetiredObjectKind kind = RetiredObjectKind::Buffer;
        std::uint32_t index = 0;
    };

    std::vector<std::vector<RetiredObject>> retirementBuckets_;

    // Persistent transient resources for immediate copy operations (v0).
    VkCommandPool transientCommandPool_ = VK_NULL_HANDLE;
    VkFence transientFence_ = VK_NULL_HANDLE;

    auto EnsureTransientResources() -> Result<void> {
        if (transientCommandPool_ != VK_NULL_HANDLE && transientFence_ != VK_NULL_HANDLE) {
            return Result<void>::Ok();
        }
        DestroyTransientResources();

        VkCommandPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        poolInfo.queueFamilyIndex = graphicsQueueFamily_;
        poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        VkResult result = vkCreateCommandPool(device_, &poolInfo, nullptr, &transientCommandPool_);
        if (result != VK_SUCCESS) {
            transientCommandPool_ = VK_NULL_HANDLE;
            return Result<void>::Err(VkResultToErrorCode(result),
                                     BuildVkErrorMessage("vkCreateCommandPool", result));
        }

        VkFenceCreateInfo fenceInfo{};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        result = vkCreateFence(device_, &fenceInfo, nullptr, &transientFence_);
        if (result != VK_SUCCESS) {
            DestroyTransientResources();
            return Result<void>::Err(VkResultToErrorCode(result),
                                     BuildVkErrorMessage("vkCreateFence", result));
        }

        return Result<void>::Ok();
    }

    void DestroyTransientResources() noexcept {
        if (transientFence_ != VK_NULL_HANDLE) {
            vkDestroyFence(device_, transientFence_, nullptr);
            transientFence_ = VK_NULL_HANDLE;
        }
        if (transientCommandPool_ != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device_, transientCommandPool_, nullptr);
            transientCommandPool_ = VK_NULL_HANDLE;
        }
    }

    [[nodiscard]] auto CanDestroyImmediately() const noexcept -> bool {
        return gpuIdle_ && !frameInProgress_;
    }

    [[nodiscard]] auto GetRetirementSlot() const noexcept -> std::uint32_t {
        if (retirementBuckets_.empty()) {
            return 0;
        }
        const std::uint32_t slot = frameInProgress_ ? currentFrameSlot_ : lastSubmittedFrameSlot_;
        return slot % static_cast<std::uint32_t>(retirementBuckets_.size());
    }

    auto AdvanceFrameSlot() -> void {
        if (retirementBuckets_.empty()) {
            currentFrameSlot_ = 0;
            return;
        }
        currentFrameSlot_ =
            (currentFrameSlot_ + 1U) % static_cast<std::uint32_t>(retirementBuckets_.size());
    }

    auto RequestSwapchainRecreationFromCurrentExtent() noexcept -> void {
        if (!swapchain_) {
            return;
        }
        framebufferResized_ = true;
        pendingWidth_ = swapchain_->GetExtent().width;
        pendingHeight_ = swapchain_->GetExtent().height;
    }

    auto FinishSubmittedFrame() -> void {
        currentCommandList_.reset();
        AdvanceFrameSlot();
        if (swapchain_) {
            swapchain_->AdvanceFrame();
        }
    }

    void UpdateGpuIdleFromSubmittedFrames() noexcept {
        gpuIdle_ = !frameInProgress_ &&
                   std::all_of(submittedFrameSerials_.begin(), submittedFrameSerials_.end(),
                               [](std::uint64_t serial) { return serial == 0; });
    }

    auto DestroyBufferNow(std::uint32_t index) -> void {
        if (index >= buffers_.size()) {
            return;
        }

        auto& entry = buffers_[index];
        if (!entry.inUse && !entry.buffer.IsValid()) {
            return;
        }

        entry.buffer = VulkanBuffer{};
        entry.desc = BufferDesc{};
        if (entry.backingBlock.IsValid() && entry.backingBlock.index < backingBlocks_.size()) {
            auto& backing = backingBlocks_[entry.backingBlock.index];
            if (backing.livePlacedResourceCount > 0) {
                --backing.livePlacedResourceCount;
            }
        }
        entry.backingBlock = RhiBackingBlockHandle{};
        entry.inUse = false;
        entry.retiring = false;
        freeBufferIndices_.push_back(index);
    }

    auto DestroyTextureNow(std::uint32_t index) -> void {
        if (index >= textures_.size()) {
            return;
        }

        auto& entry = textures_[index];
        if (!entry.inUse && !entry.texture.IsValid()) {
            return;
        }

        entry.texture = VulkanTexture{};
        entry.desc = TextureDesc{};
        entry.debugName.clear();
        if (entry.backingBlock.IsValid() && entry.backingBlock.index < backingBlocks_.size()) {
            auto& backing = backingBlocks_[entry.backingBlock.index];
            if (backing.livePlacedResourceCount > 0) {
                --backing.livePlacedResourceCount;
            }
        }
        entry.backingBlock = RhiBackingBlockHandle{};
        entry.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        entry.inUse = false;
        entry.retiring = false;
        freeTextureIndices_.push_back(index);
    }

    auto DestroySamplerNow(std::uint32_t index) -> void {
        if (index >= samplers_.size()) {
            return;
        }

        auto& entry = samplers_[index];
        if (!entry.inUse && !entry.sampler.IsValid()) {
            return;
        }

        entry.sampler = VulkanSampler{};
        entry.inUse = false;
        entry.retiring = false;
        freeSamplerIndices_.push_back(index);
    }

    auto QueueRetiredObject(RetiredObjectKind kind, std::uint32_t index) -> void {
        if (retirementBuckets_.empty()) {
            switch (kind) {
            case RetiredObjectKind::Buffer:
                DestroyBufferNow(index);
                return;
            case RetiredObjectKind::Texture:
                DestroyTextureNow(index);
                return;
            case RetiredObjectKind::Sampler:
                DestroySamplerNow(index);
                return;
            }
        }

        retirementBuckets_[GetRetirementSlot()].push_back({kind, index});
    }

    auto FlushRetirementBucket(std::uint32_t slot) -> void {
        if (slot >= retirementBuckets_.size() || retirementBuckets_[slot].empty()) {
            return;
        }

        std::vector<RetiredObject> retired = std::move(retirementBuckets_[slot]);
        retirementBuckets_[slot].clear();

        for (const auto& object : retired) {
            switch (object.kind) {
            case RetiredObjectKind::Buffer:
                DestroyBufferNow(object.index);
                break;
            case RetiredObjectKind::Texture:
                DestroyTextureNow(object.index);
                break;
            case RetiredObjectKind::Sampler:
                DestroySamplerNow(object.index);
                break;
            }
        }
    }

    auto FlushAllRetiredObjects() -> void {
        for (std::uint32_t slot = 0; slot < retirementBuckets_.size(); ++slot) {
            FlushRetirementBucket(slot);
        }
    }
};

// ── VulkanDevice ────────────────────────────────────────────────

VulkanDevice::VulkanDevice() noexcept = default;

VulkanDevice::VulkanDevice(VulkanDevice&& other) noexcept : impl_(std::move(other.impl_)) {}

auto VulkanDevice::operator=(VulkanDevice&& other) noexcept -> VulkanDevice& {
    if (this != &other) {
        impl_ = std::move(other.impl_);
    }
    return *this;
}

VulkanDevice::~VulkanDevice() = default;

// ── RHIDevice overrides ─────────────────────────────────────────

Backend VulkanDevice::GetBackend() const noexcept {
    return Backend::Vulkan;
}

auto VulkanDevice::GetFeatureProfile() const noexcept -> const RHIFeatureProfile& {
    assert(impl_ && "VulkanDevice::GetFeatureProfile called before initialization");
    return impl_->featureProfile_;
}

bool VulkanDevice::IsDeviceLost() const noexcept {
    return impl_ && impl_->deviceLostObservers_.HasDeviceLost();
}

auto VulkanDevice::RegisterDeviceLostObserver(DeviceLostObserverCallback callback)
    -> Result<DeviceLostObserverId> {
    if (!impl_) {
        return Result<DeviceLostObserverId>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    return impl_->deviceLostObservers_.Register(std::move(callback));
}

void VulkanDevice::UnregisterDeviceLostObserver(DeviceLostObserverId id) noexcept {
    if (!impl_) {
        return;
    }
    impl_->deviceLostObservers_.Unregister(id);
}

auto VulkanDevice::GetPreferredDepthFormat() const noexcept -> Format {
    return impl_ ? impl_->preferredDepthFormat_ : Format::Undefined;
}

auto VulkanDevice::IsDepthFormatSupported(Format format) const noexcept -> bool {
    if (!impl_ || impl_->physicalDevice_ == VK_NULL_HANDLE || !IsDepthFormat(format)) {
        return false;
    }
    return detail::ProbeDepthAttachmentSupport(impl_->physicalDevice_, format);
}

// ── VulkanDevice::Create ────────────────────────────────────────

auto VulkanDevice::Create(const RHIConfig& config, const AdapterInfo& adapter,
                          const platform::Window& window) -> Result<std::unique_ptr<VulkanDevice>> {

    auto impl = std::make_unique<Impl>();
    impl->maxFramesInFlight_ = config.maxFramesInFlight;
    if (impl->maxFramesInFlight_ == 0) {
        impl->maxFramesInFlight_ = 1;
    }
    impl->retirementBuckets_.resize(impl->maxFramesInFlight_);
    impl->submittedFrameSerials_.assign(impl->maxFramesInFlight_, 0);

    // ── Get surface extensions from platform ────────────────────
    const auto surfaceExtensions = platform::GetRequiredVulkanInstanceExtensions(window);

    // ── Create Vulkan instance ─────────────────────────────────
    auto instanceResult = VulkanInstance::Create("Duct Engine", config.enableValidation,
                                                 config.enableDebugLabels, surfaceExtensions);

    if (instanceResult.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(instanceResult.GetError(),
                                                          std::string(instanceResult.GetMessage()));
    }
    impl->instance_ = std::move(instanceResult).Unwrap();

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Vulkan instance created");

    // ── Create surface ──────────────────────────────────────────
    auto surfaceResult = platform::CreateVulkanSurface(impl->instance_.Get(), window);
    if (surfaceResult.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(surfaceResult.GetError(),
                                                          std::string(surfaceResult.GetMessage()));
    }
    impl->surface_ = surfaceResult.Unwrap();
    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Vulkan surface created");

    // ── Select physical device ──────────────────────────────────
    auto physicalDeviceResult =
        SelectPhysicalDevice(impl->instance_.Get(), impl->surface_, adapter);
    if (physicalDeviceResult.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            physicalDeviceResult.GetError(), std::string(physicalDeviceResult.GetMessage()));
    }
    const auto& physicalInfo = physicalDeviceResult.Unwrap();
    impl->physicalDevice_ = physicalInfo.device;
    impl->graphicsQueueFamily_ = physicalInfo.graphicsQueueFamily;
    impl->presentQueueFamily_ = physicalInfo.presentQueueFamily;
    impl->preferredDepthFormat_ = physicalInfo.preferredDepthFormat;
    const bool supportsMemoryBudget =
        VulkanDeviceExtensionSupported(impl->physicalDevice_, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    const bool supportsBufferDeviceAddress = physicalInfo.features12.bufferDeviceAddress == VK_TRUE;
    const VulkanBindlessFeatureSupport bindlessSupport = BuildBindlessFeatureSupport(physicalInfo);
    const bool supportsBindlessBaseline = SupportsVulkanBindlessBaseline(bindlessSupport);
    impl->featureProfile_ = RHIFeatureProfile{
        .backend = Backend::Vulkan,
        .maxPushConstantBytes = physicalInfo.properties.limits.maxPushConstantsSize,
        .maxBindGroups = physicalInfo.properties.limits.maxBoundDescriptorSets,
        .supportsSeparateTextureSampler = false,
        .supportsCombinedImageSampler = true,
        .supportsDedicatedCopyQueue = false,
        .supportsBindless = supportsBindlessBaseline,
        .supportsDeviceLocalHostVisibleMemory = false,
        .supportsBufferDeviceAddress = supportsBufferDeviceAddress,
        .supportsMemoryBudget = supportsMemoryBudget,
        .limits =
            RHIDeviceLimits{
                .nonCoherentAtomSize = physicalInfo.properties.limits.nonCoherentAtomSize,
                .dynamicUniformBufferOffsetAlignment =
                    physicalInfo.properties.limits.minUniformBufferOffsetAlignment,
                .dynamicStorageBufferOffsetAlignment =
                    physicalInfo.properties.limits.minStorageBufferOffsetAlignment,
                .bufferCopyOffsetAlignment =
                    physicalInfo.properties.limits.optimalBufferCopyOffsetAlignment,
                .bufferCopyRowPitchAlignment =
                    physicalInfo.properties.limits.optimalBufferCopyRowPitchAlignment,
                .placedBufferAlignment = physicalInfo.properties.limits.bufferImageGranularity,
                .placedTextureAlignment = physicalInfo.properties.limits.bufferImageGranularity,
                .backingBlockAlignment = physicalInfo.properties.limits.bufferImageGranularity,
            },
    };

    DUCT_LOG_INFO(log::Category{"Vulkan"},
                  "Physical device: '%s', graphicsQueue=%u, presentQueue=%u, dynamicRendering=%d",
                  physicalInfo.properties.deviceName, impl->graphicsQueueFamily_,
                  impl->presentQueueFamily_, physicalInfo.supportsDynamicRendering ? 1 : 0);

    // ── Create logical device ───────────────────────────────────
    // Use separate queue families if they differ.
    std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;
    std::set<std::uint32_t> uniqueQueueFamilies = {impl->graphicsQueueFamily_,
                                                   impl->presentQueueFamily_};

    const float queuePriority = 1.0f;
    for (std::uint32_t qFamily : uniqueQueueFamilies) {
        VkDeviceQueueCreateInfo queueInfo{};
        queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queueInfo.queueFamilyIndex = qFamily;
        queueInfo.queueCount = 1;
        queueInfo.pQueuePriorities = &queuePriority;
        queueCreateInfos.push_back(queueInfo);
    }

    // Enable dynamic rendering (Vulkan 1.3 core feature).
    VkPhysicalDeviceDynamicRenderingFeatures dynamicRenderingFeature{};
    dynamicRenderingFeature.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
    dynamicRenderingFeature.dynamicRendering = VK_TRUE;

    // Enable synchronization2 (Vulkan 1.3 core, needed for dynamic rendering).
    VkPhysicalDeviceSynchronization2Features synchronization2Feature{};
    synchronization2Feature.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES;
    synchronization2Feature.synchronization2 = VK_TRUE;
    synchronization2Feature.pNext = &dynamicRenderingFeature;

    VkPhysicalDeviceVulkan12Features vulkan12Feature{};
    vulkan12Feature.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    vulkan12Feature.bufferDeviceAddress = supportsBufferDeviceAddress ? VK_TRUE : VK_FALSE;
    if (supportsBindlessBaseline) {
        vulkan12Feature.runtimeDescriptorArray = VK_TRUE;
        vulkan12Feature.descriptorBindingPartiallyBound = VK_TRUE;
        vulkan12Feature.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
        vulkan12Feature.descriptorBindingStorageBufferUpdateAfterBind = VK_TRUE;
        vulkan12Feature.descriptorBindingStorageImageUpdateAfterBind = VK_TRUE;
        vulkan12Feature.descriptorBindingVariableDescriptorCount = VK_TRUE;
        vulkan12Feature.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
        vulkan12Feature.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
        vulkan12Feature.shaderStorageBufferArrayNonUniformIndexing = VK_TRUE;
        vulkan12Feature.shaderStorageImageArrayNonUniformIndexing = VK_TRUE;
    }
    vulkan12Feature.pNext = &synchronization2Feature;

    VkPhysicalDeviceFeatures deviceFeatures{};

    VkDeviceCreateInfo deviceCreateInfo{};
    deviceCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    deviceCreateInfo.pNext = &vulkan12Feature;
    deviceCreateInfo.queueCreateInfoCount = static_cast<std::uint32_t>(queueCreateInfos.size());
    deviceCreateInfo.pQueueCreateInfos = queueCreateInfos.data();
    deviceCreateInfo.pEnabledFeatures = &deviceFeatures;

    // Required device extensions.
    std::vector<const char*> deviceExtensions = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
    };
    if (supportsMemoryBudget) {
        deviceExtensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    }

    deviceCreateInfo.enabledExtensionCount = static_cast<std::uint32_t>(deviceExtensions.size());
    deviceCreateInfo.ppEnabledExtensionNames = deviceExtensions.data();

    VkDevice logicalDevice = VK_NULL_HANDLE;
    const VkResult deviceResult =
        vkCreateDevice(impl->physicalDevice_, &deviceCreateInfo, nullptr, &logicalDevice);
    if (deviceResult != VK_SUCCESS) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            ErrorCode::PipelineCreationFailed, BuildVkErrorMessage("vkCreateDevice", deviceResult));
    }
    impl->device_ = logicalDevice;
    auto allocatorInit = impl->gpuAllocator_.Init(VulkanGpuAllocatorInitInfo{
        .instance = impl->instance_.Get(),
        .physicalDevice = impl->physicalDevice_,
        .device = impl->device_,
        .vulkanApiVersion = VK_API_VERSION_1_3,
        .enableMemoryBudget = supportsMemoryBudget,
        .enableBufferDeviceAddress = supportsBufferDeviceAddress,
    });
    if (allocatorInit.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(allocatorInit.GetError(),
                                                          std::string(allocatorInit.GetMessage()));
    }
    impl->featureProfile_.supportsDeviceLocalHostVisibleMemory =
        impl->gpuAllocator_.SupportsDeviceLocalHostVisible();

    // ── Get queues ──────────────────────────────────────────────
    vkGetDeviceQueue(impl->device_, impl->graphicsQueueFamily_, 0, &impl->graphicsQueue_);
    vkGetDeviceQueue(impl->device_, impl->presentQueueFamily_, 0, &impl->presentQueue_);

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "Logical device created");

    // ── Get window framebuffer size ─────────────────────────────
    auto framebufferSize = window.GetFramebufferSize();
    if (framebufferSize.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            framebufferSize.GetError(), std::string(framebufferSize.GetMessage()));
    }
    auto [fbWidth, fbHeight] = framebufferSize.Unwrap();

    // ── Create swapchain ────────────────────────────────────────
    auto swapchainResult = VulkanSwapchain::Create(
        impl->physicalDevice_, impl->device_, impl->surface_, impl->graphicsQueueFamily_,
        impl->presentQueueFamily_, impl->maxFramesInFlight_, config.preferredPresentMode, fbWidth,
        fbHeight);

    if (swapchainResult.IsErr()) {
        return Result<std::unique_ptr<VulkanDevice>>::Err(
            swapchainResult.GetError(), std::string(swapchainResult.GetMessage()));
    }

    impl->swapchain_ = std::make_unique<VulkanSwapchain>(std::move(swapchainResult).Unwrap());
    impl->maxFramesInFlight_ = impl->swapchain_->GetMaxFramesInFlight();
    impl->retirementBuckets_.assign(impl->maxFramesInFlight_, {});
    impl->submittedFrameSerials_.assign(impl->maxFramesInFlight_, 0);
    impl->submittedFrameProgress_.assign(impl->maxFramesInFlight_, {});
    impl->rhiSwapchain_ = std::make_unique<VulkanRHISwapchain>(*impl->swapchain_);

    // ── Build the device ────────────────────────────────────────
    auto device = std::make_unique<VulkanDevice>();
    device->impl_ = std::move(impl);

    DUCT_LOG_INFO(log::Category{"Vulkan"}, "VulkanDevice initialized successfully");
    return Result<std::unique_ptr<VulkanDevice>>::Ok(std::move(device));
}

// ── BeginFrame ──────────────────────────────────────────────────

auto VulkanDevice::BeginFrame() -> Result<void> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("BeginFrame"));
    }

    auto& swapchain = *impl_->swapchain_;

    // Handle explicit resize and deferred suboptimal/out-of-date recreation at the frame boundary.
    if (impl_->framebufferResized_ || swapchain.NeedsRecreation()) {
        const bool explicitResize = impl_->framebufferResized_;
        const std::uint32_t newWidth =
            explicitResize ? impl_->pendingWidth_ : swapchain.GetExtent().width;
        const std::uint32_t newHeight =
            explicitResize ? impl_->pendingHeight_ : swapchain.GetExtent().height;

        if (newWidth == 0 || newHeight == 0) {
            return Result<void>::Err(ErrorCode::SwapchainCreationFailed,
                                     "Cannot recreate swapchain with zero-sized framebuffer");
        }

        DUCT_LOG_INFO(log::Category{"Vulkan"}, "Recreating swapchain: %ux%u", newWidth, newHeight);

        // Wait for device to be idle before destroying old swapchain.
        const VkResult waitIdleResult = vkDeviceWaitIdle(impl_->device_);
        if (waitIdleResult != VK_SUCCESS) {
            impl_->RecordVkFailure("vkDeviceWaitIdle", waitIdleResult);
            return Result<void>::Err(VkResultToErrorCode(waitIdleResult),
                                     BuildVkErrorMessage("vkDeviceWaitIdle", waitIdleResult));
        }
        impl_->gpuIdle_ = true;
        impl_->FlushAllRetiredObjects();
        impl_->currentCommandList_.reset();

        auto recreateResult = swapchain.Recreate(newWidth, newHeight);
        if (recreateResult.IsErr()) {
            return recreateResult;
        }
        impl_->maxFramesInFlight_ = swapchain.GetMaxFramesInFlight();
        impl_->retirementBuckets_.assign(impl_->maxFramesInFlight_, {});
        impl_->submittedFrameSerials_.assign(impl_->maxFramesInFlight_, 0);
        impl_->submittedFrameProgress_.assign(impl_->maxFramesInFlight_, {});
        impl_->framebufferResized_ = false;
        impl_->pendingWidth_ = 0;
        impl_->pendingHeight_ = 0;
        impl_->currentFrameSlot_ = 0;
        impl_->lastSubmittedFrameSlot_ = 0;
    }

    // Wait for current frame fence (prevents CPU from getting too far ahead of GPU).
    auto& frameData = swapchain.GetCurrentFrame();
    const VkResult waitResult =
        vkWaitForFences(impl_->device_, 1, &frameData.inFlightFence, VK_TRUE, UINT64_MAX);
    if (waitResult != VK_SUCCESS) {
        impl_->RecordVkFailure("vkWaitForFences", waitResult);
        return Result<void>::Err(VkResultToErrorCode(waitResult),
                                 BuildVkErrorMessage("vkWaitForFences", waitResult));
    }
    impl_->FlushRetirementBucket(impl_->currentFrameSlot_);
    if (impl_->currentFrameSlot_ < impl_->submittedFrameProgress_.size()) {
        const auto submittedProgress = impl_->submittedFrameProgress_[impl_->currentFrameSlot_];
        if (submittedProgress.value > impl_->completedGpuProgress_.value) {
            impl_->completedGpuProgress_ = submittedProgress;
        }
        impl_->submittedFrameProgress_[impl_->currentFrameSlot_] = {};
    }
    if (impl_->currentFrameSlot_ < impl_->submittedFrameSerials_.size()) {
        impl_->submittedFrameSerials_[impl_->currentFrameSlot_] = 0;
    }
    impl_->UpdateGpuIdleFromSubmittedFrames();

    // Acquire next image.
    auto acquireResult =
        swapchain.AcquireNextImage(frameData.imageAvailableSemaphore, VK_NULL_HANDLE);

    if (acquireResult.IsErr()) {
        if (acquireResult.GetError() == ErrorCode::DeviceLost) {
            impl_->RecordDeviceLost("VulkanDevice::BeginFrame: swapchain image acquire reported "
                                    "device lost");
        }
        // Swapchain out of date — flag for recreation next frame.
        if (swapchain.NeedsRecreation()) {
            impl_->RequestSwapchainRecreationFromCurrentExtent();
        }
        return Result<void>::Err(acquireResult.GetError(), std::string(acquireResult.GetMessage()));
    }

    // Reset only after acquire succeeds. If acquire reports out-of-date, the previous
    // signaled fence must remain signaled so the next frame cannot deadlock.
    const VkResult resetResult = vkResetFences(impl_->device_, 1, &frameData.inFlightFence);
    if (resetResult != VK_SUCCESS) {
        impl_->RecordVkFailure("vkResetFences", resetResult);
        return Result<void>::Err(VkResultToErrorCode(resetResult),
                                 BuildVkErrorMessage("vkResetFences", resetResult));
    }
    impl_->frameInProgress_ = true;
    ++impl_->frameSerial_;

    return Result<void>::Ok();
}

// ── AbortFrame ──────────────────────────────────────────────────

auto VulkanDevice::AbortFrame() noexcept -> void {
    if (!impl_ || !impl_->swapchain_)
        return;

    auto& frameData = impl_->swapchain_->GetCurrentFrame();
    VkSemaphore renderFinishedSem = impl_->swapchain_->GetCurrentRenderFinishedSemaphore();

    VkCommandBuffer cmdBuf = VK_NULL_HANDLE;
    VkResult result = VK_SUCCESS;

    auto transientResult = impl_->EnsureTransientResources();
    if (transientResult.IsErr()) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"}, "AbortFrame transient setup failed: %.*s",
                       static_cast<int>(transientResult.GetMessage().size()),
                       transientResult.GetMessage().data());
        result = VK_ERROR_INITIALIZATION_FAILED;
    } else {
        VkCommandBufferAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocInfo.commandPool = impl_->transientCommandPool_;
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandBufferCount = 1;

        result = vkAllocateCommandBuffers(impl_->device_, &allocInfo, &cmdBuf);
    }

    if (result == VK_SUCCESS) {
        VkCommandBufferBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

        result = vkBeginCommandBuffer(cmdBuf, &beginInfo);
        if (result == VK_SUCCESS) {
            // Barrier: UNDEFINED → PRESENT_SRC_KHR.
            // srcStage/Access = NONE (image just acquired, no prior writes to wait for).
            // dstStage/Access = NONE (present engine reads the image, no memory dependency needed).
            const VkImageMemoryBarrier2 barrier =
                MakeImageBarrier2(impl_->swapchain_->GetCurrentImage(), VK_IMAGE_LAYOUT_UNDEFINED,
                                  VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_NONE,
                                  VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
                                  ImageSubresourceRange(VK_IMAGE_ASPECT_COLOR_BIT));
            CmdImageBarrier2(cmdBuf, barrier);

            result = vkEndCommandBuffer(cmdBuf);
        }
    }

    if (result != VK_SUCCESS) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "AbortFrame failed to record present transition: %s",
                       BuildVkErrorMessage("AbortFrame", result).c_str());
    }

    // Submit: wait on imageAvailableSemaphore before TOP_OF_PIPE, signal renderFinishedSem.
    VkSemaphoreSubmitInfo waitSemInfo{};
    waitSemInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    waitSemInfo.semaphore = frameData.imageAvailableSemaphore;
    waitSemInfo.stageMask = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;

    VkSemaphoreSubmitInfo signalSemInfo{};
    signalSemInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    signalSemInfo.semaphore = renderFinishedSem;
    signalSemInfo.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

    VkCommandBufferSubmitInfo cmdBufInfo{};
    cmdBufInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    cmdBufInfo.commandBuffer = result == VK_SUCCESS ? cmdBuf : VK_NULL_HANDLE;

    VkSubmitInfo2 submitInfo2{};
    submitInfo2.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submitInfo2.waitSemaphoreInfoCount = 1;
    submitInfo2.pWaitSemaphoreInfos = &waitSemInfo;
    submitInfo2.commandBufferInfoCount = result == VK_SUCCESS ? 1u : 0u;
    submitInfo2.pCommandBufferInfos = result == VK_SUCCESS ? &cmdBufInfo : nullptr;
    submitInfo2.signalSemaphoreInfoCount = 1;
    submitInfo2.pSignalSemaphoreInfos = &signalSemInfo;

    const VkResult submitResult =
        vkQueueSubmit2(impl_->graphicsQueue_, 1, &submitInfo2, frameData.inFlightFence);
    if (submitResult != VK_SUCCESS) {
        impl_->RecordVkFailure("vkQueueSubmit2", submitResult);
        impl_->frameInProgress_ = false;
        impl_->currentCommandList_.reset();
        DUCT_LOG_ERROR(log::Category{"Vulkan"}, "AbortFrame submit failed: %s",
                       BuildVkErrorMessage("vkQueueSubmit2", submitResult).c_str());
        auto fenceRecoveryResult = RecreateFrameFenceSignaled(impl_->device_, frameData);
        if (fenceRecoveryResult.IsErr()) {
            DUCT_LOG_ERROR(log::Category{"Vulkan"}, "AbortFrame fence recovery failed: %.*s",
                           static_cast<int>(fenceRecoveryResult.GetMessage().size()),
                           fenceRecoveryResult.GetMessage().data());
        }
        if (cmdBuf != VK_NULL_HANDLE) {
            vkFreeCommandBuffers(impl_->device_, impl_->transientCommandPool_, 1, &cmdBuf);
        }
        return;
    }
    impl_->gpuIdle_ = false;
    const auto submittedProgress = GpuProgressValue{++impl_->gpuProgressCounter_};
    impl_->lastSubmittedGpuProgress_ = submittedProgress;
    if (impl_->currentFrameSlot_ < impl_->submittedFrameProgress_.size()) {
        impl_->submittedFrameProgress_[impl_->currentFrameSlot_] = submittedProgress;
    }
    if (impl_->currentFrameSlot_ < impl_->submittedFrameSerials_.size()) {
        impl_->submittedFrameSerials_[impl_->currentFrameSlot_] = impl_->frameSerial_;
    }
    impl_->frameInProgress_ = false;
    impl_->lastSubmittedFrameSlot_ = impl_->currentFrameSlot_;

    auto presentResult = impl_->swapchain_->Present(impl_->presentQueue_, renderFinishedSem);
    if (presentResult.IsErr()) {
        if (presentResult.GetError() == ErrorCode::DeviceLost) {
            impl_->RecordDeviceLost("VulkanDevice::AbortFrame: present reported device lost");
        }
        if (impl_->swapchain_->NeedsRecreation()) {
            impl_->RequestSwapchainRecreationFromCurrentExtent();
        }
        DUCT_LOG_WARN(log::Category{"Vulkan"}, "AbortFrame present failed: %.*s",
                      static_cast<int>(presentResult.GetMessage().size()),
                      presentResult.GetMessage().data());
    }

    const VkResult waitResult =
        vkWaitForFences(impl_->device_, 1, &frameData.inFlightFence, VK_TRUE, UINT64_MAX);
    if (waitResult != VK_SUCCESS) {
        impl_->RecordVkFailure("vkWaitForFences", waitResult);
        DUCT_LOG_ERROR(log::Category{"Vulkan"}, "AbortFrame fence wait failed: %s",
                       BuildVkErrorMessage("vkWaitForFences", waitResult).c_str());
    }

    if (cmdBuf != VK_NULL_HANDLE) {
        vkFreeCommandBuffers(impl_->device_, impl_->transientCommandPool_, 1, &cmdBuf);
    }

    impl_->currentCommandList_.reset();
    if (impl_->currentFrameSlot_ < impl_->submittedFrameSerials_.size()) {
        impl_->submittedFrameSerials_[impl_->currentFrameSlot_] = 0;
    }
    if (impl_->currentFrameSlot_ < impl_->submittedFrameProgress_.size()) {
        const auto progress = impl_->submittedFrameProgress_[impl_->currentFrameSlot_];
        if (progress.value > impl_->completedGpuProgress_.value) {
            impl_->completedGpuProgress_ = progress;
        }
        impl_->submittedFrameProgress_[impl_->currentFrameSlot_] = {};
    }
    impl_->FlushRetirementBucket(impl_->currentFrameSlot_);
    impl_->UpdateGpuIdleFromSubmittedFrames();
    impl_->AdvanceFrameSlot();
    impl_->swapchain_->AdvanceFrame();
}

// ── ClearAndPresent ─────────────────────────────────────────────

auto VulkanDevice::ClearAndPresent(const ClearColor& color) -> Result<void> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("ClearAndPresent"));
    }

    auto cmdListResult = BeginCommandList();
    if (cmdListResult.IsErr()) {
        AbortFrame();
        return Result<void>::Err(cmdListResult.GetError(), std::string(cmdListResult.GetMessage()));
    }
    auto* cmdList = cmdListResult.Unwrap();

    // Begin recording.
    auto beginResult = cmdList->Begin();
    if (beginResult.IsErr()) {
        AbortFrame();
        return beginResult;
    }

    // Begin rendering (handles UNDEFINED→COLOR_ATTACHMENT barrier internally).
    RenderingInfo renderingInfo{};
    renderingInfo.colorAttachment.format = FromVkSwapchainFormat(impl_->swapchain_->GetFormat());
    renderingInfo.colorAttachment.clearColor = color;
    renderingInfo.renderWidth = impl_->swapchain_->GetExtent().width;
    renderingInfo.renderHeight = impl_->swapchain_->GetExtent().height;

    auto renderResult = cmdList->BeginRendering(renderingInfo);
    if (renderResult.IsErr()) {
        AbortFrame();
        return renderResult;
    }

    auto endRenderResult = cmdList->EndRendering();
    if (endRenderResult.IsErr()) {
        AbortFrame();
        return endRenderResult;
    }

    // End recording.
    auto endResult = cmdList->End();
    if (endResult.IsErr()) {
        AbortFrame();
        return endResult;
    }

    return SubmitAndPresent(*cmdList);
}

// ── SubmitAndPresent ────────────────────────────────────────────

auto VulkanDevice::SubmitAndPresent(RHICommandList& cmdList) -> Result<void> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("SubmitAndPresent"));
    }

    // Verify the command list is the one created by BeginCommandList for the current frame.
    if (!impl_->currentCommandList_ || &cmdList != impl_->currentCommandList_.get()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SubmitAndPresent: command list not from this device/frame");
    }

    auto* vkCmdList = impl_->currentCommandList_.get();

    // Submit command buffer.
    auto& frameData = impl_->swapchain_->GetCurrentFrame();

    VkSemaphore renderFinishedSem = impl_->swapchain_->GetCurrentRenderFinishedSemaphore();
    VkCommandBuffer cmdBuf = vkCmdList->GetVkCommandBuffer();

    // Submit: wait on imageAvailableSemaphore before COLOR_ATTACHMENT_OUTPUT, signal
    // renderFinishedSem.
    VkSemaphoreSubmitInfo waitSemInfo{};
    waitSemInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    waitSemInfo.semaphore = frameData.imageAvailableSemaphore;
    waitSemInfo.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

    VkSemaphoreSubmitInfo signalSemInfo{};
    signalSemInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    signalSemInfo.semaphore = renderFinishedSem;
    signalSemInfo.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

    VkCommandBufferSubmitInfo cmdBufInfo{};
    cmdBufInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    cmdBufInfo.commandBuffer = cmdBuf;

    VkSubmitInfo2 submitInfo2{};
    submitInfo2.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submitInfo2.waitSemaphoreInfoCount = 1;
    submitInfo2.pWaitSemaphoreInfos = &waitSemInfo;
    submitInfo2.commandBufferInfoCount = 1;
    submitInfo2.pCommandBufferInfos = &cmdBufInfo;
    submitInfo2.signalSemaphoreInfoCount = 1;
    submitInfo2.pSignalSemaphoreInfos = &signalSemInfo;

    const VkResult submitResult =
        vkQueueSubmit2(impl_->graphicsQueue_, 1, &submitInfo2, frameData.inFlightFence);
    if (submitResult != VK_SUCCESS) {
        impl_->RecordVkFailure("vkQueueSubmit2", submitResult);
        impl_->frameInProgress_ = false;
        impl_->currentCommandList_.reset();
        auto fenceRecoveryResult = RecreateFrameFenceSignaled(impl_->device_, frameData);
        if (fenceRecoveryResult.IsErr()) {
            return Result<void>::Err(fenceRecoveryResult.GetError(),
                                     BuildVkErrorMessage("vkQueueSubmit2", submitResult) +
                                         "; frame fence recovery failed: " +
                                         std::string(fenceRecoveryResult.GetMessage()));
        }
        return Result<void>::Err(VkResultToErrorCode(submitResult),
                                 BuildVkErrorMessage("vkQueueSubmit2", submitResult));
    }
    impl_->gpuIdle_ = false;
    const auto submittedProgress = GpuProgressValue{++impl_->gpuProgressCounter_};
    impl_->lastSubmittedGpuProgress_ = submittedProgress;
    if (impl_->currentFrameSlot_ < impl_->submittedFrameProgress_.size()) {
        impl_->submittedFrameProgress_[impl_->currentFrameSlot_] = submittedProgress;
    }
    if (impl_->currentFrameSlot_ < impl_->submittedFrameSerials_.size()) {
        impl_->submittedFrameSerials_[impl_->currentFrameSlot_] = impl_->frameSerial_;
    }
    impl_->frameInProgress_ = false;
    impl_->lastSubmittedFrameSlot_ = impl_->currentFrameSlot_;
    for (const auto& pending : vkCmdList->GetPendingTextureLayouts()) {
        SetTextureLayout(pending.first, pending.second);
    }

    // Present.
    auto presentResult = impl_->swapchain_->Present(impl_->presentQueue_, renderFinishedSem);
    if (presentResult.IsErr()) {
        if (presentResult.GetError() == ErrorCode::DeviceLost) {
            impl_->RecordDeviceLost("VulkanDevice::SubmitAndPresent: present reported device lost");
        }
        if (impl_->swapchain_->NeedsRecreation()) {
            impl_->RequestSwapchainRecreationFromCurrentExtent();
        }
        impl_->FinishSubmittedFrame();
        return presentResult;
    }

    impl_->FinishSubmittedFrame();

    return Result<void>::Ok();
}

// ── WaitIdle ────────────────────────────────────────────────────

void VulkanDevice::WaitIdle() noexcept {
    if (impl_ && impl_->device_ != VK_NULL_HANDLE) {
        const VkResult waitResult = vkDeviceWaitIdle(impl_->device_);
        impl_->RecordVkFailure("vkDeviceWaitIdle", waitResult);
        impl_->gpuIdle_ = true;
        impl_->completedGpuProgress_ = impl_->lastSubmittedGpuProgress_;
        std::fill(impl_->submittedFrameSerials_.begin(), impl_->submittedFrameSerials_.end(), 0);
        std::fill(impl_->submittedFrameProgress_.begin(), impl_->submittedFrameProgress_.end(),
                  GpuProgressValue{});
        impl_->FlushAllRetiredObjects();
    }
}

auto VulkanDevice::WaitForFrameCompletion(FrameResourceContext context) -> Result<void> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("WaitForFrameCompletion"));
    }
    if (context.framesInFlight != impl_->maxFramesInFlight_) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "WaitForFrameCompletion: frame-resource context framesInFlight does not match device");
    }
    if (context.frameSlot >= impl_->maxFramesInFlight_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WaitForFrameCompletion: frame slot is out of range");
    }
    if (context.frameSerial == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WaitForFrameCompletion: frame serial must be non-zero");
    }
    if (context.frameSlot >= impl_->submittedFrameSerials_.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WaitForFrameCompletion: frame slot is not tracked");
    }

    const auto submittedSerial = impl_->submittedFrameSerials_[context.frameSlot];
    if (submittedSerial == 0 || submittedSerial > context.frameSerial) {
        return Result<void>::Ok();
    }
    if (submittedSerial < context.frameSerial) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "WaitForFrameCompletion: requested frame serial was never submitted for this slot");
    }

    auto* frameData = impl_->swapchain_->GetFrame(context.frameSlot);
    if (frameData == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WaitForFrameCompletion: frame slot is not owned by swapchain");
    }

    const VkResult waitResult =
        vkWaitForFences(impl_->device_, 1, &frameData->inFlightFence, VK_TRUE, UINT64_MAX);
    if (waitResult != VK_SUCCESS) {
        impl_->RecordVkFailure("vkWaitForFences", waitResult);
        return Result<void>::Err(VkResultToErrorCode(waitResult),
                                 BuildVkErrorMessage("vkWaitForFences", waitResult));
    }

    impl_->FlushRetirementBucket(context.frameSlot);
    if (context.frameSlot < impl_->submittedFrameProgress_.size()) {
        const auto progress = impl_->submittedFrameProgress_[context.frameSlot];
        if (progress.value > impl_->completedGpuProgress_.value) {
            impl_->completedGpuProgress_ = progress;
        }
        impl_->submittedFrameProgress_[context.frameSlot] = {};
    }
    impl_->submittedFrameSerials_[context.frameSlot] = 0;
    impl_->UpdateGpuIdleFromSubmittedFrames();
    return Result<void>::Ok();
}

auto VulkanDevice::GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue {
    return impl_ ? impl_->lastSubmittedGpuProgress_ : GpuProgressValue{};
}

auto VulkanDevice::GetCompletedGpuProgress() const noexcept -> GpuProgressValue {
    return impl_ ? impl_->completedGpuProgress_ : GpuProgressValue{};
}

auto VulkanDevice::IsGpuProgressRetired(GpuProgressValue value) const noexcept -> bool {
    return value.value <= GetCompletedGpuProgress().value;
}

auto VulkanDevice::IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
    GpuQueueClass queue, const char* debugName) -> Result<GpuRetirementToken> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<GpuRetirementToken>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<GpuRetirementToken>::Err(ErrorCode::DeviceLost,
                                               impl_->DeviceLostMessage("GpuRetirementToken"));
    }
    if (impl_->frameInProgress_) {
        return Result<GpuRetirementToken>::Err(
            ErrorCode::InvalidData,
            std::string(debugName != nullptr ? debugName : "GpuRetirementToken") +
                ": cannot issue an already-completed retirement token while a frame is in "
                "progress");
    }
    for (std::uint32_t frameSlot = 0; frameSlot < impl_->submittedFrameSerials_.size() &&
                                      frameSlot < impl_->submittedFrameProgress_.size();
         ++frameSlot) {
        if (impl_->submittedFrameSerials_[frameSlot] == 0) {
            continue;
        }
        if (!impl_->swapchain_) {
            return Result<GpuRetirementToken>::Err(
                ErrorCode::InvalidData,
                std::string(debugName != nullptr ? debugName : "GpuRetirementToken") +
                    ": cannot validate submitted frame progress without a swapchain");
        }
        auto* frameData = impl_->swapchain_->GetFrame(frameSlot);
        if (frameData == nullptr) {
            return Result<GpuRetirementToken>::Err(
                ErrorCode::InvalidData,
                std::string(debugName != nullptr ? debugName : "GpuRetirementToken") +
                    ": cannot validate submitted frame progress for an invalid frame slot");
        }
        const VkResult fenceStatus = vkGetFenceStatus(impl_->device_, frameData->inFlightFence);
        if (fenceStatus == VK_NOT_READY) {
            return Result<GpuRetirementToken>::Err(
                ErrorCode::InvalidData,
                std::string(debugName != nullptr ? debugName : "GpuRetirementToken") +
                    ": cannot issue an already-completed retirement token while submitted GPU "
                    "work is still in flight");
        }
        if (fenceStatus != VK_SUCCESS) {
            impl_->RecordVkFailure("vkGetFenceStatus", fenceStatus);
            return Result<GpuRetirementToken>::Err(
                VkResultToErrorCode(fenceStatus),
                BuildVkErrorMessage("vkGetFenceStatus", fenceStatus));
        }
        const auto progress = impl_->submittedFrameProgress_[frameSlot];
        if (progress.value > impl_->completedGpuProgress_.value) {
            impl_->completedGpuProgress_ = progress;
        }
        impl_->submittedFrameSerials_[frameSlot] = 0;
        impl_->submittedFrameProgress_[frameSlot] = {};
        impl_->FlushRetirementBucket(frameSlot);
    }
    impl_->UpdateGpuIdleFromSubmittedFrames();
    if (impl_->lastSubmittedGpuProgress_.value > impl_->completedGpuProgress_.value) {
        return Result<GpuRetirementToken>::Err(
            ErrorCode::InvalidData,
            std::string(debugName != nullptr ? debugName : "GpuRetirementToken") +
                ": cannot issue an already-completed retirement token while submitted GPU work "
                "is still in flight");
    }

    const auto progress = GpuProgressValue{++impl_->gpuProgressCounter_};
    impl_->lastSubmittedGpuProgress_ = progress;
    impl_->completedGpuProgress_ = progress;
    return Result<GpuRetirementToken>::Ok(GpuRetirementToken{
        .queue = queue,
        .progress = progress,
        .frameSerial = impl_->frameSerial_,
    });
}

auto VulkanDevice::CaptureResourceLeakReport() const -> RhiResourceLeakReport {
    RhiResourceLeakReport report;
    if (!impl_) {
        return report;
    }
    for (std::uint32_t index = 0; index < impl_->buffers_.size(); ++index) {
        const auto& entry = impl_->buffers_[index];
        if (!entry.inUse || entry.backingBlock.IsValid()) {
            continue;
        }
        report.committedResources.push_back(RhiLiveResourceRecord{
            .owner = "RHI/Vulkan",
            .handleKind = "Buffer",
            .debugName =
                entry.desc.debugName == nullptr ? std::string{} : std::string(entry.desc.debugName),
            .bytes = entry.desc.size,
            .handleIndex = index,
            .handleGeneration = entry.generation,
            .lateDestroy = entry.retiring,
        });
    }
    for (std::uint32_t index = 0; index < impl_->textures_.size(); ++index) {
        const auto& entry = impl_->textures_[index];
        if (!entry.inUse || entry.backingBlock.IsValid()) {
            continue;
        }
        report.committedResources.push_back(RhiLiveResourceRecord{
            .owner = "RHI/Vulkan",
            .handleKind = "Texture",
            .debugName = entry.debugName,
            .bytes = ApproxTextureBytes(entry.desc),
            .handleIndex = index,
            .handleGeneration = entry.generation,
            .lateDestroy = entry.retiring,
        });
    }
    for (std::uint32_t index = 0; index < impl_->backingBlocks_.size(); ++index) {
        const auto& entry = impl_->backingBlocks_[index];
        if (!entry.inUse) {
            continue;
        }
        report.backingResources.push_back(RhiLiveResourceRecord{
            .owner = "RHI/Vulkan",
            .handleKind = "BackingBlock",
            .debugName = entry.debugName,
            .bytes = entry.desc.size,
            .handleIndex = index,
            .handleGeneration = entry.generation,
            .lateDestroy = entry.livePlacedResourceCount > 0,
        });
    }
    return report;
}

// ── OnFramebufferResize ─────────────────────────────────────────

void VulkanDevice::OnFramebufferResize(std::uint32_t width, std::uint32_t height) {
    if (!impl_)
        return;

    impl_->framebufferResized_ = true;
    impl_->pendingWidth_ = width;
    impl_->pendingHeight_ = height;
}

// ── GetSwapchain ────────────────────────────────────────────────

auto VulkanDevice::GetSwapchain() const -> Result<std::reference_wrapper<const RHISwapchain>> {
    if (!impl_ || !impl_->rhiSwapchain_) {
        return Result<std::reference_wrapper<const RHISwapchain>>::Err(ErrorCode::Unknown,
                                                                       "Swapchain not available");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<std::reference_wrapper<const RHISwapchain>>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetSwapchain"));
    }
    return Result<std::reference_wrapper<const RHISwapchain>>::Ok(std::cref(*impl_->rhiSwapchain_));
}

// ── GetFrameResourceContext ──────────────────────────────────────

auto VulkanDevice::GetFrameResourceContext() const -> Result<FrameResourceContext> {
    if (!impl_) {
        return Result<FrameResourceContext>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<FrameResourceContext>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetFrameResourceContext"));
    }
    if (!impl_->frameInProgress_) {
        return Result<FrameResourceContext>::Err(
            ErrorCode::InvalidData,
            "GetFrameResourceContext: no frame in progress. "
            "Call BeginFrame() before querying the frame-resource context.");
    }
    return Result<FrameResourceContext>::Ok(FrameResourceContext{
        .frameSlot = impl_->currentFrameSlot_,
        .framesInFlight = impl_->maxFramesInFlight_,
        .frameSerial = impl_->frameSerial_,
    });
}

// ── BeginCommandList ──────────────────────────────────────────────

auto VulkanDevice::BeginCommandList() -> Result<RHICommandList*> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<RHICommandList*>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<RHICommandList*>::Err(ErrorCode::DeviceLost,
                                            impl_->DeviceLostMessage("BeginCommandList"));
    }

    auto& swapchain = *impl_->swapchain_;
    auto& frameData = swapchain.GetCurrentFrame();

    // Reset the command pool for this frame's command buffer.
    VkResult result = vkResetCommandPool(impl_->device_, frameData.commandPool, 0);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkResetCommandPool", result);
        return Result<RHICommandList*>::Err(VkResultToErrorCode(result),
                                            BuildVkErrorMessage("vkResetCommandPool", result));
    }

    // Create a new command list borrowing the current frame's command buffer.
    impl_->currentCommandList_ = std::make_unique<VulkanCommandList>(
        *this, frameData.commandBuffer, swapchain.GetCurrentImage(),
        swapchain.GetCurrentImageView(), swapchain.GetExtent());

    return Result<RHICommandList*>::Ok(impl_->currentCommandList_.get());
}

// ── Vulkan-specific accessors ───────────────────────────────────

VkDevice VulkanDevice::GetVkDevice() const noexcept {
    return impl_ ? impl_->device_ : VK_NULL_HANDLE;
}

VkPhysicalDevice VulkanDevice::GetVkPhysicalDevice() const noexcept {
    return impl_ ? impl_->physicalDevice_ : VK_NULL_HANDLE;
}

VkInstance VulkanDevice::GetVkInstance() const noexcept {
    return impl_ ? impl_->instance_.Get() : VK_NULL_HANDLE;
}

std::uint32_t VulkanDevice::GetGraphicsQueueFamily() const noexcept {
    return impl_ ? impl_->graphicsQueueFamily_ : 0;
}

VkFormat VulkanDevice::GetSwapchainFormat() const noexcept {
    return (impl_ && impl_->swapchain_) ? impl_->swapchain_->GetFormat() : VK_FORMAT_UNDEFINED;
}

// ── Resource creation ────────────────────────────────────────────

auto VulkanDevice::CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<BufferHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<BufferHandle>::Err(ErrorCode::DeviceLost,
                                         impl_->DeviceLostMessage("CreateBuffer"));
    }

    auto bufferResult = VulkanBuffer::Create(impl_->gpuAllocator_, impl_->device_, desc);
    if (bufferResult.IsErr()) {
        return Result<BufferHandle>::Err(bufferResult.GetError(),
                                         std::string(bufferResult.GetMessage()));
    }

    auto buffer = std::move(bufferResult).Unwrap();

    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    if (!impl_->freeBufferIndices_.empty()) {
        index = impl_->freeBufferIndices_.back();
        impl_->freeBufferIndices_.pop_back();
        generation = ++impl_->buffers_[index].generation;
        impl_->buffers_[index].buffer = std::move(buffer);
        impl_->buffers_[index].desc = desc;
        impl_->buffers_[index].backingBlock = RhiBackingBlockHandle{};
        impl_->buffers_[index].inUse = true;
        impl_->buffers_[index].retiring = false;
    } else {
        index = static_cast<std::uint32_t>(impl_->buffers_.size());
        generation = 0;
        impl_->buffers_.push_back(
            {std::move(buffer), generation, desc, RhiBackingBlockHandle{}, true, false});
    }

    return Result<BufferHandle>::Ok(BufferHandle(index, generation));
}

auto VulkanDevice::AllocateBackingBlock(const RhiBackingBlockDesc& desc)
    -> Result<RhiBackingBlockHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<RhiBackingBlockHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<RhiBackingBlockHandle>::Err(ErrorCode::DeviceLost,
                                                  impl_->DeviceLostMessage("AllocateBackingBlock"));
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<RhiBackingBlockHandle>::Err(validation.GetError(),
                                                  std::string(validation.GetMessage()));
    }
    auto allocationResult = impl_->gpuAllocator_.AllocateBackingBlock(desc);
    if (allocationResult.IsErr()) {
        return Result<RhiBackingBlockHandle>::Err(allocationResult.GetError(),
                                                  std::string(allocationResult.GetMessage()));
    }

    Impl::BackingBlockEntry entry;
    entry.allocation = std::move(allocationResult).Unwrap();
    entry.desc = desc;
    entry.debugName = desc.debugName != nullptr ? desc.debugName : "";
    entry.inUse = true;

    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    if (!impl_->freeBackingBlockIndices_.empty()) {
        index = impl_->freeBackingBlockIndices_.back();
        impl_->freeBackingBlockIndices_.pop_back();
        generation = ++impl_->backingBlocks_[index].generation;
        entry.generation = generation;
        impl_->backingBlocks_[index] = std::move(entry);
    } else {
        index = static_cast<std::uint32_t>(impl_->backingBlocks_.size());
        entry.generation = generation;
        impl_->backingBlocks_.push_back(std::move(entry));
    }
    return Result<RhiBackingBlockHandle>::Ok(RhiBackingBlockHandle(index, generation));
}

void VulkanDevice::ReleaseBackingBlock(RhiBackingBlockHandle handle) noexcept {
    if (!impl_ || !handle.IsValid() || handle.index >= impl_->backingBlocks_.size()) {
        return;
    }
    auto& entry = impl_->backingBlocks_[handle.index];
    if (!entry.inUse || entry.generation != handle.generation) {
        return;
    }
    if (entry.livePlacedResourceCount != 0) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "ReleaseBackingBlock rejected backing block with %u live placed resources: "
                       "name=%s",
                       entry.livePlacedResourceCount,
                       entry.debugName.empty() ? "(unnamed)" : entry.debugName.c_str());
        return;
    }
    impl_->gpuAllocator_.Release(entry.allocation);
    entry.desc = RhiBackingBlockDesc{};
    entry.debugName.clear();
    entry.inUse = false;
    ++entry.generation;
    impl_->freeBackingBlockIndices_.push_back(handle.index);
}

auto VulkanDevice::CreatePlacedBuffer(const RhiPlacedBufferDesc& desc) -> Result<BufferHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<BufferHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<BufferHandle>::Err(ErrorCode::DeviceLost,
                                         impl_->DeviceLostMessage("CreatePlacedBuffer"));
    }
    if (!desc.backingBlock.IsValid() || desc.backingBlock.index >= impl_->backingBlocks_.size()) {
        return Result<BufferHandle>::Err(ErrorCode::InvalidData,
                                         "CreatePlacedBuffer: backing block handle is invalid");
    }
    auto& backing = impl_->backingBlocks_[desc.backingBlock.index];
    if (!backing.inUse || backing.generation != desc.backingBlock.generation) {
        return Result<BufferHandle>::Err(ErrorCode::InvalidData,
                                         "CreatePlacedBuffer: backing block handle is stale");
    }
    auto validation = Validate(desc, backing.desc);
    if (validation.IsErr()) {
        return Result<BufferHandle>::Err(validation.GetError(),
                                         std::string(validation.GetMessage()));
    }

    auto bufferResult = VulkanBuffer::CreatePlaced(impl_->gpuAllocator_, impl_->device_,
                                                   backing.allocation, desc.offset, desc.buffer);
    if (bufferResult.IsErr()) {
        return Result<BufferHandle>::Err(bufferResult.GetError(),
                                         std::string(bufferResult.GetMessage()));
    }

    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    if (!impl_->freeBufferIndices_.empty()) {
        index = impl_->freeBufferIndices_.back();
        impl_->freeBufferIndices_.pop_back();
        generation = ++impl_->buffers_[index].generation;
        impl_->buffers_[index].buffer = std::move(bufferResult).Unwrap();
        impl_->buffers_[index].desc = desc.buffer;
        impl_->buffers_[index].backingBlock = desc.backingBlock;
        impl_->buffers_[index].inUse = true;
        impl_->buffers_[index].retiring = false;
    } else {
        index = static_cast<std::uint32_t>(impl_->buffers_.size());
        impl_->buffers_.push_back({std::move(bufferResult).Unwrap(), generation, desc.buffer,
                                   desc.backingBlock, true, false});
    }
    ++backing.livePlacedResourceCount;
    return Result<BufferHandle>::Ok(BufferHandle(index, generation));
}

auto VulkanDevice::CreatePlacedTexture(const RhiPlacedTextureDesc& desc) -> Result<TextureHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<TextureHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<TextureHandle>::Err(ErrorCode::DeviceLost,
                                          impl_->DeviceLostMessage("CreatePlacedTexture"));
    }
    if (!desc.backingBlock.IsValid() || desc.backingBlock.index >= impl_->backingBlocks_.size()) {
        return Result<TextureHandle>::Err(ErrorCode::InvalidData,
                                          "CreatePlacedTexture: backing block handle is invalid");
    }
    auto& backing = impl_->backingBlocks_[desc.backingBlock.index];
    if (!backing.inUse || backing.generation != desc.backingBlock.generation) {
        return Result<TextureHandle>::Err(ErrorCode::InvalidData,
                                          "CreatePlacedTexture: backing block handle is stale");
    }
    auto validation = Validate(desc, backing.desc);
    if (validation.IsErr()) {
        return Result<TextureHandle>::Err(validation.GetError(),
                                          std::string(validation.GetMessage()));
    }

    auto textureResult = VulkanTexture::CreatePlaced(impl_->gpuAllocator_, impl_->device_,
                                                     backing.allocation, desc.offset, desc.texture);
    if (textureResult.IsErr()) {
        return Result<TextureHandle>::Err(textureResult.GetError(),
                                          std::string(textureResult.GetMessage()));
    }

    TextureDesc storedDesc = desc.texture;
    storedDesc.debugName = nullptr;
    const std::string debugName = desc.texture.debugName ? desc.texture.debugName : "";

    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    if (!impl_->freeTextureIndices_.empty()) {
        index = impl_->freeTextureIndices_.back();
        impl_->freeTextureIndices_.pop_back();
        generation = ++impl_->textures_[index].generation;
        impl_->textures_[index].texture = std::move(textureResult).Unwrap();
        impl_->textures_[index].desc = storedDesc;
        impl_->textures_[index].debugName = debugName;
        impl_->textures_[index].backingBlock = desc.backingBlock;
        impl_->textures_[index].layout = VK_IMAGE_LAYOUT_UNDEFINED;
        impl_->textures_[index].inUse = true;
        impl_->textures_[index].retiring = false;
    } else {
        index = static_cast<std::uint32_t>(impl_->textures_.size());
        Impl::TextureEntry entry;
        entry.texture = std::move(textureResult).Unwrap();
        entry.generation = generation;
        entry.desc = storedDesc;
        entry.debugName = debugName;
        entry.backingBlock = desc.backingBlock;
        entry.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        entry.inUse = true;
        impl_->textures_.push_back(std::move(entry));
    }
    ++backing.livePlacedResourceCount;
    return Result<TextureHandle>::Ok(TextureHandle(index, generation));
}

void VulkanDevice::DestroyBuffer(BufferHandle handle) noexcept {
    if (!impl_ || !handle.IsValid())
        return;
    if (handle.index >= impl_->buffers_.size())
        return;

    auto& entry = impl_->buffers_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring)
        return; // stale handle

    ++entry.generation; // invalidate old handles immediately
    entry.retiring = true;

    if (impl_->CanDestroyImmediately()) {
        impl_->DestroyBufferNow(handle.index);
        return;
    }

    impl_->QueueRetiredObject(Impl::RetiredObjectKind::Buffer, handle.index);
}

auto VulkanDevice::GetBuffer(BufferHandle handle) -> Result<std::reference_wrapper<VulkanBuffer>> {
    if (!impl_ || !handle.IsValid()) {
        return Result<std::reference_wrapper<VulkanBuffer>>::Err(ErrorCode::InvalidData,
                                                                 "Invalid buffer handle");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<std::reference_wrapper<VulkanBuffer>>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetBuffer"));
    }
    if (handle.index >= impl_->buffers_.size()) {
        return Result<std::reference_wrapper<VulkanBuffer>>::Err(
            ErrorCode::InvalidData, "Buffer handle index is out of range");
    }
    auto& entry = impl_->buffers_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring ||
        !entry.buffer.IsValid()) {
        return Result<std::reference_wrapper<VulkanBuffer>>::Err(
            ErrorCode::InvalidData, "Buffer handle is stale or destroyed");
    }
    return Result<std::reference_wrapper<VulkanBuffer>>::Ok(std::ref(entry.buffer));
}

// ── Shader module ────────────────────────────────────────────────

auto VulkanDevice::CreateShaderModule(const ShaderModuleDesc& desc) -> Result<ShaderHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<ShaderHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<ShaderHandle>::Err(ErrorCode::DeviceLost,
                                         impl_->DeviceLostMessage("CreateShaderModule"));
    }

    // Validate descriptor.
    auto validationResult = rhi::Validate(desc);
    if (validationResult.IsErr()) {
        return Result<ShaderHandle>::Err(validationResult.GetError(),
                                         std::string(validationResult.GetMessage()));
    }
    if (desc.format != ShaderBytecodeFormat::Spirv) {
        return Result<ShaderHandle>::Err(
            ErrorCode::InvalidData,
            "VulkanDevice::CreateShaderModule: only SPIR-V bytecode is supported");
    }

    VkShaderStageFlagBits vkStage = ToVkShaderStage(desc.stage);

    auto shaderResult = VulkanShaderModule::Create(impl_->device_, vkStage, desc.bytecode,
                                                   desc.entryPoint, desc.debugName);
    if (shaderResult.IsErr()) {
        return Result<ShaderHandle>::Err(shaderResult.GetError(),
                                         std::string(shaderResult.GetMessage()));
    }

    auto shader = std::move(shaderResult).Unwrap();

    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    if (!impl_->freeShaderIndices_.empty()) {
        index = impl_->freeShaderIndices_.back();
        impl_->freeShaderIndices_.pop_back();
        generation = ++impl_->shaders_[index].generation;
        impl_->shaders_[index].shader = std::move(shader);
    } else {
        index = static_cast<std::uint32_t>(impl_->shaders_.size());
        generation = 0;
        impl_->shaders_.push_back({std::move(shader), generation});
    }

    return Result<ShaderHandle>::Ok(ShaderHandle(index, generation));
}

void VulkanDevice::DestroyShaderModule(ShaderHandle handle) noexcept {
    if (!impl_ || !handle.IsValid())
        return;
    if (handle.index >= impl_->shaders_.size())
        return;

    auto& entry = impl_->shaders_[handle.index];
    if (entry.generation != handle.generation)
        return; // stale handle

    entry.shader = VulkanShaderModule{}; // destroy the Vulkan shader module
    ++entry.generation;                  // invalidate old handles
    impl_->freeShaderIndices_.push_back(handle.index);
}

auto VulkanDevice::GetShaderModule(ShaderHandle handle)
    -> Result<std::reference_wrapper<VulkanShaderModule>> {
    if (!impl_ || !handle.IsValid()) {
        return Result<std::reference_wrapper<VulkanShaderModule>>::Err(ErrorCode::InvalidData,
                                                                       "Invalid shader handle");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<std::reference_wrapper<VulkanShaderModule>>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetShaderModule"));
    }
    if (handle.index >= impl_->shaders_.size()) {
        return Result<std::reference_wrapper<VulkanShaderModule>>::Err(
            ErrorCode::InvalidData, "Shader handle index is out of range");
    }
    auto& entry = impl_->shaders_[handle.index];
    if (entry.generation != handle.generation || !entry.shader.IsValid()) {
        return Result<std::reference_wrapper<VulkanShaderModule>>::Err(
            ErrorCode::InvalidData, "Shader handle is stale or destroyed");
    }
    return Result<std::reference_wrapper<VulkanShaderModule>>::Ok(std::ref(entry.shader));
}

// ── Pipeline layout ──────────────────────────────────────────────

auto VulkanDevice::CreatePipelineLayout(const PipelineLayoutDesc& desc) -> Result<PipelineHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<PipelineHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<PipelineHandle>::Err(ErrorCode::DeviceLost,
                                           impl_->DeviceLostMessage("CreatePipelineLayout"));
    }

    // Validate push constant ranges.
    auto pcValidation = rhi::Validate(desc);
    if (pcValidation.IsErr()) {
        return Result<PipelineHandle>::Err(pcValidation.GetError(),
                                           std::string(pcValidation.GetMessage()));
    }

    if (desc.bindGroupLayouts.size() > impl_->featureProfile_.maxBindGroups) {
        return Result<PipelineHandle>::Err(
            ErrorCode::InvalidData,
            "PipelineLayoutDesc: bind group layout count exceeds Vulkan device limit");
    }

    const auto maxPushConstantBytes = impl_->featureProfile_.maxPushConstantBytes;
    for (const auto& pcRange : desc.pushConstantRanges) {
        const auto end =
            static_cast<std::uint64_t>(pcRange.offset) + static_cast<std::uint64_t>(pcRange.size);
        if (end > maxPushConstantBytes) {
            return Result<PipelineHandle>::Err(
                ErrorCode::InvalidData,
                "PipelineLayoutDesc: push constant range exceeds Vulkan device limit");
        }
    }

    std::vector<VkDescriptorSetLayout> vkLayouts;
    vkLayouts.reserve(desc.bindGroupLayouts.size());
    std::vector<BindGroupLayoutHandle> bindGroupLayouts;
    bindGroupLayouts.reserve(desc.bindGroupLayouts.size());
    for (const auto& descriptorLayout : desc.bindGroupLayouts) {
        auto layoutResult = GetDescriptorLayout(descriptorLayout);
        if (layoutResult.IsErr()) {
            return Result<PipelineHandle>::Err(layoutResult.GetError(),
                                               "PipelineLayoutDesc: " +
                                                   std::string(layoutResult.GetMessage()));
        }
        vkLayouts.push_back(layoutResult.Unwrap().get().GetVkDescriptorSetLayout());
        bindGroupLayouts.push_back(descriptorLayout);
    }

    // Convert RHI push constant ranges to Vulkan push constant ranges.
    std::vector<VkPushConstantRange> vkPushConstantRanges;
    vkPushConstantRanges.reserve(desc.pushConstantRanges.size());
    for (const auto& pcRange : desc.pushConstantRanges) {
        VkPushConstantRange vkRange{};
        vkRange.stageFlags = ToVkShaderStageFlags(pcRange.stages);
        vkRange.offset = pcRange.offset;
        vkRange.size = pcRange.size;
        vkPushConstantRanges.push_back(vkRange);
    }

    auto layoutResult = VulkanPipelineLayout::Create(
        impl_->device_, vkLayouts, vkPushConstantRanges, desc.pushConstantRanges, desc.debugName);
    if (layoutResult.IsErr()) {
        return Result<PipelineHandle>::Err(layoutResult.GetError(),
                                           std::string(layoutResult.GetMessage()));
    }

    auto layout = std::move(layoutResult).Unwrap();

    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    if (!impl_->freePipelineLayoutIndices_.empty()) {
        index = impl_->freePipelineLayoutIndices_.back();
        impl_->freePipelineLayoutIndices_.pop_back();
        generation = ++impl_->pipelineLayouts_[index].generation;
        impl_->pipelineLayouts_[index].layout = std::move(layout);
        impl_->pipelineLayouts_[index].bindGroupLayouts = std::move(bindGroupLayouts);
    } else {
        index = static_cast<std::uint32_t>(impl_->pipelineLayouts_.size());
        generation = 0;
        impl_->pipelineLayouts_.push_back(
            {std::move(layout), std::move(bindGroupLayouts), generation});
    }

    return Result<PipelineHandle>::Ok(PipelineHandle(index, generation));
}

void VulkanDevice::DestroyPipelineLayout(PipelineHandle handle) noexcept {
    if (!impl_ || !handle.IsValid())
        return;
    if (handle.index >= impl_->pipelineLayouts_.size())
        return;

    auto& entry = impl_->pipelineLayouts_[handle.index];
    if (entry.generation != handle.generation)
        return; // stale handle

    entry.layout = VulkanPipelineLayout{}; // destroy the Vulkan pipeline layout
    entry.bindGroupLayouts.clear();
    ++entry.generation; // invalidate old handles
    impl_->freePipelineLayoutIndices_.push_back(handle.index);
}

auto VulkanDevice::GetPipelineLayout(PipelineHandle handle)
    -> Result<std::reference_wrapper<VulkanPipelineLayout>> {
    if (!impl_ || !handle.IsValid()) {
        return Result<std::reference_wrapper<VulkanPipelineLayout>>::Err(
            ErrorCode::InvalidData, "Invalid pipeline layout handle");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<std::reference_wrapper<VulkanPipelineLayout>>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetPipelineLayout"));
    }
    if (handle.index >= impl_->pipelineLayouts_.size()) {
        return Result<std::reference_wrapper<VulkanPipelineLayout>>::Err(
            ErrorCode::InvalidData, "Pipeline layout handle index is out of range");
    }
    auto& entry = impl_->pipelineLayouts_[handle.index];
    if (entry.generation != handle.generation || !entry.layout.IsValid()) {
        return Result<std::reference_wrapper<VulkanPipelineLayout>>::Err(
            ErrorCode::InvalidData, "Pipeline layout handle is stale or destroyed");
    }
    return Result<std::reference_wrapper<VulkanPipelineLayout>>::Ok(std::ref(entry.layout));
}

// ── Graphics pipeline ─────────────────────────────────────────────

auto VulkanDevice::CreateGraphicsPipeline(const GraphicsPipelineDesc& desc)
    -> Result<PipelineHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<PipelineHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<PipelineHandle>::Err(ErrorCode::DeviceLost,
                                           impl_->DeviceLostMessage("CreateGraphicsPipeline"));
    }

    // Validate descriptor.
    auto validationResult = rhi::Validate(desc);
    if (validationResult.IsErr()) {
        return Result<PipelineHandle>::Err(validationResult.GetError(),
                                           std::string(validationResult.GetMessage()));
    }

    // Validate handle ownership — all handles must be from this device.
    auto vertModule = GetShaderModule(desc.vertexShader);
    if (vertModule.IsErr()) {
        return Result<PipelineHandle>::Err(
            vertModule.GetError(), "GraphicsPipelineDesc: " + std::string(vertModule.GetMessage()));
    }
    auto fragModule = GetShaderModule(desc.fragmentShader);
    if (fragModule.IsErr()) {
        return Result<PipelineHandle>::Err(
            fragModule.GetError(), "GraphicsPipelineDesc: " + std::string(fragModule.GetMessage()));
    }
    auto pipelineLayout = GetPipelineLayout(desc.pipelineLayout);
    if (pipelineLayout.IsErr()) {
        return Result<PipelineHandle>::Err(pipelineLayout.GetError(),
                                           "GraphicsPipelineDesc: " +
                                               std::string(pipelineLayout.GetMessage()));
    }

    // Map RHI format to Vulkan format for the pipeline.
    VkFormat vkFormat = ToVkFormat(desc.colorAttachmentFormat);
    if (vkFormat == VK_FORMAT_UNDEFINED) {
        return Result<PipelineHandle>::Err(
            ErrorCode::InvalidData, "GraphicsPipelineDesc: unsupported color attachment format");
    }

    // Convert vertex buffer layouts.
    std::vector<VkVertexInputBindingDescription> vkBindings;
    std::vector<VkVertexInputAttributeDescription> vkAttrs;
    for (const auto& vb : desc.vertexBuffers) {
        VkVertexInputBindingDescription binding{};
        binding.binding = vb.binding;
        binding.stride = vb.stride;
        binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
        vkBindings.push_back(binding);
        for (const auto& attr : vb.attributes) {
            VkVertexInputAttributeDescription vkAttr{};
            vkAttr.location = attr.location;
            vkAttr.binding = vb.binding;
            vkAttr.format = ToVkVertexFormat(attr.format);
            vkAttr.offset = attr.offset;
            vkAttrs.push_back(vkAttr);
        }
    }

    auto& vertexShader = vertModule.Unwrap().get();
    auto& fragmentShader = fragModule.Unwrap().get();
    auto& pipelineLayoutRef = pipelineLayout.Unwrap().get();

    VulkanGraphicsPipeline::CreateInfo createInfo{};
    createInfo.device = impl_->device_;
    createInfo.vertexShader = vertexShader.GetVkShaderModule();
    createInfo.fragmentShader = fragmentShader.GetVkShaderModule();
    createInfo.vertexEntryPoint = vertexShader.GetEntryPoint();
    createInfo.fragmentEntryPoint = fragmentShader.GetEntryPoint();
    createInfo.pipelineLayout = pipelineLayoutRef.GetVkPipelineLayout();
    createInfo.colorAttachmentFormat = vkFormat;
    createInfo.topology = ToVkTopology(desc.topology);
    createInfo.vertexBindings = std::move(vkBindings);
    createInfo.vertexAttributes = std::move(vkAttrs);
    createInfo.debugName = desc.debugName;
    // Translate depth-stencil state from RHI desc.
    createInfo.depthTestEnable = desc.depthStencil.depthTestEnable;
    createInfo.depthWriteEnable = desc.depthStencil.depthWriteEnable;
    createInfo.depthCompareOp = ConvertCompareOp(desc.depthStencil.depthCompareOp);
    createInfo.depthAttachmentFormat = ToVkFormat(desc.depthStencil.depthAttachmentFormat);
    // Translate color blend state from RHI desc.
    createInfo.colorBlendAttachment = ToVkColorBlendAttachment(desc.colorBlend);

    // width/height are not required by the RHI API — scope and viewport are dynamic state.
    // Use a non-zero dummy for validation (backend requires > 0).
    createInfo.width = 1;
    createInfo.height = 1;

    auto pipelineResult = VulkanGraphicsPipeline::Create(createInfo);
    if (pipelineResult.IsErr()) {
        return Result<PipelineHandle>::Err(pipelineResult.GetError(),
                                           std::string(pipelineResult.GetMessage()));
    }

    auto pipeline = std::move(pipelineResult).Unwrap();

    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    if (!impl_->freePipelineIndices_.empty()) {
        index = impl_->freePipelineIndices_.back();
        impl_->freePipelineIndices_.pop_back();
        generation = ++impl_->pipelines_[index].generation;
        impl_->pipelines_[index].pipeline = std::move(pipeline);
    } else {
        index = static_cast<std::uint32_t>(impl_->pipelines_.size());
        generation = 0;
        impl_->pipelines_.push_back({std::move(pipeline), generation});
    }

    return Result<PipelineHandle>::Ok(PipelineHandle(index, generation));
}

void VulkanDevice::DestroyGraphicsPipeline(PipelineHandle handle) noexcept {
    if (!impl_ || !handle.IsValid())
        return;
    if (handle.index >= impl_->pipelines_.size())
        return;

    auto& entry = impl_->pipelines_[handle.index];
    if (entry.generation != handle.generation)
        return; // stale handle

    entry.pipeline = VulkanGraphicsPipeline{}; // destroy the Vulkan pipeline
    ++entry.generation;                        // invalidate old handles
    impl_->freePipelineIndices_.push_back(handle.index);
}

auto VulkanDevice::GetGraphicsPipeline(PipelineHandle handle)
    -> Result<std::reference_wrapper<VulkanGraphicsPipeline>> {
    if (!impl_ || !handle.IsValid()) {
        return Result<std::reference_wrapper<VulkanGraphicsPipeline>>::Err(
            ErrorCode::InvalidData, "Invalid graphics pipeline handle");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<std::reference_wrapper<VulkanGraphicsPipeline>>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetGraphicsPipeline"));
    }
    if (handle.index >= impl_->pipelines_.size()) {
        return Result<std::reference_wrapper<VulkanGraphicsPipeline>>::Err(
            ErrorCode::InvalidData, "Graphics pipeline handle index is out of range");
    }
    auto& entry = impl_->pipelines_[handle.index];
    if (entry.generation != handle.generation || !entry.pipeline.IsValid()) {
        return Result<std::reference_wrapper<VulkanGraphicsPipeline>>::Err(
            ErrorCode::InvalidData, "Graphics pipeline handle is stale or destroyed");
    }
    return Result<std::reference_wrapper<VulkanGraphicsPipeline>>::Ok(std::ref(entry.pipeline));
}

// ── Buffer info / write / copy ──────────────────────────────────

auto VulkanDevice::GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo> {
    if (!impl_ || !handle.IsValid()) {
        return Result<BufferInfo>::Err(ErrorCode::InvalidData, "GetBufferInfo: invalid handle");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<BufferInfo>::Err(ErrorCode::DeviceLost,
                                       impl_->DeviceLostMessage("GetBufferInfo"));
    }
    if (handle.index >= impl_->buffers_.size()) {
        return Result<BufferInfo>::Err(ErrorCode::InvalidData,
                                       "GetBufferInfo: handle index out of range");
    }
    const auto& entry = impl_->buffers_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring) {
        return Result<BufferInfo>::Err(ErrorCode::InvalidData, "GetBufferInfo: stale handle");
    }

    BufferInfo info;
    info.size = entry.desc.size;
    info.usage = entry.desc.usage;
    info.memoryUsage = entry.desc.memoryUsage;
    return Result<BufferInfo>::Ok(info);
}

auto VulkanDevice::WriteBuffer(BufferHandle handle, std::uint64_t offset,
                               std::span<const std::byte> data) -> Result<void> {
    if (!impl_ || !handle.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: invalid handle");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("WriteBuffer"));
    }
    if (handle.index >= impl_->buffers_.size()) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: handle index out of range");
    }
    auto& entry = impl_->buffers_[handle.index];
    if (entry.generation != handle.generation) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: stale handle");
    }

    if (data.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: empty data span");
    }

    // Overflow check.
    if (offset + data.size() < offset) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: offset + size overflow");
    }

    // Bounds check.
    if (offset + data.size() > entry.desc.size) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: write exceeds buffer size");
    }

    // Only CPU-visible buffers can be written.
    if (!entry.buffer.IsMappable()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WriteBuffer: buffer is GPU-only, use CopyBuffer instead");
    }

    auto mapResult = entry.buffer.Map();
    if (mapResult.IsErr()) {
        return Result<void>::Err(mapResult.GetError(), std::string(mapResult.GetMessage()));
    }

    auto* mappedPtr = static_cast<std::byte*>(mapResult.Unwrap()) + offset;
    std::memcpy(mappedPtr, data.data(), data.size());
    entry.buffer.Unmap();

    return Result<void>::Ok();
}

auto VulkanDevice::CopyBuffer(BufferHandle src, BufferHandle dst, std::uint64_t srcOffset,
                              std::uint64_t dstOffset, std::uint64_t size) -> Result<void> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("CopyBuffer"));
    }

    if (size == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "CopyBuffer: size must be > 0");
    }

    // Validate src handle.
    if (!src.IsValid() || src.index >= impl_->buffers_.size()) {
        return Result<void>::Err(ErrorCode::InvalidData, "CopyBuffer: invalid src handle");
    }
    auto& srcEntry = impl_->buffers_[src.index];
    if (srcEntry.generation != src.generation) {
        return Result<void>::Err(ErrorCode::InvalidData, "CopyBuffer: stale src handle");
    }
    if (!HasAnyFlag(srcEntry.desc.usage, BufferUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: src must have TransferSrc usage");
    }

    // Validate dst handle.
    if (!dst.IsValid() || dst.index >= impl_->buffers_.size()) {
        return Result<void>::Err(ErrorCode::InvalidData, "CopyBuffer: invalid dst handle");
    }
    auto& dstEntry = impl_->buffers_[dst.index];
    if (dstEntry.generation != dst.generation) {
        return Result<void>::Err(ErrorCode::InvalidData, "CopyBuffer: stale dst handle");
    }
    if (!HasAnyFlag(dstEntry.desc.usage, BufferUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: dst must have TransferDst usage");
    }

    // Bounds check.
    if (srcOffset > srcEntry.desc.size || size > srcEntry.desc.size - srcOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: src range exceeds buffer size");
    }
    if (dstOffset > dstEntry.desc.size || size > dstEntry.desc.size - dstOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: dst range exceeds buffer size");
    }

    // Ensure persistent transient resources are created (lazy init, reused across calls).
    auto transientResult = impl_->EnsureTransientResources();
    if (transientResult.IsErr()) {
        return Result<void>::Err(transientResult.GetError(),
                                 std::string(transientResult.GetMessage()));
    }

    // Allocate a transient command buffer.
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = impl_->transientCommandPool_;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;

    VkCommandBuffer cmdBuf = VK_NULL_HANDLE;
    VkResult result = vkAllocateCommandBuffers(impl_->device_, &allocInfo, &cmdBuf);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkAllocateCommandBuffers", result);
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkAllocateCommandBuffers (CopyBuffer)", result));
    }

    auto freeCommandBuffer = [&]() noexcept {
        if (cmdBuf != VK_NULL_HANDLE) {
            vkFreeCommandBuffers(impl_->device_, impl_->transientCommandPool_, 1, &cmdBuf);
            cmdBuf = VK_NULL_HANDLE;
        }
    };

    // Record copy command.
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    result = vkBeginCommandBuffer(cmdBuf, &beginInfo);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkBeginCommandBuffer", result);
        freeCommandBuffer();
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkBeginCommandBuffer (CopyBuffer)", result));
    }

    VkBufferCopy copyRegion{};
    copyRegion.srcOffset = srcOffset;
    copyRegion.dstOffset = dstOffset;
    copyRegion.size = size;
    vkCmdCopyBuffer(cmdBuf, srcEntry.buffer.GetVkBuffer(), dstEntry.buffer.GetVkBuffer(), 1,
                    &copyRegion);

    result = vkEndCommandBuffer(cmdBuf);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkEndCommandBuffer", result);
        freeCommandBuffer();
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkEndCommandBuffer (CopyBuffer)", result));
    }

    // Submit and wait on the persistent fence (no semaphores — immediate synchronous copy).
    VkCommandBufferSubmitInfo cmdBufInfo{};
    cmdBufInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    cmdBufInfo.commandBuffer = cmdBuf;

    VkSubmitInfo2 submitInfo2{};
    submitInfo2.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submitInfo2.commandBufferInfoCount = 1;
    submitInfo2.pCommandBufferInfos = &cmdBufInfo;

    result = vkResetFences(impl_->device_, 1, &impl_->transientFence_);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkResetFences", result);
        freeCommandBuffer();
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkResetFences (CopyBuffer)", result));
    }

    result = vkQueueSubmit2(impl_->graphicsQueue_, 1, &submitInfo2, impl_->transientFence_);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkQueueSubmit2", result);
        freeCommandBuffer();
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkQueueSubmit2 (CopyBuffer)", result));
    }

    result = vkWaitForFences(impl_->device_, 1, &impl_->transientFence_, VK_TRUE, UINT64_MAX);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkWaitForFences", result);
        freeCommandBuffer();
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkWaitForFences (CopyBuffer)", result));
    }

    // Free the command buffer (pool survives for reuse).
    freeCommandBuffer();

    return Result<void>::Ok();
}

// ── CopyBufferToTexture ────────────────────────────────────────

auto VulkanDevice::CopyBufferToTexture(BufferHandle src, TextureHandle dst,
                                       const BufferTextureCopyRegion& region) -> Result<void> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("CopyBufferToTexture"));
    }

    // Validate region.
    auto regionResult = rhi::Validate(region);
    if (regionResult.IsErr()) {
        return regionResult;
    }

    // Validate src buffer.
    auto srcResult = GetBuffer(src);
    if (srcResult.IsErr()) {
        return Result<void>::Err(srcResult.GetError(),
                                 "CopyBufferToTexture: " + std::string(srcResult.GetMessage()));
    }
    auto& srcBuffer = srcResult.Unwrap().get();

    // Validate buffer has TransferSrc usage.
    auto srcInfo = GetBufferInfo(src);
    if (srcInfo.IsErr()) {
        return Result<void>::Err(srcInfo.GetError(),
                                 "CopyBufferToTexture: " + std::string(srcInfo.GetMessage()));
    }
    if (!HasAnyFlag(srcInfo.Unwrap().usage, BufferUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: src buffer must have TransferSrc usage");
    }
    const auto srcBufferInfo = srcInfo.Unwrap();

    // Validate dst texture.
    auto dstResult = GetTexture(dst);
    if (dstResult.IsErr()) {
        return Result<void>::Err(dstResult.GetError(),
                                 "CopyBufferToTexture: " + std::string(dstResult.GetMessage()));
    }
    auto& dstTexture = dstResult.Unwrap().get();
    auto& dstEntry = impl_->textures_[dst.index];
    if (!HasAnyFlag(dstEntry.desc.usage, TextureUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: dst texture must have TransferDst usage");
    }
    auto bppResult = TextureCopyBytesPerPixel(dstEntry.desc.format);
    if (bppResult.IsErr()) {
        return Result<void>::Err(bppResult.GetError(), std::string(bppResult.GetMessage()));
    }
    const std::uint32_t bytesPerPixel = bppResult.Unwrap();

    if (region.subresource.mipLevel >= dstEntry.desc.mipLevels) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: mipLevel exceeds texture mipLevels");
    }
    if (region.subresource.arrayLayer >= dstEntry.desc.arrayLayers) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: arrayLayer exceeds texture arrayLayers");
    }

    // Bounds check: region must fit within texture.
    const std::uint32_t mipWidth = MipExtent(dstEntry.desc.width, region.subresource.mipLevel);
    const std::uint32_t mipHeight = MipExtent(dstEntry.desc.height, region.subresource.mipLevel);
    if (region.offsetX >= mipWidth || region.width > mipWidth - region.offsetX) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: region width exceeds texture bounds");
    }
    if (region.offsetY >= mipHeight || region.height > mipHeight - region.offsetY) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: region height exceeds texture bounds");
    }

    // Validate buffer size covers the copied rows, including explicit row length padding.
    const std::uint64_t rowLength =
        region.bufferRowLength == 0 ? region.width : region.bufferRowLength;
    const std::uint64_t requiredTexels =
        (static_cast<std::uint64_t>(region.height) - 1U) * rowLength + region.width;
    const std::uint64_t requiredSize = requiredTexels * bytesPerPixel;
    if (region.bufferOffset + requiredSize < region.bufferOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: bufferOffset + size overflow");
    }
    if (region.bufferOffset > srcBufferInfo.size ||
        requiredSize > srcBufferInfo.size - region.bufferOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: source range exceeds buffer size");
    }

    // Ensure transient resources.
    auto transientResult = impl_->EnsureTransientResources();
    if (transientResult.IsErr()) {
        return transientResult;
    }

    // Allocate transient command buffer.
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = impl_->transientCommandPool_;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;

    VkCommandBuffer cmdBuf = VK_NULL_HANDLE;
    VkResult result = vkAllocateCommandBuffers(impl_->device_, &allocInfo, &cmdBuf);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkAllocateCommandBuffers", result);
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkAllocateCommandBuffers (CopyBufferToTexture)", result));
    }

    auto freeCommandBuffer = [&]() noexcept {
        if (cmdBuf != VK_NULL_HANDLE) {
            vkFreeCommandBuffers(impl_->device_, impl_->transientCommandPool_, 1, &cmdBuf);
            cmdBuf = VK_NULL_HANDLE;
        }
    };

    // Begin recording.
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    result = vkBeginCommandBuffer(cmdBuf, &beginInfo);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkBeginCommandBuffer", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkBeginCommandBuffer (CopyBufferToTexture)", result));
    }

    // Barrier 1: current layout → TRANSFER_DST_OPTIMAL.
    // src stage/access are derived from the real tracked oldLayout via the shared layout helpers
    // (same discipline as CopyTextureToBuffer), not hardcoded — correct for any tracked layout,
    // not only SHADER_READ_ONLY. For UNDEFINED the helpers yield NONE/NONE (no prior writes).
    const VkImageLayout oldLayout = dstEntry.layout;
    const VkPipelineStageFlags2 srcStage2 = PipelineStageForLayout2(oldLayout);
    const VkAccessFlags2 srcAccess2 = AccessMaskForLayout2(oldLayout);
    {
        const VkImageSubresourceRange allSubresources = ImageSubresourceRange(
            VK_IMAGE_ASPECT_COLOR_BIT, 0, dstEntry.desc.mipLevels, 0, dstEntry.desc.arrayLayers);
        const VkImageMemoryBarrier2 barrier = MakeImageBarrier2(
            dstTexture.GetVkImage(), oldLayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, srcStage2,
            srcAccess2, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            allSubresources);
        CmdImageBarrier2(cmdBuf, barrier);
    }

    // Copy buffer to image.
    {
        VkBufferImageCopy copyRegion{};
        copyRegion.bufferOffset = region.bufferOffset;
        copyRegion.bufferRowLength = region.bufferRowLength;
        copyRegion.bufferImageHeight = region.bufferImageHeight;
        copyRegion.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copyRegion.imageSubresource.mipLevel = region.subresource.mipLevel;
        copyRegion.imageSubresource.baseArrayLayer = region.subresource.arrayLayer;
        copyRegion.imageSubresource.layerCount = 1;
        copyRegion.imageOffset.x = static_cast<std::int32_t>(region.offsetX);
        copyRegion.imageOffset.y = static_cast<std::int32_t>(region.offsetY);
        copyRegion.imageOffset.z = static_cast<std::int32_t>(region.offsetZ);
        copyRegion.imageExtent.width = region.width;
        copyRegion.imageExtent.height = region.height;
        copyRegion.imageExtent.depth = region.depth;

        vkCmdCopyBufferToImage(cmdBuf, srcBuffer.GetVkBuffer(), dstTexture.GetVkImage(),
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);
    }

    // Barrier 2: TRANSFER_DST_OPTIMAL → final layout.
    // Deliberate upload contract (single source of truth): CopyBufferToTexture is a content
    // mutation whose only consumers (gpu_resource_bridge texture upload, imgui font atlas) follow
    // create → upload → sample, so the texture ends sampleable in SHADER_READ_ONLY_OPTIMAL.
    // Unlike CopyTextureToBuffer (a read-only op that restores oldLayout), restoring oldLayout here
    // would be wrong: a freshly created texture's oldLayout is UNDEFINED, which is not sampleable.
    // dst stage/access are derived from the chosen final layout via the shared helper, not
    // hardcoded. When a caller needs a different post-upload layout (e.g. upload into a
    // color/storage texture), promote this to a caller-driven final state then — not before
    // (YAGNI).
    constexpr VkImageLayout kUploadFinalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    {
        const VkImageSubresourceRange allSubresources = ImageSubresourceRange(
            VK_IMAGE_ASPECT_COLOR_BIT, 0, dstEntry.desc.mipLevels, 0, dstEntry.desc.arrayLayers);
        const VkImageMemoryBarrier2 barrier = MakeImageBarrier2(
            dstTexture.GetVkImage(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, kUploadFinalLayout,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            PipelineStageForLayout2(kUploadFinalLayout), AccessMaskForLayout2(kUploadFinalLayout),
            allSubresources);
        CmdImageBarrier2(cmdBuf, barrier);
    }

    result = vkEndCommandBuffer(cmdBuf);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkEndCommandBuffer", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkEndCommandBuffer (CopyBufferToTexture)", result));
    }

    // Submit and wait (no semaphores — immediate synchronous copy).
    VkCommandBufferSubmitInfo cmdBufInfo2{};
    cmdBufInfo2.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    cmdBufInfo2.commandBuffer = cmdBuf;

    VkSubmitInfo2 submitInfo2{};
    submitInfo2.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submitInfo2.commandBufferInfoCount = 1;
    submitInfo2.pCommandBufferInfos = &cmdBufInfo2;

    result = vkResetFences(impl_->device_, 1, &impl_->transientFence_);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkResetFences", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkResetFences (CopyBufferToTexture)", result));
    }

    result = vkQueueSubmit2(impl_->graphicsQueue_, 1, &submitInfo2, impl_->transientFence_);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkQueueSubmit2", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkQueueSubmit2 (CopyBufferToTexture)", result));
    }

    result = vkWaitForFences(impl_->device_, 1, &impl_->transientFence_, VK_TRUE, UINT64_MAX);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkWaitForFences", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkWaitForFences (CopyBufferToTexture)", result));
    }

    dstEntry.layout = kUploadFinalLayout;
    freeCommandBuffer();

    return Result<void>::Ok();
}

// ── ReadBuffer / CopyTextureToBuffer ───────────────────────────────

// v0: synchronous submit+wait readback. Tooling / validation / offline path only — NOT for
// per-frame readback (see spec D4). Async readback ring is a future optimization.
auto VulkanDevice::ReadBuffer(BufferHandle handle, std::uint64_t offset, std::span<std::byte> dst)
    -> Result<void> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("ReadBuffer"));
    }

    if (dst.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "ReadBuffer: empty destination span");
    }

    // Validate handle.
    if (!handle.IsValid() || handle.index >= impl_->buffers_.size()) {
        return Result<void>::Err(ErrorCode::InvalidData, "ReadBuffer: invalid handle");
    }
    auto& entry = impl_->buffers_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring) {
        return Result<void>::Err(ErrorCode::InvalidData, "ReadBuffer: stale handle");
    }

    // Readback requires a CPU-visible buffer optimized for GPU->CPU transfer.
    if (entry.desc.memoryUsage != MemoryUsage::GpuToCpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ReadBuffer: buffer must be MemoryUsage::GpuToCpu");
    }

    // Overflow check.
    if (offset + dst.size() < offset) {
        return Result<void>::Err(ErrorCode::InvalidData, "ReadBuffer: offset + size overflow");
    }
    // Bounds check.
    if (offset + dst.size() > entry.desc.size) {
        return Result<void>::Err(ErrorCode::InvalidData, "ReadBuffer: read exceeds buffer size");
    }

    // ReadBuffer is a validation/offline contract, not a hot path. Wait for submitted GPU work so
    // GPU writes into a readback buffer are complete before the CPU maps it.
    const VkResult waitResult = vkDeviceWaitIdle(impl_->device_);
    if (waitResult != VK_SUCCESS) {
        impl_->RecordVkFailure("vkDeviceWaitIdle", waitResult);
        return Result<void>::Err(VkResultToErrorCode(waitResult),
                                 BuildVkErrorMessage("vkDeviceWaitIdle (ReadBuffer)", waitResult));
    }
    impl_->gpuIdle_ = true;
    impl_->FlushAllRetiredObjects();

    // GpuToCpu memory is HOST_VISIBLE | HOST_COHERENT (see MemoryPropertyFlagsForDomain), so the
    // mapped contents are visible without an explicit vkInvalidateMappedMemoryRanges.
    auto mapResult = entry.buffer.Map();
    if (mapResult.IsErr()) {
        return Result<void>::Err(mapResult.GetError(),
                                 "ReadBuffer: " + std::string(mapResult.GetMessage()));
    }

    const auto* mappedPtr = static_cast<const std::byte*>(mapResult.Unwrap()) + offset;
    std::memcpy(dst.data(), mappedPtr, dst.size());
    entry.buffer.Unmap();

    return Result<void>::Ok();
}

// v0: synchronous submit+wait. Tooling / validation path only — NOT per-frame (see spec D4).
// Tightly-packed only — no row padding in v0 (see spec D6): the row stride is width *
// bytesPerPixel.
auto VulkanDevice::CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
                                       const BufferTextureCopyRegion& region) -> Result<void> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("CopyTextureToBuffer"));
    }

    // Validate region.
    auto regionResult = rhi::Validate(region);
    if (regionResult.IsErr()) {
        return regionResult;
    }

    // D6: v0 readback row layout is tightly-packed. Reject any padded buffer row/image layout so
    // golden byte comparisons never silently depend on an implicit stride assumption.
    if (region.bufferRowLength != 0 && region.bufferRowLength != region.width) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureToBuffer: v0 tightly-packed only — bufferRowLength must be 0 or == width");
    }
    if (region.bufferImageHeight != 0 && region.bufferImageHeight != region.height) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureToBuffer: v0 tightly-packed only — bufferImageHeight must be 0 or == "
            "height");
    }

    // Validate src texture.
    auto srcResult = GetTexture(src);
    if (srcResult.IsErr()) {
        return Result<void>::Err(srcResult.GetError(),
                                 "CopyTextureToBuffer: " + std::string(srcResult.GetMessage()));
    }
    auto& srcTexture = srcResult.Unwrap().get();
    auto& srcEntry = impl_->textures_[src.index];
    if (!HasAnyFlag(srcEntry.desc.usage, TextureUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: src texture must have TransferSrc usage");
    }

    // Only color formats supported by readback v0: RGBA8/BGRA8, RGBA16F, R16G16F. Depth/stencil
    // and compressed formats use a different aspect mask / layout and are an explicit follow-up
    // gap.
    const auto bytesPerPixelResult = ReadbackBytesPerPixel(srcEntry.desc.format);
    if (bytesPerPixelResult.IsErr()) {
        return Result<void>::Err(bytesPerPixelResult.GetError(),
                                 std::string(bytesPerPixelResult.GetMessage()));
    }
    const std::uint32_t bytesPerPixel = bytesPerPixelResult.Unwrap();

    // Validate dst buffer.
    auto dstResult = GetBuffer(dst);
    if (dstResult.IsErr()) {
        return Result<void>::Err(dstResult.GetError(),
                                 "CopyTextureToBuffer: " + std::string(dstResult.GetMessage()));
    }
    auto& dstBuffer = dstResult.Unwrap().get();

    auto dstInfo = GetBufferInfo(dst);
    if (dstInfo.IsErr()) {
        return Result<void>::Err(dstInfo.GetError(),
                                 "CopyTextureToBuffer: " + std::string(dstInfo.GetMessage()));
    }
    const auto dstBufferInfo = dstInfo.Unwrap();
    if (!HasAnyFlag(dstBufferInfo.usage, BufferUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: dst buffer must have TransferDst usage");
    }

    // Subresource / region bounds against the source texture.
    if (region.subresource.mipLevel >= srcEntry.desc.mipLevels) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: mipLevel exceeds texture mipLevels");
    }
    if (region.subresource.arrayLayer >= srcEntry.desc.arrayLayers) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: arrayLayer exceeds texture arrayLayers");
    }
    const std::uint32_t mipWidth = MipExtent(srcEntry.desc.width, region.subresource.mipLevel);
    const std::uint32_t mipHeight = MipExtent(srcEntry.desc.height, region.subresource.mipLevel);
    if (region.offsetX >= mipWidth || region.width > mipWidth - region.offsetX) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: region width exceeds texture bounds");
    }
    if (region.offsetY >= mipHeight || region.height > mipHeight - region.offsetY) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: region height exceeds texture bounds");
    }

    // Tightly-packed byte size (D6): row stride == width * bytesPerPixel, no row padding.
    const std::uint64_t rowStride =
        static_cast<std::uint64_t>(region.width) * static_cast<std::uint64_t>(bytesPerPixel);
    const std::uint64_t requiredSize = rowStride * static_cast<std::uint64_t>(region.height);
    if (region.bufferOffset + requiredSize < region.bufferOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: bufferOffset + size overflow");
    }
    if (region.bufferOffset > dstBufferInfo.size ||
        requiredSize > dstBufferInfo.size - region.bufferOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: destination range exceeds buffer size");
    }

    // D5: snapshot the real current layout; we must restore it after the copy and must NOT
    // hardcode a transition back to SHADER_READ_ONLY_OPTIMAL.
    const VkImageLayout oldLayout = srcEntry.layout;
    if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureToBuffer: source texture layout is UNDEFINED — nothing to read back");
    }

    // Ensure transient resources.
    auto transientResult = impl_->EnsureTransientResources();
    if (transientResult.IsErr()) {
        return transientResult;
    }

    // Allocate transient command buffer.
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = impl_->transientCommandPool_;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;

    VkCommandBuffer cmdBuf = VK_NULL_HANDLE;
    VkResult result = vkAllocateCommandBuffers(impl_->device_, &allocInfo, &cmdBuf);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkAllocateCommandBuffers", result);
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkAllocateCommandBuffers (CopyTextureToBuffer)", result));
    }

    auto freeCommandBuffer = [&]() noexcept {
        if (cmdBuf != VK_NULL_HANDLE) {
            vkFreeCommandBuffers(impl_->device_, impl_->transientCommandPool_, 1, &cmdBuf);
            cmdBuf = VK_NULL_HANDLE;
        }
    };

    // Begin recording.
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    result = vkBeginCommandBuffer(cmdBuf, &beginInfo);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkBeginCommandBuffer", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkBeginCommandBuffer (CopyTextureToBuffer)", result));
    }

    const VkImageSubresourceRange allSubresources = ImageSubresourceRange(
        VK_IMAGE_ASPECT_COLOR_BIT, 0, srcEntry.desc.mipLevels, 0, srcEntry.desc.arrayLayers);

    // Barrier 1: oldLayout → TRANSFER_SRC_OPTIMAL. src stage/access are derived from the real
    // old layout via the Sync2 helpers — never a hardcoded default (spec D5).
    {
        const VkImageMemoryBarrier2 barrier = MakeImageBarrier2(
            srcTexture.GetVkImage(), oldLayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            PipelineStageForLayout2(oldLayout), AccessMaskForLayout2(oldLayout),
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, allSubresources);
        CmdImageBarrier2(cmdBuf, barrier);
    }

    // Copy image to buffer. bufferRowLength/bufferImageHeight stay 0 (tightly packed, D6).
    {
        VkBufferImageCopy copyRegion{};
        copyRegion.bufferOffset = region.bufferOffset;
        copyRegion.bufferRowLength = 0;
        copyRegion.bufferImageHeight = 0;
        copyRegion.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copyRegion.imageSubresource.mipLevel = region.subresource.mipLevel;
        copyRegion.imageSubresource.baseArrayLayer = region.subresource.arrayLayer;
        copyRegion.imageSubresource.layerCount = 1;
        copyRegion.imageOffset.x = static_cast<std::int32_t>(region.offsetX);
        copyRegion.imageOffset.y = static_cast<std::int32_t>(region.offsetY);
        copyRegion.imageOffset.z = static_cast<std::int32_t>(region.offsetZ);
        copyRegion.imageExtent.width = region.width;
        copyRegion.imageExtent.height = region.height;
        copyRegion.imageExtent.depth = region.depth;

        vkCmdCopyImageToBuffer(cmdBuf, srcTexture.GetVkImage(),
                               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dstBuffer.GetVkBuffer(), 1,
                               &copyRegion);
    }

    // Barrier 2: TRANSFER_SRC_OPTIMAL → oldLayout (true restore, spec D5). dst stage/access are
    // derived from the real old layout — the tracking layout stays unchanged below.
    {
        const VkImageMemoryBarrier2 barrier = MakeImageBarrier2(
            srcTexture.GetVkImage(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, oldLayout,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
            PipelineStageForLayout2(oldLayout), AccessMaskForLayout2(oldLayout), allSubresources);
        CmdImageBarrier2(cmdBuf, barrier);
    }

    result = vkEndCommandBuffer(cmdBuf);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkEndCommandBuffer", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkEndCommandBuffer (CopyTextureToBuffer)", result));
    }

    // Submit and wait (no semaphores — immediate synchronous copy).
    VkCommandBufferSubmitInfo cmdBufInfo{};
    cmdBufInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    cmdBufInfo.commandBuffer = cmdBuf;

    VkSubmitInfo2 submitInfo2{};
    submitInfo2.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submitInfo2.commandBufferInfoCount = 1;
    submitInfo2.pCommandBufferInfos = &cmdBufInfo;

    result = vkResetFences(impl_->device_, 1, &impl_->transientFence_);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkResetFences", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkResetFences (CopyTextureToBuffer)", result));
    }

    result = vkQueueSubmit2(impl_->graphicsQueue_, 1, &submitInfo2, impl_->transientFence_);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkQueueSubmit2", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkQueueSubmit2 (CopyTextureToBuffer)", result));
    }

    result = vkWaitForFences(impl_->device_, 1, &impl_->transientFence_, VK_TRUE, UINT64_MAX);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkWaitForFences", result);
        freeCommandBuffer();
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkWaitForFences (CopyTextureToBuffer)", result));
    }

    // D5: tracking layout is restored to its real prior value — it never changed from the
    // caller's perspective. Do NOT assign SHADER_READ_ONLY_OPTIMAL here.
    freeCommandBuffer();

    return Result<void>::Ok();
}

// ── Texture ──────────────────────────────────────────────────────

auto VulkanDevice::CreateTexture(const TextureDesc& desc) -> Result<TextureHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<TextureHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<TextureHandle>::Err(ErrorCode::DeviceLost,
                                          impl_->DeviceLostMessage("CreateTexture"));
    }

    auto textureResult = VulkanTexture::Create(impl_->gpuAllocator_, impl_->device_, desc);
    if (textureResult.IsErr()) {
        return Result<TextureHandle>::Err(textureResult.GetError(),
                                          std::string(textureResult.GetMessage()));
    }

    auto texture = std::move(textureResult).Unwrap();
    TextureDesc storedDesc = desc;
    storedDesc.debugName = nullptr;
    const std::string debugName = desc.debugName ? desc.debugName : "";

    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    if (!impl_->freeTextureIndices_.empty()) {
        index = impl_->freeTextureIndices_.back();
        impl_->freeTextureIndices_.pop_back();
        generation = ++impl_->textures_[index].generation;
        impl_->textures_[index].texture = std::move(texture);
        impl_->textures_[index].desc = storedDesc;
        impl_->textures_[index].debugName = debugName;
        impl_->textures_[index].backingBlock = RhiBackingBlockHandle{};
        impl_->textures_[index].layout = VK_IMAGE_LAYOUT_UNDEFINED;
        impl_->textures_[index].inUse = true;
        impl_->textures_[index].retiring = false;
    } else {
        index = static_cast<std::uint32_t>(impl_->textures_.size());
        generation = 0;
        Impl::TextureEntry entry;
        entry.texture = std::move(texture);
        entry.generation = generation;
        entry.desc = storedDesc;
        entry.debugName = debugName;
        entry.backingBlock = RhiBackingBlockHandle{};
        entry.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        entry.inUse = true;
        impl_->textures_.push_back(std::move(entry));
    }

    return Result<TextureHandle>::Ok(TextureHandle(index, generation));
}

void VulkanDevice::DestroyTexture(TextureHandle handle) noexcept {
    if (!impl_ || !handle.IsValid())
        return;
    if (handle.index >= impl_->textures_.size())
        return;

    auto& entry = impl_->textures_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring)
        return; // stale handle

    ++entry.generation; // invalidate old handles
    entry.retiring = true;

    if (impl_->CanDestroyImmediately()) {
        impl_->DestroyTextureNow(handle.index);
        return;
    }

    impl_->QueueRetiredObject(Impl::RetiredObjectKind::Texture, handle.index);
}

auto VulkanDevice::GetTextureInfo(TextureHandle handle) const -> Result<TextureInfo> {
    if (!impl_ || !handle.IsValid()) {
        return Result<TextureInfo>::Err(ErrorCode::InvalidData, "GetTextureInfo: invalid handle");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<TextureInfo>::Err(ErrorCode::DeviceLost,
                                        impl_->DeviceLostMessage("GetTextureInfo"));
    }
    if (handle.index >= impl_->textures_.size()) {
        return Result<TextureInfo>::Err(ErrorCode::InvalidData,
                                        "GetTextureInfo: handle index out of range");
    }

    const auto& entry = impl_->textures_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring) {
        return Result<TextureInfo>::Err(ErrorCode::InvalidData,
                                        "GetTextureInfo: stale or destroyed handle");
    }

    TextureInfo info;
    info.width = entry.desc.width;
    info.height = entry.desc.height;
    info.depth = entry.desc.depth;
    info.mipLevels = entry.desc.mipLevels;
    info.arrayLayers = entry.desc.arrayLayers;
    info.format = entry.desc.format;
    info.dimension = entry.desc.dimension;
    info.usage = entry.desc.usage;
    info.samples = entry.desc.samples;
    return Result<TextureInfo>::Ok(info);
}

auto VulkanDevice::CreateAccelerationStructure(const AccelerationStructureDesc& desc)
    -> Result<AccelerationStructureHandle> {
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<AccelerationStructureHandle>::Err(validation.GetError(),
                                                        std::string(validation.GetMessage()));
    }
    return Result<AccelerationStructureHandle>::Err(
        ErrorCode::InvalidData,
        "Vulkan CreateAccelerationStructure is unsupported in RF-11 Phase 1; acceleration "
        "structure resource ownership is not wired");
}

void VulkanDevice::DestroyAccelerationStructure(AccelerationStructureHandle /*handle*/) noexcept {}

auto VulkanDevice::GetAccelerationStructureInfo(AccelerationStructureHandle /*handle*/) const
    -> Result<AccelerationStructureInfo> {
    return Result<AccelerationStructureInfo>::Err(
        ErrorCode::InvalidData,
        "Vulkan GetAccelerationStructureInfo is unsupported in RF-11 Phase 1; acceleration "
        "structure resource ownership is not wired");
}

auto VulkanDevice::GetTexture(TextureHandle handle)
    -> Result<std::reference_wrapper<VulkanTexture>> {
    if (!impl_ || !handle.IsValid()) {
        return Result<std::reference_wrapper<VulkanTexture>>::Err(ErrorCode::InvalidData,
                                                                  "Invalid texture handle");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<std::reference_wrapper<VulkanTexture>>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetTexture"));
    }
    if (handle.index >= impl_->textures_.size()) {
        return Result<std::reference_wrapper<VulkanTexture>>::Err(
            ErrorCode::InvalidData, "Texture handle index is out of range");
    }
    auto& entry = impl_->textures_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring) {
        return Result<std::reference_wrapper<VulkanTexture>>::Err(
            ErrorCode::InvalidData, "Texture handle is stale or destroyed");
    }
    return Result<std::reference_wrapper<VulkanTexture>>::Ok(std::ref(entry.texture));
}

auto VulkanDevice::GetTextureLayout(TextureHandle handle) const -> Result<VkImageLayout> {
    if (!impl_ || !handle.IsValid()) {
        return Result<VkImageLayout>::Err(ErrorCode::InvalidData,
                                          "GetTextureLayout: invalid handle");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<VkImageLayout>::Err(ErrorCode::DeviceLost,
                                          impl_->DeviceLostMessage("GetTextureLayout"));
    }
    if (handle.index >= impl_->textures_.size()) {
        return Result<VkImageLayout>::Err(ErrorCode::InvalidData,
                                          "GetTextureLayout: handle index out of range");
    }

    const auto& entry = impl_->textures_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring) {
        return Result<VkImageLayout>::Err(ErrorCode::InvalidData,
                                          "GetTextureLayout: stale or destroyed handle");
    }
    return Result<VkImageLayout>::Ok(entry.layout);
}

void VulkanDevice::SetTextureLayout(TextureHandle handle, VkImageLayout layout) noexcept {
    if (!impl_ || !handle.IsValid() || handle.index >= impl_->textures_.size()) {
        return;
    }
    auto& entry = impl_->textures_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring) {
        return;
    }
    entry.layout = layout;
}

// ── Sampler ──────────────────────────────────────────────────────

auto VulkanDevice::CreateSampler(const SamplerDesc& desc) -> Result<SamplerHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<SamplerHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<SamplerHandle>::Err(ErrorCode::DeviceLost,
                                          impl_->DeviceLostMessage("CreateSampler"));
    }

    auto samplerResult = VulkanSampler::Create(impl_->physicalDevice_, impl_->device_, desc);
    if (samplerResult.IsErr()) {
        return Result<SamplerHandle>::Err(samplerResult.GetError(),
                                          std::string(samplerResult.GetMessage()));
    }

    auto sampler = std::move(samplerResult).Unwrap();

    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    if (!impl_->freeSamplerIndices_.empty()) {
        index = impl_->freeSamplerIndices_.back();
        impl_->freeSamplerIndices_.pop_back();
        generation = ++impl_->samplers_[index].generation;
        impl_->samplers_[index].sampler = std::move(sampler);
        impl_->samplers_[index].inUse = true;
        impl_->samplers_[index].retiring = false;
    } else {
        index = static_cast<std::uint32_t>(impl_->samplers_.size());
        generation = 0;
        impl_->samplers_.push_back({std::move(sampler), generation, true, false});
    }

    return Result<SamplerHandle>::Ok(SamplerHandle(index, generation));
}

void VulkanDevice::DestroySampler(SamplerHandle handle) noexcept {
    if (!impl_ || !handle.IsValid())
        return;
    if (handle.index >= impl_->samplers_.size())
        return;

    auto& entry = impl_->samplers_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring)
        return; // stale handle

    ++entry.generation; // invalidate old handles
    entry.retiring = true;

    if (impl_->CanDestroyImmediately()) {
        impl_->DestroySamplerNow(handle.index);
        return;
    }

    impl_->QueueRetiredObject(Impl::RetiredObjectKind::Sampler, handle.index);
}

auto VulkanDevice::GetSampler(SamplerHandle handle)
    -> Result<std::reference_wrapper<VulkanSampler>> {
    if (!impl_ || !handle.IsValid()) {
        return Result<std::reference_wrapper<VulkanSampler>>::Err(ErrorCode::InvalidData,
                                                                  "Invalid sampler handle");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<std::reference_wrapper<VulkanSampler>>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetSampler"));
    }
    if (handle.index >= impl_->samplers_.size()) {
        return Result<std::reference_wrapper<VulkanSampler>>::Err(
            ErrorCode::InvalidData, "Sampler handle index is out of range");
    }
    auto& entry = impl_->samplers_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse || entry.retiring) {
        return Result<std::reference_wrapper<VulkanSampler>>::Err(
            ErrorCode::InvalidData, "Sampler handle is stale or destroyed");
    }
    return Result<std::reference_wrapper<VulkanSampler>>::Ok(std::ref(entry.sampler));
}

// ── Bind group layout ────────────────────────────────────────────

auto VulkanDevice::CreateBindGroupLayout(const BindGroupLayoutDesc& desc)
    -> Result<BindGroupLayoutHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<BindGroupLayoutHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<BindGroupLayoutHandle>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("CreateBindGroupLayout"));
    }

    auto layoutResult = VulkanDescriptorLayout::Create(impl_->device_, desc);
    if (layoutResult.IsErr()) {
        return Result<BindGroupLayoutHandle>::Err(layoutResult.GetError(),
                                                  std::string(layoutResult.GetMessage()));
    }

    auto layout = std::move(layoutResult).Unwrap();
    std::vector<BindGroupLayoutEntry> bindings(desc.bindings.begin(), desc.bindings.end());

    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    if (!impl_->freeDescriptorLayoutIndices_.empty()) {
        index = impl_->freeDescriptorLayoutIndices_.back();
        impl_->freeDescriptorLayoutIndices_.pop_back();
        generation = ++impl_->bindGroupLayouts_[index].generation;
        impl_->bindGroupLayouts_[index].layout = std::move(layout);
        impl_->bindGroupLayouts_[index].bindings = std::move(bindings);
        impl_->bindGroupLayouts_[index].inUse = true;
    } else {
        index = static_cast<std::uint32_t>(impl_->bindGroupLayouts_.size());
        generation = 0;
        impl_->bindGroupLayouts_.push_back(
            {std::move(layout), std::move(bindings), generation, true});
    }

    return Result<BindGroupLayoutHandle>::Ok(BindGroupLayoutHandle(index, generation));
}

void VulkanDevice::DestroyBindGroupLayout(BindGroupLayoutHandle handle) noexcept {
    if (!impl_ || !handle.IsValid())
        return;
    if (handle.index >= impl_->bindGroupLayouts_.size())
        return;

    auto& entry = impl_->bindGroupLayouts_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse)
        return; // stale handle

    entry.layout = VulkanDescriptorLayout{}; // destroy the Vulkan bind group layout
    entry.bindings.clear();
    entry.inUse = false;
    ++entry.generation; // invalidate old handles
    impl_->freeDescriptorLayoutIndices_.push_back(handle.index);
}

auto VulkanDevice::GetDescriptorLayout(BindGroupLayoutHandle handle)
    -> Result<std::reference_wrapper<VulkanDescriptorLayout>> {
    if (!impl_ || !handle.IsValid()) {
        return Result<std::reference_wrapper<VulkanDescriptorLayout>>::Err(
            ErrorCode::InvalidData, "Invalid bind group layout handle");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<std::reference_wrapper<VulkanDescriptorLayout>>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetDescriptorLayout"));
    }
    if (handle.index >= impl_->bindGroupLayouts_.size()) {
        return Result<std::reference_wrapper<VulkanDescriptorLayout>>::Err(
            ErrorCode::InvalidData, "Bind group layout handle index is out of range");
    }
    auto& entry = impl_->bindGroupLayouts_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse) {
        return Result<std::reference_wrapper<VulkanDescriptorLayout>>::Err(
            ErrorCode::InvalidData, "Bind group layout handle is stale or destroyed");
    }
    return Result<std::reference_wrapper<VulkanDescriptorLayout>>::Ok(std::ref(entry.layout));
}

// ── Bind group allocation ─────────────────────────────────────

auto VulkanDevice::AllocateBindGroup(BindGroupLayoutHandle layout) -> Result<BindGroupHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<BindGroupHandle>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<BindGroupHandle>::Err(ErrorCode::DeviceLost,
                                            impl_->DeviceLostMessage("AllocateBindGroup"));
    }

    // Validate layout handle.
    auto layoutResult = GetDescriptorLayout(layout);
    if (layoutResult.IsErr()) {
        return Result<BindGroupHandle>::Err(layoutResult.GetError(),
                                            std::string(layoutResult.GetMessage()));
    }

    // Lazy-create descriptor pool manager on first allocation.
    if (!impl_->descriptorPoolManager_.IsValid()) {
        auto managerResult = VulkanDescriptorPoolManager::Create(impl_->device_);
        if (managerResult.IsErr()) {
            return Result<BindGroupHandle>::Err(managerResult.GetError(),
                                                std::string(managerResult.GetMessage()));
        }
        impl_->descriptorPoolManager_ = std::move(managerResult).Unwrap();
    }

    VkDescriptorSetLayout vkLayout = layoutResult.Unwrap().get().GetVkDescriptorSetLayout();
    auto setResult = impl_->descriptorPoolManager_.Allocate(vkLayout);
    if (setResult.IsErr()) {
        return Result<BindGroupHandle>::Err(setResult.GetError(),
                                            std::string(setResult.GetMessage()));
    }

    const auto allocation = setResult.Unwrap();

    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    if (!impl_->freeDescriptorSetIndices_.empty()) {
        index = impl_->freeDescriptorSetIndices_.back();
        impl_->freeDescriptorSetIndices_.pop_back();
        generation = ++impl_->descriptorSets_[index].generation;
        impl_->descriptorSets_[index].vkSet = allocation.set;
        impl_->descriptorSets_[index].descriptorPoolIndex = allocation.poolIndex;
        impl_->descriptorSets_[index].layout = layout;
        impl_->descriptorSets_[index].inUse = true;
    } else {
        index = static_cast<std::uint32_t>(impl_->descriptorSets_.size());
        generation = 0;
        impl_->descriptorSets_.push_back(
            {allocation.set, allocation.poolIndex, layout, generation, true});
    }

    return Result<BindGroupHandle>::Ok(BindGroupHandle(index, generation));
}

void VulkanDevice::FreeBindGroup(BindGroupHandle set) noexcept {
    if (!impl_ || !set.IsValid())
        return;
    if (set.index >= impl_->descriptorSets_.size())
        return;

    auto& entry = impl_->descriptorSets_[set.index];
    if (entry.generation != set.generation || !entry.inUse)
        return; // stale handle

    impl_->descriptorPoolManager_.Free(
        VulkanDescriptorSetAllocation{entry.vkSet, entry.descriptorPoolIndex});
    entry.vkSet = VK_NULL_HANDLE;
    entry.descriptorPoolIndex = 0;
    entry.layout = BindGroupLayoutHandle{};
    entry.inUse = false;
    ++entry.generation; // invalidate old handles
    impl_->freeDescriptorSetIndices_.push_back(set.index);
}

auto VulkanDevice::GetDescriptorSet(BindGroupHandle handle) -> Result<VkDescriptorSet> {
    if (!impl_ || !handle.IsValid()) {
        return Result<VkDescriptorSet>::Err(ErrorCode::InvalidData, "Invalid bind group handle");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<VkDescriptorSet>::Err(ErrorCode::DeviceLost,
                                            impl_->DeviceLostMessage("GetDescriptorSet"));
    }
    if (handle.index >= impl_->descriptorSets_.size()) {
        return Result<VkDescriptorSet>::Err(ErrorCode::InvalidData,
                                            "Bind group handle index is out of range");
    }
    auto& entry = impl_->descriptorSets_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse) {
        return Result<VkDescriptorSet>::Err(ErrorCode::InvalidData,
                                            "Bind group handle is stale or destroyed");
    }
    return Result<VkDescriptorSet>::Ok(entry.vkSet);
}

auto VulkanDevice::ValidateBindGroupBinding(std::uint32_t groupIndex, PipelineHandle pipelineLayout,
                                            BindGroupHandle bindGroup) -> Result<VkDescriptorSet> {
    if (!impl_ || !bindGroup.IsValid()) {
        return Result<VkDescriptorSet>::Err(ErrorCode::InvalidData,
                                            "SetBindGroup: invalid bind group handle");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<VkDescriptorSet>::Err(ErrorCode::DeviceLost,
                                            impl_->DeviceLostMessage("ValidateBindGroupBinding"));
    }
    if (bindGroup.index >= impl_->descriptorSets_.size()) {
        return Result<VkDescriptorSet>::Err(
            ErrorCode::InvalidData, "SetBindGroup: bind group handle index is out of range");
    }
    const auto& bindGroupEntry = impl_->descriptorSets_[bindGroup.index];
    if (bindGroupEntry.generation != bindGroup.generation || !bindGroupEntry.inUse) {
        return Result<VkDescriptorSet>::Err(
            ErrorCode::InvalidData, "SetBindGroup: bind group handle is stale or destroyed");
    }
    if (!bindGroupEntry.layout.IsValid() ||
        bindGroupEntry.layout.index >= impl_->bindGroupLayouts_.size()) {
        return Result<VkDescriptorSet>::Err(ErrorCode::InvalidData,
                                            "SetBindGroup: bind group layout handle is invalid");
    }
    const auto& bindGroupLayoutEntry = impl_->bindGroupLayouts_[bindGroupEntry.layout.index];
    if (bindGroupLayoutEntry.generation != bindGroupEntry.layout.generation ||
        !bindGroupLayoutEntry.inUse) {
        return Result<VkDescriptorSet>::Err(
            ErrorCode::InvalidData, "SetBindGroup: bind group layout handle is stale or destroyed");
    }

    if (!pipelineLayout.IsValid()) {
        return Result<VkDescriptorSet>::Err(ErrorCode::InvalidData,
                                            "SetBindGroup: invalid pipeline layout handle");
    }
    if (pipelineLayout.index >= impl_->pipelineLayouts_.size()) {
        return Result<VkDescriptorSet>::Err(
            ErrorCode::InvalidData, "SetBindGroup: pipeline layout handle index is out of range");
    }
    const auto& pipelineLayoutEntry = impl_->pipelineLayouts_[pipelineLayout.index];
    if (pipelineLayoutEntry.generation != pipelineLayout.generation ||
        !pipelineLayoutEntry.layout.IsValid()) {
        return Result<VkDescriptorSet>::Err(
            ErrorCode::InvalidData, "SetBindGroup: pipeline layout handle is stale or destroyed");
    }
    auto compatibility = detail::ValidateBindGroupLayoutSlotCompatibility(
        pipelineLayoutEntry.bindGroupLayouts, groupIndex, bindGroupEntry.layout);
    if (compatibility.IsErr()) {
        return Result<VkDescriptorSet>::Err(compatibility.GetError(),
                                            std::string(compatibility.GetMessage()));
    }

    return Result<VkDescriptorSet>::Ok(bindGroupEntry.vkSet);
}

// ── UpdateBindGroup ───────────────────────────────────────────

auto VulkanDevice::UpdateBindGroup(std::span<const BindGroupWrite> writes) -> Result<void> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<void>::Err(ErrorCode::Unknown, "Device not initialized");
    }
    if (impl_->deviceLostObservers_.HasDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("UpdateBindGroup"));
    }

    if (writes.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UpdateBindGroup: writes must not be empty");
    }

    // Accumulate write structures and keep descriptor infos alive during vkUpdateDescriptorSets.
    std::vector<VkWriteDescriptorSet> vkWrites;
    vkWrites.reserve(writes.size());

    std::vector<VkDescriptorBufferInfo> bufferInfos;
    std::vector<VkDescriptorImageInfo> imageInfos;
    bufferInfos.reserve(writes.size());
    imageInfos.reserve(writes.size());

    for (const auto& write : writes) {
        // Validate bind group handle.
        auto setResult = GetDescriptorSet(write.bindGroup);
        if (setResult.IsErr()) {
            return Result<void>::Err(setResult.GetError(),
                                     "UpdateBindGroup: " + std::string(setResult.GetMessage()));
        }
        VkDescriptorSet vkSet = setResult.Unwrap();
        const auto& setEntry = impl_->descriptorSets_[write.bindGroup.index];
        const auto layoutHandle = setEntry.layout;
        if (!layoutHandle.IsValid() || layoutHandle.index >= impl_->bindGroupLayouts_.size()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UpdateBindGroup: bind group layout handle is invalid");
        }
        const auto& layoutEntry = impl_->bindGroupLayouts_[layoutHandle.index];
        if (layoutEntry.generation != layoutHandle.generation || !layoutEntry.inUse) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "UpdateBindGroup: bind group layout handle is stale or destroyed");
        }
        const auto* bindingEntry = FindBindingEntry(layoutEntry.bindings, write.binding);
        if (!bindingEntry) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UpdateBindGroup: binding is not declared by layout");
        }
        if (bindingEntry->type != write.type) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UpdateBindGroup: write type does not match layout binding");
        }
        if (bindingEntry->count != 1) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "UpdateBindGroup: descriptor array writes are not supported in v0");
        }

        VkWriteDescriptorSet vkWrite{};
        vkWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        vkWrite.dstSet = vkSet;
        vkWrite.dstBinding = write.binding;
        vkWrite.dstArrayElement = 0;
        vkWrite.descriptorCount = bindingEntry->count;
        vkWrite.descriptorType = ToVkWriteDescriptorType(bindingEntry->type);

        switch (bindingEntry->type) {
        case BindingType::UniformBuffer: {
            // Validate buffer handle.
            auto bufferResult = GetBuffer(write.buffer.buffer);
            if (bufferResult.IsErr()) {
                return Result<void>::Err(bufferResult.GetError(),
                                         "UpdateBindGroup: " +
                                             std::string(bufferResult.GetMessage()));
            }
            auto& buffer = bufferResult.Unwrap().get();
            auto bufferInfoResult = GetBufferInfo(write.buffer.buffer);
            if (bufferInfoResult.IsErr()) {
                return Result<void>::Err(bufferInfoResult.GetError(),
                                         "UpdateBindGroup: " +
                                             std::string(bufferInfoResult.GetMessage()));
            }
            const auto rhiBufferInfo = bufferInfoResult.Unwrap();
            if (!HasAnyFlag(rhiBufferInfo.usage, BufferUsage::Uniform)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "UpdateBindGroup: uniform buffer write requires Uniform usage");
            }
            if (write.buffer.range == 0) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "UpdateBindGroup: uniform buffer range must be > 0");
            }
            if (write.buffer.offset > rhiBufferInfo.size ||
                write.buffer.range > rhiBufferInfo.size - write.buffer.offset) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "UpdateBindGroup: uniform buffer range exceeds buffer size");
            }

            VkDescriptorBufferInfo bufferInfo{};
            bufferInfo.buffer = buffer.GetVkBuffer();
            bufferInfo.offset = write.buffer.offset;
            bufferInfo.range = write.buffer.range;

            bufferInfos.push_back(bufferInfo);
            vkWrite.pBufferInfo = &bufferInfos.back();
            break;
        }
        case BindingType::CombinedImageSampler: {
            // Validate texture handle.
            auto textureResult = GetTexture(write.image.texture);
            if (textureResult.IsErr()) {
                return Result<void>::Err(textureResult.GetError(),
                                         "UpdateBindGroup: " +
                                             std::string(textureResult.GetMessage()));
            }
            auto& texture = textureResult.Unwrap().get();
            const auto& textureEntry = impl_->textures_[write.image.texture.index];
            if (!HasAnyFlag(textureEntry.desc.usage, TextureUsage::Sampled)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "UpdateBindGroup: sampled image write requires Sampled texture usage");
            }

            // Validate sampler handle.
            auto samplerResult = GetSampler(write.image.sampler);
            if (samplerResult.IsErr()) {
                return Result<void>::Err(samplerResult.GetError(),
                                         "UpdateBindGroup: " +
                                             std::string(samplerResult.GetMessage()));
            }
            auto& sampler = samplerResult.Unwrap().get();

            VkDescriptorImageInfo imageInfo{};
            imageInfo.sampler = sampler.GetVkSampler();
            imageInfo.imageView = texture.GetVkImageView();
            imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

            imageInfos.push_back(imageInfo);
            vkWrite.pImageInfo = &imageInfos.back();
            break;
        }
        }

        vkWrites.push_back(vkWrite);
    }

    // Single vkUpdateDescriptorSets call for all writes.
    vkUpdateDescriptorSets(impl_->device_, static_cast<std::uint32_t>(vkWrites.size()),
                           vkWrites.data(), 0, nullptr);

    return Result<void>::Ok();
}

} // namespace duct::rhi::vulkan
