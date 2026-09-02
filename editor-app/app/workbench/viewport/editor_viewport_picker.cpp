#include "editor-app/app/workbench/viewport/editor_viewport_picker.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/intersections.h"
#include "engine/core/math/picking.h"
#include "engine/ecs/world.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"

#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto ContainsImagePoint(const dgui::DguiRect& rect, dgui::DguiVec2 point) noexcept
    -> bool {
    return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(rect.min.x) &&
           std::isfinite(rect.min.y) && std::isfinite(rect.max.x) && std::isfinite(rect.max.y) &&
           point.x >= rect.min.x && point.x < rect.max.x && point.y >= rect.min.y &&
           point.y < rect.max.y;
}

[[nodiscard]] auto TransformPoint(const math::float4x4& matrix, math::float3 point) noexcept
    -> math::float3 {
    const math::float4 transformed = matrix * math::float4{point.x, point.y, point.z, 1.0F};
    return {transformed.x, transformed.y, transformed.z};
}

[[nodiscard]] auto TransformVector(const math::float4x4& matrix, math::float3 direction) noexcept
    -> math::float3 {
    const math::float4 transformed =
        matrix * math::float4{direction.x, direction.y, direction.z, 0.0F};
    return {transformed.x, transformed.y, transformed.z};
}

[[nodiscard]] constexpr auto SceneEntityIdLess(core::SceneEntityId left,
                                               core::SceneEntityId right) noexcept -> bool {
    return left.hi < right.hi || (left.hi == right.hi && left.lo < right.lo);
}

[[nodiscard]] auto IsCloserWinner(float candidateDistance, core::SceneEntityId candidateId,
                                  float bestDistance, core::SceneEntityId bestId) noexcept -> bool {
    if (candidateDistance < bestDistance) {
        return true;
    }
    if (candidateDistance > bestDistance) {
        return false;
    }
    return SceneEntityIdLess(candidateId, bestId);
}

void RecordUnresolved(std::optional<Error>& unresolvedMesh, Error error) {
    if (!unresolvedMesh.has_value()) {
        unresolvedMesh = std::move(error);
    }
}

[[nodiscard]] auto
ResolveLoadedMesh(const scene::MeshRenderer& meshRenderer, resource::AssetRegistry& assets,
                  resource::ResourceRegistry& resources, std::optional<Error>& unresolvedMesh)
    -> std::optional<std::reference_wrapper<const resource::MeshResource>> {
    if (meshRenderer.meshRef.IsNull()) {
        return std::nullopt;
    }

    auto typeHash = assets.GetRegisteredTypeHash(meshRenderer.meshRef.assetId);
    if (typeHash.IsErr()) {
        RecordUnresolved(unresolvedMesh, std::move(typeHash).TakeError().WithContext(
                                             "Viewport pick skipped an unresolved mesh asset"));
        return std::nullopt;
    }
    if (typeHash.Unwrap() != resource::ResourceTraits<resource::MeshResource>::GetTypeHash()) {
        RecordUnresolved(unresolvedMesh,
                         Error(ErrorCode::ResourceTypeMismatch,
                               "Viewport pick skipped a mesh renderer whose asset is not a mesh",
                               ErrorSubsystem::Editor));
        return std::nullopt;
    }

    auto path = assets.GetPath(meshRenderer.meshRef.assetId);
    if (path.IsErr()) {
        RecordUnresolved(unresolvedMesh, std::move(path).TakeError().WithContext(
                                             "Viewport pick skipped an unresolved mesh asset"));
        return std::nullopt;
    }

    auto found = resources.FindLoaded<resource::MeshResource>(path.Unwrap());
    if (found.IsErr()) {
        RecordUnresolved(unresolvedMesh, std::move(found).TakeError().WithContext(
                                             "Viewport pick skipped an unresolved mesh asset"));
        return std::nullopt;
    }

    auto mesh = resources.Get<resource::MeshResource>(found.Unwrap());
    if (mesh.IsErr()) {
        RecordUnresolved(unresolvedMesh, std::move(mesh).TakeError().WithContext(
                                             "Viewport pick skipped an unresolved mesh asset"));
        return std::nullopt;
    }
    return std::cref(mesh.Unwrap().get());
}

} // namespace

auto ResolveEditorViewportLmbOwner(const EditorViewportLmbFacts& facts) noexcept
    -> EditorViewportLmbOwner {
    if (!facts.interactionEnabled) {
        return EditorViewportLmbOwner::None;
    }
    if (facts.gizmoUsing) {
        return EditorViewportLmbOwner::Gizmo;
    }
    if (facts.chromeClaimed && facts.primaryPointerPressed) {
        return EditorViewportLmbOwner::Chrome;
    }
    if (facts.gizmoHovered) {
        return EditorViewportLmbOwner::Gizmo;
    }
    if (facts.navigationCaptured) {
        return EditorViewportLmbOwner::Navigation;
    }
    if (!facts.primaryPointerPressed || !facts.pointerInImage) {
        return EditorViewportLmbOwner::None;
    }
    if (facts.createToolActive) {
        return EditorViewportLmbOwner::Create;
    }
    if (facts.pickToolActive && facts.scenePreviewAvailable) {
        return EditorViewportLmbOwner::Picker;
    }
    return EditorViewportLmbOwner::None;
}

