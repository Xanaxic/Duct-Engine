#include "editor_thumbnail_preview.h"

#include "editor-app/app/product/editor_resource_lease.h"
#include "editor-app/app/workbench/viewport/editor_viewport_picker.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/constants.h"
#include "engine/ecs/world.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tools/asset_database/project_asset_catalog.h"

#include <algorithm>
#include <chrono>
#include <set>

namespace duct::editor {

namespace {
template <typename T>
auto LoadPreviewResource(resource::Registry& resources, resource::AssetRegistry& assets,
                         ResourceLease& lease, core::AssetId asset, std::uint64_t& peakNs)
    -> Result<std::reference_wrapper<const T>> {
    const auto start = std::chrono::steady_clock::now();
    auto loaded =
        resource::LoadResourceNow<T>(resources, assets, resource::LoadRequest::For<T>(asset));
    peakNs = std::max(
        peakNs, static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                               std::chrono::steady_clock::now() - start)
                                               .count()));
    if (loaded.IsErr())
        return Result<std::reference_wrapper<const T>>::Err(std::move(loaded).TakeError());
    lease.Hold(asset, loaded.Unwrap());
    DUCT_TRY_ASSIGN(auto value, resources.Get(loaded.Unwrap()));
    return Result<std::reference_wrapper<const T>>::Ok(std::cref(value.get()));
}
} // namespace

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif
struct ThumbnailPreview::Impl {
    ecs::World world;
    scene::World scene{world};
    scene::ComputeWorldTransforms transforms{world};
    std::optional<render::WorldId> attached;
    ecs::EntityHandle entity;
    ResourceLease lease;
    scene::CameraView camera;
};
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

ThumbnailPreview::ThumbnailPreview() : impl_(std::make_unique<Impl>()) {}
ThumbnailPreview::~ThumbnailPreview() = default;
auto ThumbnailPreview::OutputId() -> render::OutputId {
    return {"editor.thumbnail.preview"};
}

auto ThumbnailPreview::Initialize(render_runtime::Instance& runtime) -> Result<void> {
    if (impl_->attached)
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(auto light, impl_->scene.CreateEntity());
    DUCT_TRY_ASSIGN(auto lighting, impl_->world.AddComponent<scene::DirectionalLight>(light));
    lighting.get().directionTowardLight = {0, 0.70710678F, 0.70710678F};
    DUCT_TRY_ASSIGN(impl_->entity, impl_->scene.CreateEntity());
    DUCT_TRY_ASSIGN([[maybe_unused]] auto renderer,
                    impl_->world.AddComponent<scene::MeshRenderer>(impl_->entity));
    DUCT_TRY_ASSIGN(auto id, runtime.AttachWorld({.world = &impl_->world,
                                                  .sceneWorld = &impl_->scene,
                                                  .computeWorldTransforms = &impl_->transforms}));
    impl_->attached = id;
    return Result<void>::Ok();
}

