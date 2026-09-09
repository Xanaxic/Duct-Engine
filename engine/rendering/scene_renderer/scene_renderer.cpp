#include "scene_renderer.h"

#include "loaded_mesh_resolver.h"
#include "loaded_resource_policy.h"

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

#include <string>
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

SceneRenderer::SceneRenderer(duct::ecs::World& world,
                             duct::resource::ResourceRegistry& resourceRegistry,
                             const duct::resource::AssetRegistry& assetRegistry)
    : world_(&world), resourceRegistry_(&resourceRegistry), assetRegistry_(&assetRegistry) {}

auto SceneRenderer::OnUpdate(const RenderViewData& view, const ViewCullingResult& culling)
    -> duct::Result<void> {
    renderItemBatch_.Clear();
    renderItemBatch_.SetFrameSerial(++extractionFrameSerial_);
    metrics_.Reset();

    if (!view.hasActiveCamera) {
        return duct::Result<void>::Ok();
    }
    metrics_.hasActiveCamera = true;
    const std::uint64_t currentCullingGen = culling.generation;

    auto extractError = duct::Result<void>::Ok();

    auto requireLoadedTexture =
        [&](const duct::resource::ResourceRef<duct::resource::TextureResource>& textureRef,
            const char* role) -> bool {
        if (textureRef.IsNull()) {
            return true;
        }

        auto texResolve = FindLoadedResourceRef<duct::resource::TextureResource>(
            textureRef, *assetRegistry_, *resourceRegistry_);
        if (texResolve.IsErr()) {
            ++metrics_.hardResourceErrorCount;
            auto error = texResolve.GetError();
            extractError = duct::Result<void>::Err(
                std::move(error).WithContext(std::string(role) + " texture resolve failed"));
            return false;
        }

        auto texHandle = std::move(texResolve).Unwrap();
        auto texGetResult = resourceRegistry_->Get<duct::resource::TextureResource>(texHandle);
        if (texGetResult.IsErr()) {
            ++metrics_.hardResourceErrorCount;
            auto error = texGetResult.GetError();
            extractError = duct::Result<void>::Err(
                std::move(error).WithContext(std::string(role) + " texture lookup failed"));
            return false;
        }
        return true;
    };

    world_->ForEachEntityWith<duct::scene::MeshRenderer, duct::scene::LocalToWorld>(
        [&](duct::ecs::EntityHandle entity, const duct::scene::MeshRenderer& meshRenderer,
            const duct::scene::LocalToWorld& ltw) {
            if (extractError.IsErr())
                return;

            ++metrics_.matchedEntityCount;
            ++renderItemBatch_.GetDiagnostics().matchedEntityCount;

            const auto* sceneId = world_->TryGetComponent<duct::scene::SceneId>(entity);
            const duct::core::SceneEntityId sourceSceneEntity =
                sceneId != nullptr ? sceneId->value : duct::core::SceneEntityId{};

            auto addVisibility = [&](VisibilityClassification classification,
                                     VisibilityReason reason) {
                renderItemBatch_.GetVisibilitySet().Add(VisibilityEntry{
                    .sourceSceneEntity = sourceSceneEntity,
                    .sourceRuntimeEntity = entity,
                    .classification = classification,
                    .reason = reason,
                    .cullingGeneration = currentCullingGen,
                });
            };

            if (!meshRenderer.visible) {
                ++metrics_.hiddenEntityCount;
                addVisibility(VisibilityClassification::HiddenByAuthoring,
                              VisibilityReason::HiddenByAuthoring);
                return;
            }

            if (culling.IsCulled(entity)) {
                ++metrics_.culledEntityCount;
                addVisibility(VisibilityClassification::Culled, VisibilityReason::CulledByFrustum);
                return;
            }
            ++metrics_.visibleEntityCount;
            const VisibilityReason visibilityReason = VisibilityReason::Visible;

            if (meshRenderer.meshRef.IsNull()) {
                ++metrics_.skippedNullMeshCount;
                addVisibility(VisibilityClassification::SkippedNullResource,
                              VisibilityReason::NullMeshReference);
                return;
            }

            auto meshResolve = FindLoadedMeshResource<duct::resource::MeshResource>(
                meshRenderer.meshRef, *assetRegistry_, *resourceRegistry_);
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
            auto meshHandle = std::move(meshResolve).Unwrap();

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

            const duct::resource::MaterialResource* material = nullptr;
            duct::resource::ResourceHandle<duct::resource::MaterialResource> materialHandle{};

            if (meshRenderer.materialRef.IsNull()) {
                ++metrics_.hardResourceErrorCount;
                extractError = duct::Result<void>::Err(
                    duct::ErrorCode::InvalidData,
                    "MeshRenderer materialRef is null; renderer requires an explicit material",
                    duct::ErrorSubsystem::Rendering);
                addVisibility(VisibilityClassification::SkippedInvalidResource,
                              VisibilityReason::InvalidResource);
                return;
            }

            auto matResolve = FindLoadedResourceRef<duct::resource::MaterialResource>(
                meshRenderer.materialRef, *assetRegistry_, *resourceRegistry_);
            if (matResolve.IsErr()) {
                ++metrics_.hardResourceErrorCount;
                extractError = duct::Result<void>::Err(std::move(matResolve).TakeError());
                addVisibility(VisibilityClassification::SkippedInvalidResource,
                              VisibilityReason::InvalidResource);
                return;
            }
            auto matHandle = std::move(matResolve).Unwrap();
            materialHandle = matHandle;
            auto matGetResult = resourceRegistry_->Get<duct::resource::MaterialResource>(matHandle);
            if (matGetResult.IsErr()) {
                ++metrics_.hardResourceErrorCount;
                extractError = duct::Result<void>::Err(std::move(matGetResult).TakeError());
                addVisibility(VisibilityClassification::SkippedInvalidResource,
                              VisibilityReason::InvalidResource);
                return;
            }
            material = &matGetResult.Unwrap().get();

            if (!requireLoadedTexture(material->GetBaseColorMap(), "Albedo") ||
                !requireLoadedTexture(material->GetNormalMap(), "Normal") ||
                !requireLoadedTexture(material->GetMetallicRoughnessMap(), "Metallic-roughness") ||
                !requireLoadedTexture(material->GetEmissiveMap(), "Emissive")) {
                return;
            }

            const auto modelMatrix = ltw.matrix;
            auto renderQueueResult = RenderQueueFromAlphaMode(material->GetAlphaMode());
            if (renderQueueResult.IsErr()) {
                ++metrics_.hardResourceErrorCount;
                extractError = duct::Result<void>::Err(std::move(renderQueueResult).TakeError());
                addVisibility(VisibilityClassification::SkippedInvalidResource,
                              VisibilityReason::InvalidResource);
                return;
            }
            const auto renderQueue = renderQueueResult.Unwrap();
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

                RenderItem item;
                item.kind = RenderItemKind::StaticMesh;
                item.queue = renderQueue;
                item.visibility = VisibilityClassification::Visible;
                item.sourceSceneEntity = sourceSceneEntity;
                item.sourceRuntimeEntity = entity;
                item.meshAssetId = meshRenderer.meshRef.assetId;
                item.materialAssetId = meshRenderer.materialRef.assetId;
                item.resolvedMesh = meshHandle;
                item.resolvedMaterial = materialHandle;
                item.worldFromLocal = modelMatrix;
                item.previousWorldFromLocal = modelMatrix;
                item.submeshIndex = submeshIndex;
                item.firstIndex = subMesh.indexOffset;
                item.indexCount = subMesh.indexCount;
                item.materialSlot = subMesh.materialSlot;
                item.motion.hasPreviousTransform = false;
                item.motion.writesMotionVector = false;

                renderItemBatch_.AddStaticMeshItem(item);
                ++metrics_.generatedRenderItemCount;
                emittedVisibility = true;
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
