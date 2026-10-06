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

    [[nodiscard]] auto Model() const noexcept -> hierarchy::Model;
    [[nodiscard]] auto InspectorModel() const noexcept -> inspector::Model;
    [[nodiscard]] auto Apply(std::span<const hierarchy::Intent> intents) -> Result<void>;
    [[nodiscard]] auto ApplyInspector(std::span<const inspector::Intent> intents) -> Result<void>;

  private:
    [[nodiscard]] auto ApplyOne(const hierarchy::Intent& intent) -> Result<void>;
    [[nodiscard]] auto ApplyInspectorOne(const inspector::Intent& intent) -> Result<void>;

    UiKey primaryRow_{};
    std::vector<hierarchy::RowModel> rows_;
    std::vector<inspector::SectionModel> inspectorSections_;
    std::string filter_;
    float scrollOffset_ = 0.0F;
    float inspectorScrollOffset_ = 0.0F;
};

} // namespace duct::editor
