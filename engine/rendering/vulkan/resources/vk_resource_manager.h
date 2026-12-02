#pragma once

#include "engine/rendering/vulkan/vk_buffer.h"
#include "engine/rendering/vulkan/vk_gpu_allocator.h"
#include "engine/rendering/vulkan/vk_texture.h"
#include "vk_sampler.h"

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

struct ResourceManagerCallbacks {
    std::function<bool()> isDeviceLost;
    std::function<std::string(const char*)> deviceLostMessage;
    std::function<bool()> hasUnsubmittedCommands;
    std::function<GpuFrontier()> lastSubmittedFrontier;
    std::function<GpuFrontier()> completedFrontier;
};

struct ResourceManagerInitInfo {
    VkDevice device = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    std::uint64_t backingBlockAlignment = 1;
    GpuAllocatorInitInfo allocatorInfo{};
    std::array<std::uint32_t, 2> stagingQueueFamilies{};
    ResourceManagerCallbacks callbacks;
};

class ResourceManager {
  public:
    ResourceManager() noexcept = default;
    ~ResourceManager();

    ResourceManager(const ResourceManager&) = delete;
    auto operator=(const ResourceManager&) -> ResourceManager& = delete;
    ResourceManager(ResourceManager&& other) noexcept = delete;
    auto operator=(ResourceManager&& other) noexcept -> ResourceManager& = delete;

    [[nodiscard]] auto Init(ResourceManagerInitInfo info) -> Result<void>;
    void Shutdown() noexcept;

    [[nodiscard]] auto SupportsDeviceLocalHostVisible() const noexcept -> bool;
    void CollectRetired();
    void MarkTerminalGpuDrain() noexcept;

    [[nodiscard]] auto CaptureResourceLeakReport() const -> ResourceLeakReport;
    [[nodiscard]] auto CaptureMemoryBudget() const -> GpuMemoryBudgetSnapshot;

    [[nodiscard]] auto CreateBuffer(const BufferDesc& desc, bool dedicated = false)
        -> Result<BufferHandle>;
    void DestroyBuffer(BufferHandle handle) noexcept;
    [[nodiscard]] auto IsBufferReleased(BufferHandle handle) const noexcept -> bool;
    [[nodiscard]] auto GetPlacedBufferRequirements(const BufferDesc& desc,
                                                   GpuMemoryDomain domain) const
        -> Result<PlacedResourceRequirements>;
    [[nodiscard]] auto GetPlacedTextureRequirements(const TextureDesc& desc,
                                                    GpuMemoryDomain domain) const
        -> Result<PlacedResourceRequirements>;
    // Merge a group of placed-resource requirements. Vulkan intersects hardware memoryTypeBits
    // (AND); an empty intersection rejects the group. Backend-private mask semantics stay here.
    [[nodiscard]] auto
    MergePlacedRequirements(std::span<const PlacedResourceRequirements> requirements) const
        -> Result<MergedBackingRequirement>;
    [[nodiscard]] auto AllocateBackingBlock(const BackingBlockDesc& desc)
        -> Result<BackingBlockHandle>;
    void ReleaseBackingBlock(BackingBlockHandle handle) noexcept;
    [[nodiscard]] auto IsBackingBlockReleased(BackingBlockHandle handle) const noexcept -> bool;
    [[nodiscard]] auto CreatePlacedBuffer(const PlacedBufferDesc& desc) -> Result<BufferHandle>;
    [[nodiscard]] auto CreatePlacedTexture(const PlacedTextureDesc& desc) -> Result<TextureHandle>;
    [[nodiscard]] auto CreateAccelerationStructureBacking(std::uint64_t bytes,
                                                          const char* debugName) -> Result<Buffer> {
        return Buffer::Create(
            gpuAllocator_, device_,
            {.size = bytes, .usage = BufferUsage::DeviceAddressable, .debugName = debugName},
            VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR);
    }
    [[nodiscard]] auto GetBuffer(BufferHandle handle) -> Result<std::reference_wrapper<Buffer>>;
    [[nodiscard]] auto GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo>;
    [[nodiscard]] auto WriteBuffer(BufferHandle handle, std::uint64_t offset,
                                   std::span<const std::byte> data) -> Result<void>;

    [[nodiscard]] auto CreateTexture(const TextureDesc& desc, bool dedicated = false)
        -> Result<TextureHandle>;
    void DestroyTexture(TextureHandle handle) noexcept;
    [[nodiscard]] auto IsTextureReleased(TextureHandle handle) const noexcept -> bool;
    [[nodiscard]] auto GetTexture(TextureHandle handle) -> Result<std::reference_wrapper<Texture>>;
    [[nodiscard]] auto GetTextureInfo(TextureHandle handle) const -> Result<TextureInfo>;
    [[nodiscard]] auto GetTextureLayout(TextureHandle handle) const -> Result<VkImageLayout>;
    void SetTextureLayout(TextureHandle handle, VkImageLayout layout) noexcept;

