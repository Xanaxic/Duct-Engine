#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"

#include "engine/core/error/error_code.h"

#include <string>
#include <utility>

namespace duct::render_runtime {

namespace {

[[nodiscard]] auto ValidateProviderContract(const RenderRuntimePipelineProvider& provider)
    -> Result<void> {
    const auto pipelineId = provider.PipelineId();
    if (!render::IsValid(pipelineId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderRuntimePipelineProvider: pipelineId must be non-empty",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto& descriptor = provider.Descriptor();
    if (auto validation = render::ValidateRenderRegistryDescriptor(descriptor);
        validation.IsErr()) {
        return validation;
    }
    if (descriptor.entryId.value != pipelineId.value) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderRuntimePipelineProvider '" + pipelineId.value +
                                     "': descriptor entryId must match pipeline id",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

} // namespace

auto RenderRuntimePipelineRegistry::Register(
    std::unique_ptr<RenderRuntimePipelineProvider> provider) -> Result<void> {
    if (!provider) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderRuntimePipelineRegistry: provider must not be null",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (auto validation = ValidateProviderContract(*provider); validation.IsErr()) {
        return validation;
    }
    const auto pipelineId = provider->PipelineId();
    auto descriptorResult = descriptors_.Register(provider->Descriptor());
    if (descriptorResult.IsErr()) {
        return duct::PropagateError(std::move(descriptorResult).TakeError(),
                                    "RenderRuntimePipelineRegistry");
    }
    providers_.emplace(pipelineId.value, std::move(provider));
    return Result<void>::Ok();
}

auto RenderRuntimePipelineRegistry::Find(const render::RenderPipelineId& pipelineId) const
    -> Result<std::reference_wrapper<const RenderRuntimePipelineProvider>> {
    if (!render::IsValid(pipelineId)) {
        return Result<std::reference_wrapper<const RenderRuntimePipelineProvider>>::Err(
            ErrorCode::InvalidData, "RenderRuntimePipelineRegistry: pipelineId must be non-empty",
            duct::ErrorSubsystem::Rendering);
    }
    auto descriptor = descriptors_.Find(render::RenderRegistryEntryId{pipelineId.value});
    if (descriptor.IsErr()) {
        return Result<std::reference_wrapper<const RenderRuntimePipelineProvider>>::Err(
            std::move(descriptor).TakeError().Code(),
            "RenderRuntimePipelineRegistry: provider not found '" + pipelineId.value + "'",
            duct::ErrorSubsystem::Rendering);
    }
    const auto it = providers_.find(pipelineId.value);
    if (it == providers_.end()) {
        return Result<std::reference_wrapper<const RenderRuntimePipelineProvider>>::Err(
            ErrorCode::InvalidData,
            "RenderRuntimePipelineRegistry: provider pointer missing for '" + pipelineId.value +
                "'",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<const RenderRuntimePipelineProvider>>::Ok(
        std::cref(*it->second));
}

auto RenderRuntimePipelineRegistry::Create(const RenderRuntimePipelineCreateRequest& request) const
    -> Result<RenderRuntimePipelineCreation> {
    auto providerResult = Find(request.pipelineId);
    if (providerResult.IsErr()) {
        return duct::PropagateError(std::move(providerResult).TakeError(),
                                    "RenderRuntimePipelineRegistry");
    }
    const auto& provider = providerResult.Unwrap().get();
    if (auto validation = ValidateProviderContract(provider); validation.IsErr()) {
        return duct::PropagateError(std::move(validation).TakeError(),
                                    "RenderRuntimePipelineRegistry");
    }

    auto creationResult = provider.Create(request);
    if (creationResult.IsErr()) {
        return duct::PropagateError(std::move(creationResult).TakeError(),
                                    "RenderRuntimePipelineRegistry: provider '" +
                                        request.pipelineId.value + "' creation failed");
    }
    auto creation = std::move(creationResult).Unwrap();
    if (!creation.instance) {
        return Result<RenderRuntimePipelineCreation>::Err(
            ErrorCode::InvalidData,
            "RenderRuntimePipelineRegistry: provider '" + request.pipelineId.value +
                "' returned null instance",
            duct::ErrorSubsystem::Rendering);
    }
    if (!creation.controls) {
        return Result<RenderRuntimePipelineCreation>::Err(
            ErrorCode::InvalidData,
            "RenderRuntimePipelineRegistry: provider '" + request.pipelineId.value +
                "' returned null controls",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<RenderRuntimePipelineCreation>::Ok(std::move(creation));
}

} // namespace duct::render_runtime
