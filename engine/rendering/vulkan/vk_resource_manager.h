#pragma once

#include "vk_buffer.h"
#include "vk_gpu_allocator.h"
#include "vk_sampler.h"
#include "vk_texture.h"

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace duct::rhi::vulkan {

struct VulkanResourceManagerCallbacks {
    std::function<bool()> isDeviceLost;
    std::function<std::string(const char*)> deviceLostMessage;
    std::function<bool()> canDestroyImmediately;
    std::function<std::uint32_t(std::uint32_t)> getRetirementSlot;
};

struct VulkanResourceManagerInitInfo {
    VkDevice device = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    std::uint64_t backingBlockAlignment = 1;
    VulkanGpuAllocatorInitInfo allocatorInfo{};
    VulkanResourceManagerCallbacks callbacks;
};

class VulkanResourceManager {
  public:
    VulkanResourceManager() noexcept = default;
    ~VulkanResourceManager();

    VulkanResourceManager(const VulkanResourceManager&) = delete;
    auto operator=(const VulkanResourceManager&) -> VulkanResourceManager& = delete;
    VulkanResourceManager(VulkanResourceManager&& other) noexcept = delete;
    auto operator=(VulkanResourceManager&& other) noexcept -> VulkanResourceManager& = delete;

    [[nodiscard]] auto Init(VulkanResourceManagerInitInfo info) -> Result<void>;
    void Shutdown() noexcept;

    [[nodiscard]] auto SupportsDeviceLocalHostVisible() const noexcept -> bool;
    void ResizeRetirementBuckets(std::uint32_t frameCount);
    void FlushRetirementBucket(std::uint32_t slot);
    void FlushAllRetiredObjects();

    [[nodiscard]] auto CaptureResourceLeakReport() const -> RhiResourceLeakReport;

    [[nodiscard]] auto CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle>;
    void DestroyBuffer(BufferHandle handle) noexcept;
    [[nodiscard]] auto GetPlacedBufferRequirements(const BufferDesc& desc,
                                                   GpuMemoryDomain domain) const
        -> Result<RhiPlacedResourceRequirements>;
    [[nodiscard]] auto GetPlacedTextureRequirements(const TextureDesc& desc,
                                                    GpuMemoryDomain domain) const
        -> Result<RhiPlacedResourceRequirements>;
    // Merge a group of placed-resource requirements. Vulkan intersects hardware memoryTypeBits
    // (AND); an empty intersection rejects the group. Backend-private mask semantics stay here.
    [[nodiscard]] auto
    MergePlacedRequirements(std::span<const RhiPlacedResourceRequirements> requirements) const
        -> Result<RhiMergedBackingRequirement>;
    [[nodiscard]] auto AllocateBackingBlock(const RhiBackingBlockDesc& desc)
        -> Result<RhiBackingBlockHandle>;
    void ReleaseBackingBlock(RhiBackingBlockHandle handle) noexcept;
    [[nodiscard]] auto CreatePlacedBuffer(const RhiPlacedBufferDesc& desc) -> Result<BufferHandle>;
    [[nodiscard]] auto CreatePlacedTexture(const RhiPlacedTextureDesc& desc)
        -> Result<TextureHandle>;
    [[nodiscard]] auto GetBuffer(BufferHandle handle)
        -> Result<std::reference_wrapper<VulkanBuffer>>;
    [[nodiscard]] auto GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo>;
    [[nodiscard]] auto WriteBuffer(BufferHandle handle, std::uint64_t offset,
                                   std::span<const std::byte> data) -> Result<void>;

    [[nodiscard]] auto CreateTexture(const TextureDesc& desc) -> Result<TextureHandle>;
    void DestroyTexture(TextureHandle handle) noexcept;
    [[nodiscard]] auto GetTexture(TextureHandle handle)
        -> Result<std::reference_wrapper<VulkanTexture>>;
    [[nodiscard]] auto GetTextureInfo(TextureHandle handle) const -> Result<TextureInfo>;
    [[nodiscard]] auto GetTextureLayout(TextureHandle handle) const -> Result<VkImageLayout>;
    void SetTextureLayout(TextureHandle handle, VkImageLayout layout) noexcept;

    [[nodiscard]] auto CreateSampler(const SamplerDesc& desc) -> Result<SamplerHandle>;
    void DestroySampler(SamplerHandle handle) noexcept;
    [[nodiscard]] auto GetSampler(SamplerHandle handle)
        -> Result<std::reference_wrapper<VulkanSampler>>;

  private:
    enum class RetiredObjectKind : std::uint8_t {
        Buffer,
        Texture,
        Sampler,
    };

    struct RetiredObject {
        RetiredObjectKind kind = RetiredObjectKind::Buffer;
        std::uint32_t index = 0;
    };

    struct BufferEntry {
        VulkanBuffer buffer;
        std::uint32_t generation = 0;
        BufferDesc desc;
        std::string debugName;
        RhiBackingBlockHandle backingBlock{};
        bool inUse = false;
        bool retiring = false;
    };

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

    struct BackingBlockEntry {
        VulkanGpuAllocation allocation;
        RhiBackingBlockDesc desc;
        std::string debugName;
        std::uint32_t generation = 0;
        std::uint32_t livePlacedResourceCount = 0;
        bool inUse = false;
        bool releaseRequested = false;
    };

    struct SamplerEntry {
        VulkanSampler sampler;
        std::uint32_t generation = 0;
        bool inUse = false;
        bool retiring = false;
    };

    struct BufferRequirementsCacheKey {
        std::uint64_t size = 0;
        BufferUsage usage = BufferUsage::None;
        MemoryUsage memoryUsage = MemoryUsage::GpuOnly;
        GpuMemoryDomain domain = GpuMemoryDomain::DeviceLocal;
    };

    struct BufferRequirementsCacheEntry {
        BufferRequirementsCacheKey key;
        RhiPlacedResourceRequirements requirements{};
    };

    struct TextureRequirementsCacheKey {
        std::uint32_t width = 1;
        std::uint32_t height = 1;
        std::uint32_t depth = 1;
        std::uint32_t mipLevels = 1;
        std::uint32_t arrayLayers = 1;
        Format format = Format::Undefined;
        TextureDimension dimension = TextureDimension::Texture2D;
        TextureUsage usage = TextureUsage::Sampled;
        std::uint32_t samples = 1;
        GpuMemoryDomain domain = GpuMemoryDomain::DeviceLocal;
    };

    struct TextureRequirementsCacheEntry {
        TextureRequirementsCacheKey key;
        RhiPlacedResourceRequirements requirements{};
    };

    [[nodiscard]] auto ValidateCallbacks() const -> Result<void>;
    [[nodiscard]] auto IsDeviceLost() const noexcept -> bool;
    [[nodiscard]] auto DeviceLostMessage(const char* operation) const -> std::string;
    [[nodiscard]] auto CanDestroyImmediately() const noexcept -> bool;
    [[nodiscard]] auto GetRetirementSlot() const noexcept -> std::uint32_t;

    void DestroyBufferNow(std::uint32_t index) noexcept;
    void DestroyTextureNow(std::uint32_t index) noexcept;
    void DestroySamplerNow(std::uint32_t index) noexcept;
    void ReleaseBackingBlockNow(std::uint32_t index) noexcept;
    void QueueRetiredObject(RetiredObjectKind kind, std::uint32_t index);
    void ReleasePlacedBackingReference(RhiBackingBlockHandle backingBlock,
                                       const char* operation) noexcept;
    [[nodiscard]] static auto MakeBufferRequirementsCacheKey(const BufferDesc& desc,
                                                             GpuMemoryDomain domain) noexcept
        -> BufferRequirementsCacheKey;
    [[nodiscard]] static auto MakeTextureRequirementsCacheKey(const TextureDesc& desc,
                                                              GpuMemoryDomain domain) noexcept
        -> TextureRequirementsCacheKey;
    [[nodiscard]] auto FindCachedPlacedBufferRequirements(const BufferDesc& desc,
                                                          GpuMemoryDomain domain) const noexcept
        -> const RhiPlacedResourceRequirements*;
    [[nodiscard]] auto FindCachedPlacedTextureRequirements(const TextureDesc& desc,
                                                           GpuMemoryDomain domain) const noexcept
        -> const RhiPlacedResourceRequirements*;
    void CachePlacedBufferRequirements(const BufferDesc& desc, GpuMemoryDomain domain,
                                       const RhiPlacedResourceRequirements& requirements) const;
    void CachePlacedTextureRequirements(const TextureDesc& desc, GpuMemoryDomain domain,
                                        const RhiPlacedResourceRequirements& requirements) const;

    VkDevice device_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    std::uint64_t backingBlockAlignment_ = 1;
    VulkanGpuAllocator gpuAllocator_;
    VulkanResourceManagerCallbacks callbacks_{};
    std::vector<BufferEntry> buffers_;
    std::vector<std::uint32_t> freeBufferIndices_;
    std::vector<TextureEntry> textures_;
    std::vector<std::uint32_t> freeTextureIndices_;
    std::vector<BackingBlockEntry> backingBlocks_;
    std::vector<std::uint32_t> freeBackingBlockIndices_;
    std::vector<SamplerEntry> samplers_;
    std::vector<std::uint32_t> freeSamplerIndices_;
    std::vector<std::vector<RetiredObject>> retirementBuckets_;
    mutable std::vector<BufferRequirementsCacheEntry> bufferRequirementsCache_;
    mutable std::vector<TextureRequirementsCacheEntry> textureRequirementsCache_;
};

} // namespace duct::rhi::vulkan
