#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_inspector_surface.h"

#include <functional>
#include <span>

namespace duct::editor_framework {
class ReflectionContext;
} // namespace duct::editor_framework

namespace duct::editor {

class InspectorIntentDispatcher;
class DomainSession;
class InspectorProjection;
class SceneEditCoordinator;
class SceneVisualReview;
struct InspectorUiState;

struct InspectorIntentRouteDesc {
    SceneVisualReview* visualReview = nullptr;
    InspectorIntentDispatcher* dispatcher = nullptr;
    InspectorUiState* state = nullptr;
    const InspectorProjection* projection = nullptr;
    SceneEditCoordinator* sceneEdit = nullptr;
    std::span<const inspector::Intent> intents{};
    const inspector::OwnerObservation* owner = nullptr;
    std::span<const inspector::Intent> quickIntents{};
    const inspector::OwnerObservation* quickOwner = nullptr;
    const editor_framework::ReflectionContext* reflection = nullptr;
    DomainSession* domain = nullptr;
    std::function<Result<void>(core::AssetId)> locateAsset{};
};

[[nodiscard]] auto RouteInspectorIntents(const InspectorIntentRouteDesc& desc) -> Result<void>;

} // namespace duct::editor
