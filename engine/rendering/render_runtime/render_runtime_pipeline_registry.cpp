#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"

#include "engine/core/error/error_code.h"

#include <string>
#include <utility>

namespace duct::render_runtime {

namespace {

[[nodiscard]] auto ValidateProviderContract(const PipelineProvider& provider) -> Result<void> {
    const auto pipelineId = provider.PipelineId();
    if (!render::IsValid(pipelineId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderRuntimePipelineProvider: pipelineId must be non-empty",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto& descriptor = provider.Descriptor();
    if (auto validation = render::ValidateRegistryDescriptor(descriptor); validation.IsErr()) {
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

auto PipelineRegistry::Register(std::unique_ptr<PipelineProvider> provider) -> Result<void> {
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

auto PipelineRegistry::Find(const render::PipelineId& pipelineId) const
    -> Result<std::reference_wrapper<const PipelineProvider>> {
    if (!render::IsValid(pipelineId)) {
        return Result<std::reference_wrapper<const PipelineProvider>>::Err(
            ErrorCode::InvalidData, "RenderRuntimePipelineRegistry: pipelineId must be non-empty",
            duct::ErrorSubsystem::Rendering);
    }
    auto descriptor = descriptors_.Find(render::RegistryEntryId{pipelineId.value});
    if (descriptor.IsErr()) {
        return Result<std::reference_wrapper<const PipelineProvider>>::Err(
            std::move(descriptor).TakeError().Code(),
            "RenderRuntimePipelineRegistry: provider not found '" + pipelineId.value + "'",
            duct::ErrorSubsystem::Rendering);
    }
    const auto it = providers_.find(pipelineId.value);
    if (it == providers_.end()) {
        return Result<std::reference_wrapper<const PipelineProvider>>::Err(
            ErrorCode::InvalidData,
            "RenderRuntimePipelineRegistry: provider pointer missing for '" + pipelineId.value +
                "'",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<const PipelineProvider>>::Ok(std::cref(*it->second));
}

auto PipelineRegistry::Create(const PipelineCreateRequest& request) const
    -> Result<PipelineCreation> {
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
        return Result<PipelineCreation>::Err(ErrorCode::InvalidData,
                                             "RenderRuntimePipelineRegistry: provider '" +
                                                 request.pipelineId.value +
                                                 "' returned null instance",
                                             duct::ErrorSubsystem::Rendering);
    }
    if (!creation.controls) {
        return Result<PipelineCreation>::Err(ErrorCode::InvalidData,
                                             "RenderRuntimePipelineRegistry: provider '" +
                                                 request.pipelineId.value +
                                                 "' returned null controls",
                                             duct::ErrorSubsystem::Rendering);
    }
    return Result<PipelineCreation>::Ok(std::move(creation));
}

} // namespace duct::render_runtime
