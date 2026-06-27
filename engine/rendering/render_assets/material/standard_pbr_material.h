#pragma once

#include "engine/core/error/result.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

namespace duct::render_assets::material {

[[nodiscard]] auto ExpectedStandardPBRTextureColorSpace(resource::MaterialTextureSlot slot)
    -> Result<resource::MaterialColorSpace>;

[[nodiscard]] auto MakeStandardPBRFallbackTexture(resource::MaterialTextureSlot slot)
    -> Result<resource::TextureResource>;

[[nodiscard]] auto MakeStandardPBRFallbackMaterial() -> resource::MaterialResource;

[[nodiscard]] auto ValidateForwardStandardPBRMaterial(const resource::MaterialResource& material)
    -> Result<void>;

} // namespace duct::render_assets::material
