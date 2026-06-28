#pragma once

// ImGuiFontAtlas — builds the Dear ImGui font atlas and uploads it to a GPU
// texture through the RHI abstraction (no gpu_runtime dependency; the backend
// stages the upload itself via WriteBuffer + CopyBufferToTexture).
//
// Upload path (spec §E1):
//   ImFontAtlas::GetTexDataAsRGBA32  (legacy path; ImGuiBackendFlags_RendererHasTextures
//                                     is intentionally NOT set, so 1.92 keeps this working)
//     -> CreateTexture(R8G8B8A8_UNorm, Sampled|TransferDst)
//     -> CreateBuffer(staging, CpuToGpu|TransferSrc) + WriteBuffer
//     -> CopyBufferToTexture
//     -> CreateSampler
//
// The atlas owns its texture+sampler and frees them on Shutdown.  All failures
// surface as Result::Err — there is no silent fallback to a blank atlas.

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <cstdint>

struct ImGuiContext;

namespace duct::rhi {
class RHIDevice;
} // namespace duct::rhi

namespace duct::imgui_backend {

class ImGuiFontAtlas {
  public:
    ImGuiFontAtlas() noexcept = default;
    ~ImGuiFontAtlas();

    ImGuiFontAtlas(const ImGuiFontAtlas&) = delete;
    auto operator=(const ImGuiFontAtlas&) -> ImGuiFontAtlas& = delete;
    ImGuiFontAtlas(ImGuiFontAtlas&&) = delete;
    auto operator=(ImGuiFontAtlas&&) -> ImGuiFontAtlas& = delete;

    // Build the atlas for the given (already-created) ImGui context and upload
    // it.  `context` must be the active context whose io.Fonts atlas is built.
    [[nodiscard]] auto Build(rhi::RHIDevice& device, ImGuiContext* context) -> Result<void>;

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
