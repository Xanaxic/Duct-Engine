#include "scene_renderer.h"

#include "draw_command.h"
#include "gpu_material_cache.h"
#include "gpu_mesh_cache.h"
#include "gpu_texture_cache.h"
#include "loaded_mesh_resolver.h"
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
#include "engine/scene/components/transform.h"

#include <string>
#include <utility>

namespace duct::scene_renderer {

static constexpr duct::log::Category kLogCategory{"SceneRenderer"};

[[nodiscard]] static auto IsOptionalResourceMissing(duct::ErrorCode code) noexcept -> bool {
    return code == duct::ErrorCode::ResourceNotFound || code == duct::ErrorCode::ResourceNotLoaded;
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

    // Ensure fallback GPU entries once per OnUpdate().
    auto fallbackTexResult = textureCache_->GetFallbackEntry();
    if (fallbackTexResult.IsErr()) {
        return duct::Result<void>::Err(fallbackTexResult.GetError(),
                                       std::string(fallbackTexResult.GetMessage()));
    }
    const auto& fallbackTexEntry = fallbackTexResult.Unwrap().get();

    auto fallbackMatResult = materialCache_->GetFallbackEntry(fallbackTexEntry);
    if (fallbackMatResult.IsErr()) {
        return duct::Result<void>::Err(fallbackMatResult.GetError(),
                                       std::string(fallbackMatResult.GetMessage()));
    }
    const auto& fallbackMatEntry = fallbackMatResult.Unwrap().get();

    // Error accumulator for GPU/descriptor failures inside the lambda.
    auto gpuError = duct::Result<void>::Ok();

    world_->ForEachEntityWith<duct::scene::MeshRenderer, duct::scene::LocalToWorld>(
        [&](duct::ecs::EntityHandle /*entity*/, const duct::scene::MeshRenderer& meshRenderer,
            const duct::scene::LocalToWorld& ltw) {
            if (gpuError.IsErr())
                return;

            // Skip invisible.
            if (!meshRenderer.visible)
                return;

            // Null mesh refs are valid. Skip quietly.
            if (meshRenderer.meshRef.IsNull())
                return;

            // ── Resolve mesh ────────────────────────────────────

            auto meshResolve = FindLoadedMeshResource<duct::resource::MeshResource>(
                meshRenderer.meshRef, *assetRegistry_, *resourceRegistry_);
            if (meshResolve.IsErr()) {
                DUCT_LOG_WARN(kLogCategory, "Mesh resolve failed: %s",
                              std::string(meshResolve.GetMessage()).c_str());
                return;
            }
            auto meshHandle = std::move(meshResolve).Unwrap();

            auto meshGetResult = resourceRegistry_->Get<duct::resource::MeshResource>(meshHandle);
            if (meshGetResult.IsErr()) {
                DUCT_LOG_WARN(kLogCategory, "Failed to get MeshResource: %s",
                              std::string(meshGetResult.GetMessage()).c_str());
                return;
            }
            auto& mesh = meshGetResult.Unwrap().get();

            auto buffersResult = meshCache_->GetOrUpload(meshHandle, mesh);
            if (buffersResult.IsErr()) {
                gpuError = duct::Result<void>::Err(buffersResult.GetError(),
                                                   std::string(buffersResult.GetMessage()));
                return;
            }
            const auto& buffers = buffersResult.Unwrap().get();

            // ── Resolve material ────────────────────────────────

            const GpuMaterialEntry* materialEntry = &fallbackMatEntry;
            const duct::resource::MaterialResource* material = nullptr;

            if (!meshRenderer.materialRef.IsNull()) {
                auto matResolve = FindLoadedResourceRef<duct::resource::MaterialResource>(
                    meshRenderer.materialRef, *assetRegistry_, *resourceRegistry_);
                if (matResolve.IsOk()) {
                    auto matHandle = std::move(matResolve).Unwrap();
                    auto matGetResult =
                        resourceRegistry_->Get<duct::resource::MaterialResource>(matHandle);
                    if (matGetResult.IsOk()) {
                        material = &matGetResult.Unwrap().get();

                        // ── Resolve albedo texture ─────────────

                        const GpuTextureEntry* albedoEntry = &fallbackTexEntry;
                        const auto& albedoRef = material->GetAlbedoMap();
                        if (!albedoRef.IsNull()) {
                            auto texResolve =
                                FindLoadedResourceRef<duct::resource::TextureResource>(
                                    albedoRef, *assetRegistry_, *resourceRegistry_);
                            if (texResolve.IsOk()) {
                                auto texHandle = std::move(texResolve).Unwrap();
                                auto texGetResult =
                                    resourceRegistry_->Get<duct::resource::TextureResource>(
                                        texHandle);
                                if (texGetResult.IsOk()) {
                                    auto& texture = texGetResult.Unwrap().get();
                                    auto uploadResult =
                                        textureCache_->GetOrUpload(texHandle, texture);
                                    if (uploadResult.IsErr()) {
                                        gpuError = duct::Result<void>::Err(
                                            uploadResult.GetError(),
                                            std::string(uploadResult.GetMessage()));
                                        return;
                                    }
                                    albedoEntry = &uploadResult.Unwrap().get();
                                } else if (IsOptionalResourceMissing(texGetResult.GetError())) {
                                    DUCT_LOG_WARN(kLogCategory,
                                                  "Albedo texture not loaded, using fallback: %s",
                                                  std::string(texGetResult.GetMessage()).c_str());
                                } else {
                                    gpuError = duct::Result<void>::Err(
                                        texGetResult.GetError(),
                                        std::string(texGetResult.GetMessage()));
                                    return;
                                }
                            } else if (IsOptionalResourceMissing(texResolve.GetError())) {
                                DUCT_LOG_WARN(kLogCategory,
                                              "Albedo texture resolve failed, using fallback: %s",
                                              std::string(texResolve.GetMessage()).c_str());
                            } else {
                                gpuError = duct::Result<void>::Err(
                                    texResolve.GetError(), std::string(texResolve.GetMessage()));
                                return;
                            }
                        }

                        // ── Build material GPU entry ───────────

                        auto matUploadResult =
                            materialCache_->GetOrUpload(matHandle, *material, *albedoEntry);
                        if (matUploadResult.IsErr()) {
                            gpuError =
                                duct::Result<void>::Err(matUploadResult.GetError(),
                                                        std::string(matUploadResult.GetMessage()));
                            return;
                        }
                        materialEntry = &matUploadResult.Unwrap().get();
                    } else if (IsOptionalResourceMissing(matGetResult.GetError())) {
                        DUCT_LOG_WARN(kLogCategory, "Material not loaded, using fallback: %s",
                                      std::string(matGetResult.GetMessage()).c_str());
                    } else {
                        gpuError = duct::Result<void>::Err(matGetResult.GetError(),
                                                           std::string(matGetResult.GetMessage()));
                        return;
                    }
                } else if (IsOptionalResourceMissing(matResolve.GetError())) {
                    DUCT_LOG_WARN(kLogCategory, "Material resolve failed, using fallback: %s",
                                  std::string(matResolve.GetMessage()).c_str());
                } else {
                    gpuError = duct::Result<void>::Err(matResolve.GetError(),
                                                       std::string(matResolve.GetMessage()));
                    return;
                }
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

                if (cmd.indexCount == 0) {
                    DUCT_LOG_WARN(kLogCategory, "SubMesh has indexCount=0, skipping");
                    continue;
                }
                drawCommands_.push_back(cmd);
            }
        });

    if (gpuError.IsErr()) {
        return gpuError;
    }

    return duct::Result<void>::Ok();
}

auto SceneRenderer::GetDrawCommands() const -> const std::vector<DrawCommand>& {
    return drawCommands_;
}

} // namespace duct::scene_renderer
