#include "imgui_texture_asset.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_types.h"

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <climits>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace duct::imgui_backend {

namespace {

constexpr log::Category kLogCategory{"ImGuiTextureAsset"};

struct DecodedRgba8 {
    std::vector<std::byte> pixels{};
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

[[nodiscard]] auto ReadFileBytes(const std::filesystem::path& path, const std::string& debugName)
    -> Result<std::vector<std::byte>> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::FileNotFound,
                                                   debugName + " file not found: " + path.string(),
                                                   duct::ErrorSubsystem::Rendering);
    }

    const std::streamoff end = file.tellg();
    if (end <= 0) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   debugName + " file is empty: " + path.string(),
                                                   duct::ErrorSubsystem::Editor);
    }
    file.seekg(0, std::ios::beg);

    std::vector<std::byte> bytes(static_cast<std::size_t>(end));
    file.read(reinterpret_cast<char*>(bytes.data()), end);
    if (!file) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData, "Failed to read " + debugName + " file: " + path.string(),
            duct::ErrorSubsystem::Editor);
    }
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}

[[nodiscard]] auto DecodePngRgba8(const std::filesystem::path& path, const std::string& debugName)
    -> Result<DecodedRgba8> {
    auto bytesResult = ReadFileBytes(path, debugName);
    if (bytesResult.IsErr()) {
        return Result<DecodedRgba8>::Err(std::move(bytesResult).TakeError());
    }
    const auto bytes = std::move(bytesResult).Unwrap();
    if (bytes.size() > static_cast<std::size_t>(INT_MAX)) {
        return Result<DecodedRgba8>::Err(
            ErrorCode::InvalidData, debugName + " exceeds stb input size limit: " + path.string(),
            duct::ErrorSubsystem::Editor);
    }

    int width = 0;
    int height = 0;
    int componentCount = 0;
    const auto* data = reinterpret_cast<const stbi_uc*>(bytes.data());
    const int byteCount = static_cast<int>(bytes.size());
    unsigned char* decoded =
        stbi_load_from_memory(data, byteCount, &width, &height, &componentCount, 4);
    if (decoded == nullptr) {
        const char* reason = stbi_failure_reason();
        return Result<DecodedRgba8>::Err(ErrorCode::InvalidData,
                                         debugName + " PNG decode failed: " +
                                             std::string(reason != nullptr ? reason : "unknown"),
                                         duct::ErrorSubsystem::Editor);
    }
    if (width <= 0 || height <= 0) {
        stbi_image_free(decoded);
        return Result<DecodedRgba8>::Err(ErrorCode::InvalidData,
                                         debugName + " decode returned invalid dimensions",
                                         duct::ErrorSubsystem::Editor);
    }

    const auto uWidth = static_cast<std::uint32_t>(width);
    const auto uHeight = static_cast<std::uint32_t>(height);
    constexpr std::size_t kBytesPerPixel = 4;
    const auto widthPixels = static_cast<std::size_t>(uWidth);
    const auto heightPixels = static_cast<std::size_t>(uHeight);
    if (widthPixels > std::numeric_limits<std::size_t>::max() / heightPixels / kBytesPerPixel) {
        stbi_image_free(decoded);
        return Result<DecodedRgba8>::Err(ErrorCode::InvalidData,
                                         debugName + " decoded pixel buffer is too large",
                                         duct::ErrorSubsystem::Editor);
    }
    const std::size_t size = widthPixels * heightPixels * kBytesPerPixel;
    std::vector<std::byte> pixels(size);
    std::memcpy(pixels.data(), decoded, size);
    stbi_image_free(decoded);

    return Result<DecodedRgba8>::Ok(DecodedRgba8{
        .pixels = std::move(pixels),
        .width = uWidth,
        .height = uHeight,
    });
}

} // namespace

ImGuiTextureAsset::~ImGuiTextureAsset() {
    Shutdown();
}

auto ImGuiTextureAsset::LoadPngRgba8(rhi::RHIDevice& device, const std::filesystem::path& path,
                                     std::string debugName, rhi::Format format) -> Result<void> {
    if (device_ != nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState, "ImGuiTextureAsset already loaded",
                                 duct::ErrorSubsystem::Editor);
    }
    if (path.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiTextureAsset path is empty",
                                 duct::ErrorSubsystem::Editor);
    }
    if (debugName.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiTextureAsset debugName is empty",
                                 duct::ErrorSubsystem::Editor);
    }

    auto decodedResult = DecodePngRgba8(path, debugName);
    if (decodedResult.IsErr()) {
        return Result<void>::Err(std::move(decodedResult).TakeError());
    }
    auto decoded = std::move(decodedResult).Unwrap();

    rhi::TextureDesc texDesc{};
    texDesc.width = decoded.width;
    texDesc.height = decoded.height;
    texDesc.format = format;
    texDesc.dimension = rhi::TextureDimension::Texture2D;
    texDesc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    texDesc.debugName = debugName.c_str();

    auto texResult = device.CreateTexture(texDesc);
    if (texResult.IsErr()) {
        return Result<void>::Err(std::move(texResult).TakeError());
    }
    auto texture = texResult.Unwrap();

    rhi::BufferDesc stagingDesc{};
    stagingDesc.size = decoded.pixels.size();
    stagingDesc.usage = rhi::BufferUsage::TransferSrc;
    stagingDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    const std::string stagingDebugName = debugName + "Staging";
    stagingDesc.debugName = stagingDebugName.c_str();

    auto stagingResult = device.CreateBuffer(stagingDesc);
    if (stagingResult.IsErr()) {
        device.DestroyTexture(texture);
        return Result<void>::Err(std::move(stagingResult).TakeError());
    }
    auto staging = stagingResult.Unwrap();

    auto cleanup = [&]() noexcept {
        device.DestroyBuffer(staging);
        device.DestroyTexture(texture);
    };

    auto writeResult = device.WriteBuffer(staging, 0, decoded.pixels);
    if (writeResult.IsErr()) {
        cleanup();
        return Result<void>::Err(std::move(writeResult).TakeError());
    }

    rhi::BufferTextureCopyRegion region{};
    region.width = decoded.width;
    region.height = decoded.height;
    region.depth = 1;
    auto copyResult = device.CopyBufferToTexture(staging, texture, region);
    if (copyResult.IsErr()) {
        cleanup();
        return Result<void>::Err(std::move(copyResult).TakeError());
    }

    device.DestroyBuffer(staging);

    rhi::SamplerDesc samplerDesc{};
    samplerDesc.minFilter = rhi::FilterMode::Linear;
    samplerDesc.magFilter = rhi::FilterMode::Linear;
    samplerDesc.mipFilter = rhi::FilterMode::Nearest;
    samplerDesc.addressU = rhi::AddressMode::ClampToEdge;
    samplerDesc.addressV = rhi::AddressMode::ClampToEdge;
    samplerDesc.addressW = rhi::AddressMode::ClampToEdge;
    const std::string samplerDebugName = debugName + "Sampler";
    samplerDesc.debugName = samplerDebugName.c_str();

    auto samplerResult = device.CreateSampler(samplerDesc);
    if (samplerResult.IsErr()) {
        device.DestroyTexture(texture);
        return Result<void>::Err(std::move(samplerResult).TakeError());
    }

    device_ = &device;
    texture_ = texture;
    sampler_ = samplerResult.Unwrap();
    width_ = decoded.width;
    height_ = decoded.height;

    DUCT_LOG_INFO(kLogCategory, "%s uploaded (%ux%u)", debugName.c_str(), width_, height_);
    return Result<void>::Ok();
}

void ImGuiTextureAsset::Shutdown() noexcept {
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
