#include "engine/rendering/pipelines/forward/forward_material_support.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <utility>

namespace duct::render_pipeline_forward {

auto ValidateForwardStandardPBRMaterial(const resource::MaterialResource& material)
    -> Result<void> {
    DUCT_TRY(resource::ValidateMaterial(material));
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

} // namespace duct::render_pipeline_forward
