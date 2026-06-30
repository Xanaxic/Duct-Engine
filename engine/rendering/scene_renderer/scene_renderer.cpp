#include "scene_renderer.h"

#include "culling_types.h"
#include "loaded_mesh_resolver.h"
#include "loaded_resource_policy.h"
#include "render_camera.h"

#include "engine/core/log/log.h"
#include "engine/ecs/world.h"
#include "engine/rendering/render_assets/material/standard_pbr_material.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/render_visibility.h"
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
                                          "SceneRenderer material alphaMode is unsupported");
}

SceneRenderer::SceneRenderer(duct::ecs::World& world,
                             duct::resource::ResourceRegistry& resourceRegistry,
                             const duct::resource::AssetRegistry& assetRegistry,
                             duct::render_residency::RenderResidencyManager& residency)
    : world_(&world), resourceRegistry_(&resourceRegistry), assetRegistry_(&assetRegistry),
      residency_(&residency) {}

auto SceneRenderer::OnUpdate() -> duct::Result<void> {
    renderItemBatch_.Clear();
    renderItemBatch_.SetFrameSerial(++extractionFrameSerial_);
    metrics_.Reset();

    auto captureMaterialMetrics = [&]() noexcept {
        const auto& residencyMetrics = residency_->Metrics();
        metrics_.CaptureMaterialCacheSnapshot(residencyMetrics.residentMaterialCount,
                                              residencyMetrics.residentMaterialBytes);
    };
    auto failGpu = [&](duct::ErrorCode code, std::string message) -> duct::Result<void> {
        ++metrics_.hardGpuErrorCount;
        captureMaterialMetrics();
        return duct::Result<void>::Err(code, std::move(message));
    };

    // Read RenderViewData singleton.
    auto viewDataResult = world_->GetSingleton<RenderViewData>();
    if (viewDataResult.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "No RenderViewData singleton -- run RenderCameraSystem first");
        return duct::Result<void>::Ok();
    }

    // Skip draw command generation if no active camera exists.
    const auto& renderViewData = viewDataResult.Unwrap().get();
    if (!renderViewData.hasActiveCamera) {
        return duct::Result<void>::Ok();
    }
    metrics_.hasActiveCamera = true;

    auto fallbackAlbedoResource = duct::render_assets::material::MakeStandardPBRFallbackTexture(
        duct::resource::MaterialTextureSlot::BaseColor);
    if (fallbackAlbedoResource.IsErr()) {
        return failGpu(fallbackAlbedoResource.GetError(),
                       std::string(fallbackAlbedoResource.GetMessage()));
    }
    auto fallbackNormalResource = duct::render_assets::material::MakeStandardPBRFallbackTexture(
        duct::resource::MaterialTextureSlot::Normal);
    if (fallbackNormalResource.IsErr()) {
        return failGpu(fallbackNormalResource.GetError(),
                       std::string(fallbackNormalResource.GetMessage()));
    }
    auto fallbackMrResource = duct::render_assets::material::MakeStandardPBRFallbackTexture(
        duct::resource::MaterialTextureSlot::MetallicRoughness);
    if (fallbackMrResource.IsErr()) {
        return failGpu(fallbackMrResource.GetError(), std::string(fallbackMrResource.GetMessage()));
    }
    auto fallbackEmissiveResource = duct::render_assets::material::MakeStandardPBRFallbackTexture(
        duct::resource::MaterialTextureSlot::Emissive);
    if (fallbackEmissiveResource.IsErr()) {
        return failGpu(fallbackEmissiveResource.GetError(),
                       std::string(fallbackEmissiveResource.GetMessage()));
    }

    auto fallbackAlbedoResult = residency_->CreateExplicitTextureEntry(
        fallbackAlbedoResource.Unwrap(), "standard_pbr_policy_fallback_base_color",
        duct::resource::MaterialTextureSlot::BaseColor);
    if (fallbackAlbedoResult.IsErr()) {
        return failGpu(fallbackAlbedoResult.GetError(),
                       std::string(fallbackAlbedoResult.GetMessage()));
    }
    const auto& fallbackAlbedoEntry = fallbackAlbedoResult.Unwrap().get();

    auto fallbackNormalResult = residency_->CreateExplicitTextureEntry(
        fallbackNormalResource.Unwrap(), "standard_pbr_policy_fallback_normal",
        duct::resource::MaterialTextureSlot::Normal);
    if (fallbackNormalResult.IsErr()) {
        return failGpu(fallbackNormalResult.GetError(),
                       std::string(fallbackNormalResult.GetMessage()));
    }
    const auto& fallbackNormalEntry = fallbackNormalResult.Unwrap().get();

    auto fallbackMrResult = residency_->CreateExplicitTextureEntry(
        fallbackMrResource.Unwrap(), "standard_pbr_policy_fallback_metallic_roughness",
        duct::resource::MaterialTextureSlot::MetallicRoughness);
    if (fallbackMrResult.IsErr()) {
        return failGpu(fallbackMrResult.GetError(), std::string(fallbackMrResult.GetMessage()));
    }
    const auto& fallbackMrEntry = fallbackMrResult.Unwrap().get();

    auto fallbackEmissiveResult = residency_->CreateExplicitTextureEntry(
        fallbackEmissiveResource.Unwrap(), "standard_pbr_policy_fallback_emissive",
        duct::resource::MaterialTextureSlot::Emissive);
    if (fallbackEmissiveResult.IsErr()) {
        return failGpu(fallbackEmissiveResult.GetError(),
                       std::string(fallbackEmissiveResult.GetMessage()));
    }
    const auto& fallbackEmissiveEntry = fallbackEmissiveResult.Unwrap().get();

    // Read the current culling generation so we can validate RenderVisibility freshness.
    // If the singleton is absent (culling never ran), currentCullingGen stays 0 and all
    // RenderVisibility components with cullingGeneration==0 would appear "fresh" — that
    // is intentional: CullingSystem stamps generation starting from 1 (it increments before
    // writing), so 0 is the sentinel "never written by culling".
    std::uint64_t currentCullingGen = 0;
    {
        auto cullStateResult = world_->GetSingleton<CullingFrameState>();
        if (cullStateResult.IsOk()) {
            currentCullingGen = cullStateResult.Unwrap().get().currentGeneration;
        }
    }

    // Error accumulator for GPU/descriptor failures inside the lambda.
    auto gpuError = duct::Result<void>::Ok();

    auto resolveTexture =
        [&](const duct::resource::ResourceRef<duct::resource::TextureResource>& textureRef,
            const duct::render_residency::TextureResidencyRecord& fallbackEntry,
            duct::resource::MaterialTextureSlot slot,
            const char* role) -> const duct::render_residency::TextureResidencyRecord* {
        if (textureRef.IsNull()) {
            ++metrics_.fallbackTextureUseCount;
            return &fallbackEntry;
        }

        auto texResolve = FindLoadedResourceRef<duct::resource::TextureResource>(
            textureRef, *assetRegistry_, *resourceRegistry_);
        if (texResolve.IsErr()) {
            ++metrics_.hardResourceErrorCount;
            gpuError = duct::Result<void>::Err(texResolve.GetError(),
                                               std::string(role) + " texture resolve failed: " +
                                                   std::string(texResolve.GetMessage()));
            return nullptr;
        }

        auto texHandle = std::move(texResolve).Unwrap();
        auto texGetResult = resourceRegistry_->Get<duct::resource::TextureResource>(texHandle);
        if (texGetResult.IsErr()) {
            ++metrics_.hardResourceErrorCount;
            gpuError = duct::Result<void>::Err(texGetResult.GetError(),
                                               std::string(role) + " texture lookup failed: " +
                                                   std::string(texGetResult.GetMessage()));
            return nullptr;
        }

        auto& texture = texGetResult.Unwrap().get();
        auto colorSpaceResult =
            duct::render_assets::material::ExpectedStandardPBRTextureColorSpace(slot);
        if (colorSpaceResult.IsErr()) {
            ++metrics_.hardResourceErrorCount;
            gpuError = duct::Result<void>::Err(colorSpaceResult.GetError(),
                                               std::string(role) + " texture policy failed: " +
                                                   std::string(colorSpaceResult.GetMessage()));
            return nullptr;
        }

        auto uploadResult =
            residency_->GetOrUploadTexture(texHandle, texture,
                                           duct::render_residency::TextureResidencyPolicy{
                                               .slot = slot,
                                               .colorSpace = colorSpaceResult.Unwrap(),
                                           });
        if (uploadResult.IsErr()) {
            ++metrics_.hardGpuErrorCount;
            gpuError = duct::Result<void>::Err(uploadResult.GetError(),
                                               std::string(uploadResult.GetMessage()));
            return nullptr;
        }
        return &uploadResult.Unwrap().get();
    };

    world_->ForEachEntityWith<duct::scene::MeshRenderer, duct::scene::LocalToWorld>(
        [&](duct::ecs::EntityHandle entity, const duct::scene::MeshRenderer& meshRenderer,
            const duct::scene::LocalToWorld& ltw) {
            if (gpuError.IsErr())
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

            // Skip invisible.
            if (!meshRenderer.visible) {
                ++metrics_.hiddenEntityCount;
                addVisibility(VisibilityClassification::HiddenByAuthoring,
                              VisibilityReason::HiddenByAuthoring);
                return;
            }

            auto* visibility = world_->TryGetComponent<duct::scene::RenderVisibility>(entity);
            // Only trust visibleThisFrame if it was stamped in the current culling pass.
            // Stale components (culling skipped, render-path swap, or generation mismatch) are
            // treated as visible (conservative default).
            if (visibility != nullptr && visibility->cullingGeneration == currentCullingGen &&
                currentCullingGen != 0 && !visibility->visibleThisFrame) {
                ++metrics_.culledEntityCount;
                addVisibility(VisibilityClassification::Culled, VisibilityReason::CulledByFrustum);
                return;
            }
            ++metrics_.visibleEntityCount;
            const VisibilityReason visibilityReason =
                visibility == nullptr
                    ? VisibilityReason::MissingRenderVisibility
                    : (visibility->cullingGeneration == currentCullingGen && currentCullingGen != 0
                           ? VisibilityReason::Visible
                           : VisibilityReason::StaleRenderVisibility);

            // Null mesh refs are valid. Skip quietly.
            if (meshRenderer.meshRef.IsNull()) {
                ++metrics_.skippedNullMeshCount;
                addVisibility(VisibilityClassification::SkippedNullResource,
                              VisibilityReason::NullMeshReference);
                return;
            }

            // ── Resolve mesh ────────────────────────────────────

            auto meshResolve = FindLoadedMeshResource<duct::resource::MeshResource>(
                meshRenderer.meshRef, *assetRegistry_, *resourceRegistry_);
            if (meshResolve.IsErr()) {
                if (IsOptionalResourceMissing(meshResolve.GetError())) {
                    DUCT_LOG_WARN(kLogCategory, "Mesh resolve failed, skipping: %s",
                                  std::string(meshResolve.GetMessage()).c_str());
                    ++metrics_.skippedMissingMeshCount;
                    ++metrics_.skippedMissingResourceCount;
                    ++renderItemBatch_.GetDiagnostics().skippedMissingResourceCount;
                    addVisibility(VisibilityClassification::SkippedMissingResource,
                                  VisibilityReason::MissingMeshResource);
                    return;
                }

                ++metrics_.hardResourceErrorCount;
                gpuError = duct::Result<void>::Err(meshResolve.GetError(),
                                                   std::string(meshResolve.GetMessage()));
                return;
            }
            auto meshHandle = std::move(meshResolve).Unwrap();

            auto meshGetResult = resourceRegistry_->Get<duct::resource::MeshResource>(meshHandle);
            if (meshGetResult.IsErr()) {
                if (IsOptionalResourceMissing(meshGetResult.GetError())) {
                    DUCT_LOG_WARN(kLogCategory, "Mesh not loaded, skipping: %s",
                                  std::string(meshGetResult.GetMessage()).c_str());
                    ++metrics_.skippedMissingMeshCount;
                    ++metrics_.skippedMissingResourceCount;
                    ++renderItemBatch_.GetDiagnostics().skippedMissingResourceCount;
                    addVisibility(VisibilityClassification::SkippedMissingResource,
                                  VisibilityReason::MissingMeshResource);
                    return;
                }

                ++metrics_.hardResourceErrorCount;
                gpuError = duct::Result<void>::Err(meshGetResult.GetError(),
                                                   std::string(meshGetResult.GetMessage()));
                return;
            }
            auto& mesh = meshGetResult.Unwrap().get();

            auto buffersResult = residency_->GetOrUploadMesh(meshHandle, mesh);
            if (buffersResult.IsErr()) {
                ++metrics_.hardGpuErrorCount;
                gpuError = duct::Result<void>::Err(buffersResult.GetError(),
                                                   std::string(buffersResult.GetMessage()));
                return;
            }
            (void)buffersResult.Unwrap().get();

            // ── Resolve material ────────────────────────────────

            const duct::resource::MaterialResource* material = nullptr;
            duct::resource::ResourceHandle<duct::resource::MaterialResource> materialHandle{};

            if (meshRenderer.materialRef.IsNull()) {
                ++metrics_.hardResourceErrorCount;
                gpuError = duct::Result<void>::Err(
                    duct::ErrorCode::InvalidData,
                    "MeshRenderer materialRef is null; renderer requires an explicit material");
                addVisibility(VisibilityClassification::SkippedInvalidResource,
                              VisibilityReason::InvalidResource);
                return;
            }

            auto matResolve = FindLoadedResourceRef<duct::resource::MaterialResource>(
                meshRenderer.materialRef, *assetRegistry_, *resourceRegistry_);
            if (matResolve.IsErr()) {
                ++metrics_.hardResourceErrorCount;
                gpuError = duct::Result<void>::Err(matResolve.GetError(),
                                                   std::string(matResolve.GetMessage()));
                addVisibility(VisibilityClassification::SkippedInvalidResource,
                              VisibilityReason::InvalidResource);
                return;
            }
            auto matHandle = std::move(matResolve).Unwrap();
            materialHandle = matHandle;
            auto matGetResult = resourceRegistry_->Get<duct::resource::MaterialResource>(matHandle);
            if (matGetResult.IsErr()) {
                ++metrics_.hardResourceErrorCount;
                gpuError = duct::Result<void>::Err(matGetResult.GetError(),
                                                   std::string(matGetResult.GetMessage()));
                addVisibility(VisibilityClassification::SkippedInvalidResource,
                              VisibilityReason::InvalidResource);
                return;
            }
            material = &matGetResult.Unwrap().get();

            // Optional material maps get role-specific fallback textures. Type
            // mismatches and corrupted loaded resources remain hard errors.
            const auto* albedoEntry =
                resolveTexture(material->GetAlbedoMap(), fallbackAlbedoEntry,
                               duct::resource::MaterialTextureSlot::BaseColor, "Albedo");
            if (!albedoEntry)
                return;
            const auto* normalEntry =
                resolveTexture(material->GetNormalMap(), fallbackNormalEntry,
                               duct::resource::MaterialTextureSlot::Normal, "Normal");
            if (!normalEntry)
                return;
            const auto* mrEntry = resolveTexture(
                material->GetMetallicRoughnessMap(), fallbackMrEntry,
                duct::resource::MaterialTextureSlot::MetallicRoughness, "Metallic-roughness");
            if (!mrEntry)
                return;
            const auto* emissiveEntry =
                resolveTexture(material->GetEmissiveMap(), fallbackEmissiveEntry,
                               duct::resource::MaterialTextureSlot::Emissive, "Emissive");
            if (!emissiveEntry)
                return;

            // ── Build material GPU entry ───────────

            auto matUploadResult = residency_->GetOrUploadMaterial(
                matHandle, *material, *albedoEntry, *normalEntry, *mrEntry, *emissiveEntry);
            if (matUploadResult.IsErr()) {
                ++metrics_.hardGpuErrorCount;
                gpuError = duct::Result<void>::Err(matUploadResult.GetError(),
                                                   std::string(matUploadResult.GetMessage()));
                return;
            }
            (void)matUploadResult.Unwrap().get();

            // ── Generate scene extraction render items ──────────

            const auto modelMatrix = ltw.matrix;
            auto renderQueueResult = RenderQueueFromAlphaMode(material->GetAlphaMode());
            if (renderQueueResult.IsErr()) {
                ++metrics_.hardResourceErrorCount;
                gpuError = duct::Result<void>::Err(renderQueueResult.GetError(),
                                                   std::string(renderQueueResult.GetMessage()));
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
                    gpuError = duct::Result<void>::Err(
                        duct::ErrorCode::InvalidData,
                        "Mesh submesh indexCount must be non-zero for rendering");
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

    if (gpuError.IsErr()) {
        captureMaterialMetrics();
        return gpuError;
    }

    captureMaterialMetrics();
    return duct::Result<void>::Ok();
}

auto SceneRenderer::GetRenderItemBatch() const -> const RenderItemBatch& {
    return renderItemBatch_;
}

auto SceneRenderer::GetVisibilitySet() const -> const VisibilitySet& {
    return renderItemBatch_.GetVisibilitySet();
}

auto SceneRenderer::GetFrameMetrics() const -> const RenderMetrics& {
    return metrics_;
}

} // namespace duct::scene_renderer
