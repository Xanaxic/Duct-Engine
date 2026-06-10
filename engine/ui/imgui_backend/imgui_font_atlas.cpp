#include "imgui_font_atlas.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <imgui.h>

#include <cstddef>
#include <cstring>
#include <span>
#include <string>
#include <vector>

namespace duct::imgui_backend {

namespace {
constexpr log::Category kLogCategory{"ImGuiFontAtlas"};
} // namespace

ImGuiFontAtlas::~ImGuiFontAtlas() {
    Shutdown();
}

auto ImGuiFontAtlas::Build(rhi::RHIDevice& device, ImGuiContext* context) -> Result<void> {
    if (device_ != nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiFontAtlas already built");
    }
    if (context == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiFontAtlas: null ImGui context");
    }

    // Make the target context current ourselves rather than relying on the
    // caller's ambient state — keeps this API self-contained for tests, future
    // multi-context use, and failure-retry paths.
    ImGui::SetCurrentContext(context);
    ImGuiIO& io = ImGui::GetIO();

    // Legacy RGBA32 path.  We do NOT advertise ImGuiBackendFlags_RendererHasTextures,
    // so ImGui keeps a single static atlas we upload once here.
    unsigned char* pixels = nullptr;
    int width = 0;
    int height = 0;
    int bytesPerPixel = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height, &bytesPerPixel);
    if (pixels == nullptr || width <= 0 || height <= 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiFontAtlas: GetTexDataAsRGBA32 returned empty data");
    }

    const auto uWidth = static_cast<std::uint32_t>(width);
    const auto uHeight = static_cast<std::uint32_t>(height);
    const std::size_t dataSize =
        static_cast<std::size_t>(uWidth) * static_cast<std::size_t>(uHeight) * 4U;

    // 1. Destination texture: sampled + transfer destination.
    rhi::TextureDesc texDesc{};
    texDesc.width = uWidth;
    texDesc.height = uHeight;
    texDesc.format = rhi::Format::R8G8B8A8_UNorm;
    texDesc.dimension = rhi::TextureDimension::Texture2D;
    texDesc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    texDesc.debugName = "ImGuiFontAtlas";

    auto texResult = device.CreateTexture(texDesc);
    if (texResult.IsErr()) {
        return Result<void>::Err(texResult.GetError(), std::string(texResult.GetMessage()));
    }
    auto texture = texResult.Unwrap();

    // 2. Staging buffer: host-visible, transfer source.
    rhi::BufferDesc stagingDesc{};
    stagingDesc.size = dataSize;
    stagingDesc.usage = rhi::BufferUsage::TransferSrc;
    stagingDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    stagingDesc.debugName = "ImGuiFontAtlasStaging";

    auto stagingResult = device.CreateBuffer(stagingDesc);
    if (stagingResult.IsErr()) {
        device.DestroyTexture(texture);
        return Result<void>::Err(stagingResult.GetError(),
                                 std::string(stagingResult.GetMessage()));
    }
    auto staging = stagingResult.Unwrap();

    auto cleanup = [&]() noexcept {
        device.DestroyBuffer(staging);
        device.DestroyTexture(texture);
    };

    // 3. Upload pixels into the staging buffer.
    std::span<const std::byte> pixelSpan(reinterpret_cast<const std::byte*>(pixels), dataSize);
    auto writeResult = device.WriteBuffer(staging, 0, pixelSpan);
    if (writeResult.IsErr()) {
        cleanup();
        return Result<void>::Err(writeResult.GetError(), std::string(writeResult.GetMessage()));
    }

    // 4. Copy staging buffer -> texture.
    rhi::BufferTextureCopyRegion region{};
    region.bufferOffset = 0;
    region.bufferRowLength = 0;   // tightly packed
    region.bufferImageHeight = 0; // tightly packed
    region.width = uWidth;
    region.height = uHeight;
    region.depth = 1;

    auto copyResult = device.CopyBufferToTexture(staging, texture, region);
    if (copyResult.IsErr()) {
        cleanup();
        return Result<void>::Err(copyResult.GetError(), std::string(copyResult.GetMessage()));
    }

    // Staging buffer is no longer needed once the copy is recorded/submitted.
    device.DestroyBuffer(staging);

    // 5. Sampler — linear filtering, clamp to edge (atlas, no wrap).
    rhi::SamplerDesc samplerDesc{};
    samplerDesc.minFilter = rhi::FilterMode::Linear;
    samplerDesc.magFilter = rhi::FilterMode::Linear;
    samplerDesc.mipFilter = rhi::FilterMode::Linear;
    samplerDesc.addressU = rhi::AddressMode::ClampToEdge;
    samplerDesc.addressV = rhi::AddressMode::ClampToEdge;
    samplerDesc.addressW = rhi::AddressMode::ClampToEdge;
    samplerDesc.debugName = "ImGuiFontAtlasSampler";

    auto samplerResult = device.CreateSampler(samplerDesc);
    if (samplerResult.IsErr()) {
        device.DestroyTexture(texture);
        return Result<void>::Err(samplerResult.GetError(),
                                 std::string(samplerResult.GetMessage()));
    }

    device_ = &device;
    texture_ = texture;
    sampler_ = samplerResult.Unwrap();
    width_ = uWidth;
    height_ = uHeight;

    DUCT_LOG_INFO(kLogCategory, "Font atlas uploaded (%ux%u, %zu bytes)", uWidth, uHeight,
                  dataSize);
    return Result<void>::Ok();
}

void ImGuiFontAtlas::Shutdown() noexcept {
    if (device_ == nullptr) {
        return;
    }
    if (sampler_.IsValid()) {
        device_->DestroySampler(sampler_);
        sampler_.Reset();
    }
    if (texture_.IsValid()) {
        device_->DestroyTexture(texture_);
        texture_.Reset();
    }
    width_ = 0;
    height_ = 0;
    device_ = nullptr;
}

} // namespace duct::imgui_backend
