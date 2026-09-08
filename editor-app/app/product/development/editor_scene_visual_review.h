#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_inspector_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"

#include <string>
#include <vector>

namespace duct::editor {

// App-private deterministic Hierarchy and Inspector state used only by the explicit Scene
// visual-review launch mode. It is not backed by SceneWorld, is never persisted, and must not be
// used by the normal Editor product path.
class SceneVisualReview final {
  public:
    [[nodiscard]] static auto Create() -> Result<SceneVisualReview>;

    [[nodiscard]] auto Model() const noexcept -> SceneHierarchyModel;
    [[nodiscard]] auto InspectorModel() const noexcept -> ::duct::editor::InspectorModel;
    [[nodiscard]] auto Apply(std::span<const SceneHierarchyIntent> intents) -> Result<void>;
    [[nodiscard]] auto ApplyInspector(std::span<const InspectorIntent> intents)
        -> Result<void>;

  private:
    [[nodiscard]] auto ApplyOne(const SceneHierarchyIntent& intent) -> Result<void>;
    [[nodiscard]] auto ApplyInspectorOne(const InspectorIntent& intent) -> Result<void>;

    std::vector<SceneHierarchyRowModel> rows_;
    std::vector<InspectorSectionModel> inspectorSections_;
    std::string filter_;
    float scrollOffset_ = 0.0F;
    float inspectorScrollOffset_ = 0.0F;
};

} // namespace duct::editor
