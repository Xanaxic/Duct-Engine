#include "scene_renderer.h"

#include "culling_types.h"
#include "draw_command.h"
#include "gpu_material_cache.h"
#include "gpu_mesh_cache.h"
#include "gpu_texture_cache.h"
#include "loaded_mesh_resolver.h"
#include "loaded_resource_policy.h"
#include "render_camera.h"

#include "engine/core/log/log.h"
#include "engine/ecs/world.h"
#include "engine/rendering/render_assets/material/standard_pbr_material.h"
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

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // internal migration payload contains aligned math values
#endif

struct RenderItemDrawCommandPayload {
    duct::rhi::BufferHandle vertexBuffer{};
    duct::rhi::BufferHandle indexBuffer{};
    duct::rhi::BindGroupHandle materialBindGroup{};
    duct::math::float4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
    duct::math::float3 emissiveFactor{0.0f, 0.0f, 0.0f};
    float normalScale = 1.0f;
    float metallicFactor = 0.0f;
    float roughnessFactor = 0.5f;
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

[[nodiscard]] auto ConvertRenderItemToDrawCommand(const RenderItem& item,
                                                  const RenderItemDrawCommandPayload& payload)
    -> duct::Result<DrawCommand> {
    if (item.kind != RenderItemKind::StaticMesh) {
        return duct::Result<DrawCommand>::Err(duct::ErrorCode::InvalidData,
                                              "Only static mesh render items are supported by the "
                                              "RF-04 migration draw-command converter");
    }
    if (item.indexCount == 0) {
        return duct::Result<DrawCommand>::Err(
            duct::ErrorCode::InvalidData,
            "RenderItem indexCount must be non-zero for draw-command conversion");
    }

    DrawCommand cmd;
    cmd.vertexBuffer = payload.vertexBuffer;
    cmd.indexBuffer = payload.indexBuffer;
    cmd.firstIndex = item.firstIndex;
    cmd.indexCount = item.indexCount;
    cmd.vertexOffset = 0;
    cmd.model = item.worldFromLocal;
    cmd.materialSlot = item.materialSlot;
    cmd.materialBindGroup = payload.materialBindGroup;
    cmd.baseColorFactor = payload.baseColorFactor;
    cmd.emissiveFactor = payload.emissiveFactor;
    cmd.normalScale = payload.normalScale;
    cmd.metallicFactor = payload.metallicFactor;
    cmd.roughnessFactor = payload.roughnessFactor;
    return duct::Result<DrawCommand>::Ok(cmd);
}

SceneRenderer::SceneRenderer(duct::ecs::World& world,
                             duct::resource::ResourceRegistry& resourceRegistry,
                             const duct::resource::AssetRegistry& assetRegistry,
                             GpuMeshCache& meshCache, GpuTextureCache& textureCache,
                             GpuMaterialCache& materialCache)
    : world_(&world), resourceRegistry_(&resourceRegistry), assetRegistry_(&assetRegistry),
      meshCache_(&meshCache), textureCache_(&textureCache), materialCache_(&materialCache) {}

auto SceneRenderer::OnUpdate() -> duct::Result<void> {
    drawCommands_.clear();
    renderItemBatch_.Clear();
    renderItemBatch_.SetFrameSerial(++extractionFrameSerial_);
    metrics_.Reset();
    std::vector<RenderItemDrawCommandPayload> conversionPayloads;

    bool fallbackMaterialReady = false;
    auto captureMaterialMetrics = [&]() noexcept {
        metrics_.CaptureMaterialCacheSnapshot(materialCache_->GetEntryCount(),
                                              fallbackMaterialReady,
                                              materialCache_->GetResidentBytes());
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

    auto fallbackAlbedoResult = textureCache_->CreateExplicitTextureEntry(
        fallbackAlbedoResource.Unwrap(), "standard_pbr_policy_fallback_base_color");
    if (fallbackAlbedoResult.IsErr()) {
        return failGpu(fallbackAlbedoResult.GetError(),
                       std::string(fallbackAlbedoResult.GetMessage()));
    }
    const auto& fallbackAlbedoEntry = fallbackAlbedoResult.Unwrap().get();

    auto fallbackNormalResult = textureCache_->CreateExplicitTextureEntry(
        fallbackNormalResource.Unwrap(), "standard_pbr_policy_fallback_normal");
    if (fallbackNormalResult.IsErr()) {
        return failGpu(fallbackNormalResult.GetError(),
                       std::string(fallbackNormalResult.GetMessage()));
    }
    const auto& fallbackNormalEntry = fallbackNormalResult.Unwrap().get();

    auto fallbackMrResult = textureCache_->CreateExplicitTextureEntry(
        fallbackMrResource.Unwrap(), "standard_pbr_policy_fallback_metallic_roughness");
    if (fallbackMrResult.IsErr()) {
        return failGpu(fallbackMrResult.GetError(), std::string(fallbackMrResult.GetMessage()));
    }
    const auto& fallbackMrEntry = fallbackMrResult.Unwrap().get();

    auto fallbackEmissiveResult = textureCache_->CreateExplicitTextureEntry(
        fallbackEmissiveResource.Unwrap(), "standard_pbr_policy_fallback_emissive");
    if (fallbackEmissiveResult.IsErr()) {
        return failGpu(fallbackEmissiveResult.GetError(),
                       std::string(fallbackEmissiveResult.GetMessage()));
    }
    const auto& fallbackEmissiveEntry = fallbackEmissiveResult.Unwrap().get();

    const auto fallbackMaterialResource =
        duct::render_assets::material::MakeStandardPBRFallbackMaterial();
    auto fallbackMatResult = materialCache_->CreateExplicitMaterialEntry(
        "scene_renderer_standard_pbr_fallback_material", fallbackMaterialResource,
        fallbackAlbedoEntry, fallbackNormalEntry, fallbackMrEntry, fallbackEmissiveEntry);
    if (fallbackMatResult.IsErr()) {
        return failGpu(fallbackMatResult.GetError(), std::string(fallbackMatResult.GetMessage()));
    }
    const auto& fallbackMatEntry = fallbackMatResult.Unwrap().get();
    fallbackMaterialReady = true;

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
            const GpuTextureEntry& fallbackEntry, const char* role) -> const GpuTextureEntry* {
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
        auto uploadResult = textureCache_->GetOrUpload(texHandle, texture);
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

            auto buffersResult = meshCache_->GetOrUpload(meshHandle, mesh);
            if (buffersResult.IsErr()) {
                ++metrics_.hardGpuErrorCount;
                gpuError = duct::Result<void>::Err(buffersResult.GetError(),
                                                   std::string(buffersResult.GetMessage()));
                return;
            }
            const auto& buffers = buffersResult.Unwrap().get();

            // ── Resolve material ────────────────────────────────

            const GpuMaterialEntry* materialEntry = &fallbackMatEntry;
            const duct::resource::MaterialResource* material = nullptr;
            duct::resource::ResourceHandle<duct::resource::MaterialResource> materialHandle{};
            bool usingFallbackMaterial = true;

            if (!meshRenderer.materialRef.IsNull()) {
                auto matResolve = FindLoadedResourceRef<duct::resource::MaterialResource>(
                    meshRenderer.materialRef, *assetRegistry_, *resourceRegistry_);
                if (matResolve.IsOk()) {
                    auto matHandle = std::move(matResolve).Unwrap();
                    materialHandle = matHandle;
                    auto matGetResult =
                        resourceRegistry_->Get<duct::resource::MaterialResource>(matHandle);
                    if (matGetResult.IsOk()) {
                        material = &matGetResult.Unwrap().get();

                        // Optional material maps get role-specific fallback textures. Type
                        // mismatches and corrupted loaded resources remain hard errors.
                        const GpuTextureEntry* albedoEntry =
                            resolveTexture(material->GetAlbedoMap(), fallbackAlbedoEntry, "Albedo");
                        if (!albedoEntry)
                            return;
                        const GpuTextureEntry* normalEntry =
                            resolveTexture(material->GetNormalMap(), fallbackNormalEntry, "Normal");
                        if (!normalEntry)
                            return;
                        const GpuTextureEntry* mrEntry =
                            resolveTexture(material->GetMetallicRoughnessMap(), fallbackMrEntry,
                                           "Metallic-roughness");
                        if (!mrEntry)
                            return;
                        const GpuTextureEntry* emissiveEntry = resolveTexture(
                            material->GetEmissiveMap(), fallbackEmissiveEntry, "Emissive");
                        if (!emissiveEntry)
                            return;

                        // ── Build material GPU entry ───────────

                        auto matUploadResult =
                            materialCache_->GetOrUpload(matHandle, *material, *albedoEntry,
                                                        *normalEntry, *mrEntry, *emissiveEntry);
                        if (matUploadResult.IsErr()) {
                            ++metrics_.hardGpuErrorCount;
                            gpuError =
                                duct::Result<void>::Err(matUploadResult.GetError(),
                                                        std::string(matUploadResult.GetMessage()));
                            return;
                        }
                        materialEntry = &matUploadResult.Unwrap().get();
                        usingFallbackMaterial = false;
                    } else {
                        ++metrics_.hardResourceErrorCount;
                        gpuError = duct::Result<void>::Err(matGetResult.GetError(),
                                                           std::string(matGetResult.GetMessage()));
                        addVisibility(VisibilityClassification::SkippedInvalidResource,
                                      VisibilityReason::InvalidResource);
                        return;
                    }
                } else {
                    ++metrics_.hardResourceErrorCount;
                    gpuError = duct::Result<void>::Err(matResolve.GetError(),
                                                       std::string(matResolve.GetMessage()));
                    addVisibility(VisibilityClassification::SkippedInvalidResource,
                                  VisibilityReason::InvalidResource);
                    return;
                }
            }
            if (usingFallbackMaterial) {
                ++metrics_.fallbackMaterialUseCount;
            }

            // ── Generate draw commands ──────────────────────────

            const auto modelMatrix = ltw.matrix;
            std::uint32_t submeshIndex = 0;
            bool emittedVisibility = false;
            bool skippedInvalidSubmesh = false;

            for (const auto& subMesh : mesh.GetSubMeshes()) {
                if (subMesh.indexCount == 0) {
                    DUCT_LOG_WARN(kLogCategory, "SubMesh has indexCount=0, skipping");
                    ++metrics_.skippedZeroIndexSubmeshCount;
                    ++metrics_.skippedInvalidResourceCount;
                    ++renderItemBatch_.GetDiagnostics().skippedInvalidResourceCount;
                    skippedInvalidSubmesh = true;
                    ++submeshIndex;
                    continue;
                }

                RenderItem item;
                item.kind = RenderItemKind::StaticMesh;
                item.queue = RenderQueue::Opaque;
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

                conversionPayloads.push_back(RenderItemDrawCommandPayload{
                    .vertexBuffer = buffers.vertexBuffer,
                    .indexBuffer = buffers.indexBuffer,
                    .materialBindGroup = materialEntry->bindGroup,
                    .baseColorFactor = materialEntry->baseColorFactor,
                    .emissiveFactor = materialEntry->emissiveFactor,
                    .normalScale = materialEntry->normalScale,
                    .metallicFactor = materialEntry->metallicFactor,
                    .roughnessFactor = materialEntry->roughnessFactor,
                });

                const auto convertResult = ConvertRenderItemToDrawCommand(
                    renderItemBatch_.GetItems().back(), conversionPayloads.back());
                if (convertResult.IsErr()) {
                    ++metrics_.conversionErrorCount;
                    ++renderItemBatch_.GetDiagnostics().conversionErrorCount;
                    gpuError = duct::Result<void>::Err(convertResult.GetError(),
                                                       std::string(convertResult.GetMessage()));
                    return;
                }
                drawCommands_.push_back(std::move(convertResult).Unwrap());
                ++metrics_.generatedDrawCommandCount;
                ++metrics_.migrationDrawCommandCount;
                emittedVisibility = true;
                ++submeshIndex;
            }

            if (emittedVisibility) {
                addVisibility(VisibilityClassification::Visible, visibilityReason);
            } else if (skippedInvalidSubmesh) {
                addVisibility(VisibilityClassification::SkippedInvalidResource,
                              VisibilityReason::InvalidResource);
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

auto SceneRenderer::GetMigrationDrawCommands() const -> const std::vector<DrawCommand>& {
    return drawCommands_;
}

auto SceneRenderer::GetFrameMetrics() const -> const RenderMetrics& {
    return metrics_;
}

} // namespace duct::scene_renderer