    [[nodiscard]] auto CreateSampler(const SamplerDesc& desc) -> Result<SamplerHandle>;
    void DestroySampler(SamplerHandle handle) noexcept;
    [[nodiscard]] auto GetSampler(SamplerHandle handle) -> Result<std::reference_wrapper<Sampler>>;

  private:
    enum class RetiredObjectKind : std::uint8_t {
        Buffer,
        Texture,
        Sampler,
    };

    struct RetiredObject {
        RetiredObjectKind kind = RetiredObjectKind::Buffer;
        std::uint32_t index = 0;
        GpuFrontier frontier;
        bool waitForRecording = false;
    };

    struct BufferEntry {
        Buffer buffer;
        std::uint32_t generation = 0;
        BufferDesc desc;
        std::string debugName;
        BackingBlockHandle backingBlock{};
        bool inUse = false;
        bool retiring = false;
    };

    struct TextureEntry {
        Texture texture;
        std::uint32_t generation = 0;
        TextureDesc desc;
        std::string debugName;
        BackingBlockHandle backingBlock{};
        VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
        bool inUse = false;
        bool retiring = false;
    };

    struct BackingBlockEntry {
        GpuAllocation allocation;
        BackingBlockDesc desc;
        std::string debugName;
        std::uint32_t generation = 0;
        std::uint32_t livePlacedResourceCount = 0;
        bool inUse = false;
        bool releaseRequested = false;
    };

    struct SamplerEntry {
        Sampler sampler;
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
        PlacedResourceRequirements requirements{};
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
        PlacedResourceRequirements requirements{};
    };

    [[nodiscard]] auto ValidateCallbacks() const -> Result<void>;
    [[nodiscard]] auto IsDeviceLost() const noexcept -> bool;
    [[nodiscard]] auto DeviceLostMessage(const char* operation) const -> std::string;
    [[nodiscard]] auto CanDestroyImmediately() const noexcept -> bool;

    void DestroyBufferNow(std::uint32_t index) noexcept;
    void DestroyTextureNow(std::uint32_t index) noexcept;
    void DestroySamplerNow(std::uint32_t index) noexcept;
    void ReleaseBackingBlockNow(std::uint32_t index) noexcept;
    void QueueRetiredObject(RetiredObjectKind kind, std::uint32_t index);
    void ReleasePlacedBackingReference(BackingBlockHandle backingBlock,
                                       const char* operation) noexcept;
    [[nodiscard]] static auto MakeBufferRequirementsCacheKey(const BufferDesc& desc,
                                                             GpuMemoryDomain domain) noexcept
        -> BufferRequirementsCacheKey;
    [[nodiscard]] static auto MakeTextureRequirementsCacheKey(const TextureDesc& desc,
                                                              GpuMemoryDomain domain) noexcept
        -> TextureRequirementsCacheKey;
    [[nodiscard]] auto FindCachedPlacedBufferRequirements(const BufferDesc& desc,
                                                          GpuMemoryDomain domain) const noexcept
        -> const PlacedResourceRequirements*;
    [[nodiscard]] auto FindCachedPlacedTextureRequirements(const TextureDesc& desc,
                                                           GpuMemoryDomain domain) const noexcept
        -> const PlacedResourceRequirements*;
    void CachePlacedBufferRequirements(const BufferDesc& desc, GpuMemoryDomain domain,
                                       const PlacedResourceRequirements& requirements) const;
    void CachePlacedTextureRequirements(const TextureDesc& desc, GpuMemoryDomain domain,
                                        const PlacedResourceRequirements& requirements) const;

    VkDevice device_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    std::uint64_t backingBlockAlignment_ = 1;
    GpuAllocator gpuAllocator_;
    ResourceManagerCallbacks callbacks_{};
    std::vector<BufferEntry> buffers_;
    std::vector<std::uint32_t> freeBufferIndices_;
    std::vector<TextureEntry> textures_;
    std::vector<std::uint32_t> freeTextureIndices_;
    std::vector<BackingBlockEntry> backingBlocks_;
    std::vector<std::uint32_t> freeBackingBlockIndices_;
    std::vector<SamplerEntry> samplers_;
    std::vector<std::uint32_t> freeSamplerIndices_;
    std::vector<RetiredObject> retiredObjects_;
    bool terminalGpuDrained_ = false;
    std::array<std::uint32_t, 2> stagingQueueFamilies_{};
    mutable std::vector<BufferRequirementsCacheEntry> bufferRequirementsCache_;
    mutable std::vector<TextureRequirementsCacheEntry> textureRequirementsCache_;
};

} // namespace duct::rhi::vulkan
