#include "engine/rendering/render_core/render_graph_semantics.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/object_mask.h"

#include <string>

namespace duct::render {

namespace {

[[nodiscard]] auto ValidateIdentity(const GraphBindingIdentity& identity,
                                    const GraphBindingIdentity& expected,
                                    std::string_view semanticName) -> Result<void> {
    if (!IsValid(expected)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(semanticName) +
                                     " requires a valid frame/output identity",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsValid(identity)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(semanticName) +
                                     " is missing a valid frame/output identity",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (identity.frameSerial != expected.frameSerial) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(semanticName) +
                                     " frame serial does not match the expected identity",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (identity.outputId != expected.outputId) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(semanticName) +
                                     " output identity does not match the expected identity",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateTextureShape(const GraphTextureBinding& texture,
                                        std::string_view semanticName) -> Result<void> {
    if (texture.resource == frame_graph::kInvalidResourceHandle) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(semanticName) + " is missing a graph-local resource",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (texture.extent.width == 0 || texture.extent.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(semanticName) + " extent is zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (texture.format == rhi::Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(semanticName) + " format is undefined",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (texture.sampleCount == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(semanticName) + " sample count is zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

} // namespace

auto ColorDomainName(ColorDomain domain) noexcept -> std::string_view {
    switch (domain) {
    case ColorDomain::SceneLinearHdr:
        return "scene-linear HDR";
    case ColorDomain::DisplayAcesUnorm:
        return "display ACES UNORM";
    case ColorDomain::DisplaySwapchainSrgb:
        return "display swapchain sRGB";
    }
    return "unknown color domain";
}

auto DepthConventionName(DepthConvention convention) noexcept -> std::string_view {
    switch (convention) {
    case DepthConvention::ZeroToOneLessCompare:
        return "zero-to-one less-compare depth";
    }
    return "unknown depth convention";
}

auto RequireColorBinding(const std::optional<ColorGraphBinding>& binding,
                         const GraphBindingIdentity& expectedIdentity, ColorDomain expectedDomain,
                         std::string_view semanticName) -> Result<ColorGraphBinding> {
    if (!binding.has_value()) {
        return Result<ColorGraphBinding>::Err(ErrorCode::InvalidData,
                                              std::string(semanticName) + " is required",
                                              duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(ValidateIdentity(binding->texture.identity, expectedIdentity, semanticName));
    DUCT_TRY(ValidateTextureShape(binding->texture, semanticName));
    if (binding->colorDomain != expectedDomain) {
        return Result<ColorGraphBinding>::Err(
            ErrorCode::InvalidData,
            std::string(semanticName) + " has color domain '" +
                std::string(ColorDomainName(binding->colorDomain)) + "', expected '" +
                std::string(ColorDomainName(expectedDomain)) + "'",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<ColorGraphBinding>::Ok(*binding);
}

auto RequireDepthBinding(const std::optional<DepthGraphBinding>& binding,
                         const GraphBindingIdentity& expectedIdentity,
                         DepthConvention expectedConvention, std::string_view semanticName)
    -> Result<DepthGraphBinding> {
    if (!binding.has_value()) {
        return Result<DepthGraphBinding>::Err(ErrorCode::InvalidData,
                                              std::string(semanticName) + " is required",
                                              duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(ValidateIdentity(binding->texture.identity, expectedIdentity, semanticName));
    DUCT_TRY(ValidateTextureShape(binding->texture, semanticName));
    if (binding->depthConvention != expectedConvention) {
        return Result<DepthGraphBinding>::Err(
            ErrorCode::InvalidData,
            std::string(semanticName) + " has depth convention '" +
                std::string(DepthConventionName(binding->depthConvention)) + "', expected '" +
                std::string(DepthConventionName(expectedConvention)) + "'",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<DepthGraphBinding>::Ok(*binding);
}

auto RequireColorBinding(const std::optional<ColorGraphBinding>& binding,
                         const GraphBindingIdentity& expectedIdentity, ColorDomain expectedDomain,
                         rhi::Format expectedFormat, std::uint32_t expectedSampleCount,
                         std::string_view semanticName) -> Result<ColorGraphBinding> {
    auto required = RequireColorBinding(binding, expectedIdentity, expectedDomain, semanticName);
    if (required.IsErr()) {
        return required;
    }
    const auto validated = required.Unwrap();
    if (validated.texture.format != expectedFormat) {
        return Result<ColorGraphBinding>::Err(ErrorCode::InvalidData,
                                              std::string(semanticName) + " format does not match",
                                              duct::ErrorSubsystem::Rendering);
    }
    if (validated.texture.sampleCount != expectedSampleCount) {
        return Result<ColorGraphBinding>::Err(
            ErrorCode::InvalidData, std::string(semanticName) + " sample count does not match",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<ColorGraphBinding>::Ok(validated);
}

auto RequireDepthBinding(const std::optional<DepthGraphBinding>& binding,
                         const GraphBindingIdentity& expectedIdentity,
                         DepthConvention expectedConvention, rhi::Format expectedFormat,
                         std::uint32_t expectedSampleCount, std::string_view semanticName)
    -> Result<DepthGraphBinding> {
    auto required =
        RequireDepthBinding(binding, expectedIdentity, expectedConvention, semanticName);
    if (required.IsErr()) {
        return required;
    }
    const auto validated = required.Unwrap();
    if (validated.texture.format != expectedFormat) {
        return Result<DepthGraphBinding>::Err(ErrorCode::InvalidData,
                                              std::string(semanticName) + " format does not match",
                                              duct::ErrorSubsystem::Rendering);
    }
    if (validated.texture.sampleCount != expectedSampleCount) {
        return Result<DepthGraphBinding>::Err(
            ErrorCode::InvalidData, std::string(semanticName) + " sample count does not match",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<DepthGraphBinding>::Ok(validated);
}

auto ValidateGraphTextureBinding(const frame_graph::Builder& builder,
                                 const GraphTextureBinding& binding, std::string_view semanticName)
    -> Result<void> {
    if (!binding.scope.IsValid() || binding.scope != builder.GetScope()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(semanticName) +
                                     " graph scope does not match this graph/reset epoch",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto shape = ValidateTextureShape(binding, semanticName);
    if (shape.IsErr()) {
        return shape;
    }
    const auto* declared = builder.FindResourceDeclarationFor(binding.resource);
    if (declared == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(semanticName) +
                                     " graph resource is not declared in this graph",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (declared->desc.format != binding.format) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(semanticName) +
                                     " format does not match the declared graph resource",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (declared->desc.samples != binding.sampleCount) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(semanticName) +
                                     " sample count does not match the declared graph resource",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (declared->desc.width != binding.extent.width ||
        declared->desc.height != binding.extent.height) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(semanticName) +
                                     " extent does not match the declared graph resource",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto RequireObjectMaskBindings(const std::optional<ObjectMaskBindings>& bindings,
                               const GraphBindingIdentity& expectedIdentity,
                               std::string_view semanticName) -> Result<ObjectMaskBindings> {
    if (!bindings.has_value() || !bindings->valid) {
        return Result<ObjectMaskBindings>::Err(ErrorCode::InvalidData,
                                               std::string(semanticName) + " is required",
                                               duct::ErrorSubsystem::Rendering);
    }
    const auto& mask = *bindings;
    auto identity = ValidateIdentity(mask.identity, expectedIdentity, semanticName);
    if (identity.IsErr()) {
        return Result<ObjectMaskBindings>::Err(std::move(identity).TakeError());
    }
    if (mask.selectionDepth.depthConvention != DepthConvention::ZeroToOneLessCompare) {
        return Result<ObjectMaskBindings>::Err(
            ErrorCode::InvalidData,
            std::string(semanticName) + " selection depth has depth convention '" +
                std::string(DepthConventionName(mask.selectionDepth.depthConvention)) +
                "', expected '" +
                std::string(DepthConventionName(DepthConvention::ZeroToOneLessCompare)) + "'",
            duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(ValidateTextureShape(mask.selectionDepth.texture, "selection depth"));
    DUCT_TRY(ValidateTextureShape(mask.selectionClass, "selection class"));
    auto depthIdentity =
        ValidateIdentity(mask.selectionDepth.texture.identity, expectedIdentity, "selection depth");
    if (depthIdentity.IsErr()) {
        return Result<ObjectMaskBindings>::Err(std::move(depthIdentity).TakeError());
    }
    auto classIdentity =
        ValidateIdentity(mask.selectionClass.identity, expectedIdentity, "selection class");
    if (classIdentity.IsErr()) {
        return Result<ObjectMaskBindings>::Err(std::move(classIdentity).TakeError());
    }
    if (mask.selectionDepth.texture.format != rhi::Format::D32_SFloat) {
        return Result<ObjectMaskBindings>::Err(ErrorCode::InvalidData,
                                               std::string(semanticName) +
                                                   " selection depth format does not match",
                                               duct::ErrorSubsystem::Rendering);
    }
    if (mask.selectionClass.format != rhi::Format::R8G8B8A8_UNorm) {
        return Result<ObjectMaskBindings>::Err(ErrorCode::InvalidData,
                                               std::string(semanticName) +
                                                   " selection class format does not match",
                                               duct::ErrorSubsystem::Rendering);
    }
    if (mask.extent.width == 0 || mask.extent.height == 0) {
        return Result<ObjectMaskBindings>::Err(ErrorCode::InvalidData,
                                               std::string(semanticName) + " extent is zero",
                                               duct::ErrorSubsystem::Rendering);
    }
    if (mask.extent.width != mask.selectionDepth.texture.extent.width ||
        mask.extent.height != mask.selectionDepth.texture.extent.height ||
        mask.extent.width != mask.selectionClass.extent.width ||
        mask.extent.height != mask.selectionClass.extent.height) {
        return Result<ObjectMaskBindings>::Err(ErrorCode::InvalidData,
                                               std::string(semanticName) +
                                                   " extent does not match the mask resources",
                                               duct::ErrorSubsystem::Rendering);
    }
    return Result<ObjectMaskBindings>::Ok(mask);
}

} // namespace duct::render
