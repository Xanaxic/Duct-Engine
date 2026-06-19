#pragma once

#include "engine/ui/editor_framework/editor_command.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace duct::editor_framework {

struct EditorCommandMergeKey {
    // 0 means the command is a discrete edit and must never merge implicitly.
    // Callers that own an active drag/transaction supply a stable non-zero id.
    std::uint64_t gestureId = 0;

    [[nodiscard]] auto IsActive() const noexcept -> bool { return gestureId != 0; }
};

class EditorCommandStack {
  public:
    auto Execute(std::unique_ptr<IEditorCommand> command, scene::SceneWorld& sceneWorld)
        -> Result<void>;
    auto Execute(std::unique_ptr<IEditorCommand> command, scene::SceneWorld& sceneWorld,
                 EditorCommandMergeKey mergeKey) -> Result<void>;
    auto Undo(scene::SceneWorld& sceneWorld) -> Result<void>;
    auto Redo(scene::SceneWorld& sceneWorld) -> Result<void>;

    [[nodiscard]] auto CanUndo() const noexcept -> bool;
    [[nodiscard]] auto CanRedo() const noexcept -> bool;
    void MarkSavePoint();
    [[nodiscard]] auto IsDirty() const noexcept -> bool;

  private:
    struct Entry {
        std::unique_ptr<IEditorCommand> command{};
        EditorCommandMergeKey mergeKey{};
    };

    std::vector<Entry> commands_{};
    std::size_t cursor_ = 0;
    std::optional<std::size_t> savePoint_ = std::size_t{0};
};

} // namespace duct::editor_framework
