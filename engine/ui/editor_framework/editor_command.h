#pragma once

#include "engine/core/error/result.h"

#include <string_view>

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor_framework {

class IEditorCommand {
  public:
    virtual ~IEditorCommand() = default;

    virtual auto Apply(scene::SceneWorld& sceneWorld) -> Result<void> = 0;
    virtual auto Revert(scene::SceneWorld& sceneWorld) -> Result<void> = 0;
    virtual auto MergeWith(const IEditorCommand& other) -> bool {
        (void)other;
        return false;
    }
    [[nodiscard]] virtual auto Label() const -> std::string_view = 0;
};

} // namespace duct::editor_framework
