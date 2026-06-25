#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/ui/imgui_backend/imgui_texture_asset.h"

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

    [[nodiscard]] auto GetTexture() const noexcept -> rhi::TextureHandle {
        return asset_.GetTexture();
    }
    [[nodiscard]] auto GetSampler() const noexcept -> rhi::SamplerHandle {
        return asset_.GetSampler();
    }
    [[nodiscard]] auto GetWidth() const noexcept -> std::uint32_t { return asset_.GetWidth(); }
    [[nodiscard]] auto GetHeight() const noexcept -> std::uint32_t { return asset_.GetHeight(); }

    void Shutdown() noexcept;

  private:
    ImGuiTextureAsset asset_{};
};

} // namespace duct::imgui_backend
