#include "editor-app/app/workbench/viewport/editor_viewport_picker.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/intersections.h"
#include "engine/core/math/picking.h"
#include "engine/core/math/projection.h"
#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_visibility.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_documents/scene_entity_selection.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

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

[[nodiscard]] auto ResolveLoadedMesh(const scene::MeshRenderer& meshRenderer,
                                     resource::AssetRegistry& assets, resource::Registry& resources,
                                     std::optional<Error>& unresolvedMesh)
    -> std::optional<std::reference_wrapper<const resource::MeshResource>> {
    if (meshRenderer.meshRef.IsNull()) {
        return std::nullopt;
    }

    const auto recordMissingOrError = [&](Error error) {
        if (scene_renderer::IsOptionalResourceMissing(error.Code())) {
            return;
        }
        RecordUnresolved(unresolvedMesh,
                         std::move(error).WithContext("Viewport skipped an unresolved mesh asset"));
    };

    auto handle = scene_renderer::FindLoadedResourceRef(meshRenderer.meshRef, assets, resources);
    if (handle.IsErr()) {
        recordMissingOrError(std::move(handle).TakeError());
        return std::nullopt;
    }

    auto mesh = resources.Get<resource::MeshResource>(handle.Unwrap());
    if (mesh.IsErr()) {
        recordMissingOrError(std::move(mesh).TakeError());
        return std::nullopt;
    }
    return std::cref(mesh.Unwrap().get());
}

} // namespace

auto FrameCameraBounds(const math::AABB& bounds, math::float3 forward, float horizontalFov,
                       float verticalFov, float minimumRadius) -> BoundsFraming {
    const float radius = std::max(math::Length(math::Extents(bounds)), minimumRadius);
    const float distance = radius / std::sin(std::min(horizontalFov, verticalFov) * 0.5F);
    return {.position = math::Center(bounds) - forward * distance,
            .radius = radius,
            .distance = distance};
}

auto FrameViewportScene(ViewportController& viewport, const scene::World& world,
                        resource::AssetRegistry& assets, resource::Registry& resources,
                        ViewportFrameScope scope, std::span<const core::SceneEntityId> selected)
    -> Result<void> {
    auto cameraView = viewport.BuildActiveCameraView();
    if (cameraView.IsErr()) {
        return Result<void>::Err(std::move(cameraView).TakeError());
    }
    std::vector<ecs::EntityHandle> entities;
    if (scope == ViewportFrameScope::All) {
        world.GetWorld().ForEachEntityWith<scene::SceneId>(
            [&](ecs::EntityHandle entity, const scene::SceneId&) { entities.push_back(entity); });
    } else {
        DUCT_TRY_ASSIGN(const auto roots, editor_documents::FilterSelectedRoots(world, selected));
        for (const auto id : roots) {
            entities.push_back(*world.FindBySceneId(id));
        }
    }
    std::optional<math::AABB> bounds;
    while (!entities.empty()) {
        const auto entity = entities.back();
        entities.pop_back();
        if (scope == ViewportFrameScope::Selected) {
            const auto children = world.GetChildren(entity);
            entities.insert(entities.end(), children.begin(), children.end());
        }
        const auto id = world.GetSceneId(entity);
        if (!id.has_value() || id->IsNull()) {
            continue;
        }
        const auto* transform = world.GetWorld().TryGetComponent<scene::LocalToWorld>(entity);
        if (transform == nullptr) {
            return Result<void>::Err(ErrorCode::ComponentTypeNotFound,
                                     "Frame target has no world transform", ErrorSubsystem::Editor);
        }
        const math::float3 position{transform->matrix.m[3][0], transform->matrix.m[3][1],
                                    transform->matrix.m[3][2]};
        math::AABB entityBounds{position, position};
        if (const auto* renderer = world.GetWorld().TryGetComponent<scene::MeshRenderer>(entity)) {
            std::optional<Error> unresolvedMesh;
            const auto mesh = ResolveLoadedMesh(*renderer, assets, resources, unresolvedMesh);
            if (unresolvedMesh.has_value()) {
                return Result<void>::Err(std::move(*unresolvedMesh));
            }
            if (mesh.has_value()) {
                entityBounds = math::TransformAABB(transform->matrix, mesh->get().GetBoundingBox());
            }
        }
        bounds = bounds.has_value() ? math::Union(*bounds, entityBounds) : entityBounds;
    }
    if (!bounds.has_value()) {
        return Result<void>::Ok();
    }

    const auto& camera = viewport.ActiveCamera();
    const auto& size = *viewport.ActiveCameraSize();
    const float aspectRatio = static_cast<float>(size.width) / static_cast<float>(size.height);
    const float verticalFov = VerticalFovFromHorizontal(camera.horizontalFovRadians, aspectRatio);
    // Bounds and distance are in metres; 1.0F is the minimum radius.
    const auto fitting = FrameCameraBounds(*bounds, BuildViewportCameraAxes(camera).forward,
                                           camera.horizontalFovRadians, verticalFov, 1.0F);
    const float radius = fitting.radius;
    const float distance = fitting.distance;
    const auto position = fitting.position;
    if (!math::IsFinite(position)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Frame target produced a non-finite camera position",
                                 ErrorSubsystem::Editor);
    }
    auto framed = camera;
    framed.position = position;
    framed.focusDistance = std::max(distance, kMinimumViewportFocusDistance);
    if (camera.projection != ViewportProjection::Perspective) {
        const float height = 2.0F * radius / std::min(aspectRatio, 1.0F);
        framed.orthographicHeight = height;
    }
    return viewport.SetCamera(viewport.DisplayActiveSlot(), framed);
}