auto EditorViewportToolPicksOnClick(std::string_view toolName) noexcept -> bool {
    return toolName == "select" || toolName == "translate" || toolName == "rotate" ||
           toolName == "scale";
}

auto EditorViewportToolPlacesOnClick(std::string_view toolName) noexcept -> bool {
    return toolName == "create";
}

auto EditorViewportPicker::Pick(const EditorViewportPickRequest& request, scene::SceneWorld& world,
                                resource::AssetRegistry& assets,
                                resource::ResourceRegistry& resources)
    -> Result<EditorViewportPickResult> {
    const float width = request.imageRect.Width();
    const float height = request.imageRect.Height();
    if (!std::isfinite(width) || !std::isfinite(height) || width <= 0.0F || height <= 0.0F ||
        !math::IsFinite(request.inverseViewProjection)) {
        return Result<EditorViewportPickResult>::Err(
            ErrorCode::InvalidData,
            "Viewport pick requires a finite image rect and inverse view-projection",
            ErrorSubsystem::Editor);
    }
    if (!ContainsImagePoint(request.imageRect, request.pointerScreen)) {
        return Result<EditorViewportPickResult>::Ok({});
    }

    const float localX = request.pointerScreen.x - request.imageRect.min.x;
    const float localY = request.pointerScreen.y - request.imageRect.min.y;
    DUCT_TRY_ASSIGN(
        const auto ray,
        math::TryBuildPickingRay(localX, localY, request.inverseViewProjection, width, height));

    EditorViewportPickResult result{};
    float bestDistance = std::numeric_limits<float>::infinity();
    std::optional<EditorViewportPickHit> best{};

    world.GetWorld().ForEachEntityWith<scene::MeshRenderer, scene::LocalToWorld>(
        [&](ecs::EntityHandle entity, const scene::MeshRenderer& meshRenderer,
            const scene::LocalToWorld& localToWorld) {
            const auto sceneId = world.GetSceneId(entity);
            if (!sceneId.has_value() || sceneId->IsNull()) {
                return;
            }
            if (!meshRenderer.visible) {
                return;
            }
            if (!math::IsFinite(localToWorld.matrix)) {
                return;
            }

            const auto mesh =
                ResolveLoadedMesh(meshRenderer, assets, resources, result.unresolvedMesh);
            if (!mesh.has_value()) {
                return;
            }

            const math::AABB worldBounds =
                math::TransformAABB(localToWorld.matrix, mesh->get().GetBoundingBox());
            float aabbTMin = 0.0F;
            float aabbTMax = 0.0F;
            if (!math::IntersectRayAABB(ray, worldBounds, aabbTMin, aabbTMax)) {
                return;
            }

            auto inverseWorld = localToWorld.matrix.TryInverse();
            if (inverseWorld.IsErr()) {
                return;
            }
            const math::float4x4 localFromWorld = std::move(inverseWorld).Unwrap();
            const math::Ray localRay{
                .origin = TransformPoint(localFromWorld, ray.origin),
                .direction = TransformVector(localFromWorld, ray.direction),
            };

            const auto vertices = mesh->get().GetVertices();
            const auto indices = mesh->get().GetIndices();
            if (vertices.empty() || indices.size() < 3) {
                return;
            }

            for (std::size_t index = 0; index + 2 < indices.size(); index += 3) {
                const std::uint32_t i0 = indices[index];
                const std::uint32_t i1 = indices[index + 1];
                const std::uint32_t i2 = indices[index + 2];
                if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size()) {
                    continue;
                }

                const math::Triangle triangle{
                    .v0 = vertices[i0].position,
                    .v1 = vertices[i1].position,
                    .v2 = vertices[i2].position,
                };
                float t = 0.0F;
                float u = 0.0F;
                float v = 0.0F;
                if (!math::IntersectRayTriangle(localRay, triangle, t, u, v)) {
                    continue;
                }

                const math::float3 localHit = localRay.origin + localRay.direction * t;
                const math::float3 worldHit = TransformPoint(localToWorld.matrix, localHit);
                const math::float3 offset = worldHit - ray.origin;
                const float alongRay = math::Dot(offset, ray.direction);
                if (alongRay < 0.0F || !std::isfinite(alongRay)) {
                    continue;
                }
                const float worldDistance = math::Length(offset);
                if (!std::isfinite(worldDistance)) {
                    continue;
                }

                if (!best.has_value() ||
                    IsCloserWinner(worldDistance, *sceneId, bestDistance, best->entityId)) {
                    bestDistance = worldDistance;
                    best = EditorViewportPickHit{
                        .entityId = *sceneId,
                        .worldPosition = worldHit,
                        .worldDistance = worldDistance,
                    };
                }
            }
        });

    result.hit = std::move(best);
    return Result<EditorViewportPickResult>::Ok(std::move(result));
}

} // namespace duct::editor
