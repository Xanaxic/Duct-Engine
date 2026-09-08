#include "engine/rendering/render_core/render_graph_semantics.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/object_mask.h"

#include <string>

namespace duct::render {

namespace {

[[nodiscard]] auto MakeSemanticError(std::string message) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData, std::move(message),
                             duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto ValidateIdentity(const RenderGraphBindingIdentity& identity,
                                    const RenderGraphBindingIdentity& expected,
                                    std::string_view semanticName) -> Result<void> {
    if (!IsValid(expected)) {
        return MakeSemanticError(std::string(semanticName) +
                                 " requires a valid frame/output identity");
    }
    if (!IsValid(identity)) {
        return MakeSemanticError(std::string(semanticName) +
                                 " is missing a valid frame/output identity");
    }
    if (identity.frameSerial != expected.frameSerial) {
        return MakeSemanticError(std::string(semanticName) +
                                 " frame serial does not match the expected identity");
    }
    if (identity.outputId != expected.outputId) {
        return MakeSemanticError(std::string(semanticName) +
                                 " output identity does not match the expected identity");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateTextureShape(const RenderGraphTextureBinding& texture,
                                        std::string_view semanticName) -> Result<void> {
    if (texture.resource == frame_graph::kInvalidResourceHandle) {
        return MakeSemanticError(std::string(semanticName) + " is missing a graph-local resource");
    }
    if (texture.extent.width == 0 || texture.extent.height == 0) {
        return MakeSemanticError(std::string(semanticName) + " extent is zero");
    }
    if (texture.format == rhi::Format::Undefined) {
        return MakeSemanticError(std::string(semanticName) + " format is undefined");
    }
    if (texture.sampleCount == 0) {
        return MakeSemanticError(std::string(semanticName) + " sample count is zero");
    }
    return Result<void>::Ok();
}

} // namespace

auto ColorDomainName(RenderColorDomain domain) noexcept -> std::string_view {
    switch (domain) {
    case RenderColorDomain::SceneLinearHdr:
        return "scene-linear HDR";
    case RenderColorDomain::DisplayAcesUnorm:
        return "display ACES UNORM";
    case RenderColorDomain::DisplaySwapchainSrgb:
        return "display swapchain sRGB";
    }
    return "unknown color domain";
}

auto DepthConventionName(RenderDepthConvention convention) noexcept -> std::string_view {
    switch (convention) {
    case RenderDepthConvention::ZeroToOneLessCompare:
        return "zero-to-one less-compare depth";
    }
    return "unknown depth convention";
}

auto RequireColorBinding(const std::optional<RenderColorGraphBinding>& binding,
                         const RenderGraphBindingIdentity& expectedIdentity,
                         RenderColorDomain expectedDomain, std::string_view semanticName)
    -> Result<RenderColorGraphBinding> {
    if (!binding.has_value()) {
        return Result<RenderColorGraphBinding>::Err(ErrorCode::InvalidData,
                                                    std::string(semanticName) + " is required",
                                                    duct::ErrorSubsystem::Rendering);
    }
    auto identity = ValidateIdentity(binding->texture.identity, expectedIdentity, semanticName);
    if (identity.IsErr()) {
        return Result<RenderColorGraphBinding>::Err(std::move(identity).TakeError());
    }
    auto shape = ValidateTextureShape(binding->texture, semanticName);
    if (shape.IsErr()) {
        return Result<RenderColorGraphBinding>::Err(std::move(shape).TakeError());
    }
    if (binding->colorDomain != expectedDomain) {
        return Result<RenderColorGraphBinding>::Err(
            ErrorCode::InvalidData,
            std::string(semanticName) + " has color domain '" +
                std::string(ColorDomainName(binding->colorDomain)) + "', expected '" +
                std::string(ColorDomainName(expectedDomain)) + "'",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<RenderColorGraphBinding>::Ok(*binding);
}

auto RequireDepthBinding(const std::optional<RenderDepthGraphBinding>& binding,
                         const RenderGraphBindingIdentity& expectedIdentity,
                         RenderDepthConvention expectedConvention, std::string_view semanticName)
    -> Result<RenderDepthGraphBinding> {
    if (!binding.has_value()) {
        return Result<RenderDepthGraphBinding>::Err(ErrorCode::InvalidData,
                                                    std::string(semanticName) + " is required",
                                                    duct::ErrorSubsystem::Rendering);
    }
    auto identity = ValidateIdentity(binding->texture.identity, expectedIdentity, semanticName);
    if (identity.IsErr()) {
        return Result<RenderDepthGraphBinding>::Err(std::move(identity).TakeError());
    }
    auto shape = ValidateTextureShape(binding->texture, semanticName);
    if (shape.IsErr()) {
        return Result<RenderDepthGraphBinding>::Err(std::move(shape).TakeError());
    }
    if (binding->depthConvention != expectedConvention) {
        return Result<RenderDepthGraphBinding>::Err(
            ErrorCode::InvalidData,
            std::string(semanticName) + " has depth convention '" +
                std::string(DepthConventionName(binding->depthConvention)) + "', expected '" +
                std::string(DepthConventionName(expectedConvention)) + "'",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<RenderDepthGraphBinding>::Ok(*binding);
}

auto RequireColorBinding(const std::optional<RenderColorGraphBinding>& binding,
                         const RenderGraphBindingIdentity& expectedIdentity,
                         RenderColorDomain expectedDomain, rhi::Format expectedFormat,
                         std::uint32_t expectedSampleCount, std::string_view semanticName)
    -> Result<RenderColorGraphBinding> {
    auto required = RequireColorBinding(binding, expectedIdentity, expectedDomain, semanticName);
    if (required.IsErr()) {
        return required;
    }
    const auto validated = required.Unwrap();
    if (validated.texture.format != expectedFormat) {
        return Result<RenderColorGraphBinding>::Err(
            ErrorCode::InvalidData, std::string(semanticName) + " format does not match",
            duct::ErrorSubsystem::Rendering);
    }
    if (validated.texture.sampleCount != expectedSampleCount) {
        return Result<RenderColorGraphBinding>::Err(
            ErrorCode::InvalidData, std::string(semanticName) + " sample count does not match",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<RenderColorGraphBinding>::Ok(validated);
}

auto RequireDepthBinding(const std::optional<RenderDepthGraphBinding>& binding,
                         const RenderGraphBindingIdentity& expectedIdentity,
                         RenderDepthConvention expectedConvention, rhi::Format expectedFormat,
                         std::uint32_t expectedSampleCount, std::string_view semanticName)
    -> Result<RenderDepthGraphBinding> {
    auto required =
        RequireDepthBinding(binding, expectedIdentity, expectedConvention, semanticName);
    if (required.IsErr()) {
        return required;
    }
    const auto validated = required.Unwrap();
    if (validated.texture.format != expectedFormat) {
        return Result<RenderDepthGraphBinding>::Err(
            ErrorCode::InvalidData, std::string(semanticName) + " format does not match",
            duct::ErrorSubsystem::Rendering);
    }
    if (validated.texture.sampleCount != expectedSampleCount) {
        return Result<RenderDepthGraphBinding>::Err(
            ErrorCode::InvalidData, std::string(semanticName) + " sample count does not match",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<RenderDepthGraphBinding>::Ok(validated);
}

auto ValidateGraphTextureMatchesBinding(const frame_graph::FrameGraphBuilder& builder,
                                        const RenderGraphTextureBinding& binding,
                                        std::string_view semanticName) -> Result<void> {
    if (!binding.scope.IsValid() || binding.scope != builder.GetScope()) {
        return MakeSemanticError(std::string(semanticName) +
                                 " graph scope does not match this graph/reset epoch");
    }
    auto shape = ValidateTextureShape(binding, semanticName);
    if (shape.IsErr()) {
        return shape;
    }
    const auto* declared = builder.FindResourceDeclarationFor(binding.resource);
    if (declared == nullptr) {
        return MakeSemanticError(std::string(semanticName) +
                                 " graph resource is not declared in this graph");
    }
    if (declared->desc.format != binding.format) {
        return MakeSemanticError(std::string(semanticName) +
                                 " format does not match the declared graph resource");
    }
    if (declared->desc.samples != binding.sampleCount) {
        return MakeSemanticError(std::string(semanticName) +
                                 " sample count does not match the declared graph resource");
    }
    if (declared->desc.width != binding.extent.width ||
        declared->desc.height != binding.extent.height) {
        return MakeSemanticError(std::string(semanticName) +
                                 " extent does not match the declared graph resource");
    }
    return Result<void>::Ok();
}

auto RequireObjectMaskBindings(const std::optional<ObjectMaskBindings>& bindings,
                               const RenderGraphBindingIdentity& expectedIdentity,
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
    if (mask.selectionDepth.depthConvention != RenderDepthConvention::ZeroToOneLessCompare) {
        return Result<ObjectMaskBindings>::Err(
            ErrorCode::InvalidData,
            std::string(semanticName) + " selection depth has depth convention '" +
                std::string(DepthConventionName(mask.selectionDepth.depthConvention)) +
                "', expected '" +
                std::string(DepthConventionName(RenderDepthConvention::ZeroToOneLessCompare)) + "'",
            duct::ErrorSubsystem::Rendering);
    }
    auto depthShape = ValidateTextureShape(mask.selectionDepth.texture, "selection depth");
    if (depthShape.IsErr()) {
        return Result<ObjectMaskBindings>::Err(std::move(depthShape).TakeError());
    }
    auto classShape = ValidateTextureShape(mask.selectionClass, "selection class");
    if (classShape.IsErr()) {
        return Result<ObjectMaskBindings>::Err(std::move(classShape).TakeError());
    }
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