auto ResolveViewportLmbOwner(const ViewportLmbFacts& facts) noexcept -> ViewportLmbOwner {
    if (!facts.interactionEnabled) {
        return ViewportLmbOwner::None;
    }
    if (facts.gizmoUsing) {
        return ViewportLmbOwner::Gizmo;
    }
    if (facts.chromeClaimed && facts.primaryPointerPressed) {
        return ViewportLmbOwner::Chrome;
    }
    if (facts.gizmoHovered) {
        return ViewportLmbOwner::Gizmo;
    }
    if (facts.navigationCaptured) {
        return ViewportLmbOwner::Navigation;
    }
    if (!facts.primaryPointerPressed || !facts.pointerInImage) {
        return ViewportLmbOwner::None;
    }
    if (facts.createToolActive) {
        return ViewportLmbOwner::Create;
    }
    if (facts.pickToolActive && facts.scenePreviewAvailable) {
        return ViewportLmbOwner::Picker;
    }
    return ViewportLmbOwner::None;
}

auto ViewportToolPicksOnClick(std::string_view toolName) noexcept -> bool {
    return toolName == "select" || toolName == "translate" || toolName == "rotate" ||
           toolName == "scale";
}

auto ViewportToolPlacesOnClick(std::string_view toolName) noexcept -> bool {
    return toolName == "create";
}

auto ViewportToolDrawsGizmo(std::string_view toolName) noexcept -> bool {
    return toolName == "translate" || toolName == "rotate" || toolName == "scale";
}

auto ProjectViewportLightIcons(
    const scene::World& world, const math::float4x4& viewProjection, dgui::Rect imageRect,
    float iconScale, const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>* hidden,
    const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>* locked)
    -> std::vector<ViewportLightIcon> {
    std::vector<ViewportLightIcon> icons;
    world.GetWorld().ForEachEntityWith<const scene::DirectionalLight, const scene::LocalToWorld>(
        [&](ecs::EntityHandle entity, const scene::DirectionalLight& light,
            const scene::LocalToWorld& transform) {
            const auto id = world.GetSceneId(entity);
            if (!id || (hidden && hidden->contains(*id)))
                return;
            const auto position = TransformPoint(transform.matrix, {});
            const auto clip = viewProjection * math::float4{position.x, position.y, position.z, 1};
            if (!math::IsFinite(clip) || clip.w <= math::kEpsilon || clip.z < 0 ||
                clip.z > clip.w || std::abs(clip.x) > clip.w || std::abs(clip.y) > clip.w)
                return;
            const auto screen = math::TryProjectWorldToScreen(position, viewProjection,
                                                              imageRect.Width(), imageRect.Height())
                                    .Unwrap();
            const dgui::Vec2 center{imageRect.min.x + screen.x, imageRect.min.y + screen.y};
            const float halfSize = 18 * iconScale;
            const float halfHitSize = 20 * iconScale;
            icons.push_back({.entityId = *id,
                             .worldPosition = position,
                             .emissionDirection = transform.rotation.RotateVector({0, 0, 1}),
                             .color = light.color,
                             .rect = {{center.x - halfSize, center.y - halfSize},
                                      {center.x + halfSize, center.y + halfSize}},
                             .hitRect = {{center.x - halfHitSize, center.y - halfHitSize},
                                         {center.x + halfHitSize, center.y + halfHitSize}},
                             .depth = clip.z / clip.w,
                             .selectable = !locked || !locked->contains(*id)});
        });
    std::sort(icons.begin(), icons.end(), [](const auto& a, const auto& b) {
        if (a.depth != b.depth)
            return a.depth > b.depth;
        return a.entityId.hi != b.entityId.hi ? a.entityId.hi > b.entityId.hi
                                              : a.entityId.lo > b.entityId.lo;
    });
    return icons;
}

