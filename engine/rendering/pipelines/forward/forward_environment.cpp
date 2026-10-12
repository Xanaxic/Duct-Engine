#include "engine/rendering/pipelines/forward/forward_environment.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <string>
#include <utility>

namespace duct::render_pipeline_forward {

namespace {

auto EnsureBrdfLutLoaded(resource::AssetRegistry& assets, resource::Registry& resources,
                         resource::Handle<resource::TextureResource>& brdfLutHandle)
    -> Result<resource::Handle<resource::TextureResource>> {
    if (!brdfLutHandle.IsNull() && resources.IsValid<resource::TextureResource>(brdfLutHandle)) {
        return Result<resource::Handle<resource::TextureResource>>::Ok(brdfLutHandle);
    }

    auto typeResult = assets.GetRegisteredTypeHash(scene_renderer::kBrdfLutAssetId);
    if (typeResult.IsErr()) {
        return duct::PropagateError(std::move(typeResult).TakeError(),
                                    "BRDF LUT asset is not registered");
    }
    if (typeResult.Unwrap() != resource::Traits<resource::TextureResource>::GetTypeHash()) {
        return Result<resource::Handle<resource::TextureResource>>::Err(
            ErrorCode::ResourceTypeMismatch, "BRDF LUT asset is registered with the wrong type",
            duct::ErrorSubsystem::Rendering);
    }

    auto pathResult = assets.GetPath(scene_renderer::kBrdfLutAssetId);
    if (pathResult.IsErr()) {
        return duct::PropagateError(std::move(pathResult).TakeError(),
                                    "BRDF LUT asset path lookup failed");
    }

    auto loadResult = resources.Load<resource::TextureResource>(pathResult.Unwrap());
    if (loadResult.IsErr()) {
        return duct::PropagateError(std::move(loadResult).TakeError(),
                                    "BRDF LUT resource load failed");
    }
    brdfLutHandle = loadResult.Unwrap();
    return Result<resource::Handle<resource::TextureResource>>::Ok(brdfLutHandle);
}

auto ResolveEnvironmentBindGroup(resource::AssetRegistry& assets, resource::Registry& resources,
                                 render_residency::Manager& residency,
                                 resource::Handle<resource::TextureResource>& brdfLutHandle,
                                 resource::Handle<resource::EnvironmentResource> environmentHandle,
                                 std::string_view label,
                                 render_residency::UploadTransaction* upload)
    -> Result<rhi::BindGroupHandle> {
    auto environmentResult = resources.Get(environmentHandle);
    if (environmentResult.IsErr()) {
        return duct::PropagateError(std::move(environmentResult).TakeError(),
                                    std::string(label) + " resource lookup failed");
    }

    auto brdfHandleResult = EnsureBrdfLutLoaded(assets, resources, brdfLutHandle);
    if (brdfHandleResult.IsErr()) {
        return Result<rhi::BindGroupHandle>::Err(std::move(brdfHandleResult).TakeError());
    }
    auto brdfResourceResult = resources.Get(brdfHandleResult.Unwrap());
    if (brdfResourceResult.IsErr()) {
        return duct::PropagateError(std::move(brdfResourceResult).TakeError(),
                                    std::string(label) + " BRDF LUT lookup failed");
    }

    auto brdfTextureResult =
        residency.GetOrUploadTexture(brdfHandleResult.Unwrap(), brdfResourceResult.Unwrap(),
                                     render_residency::TexturePolicy{
                                         .slot = resource::MaterialTextureSlot::MetallicRoughness,
                                         .colorSpace = resource::MaterialColorSpace::Linear,
                                     },
                                     upload);
    if (brdfTextureResult.IsErr()) {
        return duct::PropagateError(std::move(brdfTextureResult).TakeError(),
                                    std::string(label) + " BRDF LUT GPU upload failed");
    }

    auto environmentEntryResult =
        residency.GetOrUploadEnvironment(environmentHandle, environmentResult.Unwrap().get(),
                                         brdfTextureResult.Unwrap().get(), upload);
    if (environmentEntryResult.IsErr()) {
        return duct::PropagateError(std::move(environmentEntryResult).TakeError(),
                                    std::string(label) + " GPU upload failed");
    }
    return Result<rhi::BindGroupHandle>::Ok(environmentEntryResult.Unwrap().get().bindGroup);
}

} // namespace

auto Environment::Create(rhi::Device& device, const shader::PipelineLayoutDescriptor& sceneLayout)
    -> Result<std::unique_ptr<Environment>> {
    auto environment = std::unique_ptr<Environment>(new Environment());
    environment->device_ = &device;

    auto groupResult = FindLayoutGroup(sceneLayout, "Environment");
    if (groupResult.IsErr()) {
        device.WaitIdle();
        return Result<std::unique_ptr<Environment>>::Err(std::move(groupResult).TakeError());
    }
    auto layoutResult =
        CreateBindGroupLayout(device, *groupResult.Unwrap(), "scene_environment_layout");
    if (layoutResult.IsErr()) {
        device.WaitIdle();
        return Result<std::unique_ptr<Environment>>::Err(std::move(layoutResult).TakeError());
    }
    environment->environmentBindGroupLayout_ = layoutResult.Unwrap();
    return Result<std::unique_ptr<Environment>>::Ok(std::move(environment));
}

Environment::~Environment() {
    Destroy();
}

void Environment::Destroy() noexcept {
    if (resourceRegistry_ != nullptr && !brdfLutHandle_.IsNull()) {
        (void)resourceRegistry_->Unload<resource::TextureResource>(brdfLutHandle_);
        brdfLutHandle_ = {};
    }
    resourceRegistry_ = nullptr;
    if (device_ == nullptr) {
        return;
    }
    if (environmentBindGroupLayout_.IsValid()) {
        device_->DestroyBindGroupLayout(environmentBindGroupLayout_);
        environmentBindGroupLayout_.Reset();
    }
    device_ = nullptr;
}

auto Environment::ValidateAdmission(const scene_renderer::RenderSceneEnvironmentState& environment,
                                    EnvironmentPolicy policy, PipelineFrameDiagnostics& diagnostics)
    -> Result<void> {
    if (environment.resolvedStatus ==
        scene_renderer::RenderEnvironmentStatus::MultipleActiveEnvironments) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward environment has multiple active EnvironmentComponent "
                                 "instances",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (environment.resolvedStatus == scene_renderer::RenderEnvironmentStatus::NullEnvironmentRef) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward environment has an active EnvironmentComponent with a "
                                 "null environment reference",
                                 duct::ErrorSubsystem::Rendering);
    }

    if (!environment.resolvedHandle.IsNull()) {
        return Result<void>::Ok();
    }

    if (environment.resolvedStatus != scene_renderer::RenderEnvironmentStatus::NoEnvironment) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward environment state is inconsistent with the environment "
                                 "status",
                                 duct::ErrorSubsystem::Rendering);
    }

    if (policy == EnvironmentPolicy::RequireActiveEnvironment) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward environment requires an active EnvironmentComponent",
                                 duct::ErrorSubsystem::Rendering);
    }

    ++diagnostics.allowedNoEnvironmentUseCount;
    return Result<void>::Ok();
}

