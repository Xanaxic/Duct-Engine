#pragma once

#include "vk_descriptor.h"
#include "vk_pipeline.h"
#include "vk_shader.h"

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_shader.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <variant>
#include <vector>

namespace duct::rhi {
struct FeatureProfile;
}

namespace duct::rhi::vulkan {

struct PipelineManagerCallbacks {
    std::function<bool()> isDeviceLost;
    std::function<std::string(const char*)> deviceLostMessage;
    std::function<Result<std::reference_wrapper<DescriptorLayout>>(BindGroupLayoutHandle)>
        getDescriptorLayout;
    std::function<void(const char*, VkResult)> recordFailure;
};

struct PipelineManagerInitInfo {
    VkDevice device = VK_NULL_HANDLE;
    const FeatureProfile* featureProfile = nullptr;
    std::uint32_t maxBindGroups = 0;
    std::uint32_t maxPushConstantBytes = 0;
    PipelineManagerCallbacks callbacks;
};

class PipelineManager {
  public:
    PipelineManager() noexcept = default;
    ~PipelineManager();

    PipelineManager(const PipelineManager&) = delete;
    auto operator=(const PipelineManager&) -> PipelineManager& = delete;
    PipelineManager(PipelineManager&& other) noexcept = delete;
    auto operator=(PipelineManager&& other) noexcept -> PipelineManager& = delete;

    [[nodiscard]] auto Init(PipelineManagerInitInfo info) -> Result<void>;
    void Shutdown() noexcept;
    [[nodiscard]] auto InitializePipelineCache(const PipelineCacheIdentity& identity,
                                               PipelineCacheSeed seed)
        -> Result<PipelineCacheInitReport>;
    [[nodiscard]] auto ExportPipelineCacheData() -> Result<PipelineCacheExport>;
    [[nodiscard]] auto CacheStats() const noexcept -> PipelineCacheStats { return cacheStats_; }

    [[nodiscard]] auto CreateShaderModule(const ShaderModuleDesc& desc) -> Result<ShaderHandle>;
    void DestroyShaderModule(ShaderHandle handle) noexcept;
    [[nodiscard]] auto GetShaderModule(ShaderHandle handle)
        -> Result<std::reference_wrapper<ShaderModule>>;

    [[nodiscard]] auto CreatePipelineLayout(const PipelineLayoutDesc& desc)
        -> Result<PipelineHandle>;
    void DestroyPipelineLayout(PipelineHandle handle) noexcept;
    [[nodiscard]] auto GetPipelineLayout(PipelineHandle handle)
        -> Result<std::reference_wrapper<PipelineLayout>>;
    [[nodiscard]] auto GetPipelineLayoutBindGroupLayouts(PipelineHandle handle) const
        -> Result<std::reference_wrapper<const std::vector<BindGroupLayoutHandle>>>;

    [[nodiscard]] auto CreateGraphicsPipeline(const GraphicsPipelineDesc& desc)
        -> Result<PipelineHandle>;
    void DestroyGraphicsPipeline(PipelineHandle handle) noexcept;
    [[nodiscard]] auto CreateComputePipeline(const ComputePipelineDesc& desc)
        -> Result<PipelineHandle>;
    void DestroyComputePipeline(PipelineHandle handle) noexcept;
    [[nodiscard]] auto GetComputePipeline(PipelineHandle handle)
        -> Result<std::reference_wrapper<ComputePipeline>>;
    [[nodiscard]] auto GetGraphicsPipeline(PipelineHandle handle)
        -> Result<std::reference_wrapper<GraphicsPipeline>>;
    void ObservePipelineBind(PipelineHandle handle) noexcept;

  private:
    struct ShaderEntry {
        ShaderModule shader;
        std::uint32_t generation = 0;
        core::Sha256Digest digest;
    };

    struct PipelineLayoutEntry {
        PipelineLayout layout;
        std::vector<BindGroupLayoutHandle> bindGroupLayouts;
        std::uint32_t generation = 0;
        core::Sha256Digest digest;
    };

    struct PipelineEntry {
        std::variant<GraphicsPipeline, ComputePipeline> pipeline;
        std::uint32_t generation = 0;
        bool prewarmed = false;
    };

    [[nodiscard]] auto ValidateCallbacks() const -> Result<void>;
    [[nodiscard]] auto IsDeviceLost() const noexcept -> bool;
    [[nodiscard]] auto DeviceLostMessage(const char* operation) const -> std::string;
    void ObserveCreation(const PipelineCreation& creation, PipelineDomain domain, bool created);

    VkDevice device_ = VK_NULL_HANDLE;
    const FeatureProfile* featureProfile_ = nullptr;
    std::uint32_t maxBindGroups_ = 0;
    std::uint32_t maxPushConstantBytes_ = 0;
    PipelineManagerCallbacks callbacks_{};
    std::vector<ShaderEntry> shaders_;
    std::vector<std::uint32_t> freeShaderIndices_;
    std::vector<PipelineLayoutEntry> pipelineLayouts_;
    std::vector<std::uint32_t> freePipelineLayoutIndices_;
    std::vector<PipelineEntry> pipelines_;
    std::vector<std::uint32_t> freePipelineIndices_;
    VkPipelineCache cache_ = VK_NULL_HANDLE;
    core::Sha256Digest cacheProfile_;
    std::set<PipelineRecipeSignature> cacheDirectory_;
    std::vector<PipelineRecipeSignature> seedDirectory_;
    PipelineCacheStats cacheStats_;
    bool cacheInitialized_ = false;
    bool attemptedCreation_ = false;
    bool cacheExported_ = false;
    bool cacheDirty_ = false;
    bool cacheHealthy_ = true;
};

} // namespace duct::rhi::vulkan
