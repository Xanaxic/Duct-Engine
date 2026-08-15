#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"

#include <string>
#include <vector>

namespace duct::editor {

// App-private deterministic hierarchy state used only by the explicit Scene visual-review launch
// mode. It is not backed by SceneWorld, is never persisted, and must not be used by the normal
// Editor product path.
class EditorSceneVisualReview final {
  public:
    [[nodiscard]] static auto Create() -> Result<EditorSceneVisualReview>;

    [[nodiscard]] auto Model() const noexcept -> EditorSceneHierarchyModel;
    [[nodiscard]] auto Apply(std::span<const EditorSceneHierarchyIntent> intents) -> Result<void>;

  private:
    [[nodiscard]] auto ApplyOne(const EditorSceneHierarchyIntent& intent) -> Result<void>;

    std::vector<EditorSceneHierarchyRowModel> rows_;
    std::string filter_;
    float scrollOffset_ = 0.0F;
};

} // namespace duct::editor
