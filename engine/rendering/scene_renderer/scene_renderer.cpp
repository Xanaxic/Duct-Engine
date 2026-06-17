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
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/render_visibility.h"
#include "engine/scene/components/transform.h"

#include <string>
#include <utility>

namespace duct::scene_renderer {

static constexpr duct::log::Category kLogCategory{"SceneRenderer"};

SceneRenderer::SceneRenderer(duct::ecs::World& world,
                             duct::resource::ResourceRegistry& resourceRegistry,
                             const duct::resource::AssetRegistry& assetRegistry,
                             GpuMeshCache& meshCache, GpuTextureCache& textureCache,
                             GpuMaterialCache& materialCache)
    : world_(&world), resourceRegistry_(&resourceRegistry), assetRegistry_(&assetRegistry),
      meshCache_(&meshCache), textureCache_(&textureCache), materialCache_(&materialCache) {}

auto SceneRenderer::OnUpdate() -> duct::Result<void> {
    drawCommands_.clear();
    metrics_.Reset();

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

    // Ensure fallback GPU entries once per OnUpdate().
    auto fallbackAlbedoResult =
        textureCache_->GetFallbackEntry(MaterialFallbackTexture::Albedo);
    if (fallbackAlbedoResult.IsErr()) {
        return failGpu(fallbackAlbedoResult.GetError(),
                       std::string(fallbackAlbedoResult.GetMessage()));
    }
    const auto& fallbackAlbedoEntry = fallbackAlbedoResult.Unwrap().get();

    auto fallbackNormalResult =
        textureCache_->GetFallbackEntry(MaterialFallbackTexture::Normal);
    if (fallbackNormalResult.IsErr()) {
        return failGpu(fallbackNormalResult.GetError(),
                       std::string(fallbackNormalResult.GetMessage()));
    }
    const auto& fallbackNormalEntry = fallbackNormalResult.Unwrap().get();

    auto fallbackMrResult =
        textureCache_->GetFallbackEntry(MaterialFallbackTexture::MetallicRoughness);
    if (fallbackMrResult.IsErr()) {
        return failGpu(fallbackMrResult.GetError(), std::string(fallbackMrResult.GetMessage()));
    }
    const auto& fallbackMrEntry = fallbackMrResult.Unwrap().get();

    auto fallbackEmissiveResult =
        textureCache_->GetFallbackEntry(MaterialFallbackTexture::Emissive);
    if (fallbackEmissiveResult.IsErr()) {
        return failGpu(fallbackEmissiveResult.GetError(),
                       std::string(fallbackEmissiveResult.GetMessage()));
    }
    const auto& fallbackEmissiveEntry = fallbackEmissiveResult.Unwrap().get();

    auto fallbackMatResult = materialCache_->GetFallbackEntry(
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
            if (IsOptionalResourceMissing(texResolve.GetError())) {
                DUCT_LOG_WARN(kLogCategory, "%s texture resolve failed, using fallback: %s", role,
                              std::string(texResolve.GetMessage()).c_str());
                ++metrics_.fallbackTextureUseCount;
                return &fallbackEntry;
            }
            ++metrics_.hardResourceErrorCount;
            gpuError =
                duct::Result<void>::Err(texResolve.GetError(),
                                        std::string(texResolve.GetMessage()));
            return nullptr;
        }

        auto texHandle = std::move(texResolve).Unwrap();
        auto texGetResult = resourceRegistry_->Get<duct::resource::TextureResource>(texHandle);
        if (texGetResult.IsErr()) {
            if (IsOptionalResourceMissing(texGetResult.GetError())) {
                DUCT_LOG_WARN(kLogCategory, "%s texture not loaded, using fallback: %s", role,
                              std::string(texGetResult.GetMessage()).c_str());
                ++metrics_.fallbackTextureUseCount;
                return &fallbackEntry;
            }
            ++metrics_.hardResourceErrorCount;
            gpuError =
                duct::Result<void>::Err(texGetResult.GetError(),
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

            // Skip invisible.
            if (!meshRenderer.visible) {
                ++metrics_.hiddenEntityCount;
                return;
            }

            auto* visibility = world_->TryGetComponent<duct::scene::RenderVisibility>(entity);
            // Only trust visibleThisFrame if it was stamped in the current culling pass.
            // Stale components (culling skipped, render-path swap, or generation mismatch) are
            // treated as visible (conservative default).
            if (visibility != nullptr &&
                visibility->cullingGeneration == currentCullingGen &&
                currentCullingGen != 0 &&
                !visibility->visibleThisFrame) {
                ++metrics_.culledEntityCount;
                return;
            }
            ++metrics_.visibleEntityCount;

            // Null mesh refs are valid. Skip quietly.
            if (meshRenderer.meshRef.IsNull()) {
                ++metrics_.skippedNullMeshCount;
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
            bool usingFallbackMaterial = true;

            if (!meshRenderer.materialRef.IsNull()) {
                auto matResolve = FindLoadedResourceRef<duct::resource::MaterialResource>(
                    meshRenderer.materialRef, *assetRegistry_, *resourceRegistry_);
                if (matResolve.IsOk()) {
                    auto matHandle = std::move(matResolve).Unwrap();
                    auto matGetResult =
                        resourceRegistry_->Get<duct::resource::MaterialResource>(matHandle);
                    if (matGetResult.IsOk()) {
                        material = &matGetResult.Unwrap().get();

                        // Optional material maps get role-specific fallback textures. Type
                        // mismatches and corrupted loaded resources remain hard errors.
                        const GpuTextureEntry* albedoEntry = resolveTexture(
                            material->GetAlbedoMap(), fallbackAlbedoEntry, "Albedo");
                        if (!albedoEntry)
                            return;
                        const GpuTextureEntry* normalEntry = resolveTexture(
                            material->GetNormalMap(), fallbackNormalEntry, "Normal");
                        if (!normalEntry)
                            return;
                        const GpuTextureEntry* mrEntry = resolveTexture(
                            material->GetMetallicRoughnessMap(), fallbackMrEntry,
                            "Metallic-roughness");
                        if (!mrEntry)
                            return;
                        const GpuTextureEntry* emissiveEntry = resolveTexture(
                            material->GetEmissiveMap(), fallbackEmissiveEntry, "Emissive");
                        if (!emissiveEntry)
                            return;

                        // ── Build material GPU entry ───────────

                        auto matUploadResult = materialCache_->GetOrUpload(
                            matHandle, *material, *albedoEntry, *normalEntry, *mrEntry,
                            *emissiveEntry);
                        if (matUploadResult.IsErr()) {
                            ++metrics_.hardGpuErrorCount;
                            gpuError =
                                duct::Result<void>::Err(matUploadResult.GetError(),
                                                        std::string(matUploadResult.GetMessage()));
                            return;
                        }
                        materialEntry = &matUploadResult.Unwrap().get();
                        usingFallbackMaterial = false;
                    } else if (IsOptionalResourceMissing(matGetResult.GetError())) {
                        DUCT_LOG_WARN(kLogCategory, "Material not loaded, using fallback: %s",
                                      std::string(matGetResult.GetMessage()).c_str());
                        ++metrics_.missingMaterialFallbackCount;
                    } else {
                        ++metrics_.hardResourceErrorCount;
                        gpuError = duct::Result<void>::Err(matGetResult.GetError(),
                                                           std::string(matGetResult.GetMessage()));
                        return;
                    }
                } else if (IsOptionalResourceMissing(matResolve.GetError())) {
                    DUCT_LOG_WARN(kLogCategory, "Material resolve failed, using fallback: %s",
                                  std::string(matResolve.GetMessage()).c_str());
                    ++metrics_.missingMaterialFallbackCount;
                } else {
                    ++metrics_.hardResourceErrorCount;
                    gpuError = duct::Result<void>::Err(matResolve.GetError(),
                                                       std::string(matResolve.GetMessage()));
                    return;
                }
            }
            if (usingFallbackMaterial) {
                ++metrics_.fallbackMaterialUseCount;
            }

            // ── Generate draw commands ──────────────────────────

            const auto modelMatrix = ltw.matrix;

            for (const auto& subMesh : mesh.GetSubMeshes()) {
                DrawCommand cmd;
                cmd.vertexBuffer = buffers.vertexBuffer;
                cmd.indexBuffer = buffers.indexBuffer;
                cmd.firstIndex = subMesh.indexOffset;
                cmd.indexCount = subMesh.indexCount;
                cmd.vertexOffset = 0;
                cmd.model = modelMatrix;
                cmd.materialSlot = subMesh.materialSlot;
                cmd.materialDescriptorSet = materialEntry->descriptorSet;
                cmd.baseColorFactor = materialEntry->baseColorFactor;
                cmd.emissiveFactor = materialEntry->emissiveFactor;
                cmd.normalScale = materialEntry->normalScale;
                cmd.metallicFactor = materialEntry->metallicFactor;
                cmd.roughnessFactor = materialEntry->roughnessFactor;

                if (cmd.indexCount == 0) {
                    DUCT_LOG_WARN(kLogCategory, "SubMesh has indexCount=0, skipping");
                    ++metrics_.skippedZeroIndexSubmeshCount;
                    continue;
                }
                drawCommands_.push_back(cmd);
                ++metrics_.generatedDrawCommandCount;
            }
        });

    if (gpuError.IsErr()) {
        captureMaterialMetrics();
        return gpuError;
    }

    captureMaterialMetrics();
    return duct::Result<void>::Ok();
}

auto SceneRenderer::GetDrawCommands() const -> const std::vector<DrawCommand>& {
    return drawCommands_;
}

auto SceneRenderer::GetFrameMetrics() const -> const RenderMetrics& {
    return metrics_;
}

} // namespace duct::scene_renderer
