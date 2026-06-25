#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <cstdint>
#include <filesystem>

namespace duct::rhi {
class RHIDevice;
} // namespace duct::rhi

namespace duct::imgui_backend {

class ImGuiIconAtlas {
  public:
    ImGuiIconAtlas() noexcept = default;
    ~ImGuiIconAtlas();

    ImGuiIconAtlas(const ImGuiIconAtlas&) = delete;
    auto operator=(const ImGuiIconAtlas&) -> ImGuiIconAtlas& = delete;
    ImGuiIconAtlas(ImGuiIconAtlas&&) = delete;
    auto operator=(ImGuiIconAtlas&&) -> ImGuiIconAtlas& = delete;

    [[nodiscard]] auto Load(rhi::RHIDevice& device, const std::filesystem::path& path)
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
