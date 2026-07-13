#include "engine/rendering/render_assets/material/standard_pbr_material.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace duct::render_assets::material {

auto ExpectedStandardPBRTextureColorSpace(resource::MaterialTextureSlot slot)
    -> Result<resource::MaterialColorSpace> {
    switch (slot) {
    case resource::MaterialTextureSlot::BaseColor:
    case resource::MaterialTextureSlot::Emissive:
        return Result<resource::MaterialColorSpace>::Ok(resource::MaterialColorSpace::SRGB);
    case resource::MaterialTextureSlot::Normal:
        return Result<resource::MaterialColorSpace>::Ok(resource::MaterialColorSpace::Normal);
    case resource::MaterialTextureSlot::MetallicRoughness:
        return Result<resource::MaterialColorSpace>::Ok(resource::MaterialColorSpace::Data);
    }
    return Result<resource::MaterialColorSpace>::Err(ErrorCode::InvalidData,
                                                     "unknown StandardPBR texture slot",
                                                     duct::ErrorSubsystem::Rendering);
}

auto MakeStandardPBRFallbackTexture(resource::MaterialTextureSlot slot)
    -> Result<resource::TextureResource> {
    std::vector<std::byte> pixel;
    pixel.resize(4);
    switch (slot) {
    case resource::MaterialTextureSlot::BaseColor:
        pixel = {std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
        break;
    case resource::MaterialTextureSlot::Normal:
        pixel = {std::byte{128}, std::byte{128}, std::byte{255}, std::byte{255}};
        break;
    case resource::MaterialTextureSlot::MetallicRoughness:
        pixel = {std::byte{255}, std::byte{255}, std::byte{0}, std::byte{255}};
        break;
    case resource::MaterialTextureSlot::Emissive:
        pixel = {std::byte{0}, std::byte{0}, std::byte{0}, std::byte{255}};
        break;
    default:
        return Result<resource::TextureResource>::Err(ErrorCode::InvalidData,
                                                      "unknown StandardPBR fallback texture slot",
                                                      duct::ErrorSubsystem::Rendering);
    }
    return Result<resource::TextureResource>::Ok(
        resource::TextureResource(1, 1, resource::TextureFormat::R8G8B8A8_UNorm, std::move(pixel)));
}

auto MakeStandardPBRFallbackMaterial() -> resource::MaterialResource {
    return resource::MaterialResource{};
}

auto ValidateForwardStandardPBRMaterial(const resource::MaterialResource& material)
    -> Result<void> {
    auto schemaValidation = resource::ValidateMaterial(material);
    if (schemaValidation.IsErr()) {
        return Result<void>::Err(std::move(schemaValidation).TakeError());
    }
    if (material.GetMaterialModel() != resource::MaterialModelId::StandardPBR) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward material capability supports only StandardPBR",
                                 duct::ErrorSubsystem::Rendering);
    }
    switch (material.GetAlphaMode()) {
    case resource::MaterialAlphaMode::Opaque:
    case resource::MaterialAlphaMode::Mask:
    case resource::MaterialAlphaMode::Blend:
        break;
    default:
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward material alphaMode must be Opaque, Mask, or Blend",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (material.IsDoubleSided()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward material capability does not support double-sided",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

} // namespace duct::render_assets::material