auto HitViewportLightIcon(std::span<const ViewportLightIcon> icons, dgui::Vec2 pointer) noexcept
    -> const ViewportLightIcon* {
    for (auto it = icons.rbegin(); it != icons.rend(); ++it) {
        if (it->selectable && dgui::ContainsPoint(it->hitRect, pointer))
            return &*it;
    }
    return nullptr;
}

auto ViewportPicker::Pick(const ViewportPickRequest& request, scene::World& world,
                          resource::AssetRegistry& assets, resource::Registry& resources)
    -> Result<ViewportPickResult> {
    const float width = request.imageRect.Width();
    const float height = request.imageRect.Height();
    if (!std::isfinite(width) || !std::isfinite(height) || width <= 0.0F || height <= 0.0F ||
        !math::IsFinite(request.inverseViewProjection) ||
        (request.iconsVisible && (!std::isfinite(request.iconScale) || request.iconScale <= 0))) {
        return Result<ViewportPickResult>::Err(
            ErrorCode::InvalidData,
            "Viewport pick requires finite image geometry, inverse view-projection and icon scale",
            ErrorSubsystem::Editor);
    }
    if (!dgui::ContainsPoint(request.imageRect, request.pointerScreen)) {
        return Result<ViewportPickResult>::Ok({});
    }

    const float localX = request.pointerScreen.x - request.imageRect.min.x;
    const float localY = request.pointerScreen.y - request.imageRect.min.y;
    DUCT_TRY_ASSIGN(
        const auto ray,
        math::TryBuildPickingRay(localX, localY, request.inverseViewProjection, width, height));

    if (request.iconsVisible) {
        DUCT_TRY_ASSIGN(const auto viewProjection, request.inverseViewProjection.TryInverse());
        const auto icons =
            ProjectViewportLightIcons(world, viewProjection, request.imageRect, request.iconScale,
                                      request.hidden, request.locked);
        if (const auto* icon = HitViewportLightIcon(icons, request.pointerScreen)) {
            return Result<ViewportPickResult>::Ok(
                {.hit = ViewportPickHit{.entityId = icon->entityId,
                                        .worldPosition = icon->worldPosition,
                                        .worldDistance =
                                            math::Length(icon->worldPosition - ray.origin)}});
        }
    }

    ViewportPickResult result{};
    float bestDistance = std::numeric_limits<float>::infinity();
    std::optional<ViewportPickHit> best{};

    world.GetWorld().ForEachEntityWith<scene::MeshRenderer, scene::LocalToWorld>(
        [&](ecs::EntityHandle entity, const scene::MeshRenderer& meshRenderer,
            const scene::LocalToWorld& localToWorld) {
            const auto sceneId = world.GetSceneId(entity);
            if (!sceneId.has_value() || sceneId->IsNull()) {
                return;
            }
            if (!scene::IsMeshVisible(meshRenderer, *sceneId, request.hidden) ||
                (request.locked != nullptr && request.locked->contains(*sceneId))) {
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
                    best = ViewportPickHit{
                        .entityId = *sceneId,
                        .worldPosition = worldHit,
                        .worldDistance = worldDistance,
                    };
                }
            }
        });

    result.hit = std::move(best);
    return Result<ViewportPickResult>::Ok(std::move(result));
}

} // namespace duct::editor
