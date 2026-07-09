#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace duct::rhi {
class RHIDevice;
} // namespace duct::rhi

namespace duct::imgui_backend {

class ImGuiTextureAsset {
  public:
    ImGuiTextureAsset() noexcept = default;
    ~ImGuiTextureAsset();

    ImGuiTextureAsset(const ImGuiTextureAsset&) = delete;
    auto operator=(const ImGuiTextureAsset&) -> ImGuiTextureAsset& = delete;
    ImGuiTextureAsset(ImGuiTextureAsset&&) = delete;
    auto operator=(ImGuiTextureAsset&&) -> ImGuiTextureAsset& = delete;

    [[nodiscard]] auto LoadPngRgba8(rhi::RHIDevice& device, const std::filesystem::path& path,
                                    std::string debugName,
                                    rhi::Format format = rhi::Format::R8G8B8A8_UNorm)
        -> Result<void>;

    [[nodiscard]] auto GetTexture() const noexcept -> rhi::TextureHandle { return texture_; }
    [[nodiscard]] auto GetSampler() const noexcept -> rhi::SamplerHandle { return sampler_; }
    [[nodiscard]] auto GetWidth() const noexcept -> std::uint32_t { return width_; }
    [[nodiscard]] auto GetHeight() const noexcept -> std::uint32_t { return height_; }

    void Shutdown() noexcept;

  private:
    rhi::RHIDevice* device_ = nullptr;
    rhi::TextureHandle texture_{};
    rhi::SamplerHandle sampler_{};
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
};

} // namespace duct::imgui_backend