auto Environment::Prepare(const scene_renderer::RenderSceneEnvironmentState& environment,
                          resource::AssetRegistry& assets, resource::Registry& resources,
                          render_residency::Manager& residency,
                          render_residency::UploadTransaction* upload)
    -> Result<PreparedEnvironment> {
    resourceRegistry_ = &resources;
    if (!environment.resolvedHandle.IsNull()) {
        auto bindGroupResult =
            ResolveEnvironmentBindGroup(assets, resources, residency, brdfLutHandle_,
                                        environment.resolvedHandle, "Forward environment", upload);
        if (bindGroupResult.IsErr()) {
            return Result<PreparedEnvironment>::Err(std::move(bindGroupResult).TakeError());
        }
        return Result<PreparedEnvironment>::Ok({.bindGroup = bindGroupResult.Unwrap(),
                                                .useImageBasedLighting = true,
                                                .drawSkybox = environment.drawSkybox});
    }
    auto inertResult = residency.GetInertEnvironment(
        render_residency::EnvironmentPolicy::AllowNoEnvironment, upload);
    if (inertResult.IsErr()) {
        return duct::PropagateError(std::move(inertResult).TakeError(),
                                    "Forward inert environment failed");
    }
    return Result<PreparedEnvironment>::Ok({.bindGroup = inertResult.Unwrap().get().bindGroup});
}

} // namespace duct::render_pipeline_forward
