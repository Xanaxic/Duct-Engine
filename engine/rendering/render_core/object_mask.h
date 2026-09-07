#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/rendering/render_core/render_graph_semantics.h"
#include "engine/rendering/render_core/render_output_surface.h"

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace duct::render {

struct ObjectMaskRequest {
    std::vector<core::SceneEntityId> selectedSceneEntityIds;
};

struct ObjectMaskBindings {
    RenderGraphBindingIdentity identity{};
    RenderDepthGraphBinding selectionDepth{};
    RenderGraphTextureBinding selectionClass{};
    RenderExtent2D extent{};
    bool valid = false;
};

struct ObjectMaskFrameDiagnostics {
    std::size_t requestedEntityCount = 0;
    std::size_t preparedGeometryCount = 0;
    std::size_t selectedOpaqueStaticMeshCount = 0;
    std::size_t skippedUnsupportedCount = 0;
};

[[nodiscard]] inline auto IsEmpty(const ObjectMaskRequest& request) noexcept -> bool {
    return request.selectedSceneEntityIds.empty();
}

[[nodiscard]] auto RequireObjectMaskBindings(const std::optional<ObjectMaskBindings>& bindings,
                                             const RenderGraphBindingIdentity& expectedIdentity,
                                             std::string_view semanticName)
    -> Result<ObjectMaskBindings>;

} // namespace duct::render
