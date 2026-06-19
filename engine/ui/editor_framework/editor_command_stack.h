#pragma once

#include "engine/ui/editor_framework/editor_command.h"

#include <memory>
#include <optional>
#include <vector>

namespace duct::editor_framework {

class EditorCommandStack {
  public:
    auto Execute(std::unique_ptr<IEditorCommand> command, scene::SceneWorld& sceneWorld)
        -> Result<void>;
    auto Undo(scene::SceneWorld& sceneWorld) -> Result<void>;
    auto Redo(scene::SceneWorld& sceneWorld) -> Result<void>;

    [[nodiscard]] auto CanUndo() const noexcept -> bool;
    [[nodiscard]] auto CanRedo() const noexcept -> bool;
    void MarkSavePoint();
    [[nodiscard]] auto IsDirty() const noexcept -> bool;

  private:
    std::vector<std::unique_ptr<IEditorCommand>> commands_{};
    std::size_t cursor_ = 0;
    std::optional<std::size_t> savePoint_ = std::size_t{0};
};

} // namespace duct::editor_framework
