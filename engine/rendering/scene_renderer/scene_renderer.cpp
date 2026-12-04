#include "scene_renderer.h"
#include "engine/core/profiler/profiler.h"
#include "engine/resource/material_texture_source.h"

#include "loaded_resource_resolver.h"

#include "engine/core/log/log.h"
#include "engine/ecs/world.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_lightmaps.h"
#include "engine/scene/scene_visibility.h"

#include <string>
#include <unordered_map>
#include <utility>

namespace duct::scene_renderer {

static constexpr duct::log::Category kLogCategory{"SceneRenderer"};

[[nodiscard]] auto RenderQueueFromAlphaMode(duct::resource::MaterialAlphaMode alphaMode)
    -> duct::Result<RenderQueue> {
    switch (alphaMode) {
    case duct::resource::MaterialAlphaMode::Opaque:
        return duct::Result<RenderQueue>::Ok(RenderQueue::Opaque);
    case duct::resource::MaterialAlphaMode::Mask:
        return duct::Result<RenderQueue>::Ok(RenderQueue::AlphaTest);
    case duct::resource::MaterialAlphaMode::Blend:
        return duct::Result<RenderQueue>::Ok(RenderQueue::Transparent);
    }
    return duct::Result<RenderQueue>::Err(duct::ErrorCode::InvalidData,
                                          "SceneRenderer material alphaMode is unsupported",
                                          duct::ErrorSubsystem::Rendering);
}

SceneRenderer::SceneRenderer(duct::ecs::World& world, duct::resource::Registry& resourceRegistry,
                             const duct::resource::AssetRegistry& assetRegistry)
    : world_(&world), resourceRegistry_(&resourceRegistry), assetRegistry_(&assetRegistry) {}

auto SceneRenderer::OnUpdate(
    const RenderViewData& view, const ViewCullingResult& culling,
    const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>* hiddenSceneEntityIds,
    bool collectShadowCasters, const scene::LightmapSet* lightmaps, const math::AABB* oceanContact)
    -> duct::Result<void> {
    DUCT_PROFILE_SCOPE("Extract render items", duct::profiler::Owner::Scene);
    renderItemBatch_.Clear();
    renderItemBatch_.SetFrameSerial(++extractionFrameSerial_);
    metrics_.Reset();

    if (!view.hasActiveCamera) {
        return duct::Result<void>::Ok();
    }
    metrics_.hasActiveCamera = true;
    const std::uint64_t currentCullingGen = culling.generation;

    auto extractError = duct::Result<void>::Ok();
    resource::MaterialTextureLookup textureLookup(*resourceRegistry_, *assetRegistry_);
    struct ResolvedMaterialSlot {
        const resource::MaterialResource* material = nullptr;
        resource::Handle<resource::MaterialResource> handle{};
        RenderQueue queue = RenderQueue::Opaque;
        bool texturesValidated = false;
    };
    std::unordered_map<core::AssetId, ResolvedMaterialSlot, core::AssetIdHash> materialSlots;

    auto requireLoadedTexture =
        [&](const duct::resource::Ref<duct::resource::TextureResource>& textureRef,
            duct::resource::MaterialTextureSlot slot) -> bool {
        if (textureRef.IsNull()) {
            return true;
        }

        auto texResolve = textureLookup.Find(textureRef.assetId);
        if (texResolve.IsErr()) {
            ++metrics_.hardResourceErrorCount;
            auto error = std::move(texResolve).TakeError();
            extractError = duct::Result<void>::Err(std::move(error).WithContext(
                std::string(duct::resource::MaterialTextureSlotName(slot)) +
                " texture resolve failed"));
            return false;
        }
        return true;
    };

    world_->ForEachEntityWith<duct::scene::MeshRenderer,
                              duct::scene::LocalToWorld>([&](duct::ecs::EntityHandle entity,
                                                             const duct::scene::MeshRenderer&
                                                                 meshRenderer,
                                                             const duct::scene::LocalToWorld& ltw) {
        if (extractError.IsErr())
            return;

        ++metrics_.matchedEntityCount;
        ++renderItemBatch_.GetDiagnostics().matchedEntityCount;

        const auto* sceneId = world_->TryGetComponent<duct::scene::SceneId>(entity);
        const duct::core::SceneEntityId sourceSceneEntity =
            sceneId != nullptr ? sceneId->value : duct::core::SceneEntityId{};

        auto addVisibility = [&](VisibilityClassification classification, VisibilityReason reason) {
            renderItemBatch_.GetVisibilitySet().Add(VisibilityEntry{
                .sourceSceneEntity = sourceSceneEntity,
                .sourceRuntimeEntity = entity,
                .classification = classification,
                .reason = reason,
                .cullingGeneration = currentCullingGen,
            });
        };

        if (!scene::IsMeshVisible(meshRenderer, sourceSceneEntity, hiddenSceneEntityIds)) {
            ++metrics_.hiddenEntityCount;
            addVisibility(VisibilityClassification::HiddenByAuthoring,
                          VisibilityReason::HiddenByAuthoring);
            return;
        }

        const bool culled = culling.IsCulled(entity);
        if (culled) {
            ++metrics_.culledEntityCount;
            addVisibility(VisibilityClassification::Culled, VisibilityReason::CulledByFrustum);
            if (!collectShadowCasters && !oceanContact)
                return;
        }
        if (!culled)
            ++metrics_.visibleEntityCount;
        const VisibilityReason visibilityReason = VisibilityReason::Visible;

        if (meshRenderer.meshRef.IsNull()) {
            ++metrics_.skippedNullMeshCount;
            addVisibility(VisibilityClassification::SkippedNullResource,
                          VisibilityReason::NullMeshReference);
            return;
        }

        auto meshResolve = FindLoadedSceneMesh(meshRenderer.meshRef, *assetRegistry_,
                                               *resourceRegistry_, lightmaps != nullptr);
        if (meshResolve.IsErr()) {
            if (IsOptionalResourceMissing(meshResolve.GetError().Code())) {
                DUCT_LOG_WARN(kLogCategory, "Mesh resolve failed, skipping: %s",
                              std::string(meshResolve.GetError().Message()).c_str());
                ++metrics_.skippedMissingMeshCount;
                ++metrics_.skippedMissingResourceCount;
                ++renderItemBatch_.GetDiagnostics().skippedMissingResourceCount;
                addVisibility(VisibilityClassification::SkippedMissingResource,
                              VisibilityReason::MissingMeshResource);
                return;
            }

            ++metrics_.hardResourceErrorCount;
            extractError = duct::Result<void>::Err(std::move(meshResolve).TakeError());
            return;
        }
        const auto loadedMesh = meshResolve.Unwrap();
        const auto meshHandle = loadedMesh.handle;

        auto meshGetResult = resourceRegistry_->Get<duct::resource::MeshResource>(meshHandle);
        if (meshGetResult.IsErr()) {
            if (IsOptionalResourceMissing(meshGetResult.GetError().Code())) {
                DUCT_LOG_WARN(kLogCategory, "Mesh not loaded, skipping: %s",
                              std::string(meshGetResult.GetError().Message()).c_str());
                ++metrics_.skippedMissingMeshCount;
                ++metrics_.skippedMissingResourceCount;
                ++renderItemBatch_.GetDiagnostics().skippedMissingResourceCount;
                addVisibility(VisibilityClassification::SkippedMissingResource,
                              VisibilityReason::MissingMeshResource);
                return;
            }

            ++metrics_.hardResourceErrorCount;
            extractError = duct::Result<void>::Err(std::move(meshGetResult).TakeError());
            return;
        }
        auto& mesh = meshGetResult.Unwrap().get();

        if (meshRenderer.materials.empty()) {
            ++metrics_.hardResourceErrorCount;
            extractError = duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "MeshRenderer has no materials; renderer requires one material per submesh slot",
                duct::ErrorSubsystem::Rendering);
            addVisibility(VisibilityClassification::SkippedInvalidResource,
                          VisibilityReason::InvalidResource);
            return;
        }

        auto failSlot = [&](duct::Error error) -> const ResolvedMaterialSlot* {
            ++metrics_.hardResourceErrorCount;
            extractError = duct::Result<void>::Err(std::move(error));
            addVisibility(VisibilityClassification::SkippedInvalidResource,
                          VisibilityReason::InvalidResource);
            return nullptr;
        };
        auto resolveSlot = [&](std::uint32_t slot) -> const ResolvedMaterialSlot* {
            if (slot >= meshRenderer.materials.size() || meshRenderer.materials[slot].IsNull()) {
                return failSlot(
                    duct::Error(duct::ErrorCode::InvalidData,
                                "MeshRenderer has no material for submesh material slot",
                                duct::ErrorSubsystem::Rendering));
            }
            const auto& ref = meshRenderer.materials[slot];
            auto found = materialSlots.find(ref.assetId);
            const bool firstUse = found == materialSlots.end();
            if (firstUse) {
                auto matResolve = FindLoadedResourceRef<resource::MaterialResource>(
                    ref, *assetRegistry_, *resourceRegistry_);
                if (matResolve.IsErr())
                    return failSlot(std::move(matResolve).TakeError());
                const auto handle = matResolve.Unwrap();
                auto material = resourceRegistry_->Get(handle);
                if (material.IsErr())
                    return failSlot(std::move(material).TakeError());
                found = materialSlots
                            .emplace(ref.assetId,
                                     ResolvedMaterialSlot{.material = &material.Unwrap().get(),
                                                          .handle = handle})
                            .first;
            }
            auto& resolved = found->second;
            // Culled BLEND submeshes have no color or shadow consumer this frame.
            if (!resolved.texturesValidated && (!culled || resolved.material->IsShadowCaster())) {
                for (const auto& texture : resolved.material->TextureRefs()) {
                    if (!requireLoadedTexture(texture.binding->texture, texture.slot)) {
                        return nullptr;
                    }
                }
                resolved.texturesValidated = true;
            }
            if (firstUse) {
                auto queue = RenderQueueFromAlphaMode(resolved.material->GetAlphaMode());
                if (queue.IsErr())
                    return failSlot(std::move(queue).TakeError());
                resolved.queue = queue.Unwrap();
            }
            return &resolved;
        };

        const auto modelMatrix = ltw.matrix;
        const auto withinContact = [&](const math::AABB& local) {
            if (!oceanContact)
                return false;
            const auto box = math::TransformAABB(modelMatrix, local);
            return box.min.x <= oceanContact->max.x && box.max.x >= oceanContact->min.x &&
                   box.min.y <= oceanContact->max.y && box.max.y >= oceanContact->min.y &&
                   box.min.z <= oceanContact->max.z && box.max.z >= oceanContact->min.z;
        };
        const bool contactMesh = withinContact(mesh.GetAsset().bounds.aabb);
        if (culled && !collectShadowCasters && !contactMesh)
            return;
        std::uint32_t submeshIndex = 0;
        bool emittedVisibility = false;

        for (const auto& subMesh : mesh.GetSubMeshes()) {
            if (subMesh.indexCount == 0) {
                ++metrics_.hardResourceErrorCount;
                extractError = duct::Result<void>::Err(
                    duct::ErrorCode::InvalidData,
                    "Mesh submesh indexCount must be non-zero for rendering",
                    duct::ErrorSubsystem::Rendering);
                addVisibility(VisibilityClassification::SkippedInvalidResource,
                              VisibilityReason::InvalidResource);
                return;
            }

            const auto* resolved = resolveSlot(subMesh.materialSlot);
            if (!resolved) {
                return;
            }

            RenderItem item;
            item.kind = RenderItemKind::StaticMesh;
            item.queue = resolved->queue;
            item.visibility = VisibilityClassification::Visible;
            item.sourceSceneEntity = sourceSceneEntity;
            item.sourceRuntimeEntity = entity;
            item.meshAssetId = meshRenderer.meshRef.assetId;
            item.materialAssetId = meshRenderer.materials[subMesh.materialSlot].assetId;
            item.resolvedMesh = meshHandle;
            item.resolvedMaterial = resolved->handle;
            if (lightmaps && !lightmaps->atlas.IsNull() &&
                meshRenderer.mobility == scene::MeshMobility::Static &&
                !loadedMesh.artifact.IsNull()) {
                const auto surface = lightmaps->surfaces.find(sourceSceneEntity);
                if (surface != lightmaps->surfaces.end() &&
                    surface->second.mesh == item.meshAssetId &&
                    surface->second.artifact == loadedMesh.artifact) {
                    item.lightmap = surface->second;
                }
            }
            item.worldFromLocal = modelMatrix;
            item.previousWorldFromLocal = modelMatrix;
            item.submeshIndex = submeshIndex;
            const auto& bounds = mesh.GetAsset().submeshes[submeshIndex].bounds.aabb;
            item.localBoundsCenter = (bounds.min + bounds.max) * 0.5F;
            item.firstIndex = subMesh.indexOffset;
            item.indexCount = subMesh.indexCount;
            item.materialSlot = subMesh.materialSlot;
            item.motion.hasPreviousTransform = false;
            item.motion.writesMotionVector = false;

            if (contactMesh && item.queue == RenderQueue::Opaque && withinContact(bounds))
                renderItemBatch_.AddOceanContactItem(item);
            if (collectShadowCasters && resolved->material->IsShadowCaster()) {
                auto caster = item;
                if (culled) {
                    caster.visibility = VisibilityClassification::Culled;
                }
                renderItemBatch_.AddShadowCasterItem(caster,
                                                     math::TransformAABB(modelMatrix, bounds));
            }
            if (!culled) {
                renderItemBatch_.AddStaticMeshItem(item);
                ++metrics_.generatedRenderItemCount;
                emittedVisibility = true;
            }
            ++submeshIndex;
        }

        if (emittedVisibility) {
            addVisibility(VisibilityClassification::Visible, visibilityReason);
        }
    });

    if (extractError.IsErr()) {
        return extractError;
    }

    return duct::Result<void>::Ok();
}

auto SceneRenderer::GetRenderItemBatch() const -> const RenderItemBatch& {
    return renderItemBatch_;
}

auto SceneRenderer::TakeRenderItemBatch() -> RenderItemBatch {
    return std::exchange(renderItemBatch_, RenderItemBatch{});
}

void SceneRenderer::RecycleRenderItemBatch(RenderItemBatch batch) noexcept {
    batch.Clear();
    renderItemBatch_ = std::move(batch);
}

auto SceneRenderer::GetVisibilitySet() const -> const VisibilitySet& {
    return renderItemBatch_.GetVisibilitySet();
}

auto SceneRenderer::GetFrameMetrics() const -> const RenderMetrics& {
    return metrics_;
}

} // namespace duct::scene_renderer
