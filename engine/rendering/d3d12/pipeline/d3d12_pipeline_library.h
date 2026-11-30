#pragma once

#include "engine/rendering/d3d12/d3d12_device_lost.h"
#include "engine/rendering/rhi/rhi_pipeline_cache.h"

#include <mutex>
#include <set>
#include <wrl/client.h>

namespace duct::rhi::d3d12 {

class PipelineLibrary {
  public:
    [[nodiscard]] auto Initialize(ID3D12Device1& device, DeviceLostTracker& lost,
                                  const PipelineCacheIdentity& identity, PipelineCacheSeed seed)
        -> Result<PipelineCacheInitReport>;
    [[nodiscard]] auto Export(DeviceLostTracker& lost, ID3D12Device& device)
        -> Result<PipelineCacheExport>;
    void Shutdown() noexcept;

    [[nodiscard]] auto ProfileDigest() const noexcept -> const core::Sha256Digest& {
        return profile_;
    }
    [[nodiscard]] auto Stats() const noexcept -> PipelineCacheStats;
    void ObserveBind(bool& prewarmed) noexcept;
    [[nodiscard]] auto HasLibrary() const noexcept -> bool {
        return library_ != nullptr && healthy_;
    }

    [[nodiscard]] auto Create(ID3D12Device& device, DeviceLostTracker& lost,
                              const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc,
                              PipelineRecipeSignature signature,
                              rhi::detail::PipelineCreationMode mode)
        -> Result<Microsoft::WRL::ComPtr<ID3D12PipelineState>>;
    [[nodiscard]] auto Create(ID3D12Device& device, DeviceLostTracker& lost,
                              const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc,
                              PipelineRecipeSignature signature,
                              rhi::detail::PipelineCreationMode mode)
        -> Result<Microsoft::WRL::ComPtr<ID3D12PipelineState>>;

  private:
    template <typename Desc>
    auto CreateNative(ID3D12Device& device, DeviceLostTracker& lost, const Desc& desc,
                      PipelineRecipeSignature signature, PipelineDomain domain,
                      rhi::detail::PipelineCreationMode mode)
        -> Result<Microsoft::WRL::ComPtr<ID3D12PipelineState>>;

    mutable std::mutex mutex_;
    // ID3D12Device1 borrows this buffer until the library's final Release.
    std::vector<std::byte> seed_;
    Microsoft::WRL::ComPtr<ID3D12PipelineLibrary> library_;
    std::set<PipelineRecipeSignature> directory_;
    std::vector<PipelineRecipeSignature> seedDirectory_;
    core::Sha256Digest profile_;
    PipelineCacheStats stats_;
    bool initialized_ = false;
    bool attemptedCreation_ = false;
    bool exported_ = false;
    bool healthy_ = true;
    bool dirty_ = false;
};

} // namespace duct::rhi::d3d12