auto ThumbnailPreview::Prepare(core::AssetId asset, const asset_database::Catalog& catalog,
                               resource::Registry& resources, resource::AssetRegistry& assets,
                               std::uint64_t& loadPeakNs)
    -> Result<std::vector<ThumbnailDependency>> {
    Clear();
    ResourceLease lease(resources);
    std::vector<ThumbnailDependency> dependencies;
    const auto find = [&](core::AssetId id) -> const asset_database::CatalogRecord* {
        const auto record = std::ranges::find_if(
            catalog.assets, [&](const auto& value) { return value.assetId == id; });
        return record == catalog.assets.end() ? nullptr : &*record;
    };
    const auto depend = [&](core::AssetId id) -> Result<void> {
        const auto* record = find(id);
        if (!record || !record->artifact ||
            record->artifactState != asset_database::AssetArtifactState::Recorded ||
            record->presence != asset_database::AssetSourcePresence::Present)
            return Result<void>::Err(ErrorCode::ResourceNotFound,
                                     "Thumbnail dependency has no current catalog artifact",
                                     ErrorSubsystem::Editor);
        if (!std::ranges::any_of(dependencies,
                                 [&](const auto& dependency) { return dependency.asset == id; }))
            dependencies.push_back({id, record->artifact->artifactId});
        return Result<void>::Ok();
    };
    const auto* root = find(asset);
    DUCT_TRY(depend(asset));
    const auto loadMaterial = [&](core::AssetId material) -> Result<void> {
        DUCT_TRY(depend(material));
        DUCT_TRY_ASSIGN(auto value, LoadPreviewResource<resource::MaterialResource>(
                                        resources, assets, lease, material, loadPeakNs));
        DUCT_TRY(resource::ValidateMaterial(value.get()));
        for (const auto& slot : value.get().TextureRefs()) {
            const auto texture = slot.binding->texture.assetId;
            if (texture.IsNull())
                continue;
            DUCT_TRY(depend(texture));
            DUCT_TRY_ASSIGN([[maybe_unused]] auto loadedTexture,
                            LoadPreviewResource<resource::TextureResource>(resources, assets, lease,
                                                                           texture, loadPeakNs));
        }
        return Result<void>::Ok();
    };
    scene::MeshRenderer renderer;
    const bool material = root->artifact->kind == resource::ManifestAssetKind::Material;
    const auto meshId = material ? scene_renderer::kPreviewSphereMeshAssetId : asset;
    DUCT_TRY_ASSIGN(auto meshResource, LoadPreviewResource<resource::MeshResource>(
                                           resources, assets, lease, meshId, loadPeakNs));
    renderer.meshRef.assetId = meshId;
    if (material) {
        DUCT_TRY(loadMaterial(asset));
        renderer.materials = {{asset}};
    } else {
        std::set<std::uint32_t> slots;
        for (const auto& submesh : meshResource.get().GetSubMeshes())
            slots.insert(submesh.materialSlot);
        for (const auto slot : slots) {
            const auto found = std::ranges::find_if(catalog.assets, [&](const auto& value) {
                return value.sourcePath == root->sourcePath && value.assetId && value.artifact &&
                       value.artifact->kind == resource::ManifestAssetKind::Material &&
                       value.artifact->slot == slot;
            });
            if (found == catalog.assets.end())
                return Result<std::vector<ThumbnailDependency>>::Err(
                    ErrorCode::InvalidData,
                    "Thumbnail mesh has no material for its referenced slot",
                    ErrorSubsystem::Editor);
            DUCT_TRY(loadMaterial(*found->assetId));
            if (renderer.materials.size() <= slot)
                renderer.materials.resize(std::size_t(slot) + 1);
            renderer.materials[slot].assetId = *found->assetId;
        }
    }
    const auto bounds = meshResource.get().GetBoundingBox();
    const auto forward = math::Normalize(math::float3{-1, -1, -1});
    constexpr float kFov = math::kPi / 6.0F;
    const auto fit = FrameCameraBounds(bounds, forward, kFov, kFov, 1e-3F);
    // Fit a bounding sphere with a little camera-space padding; the whole cell is overwritten.
    const auto position = math::Center(bounds) - forward * (fit.distance * 1.05F);
    DUCT_TRY_ASSIGN(auto view,
                    math::float4x4::TryLookAt(position, math::Center(bounds), {0, 1, 0}));
    DUCT_TRY_ASSIGN(auto projection,
                    math::float4x4::TryPerspective(kFov, 1, fit.radius * 0.001F,
                                                   fit.distance * 1.05F + fit.radius * 4));
    impl_->camera = {.hasActiveCamera = true,
                     .viewMatrix = view,
                     .projectionMatrix = projection,
                     .viewProjectionMatrix = projection * view,
                     .cameraPosition = position};
    DUCT_TRY_ASSIGN(auto component, impl_->world.GetComponent<scene::MeshRenderer>(impl_->entity));
    component.get() = std::move(renderer);
    impl_->lease = std::move(lease);
    return Result<std::vector<ThumbnailDependency>>::Ok(std::move(dependencies));
}

auto ThumbnailPreview::Request(render::FrameKind kind, rhi::ClearColor clear) const
    -> render_runtime::ViewRequest {
    return {.outputId = OutputId(),
            .world = render_runtime::ViewAttachedWorld{*impl_->attached},
            .frameKind = kind,
            .camera = render_runtime::ViewExternalCamera{impl_->camera},
            .extent = {128, 128},
            .clearColor = clear,
            .environmentFallback =
                render_runtime::EnvironmentOverride{.environmentAssetId =
                                                        scene_renderer::kDefaultEnvironmentAssetId,
                                                    .drawSkybox = false},
            .owner = profiler::Owner::Editor,
            .displayNamePrefix = "Thumbnail"};
}

void ThumbnailPreview::Clear() {
    if (!impl_->entity.IsNull()) {
        auto renderer = impl_->world.GetComponent<scene::MeshRenderer>(impl_->entity);
        if (renderer.IsOk())
            renderer.Unwrap().get() = {};
    }
    impl_->lease.Release();
}
auto ThumbnailPreview::Shutdown(render_runtime::Instance& runtime) -> Result<void> {
    if (impl_->attached)
        DUCT_TRY(runtime.DetachWorld(*impl_->attached));
    Clear();
    impl_ = std::make_unique<Impl>();
    return Result<void>::Ok();
}

} // namespace duct::editor
