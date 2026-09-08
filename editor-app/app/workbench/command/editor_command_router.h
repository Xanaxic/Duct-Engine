#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_command_registry.h"

#include <optional>
#include <string_view>

namespace duct::editor_framework {
struct EditContext;
struct Services;
} // namespace duct::editor_framework

namespace duct::editor {

class DocumentController;
class SceneEditCoordinator;
class ToolManager;

struct CommandRouterDesc {
    editor_framework::CommandRegistry* commands = nullptr;
    editor_framework::EditContext* editContext = nullptr;
    DocumentController* documents = nullptr;
    ToolManager* tools = nullptr;
    SceneEditCoordinator* sceneEdit = nullptr;
};

class CommandRouter {
  public:
    [[nodiscard]] auto Initialize(CommandRouterDesc desc) -> Result<void>;

    [[nodiscard]] auto RegisterBuiltinCommands() -> Result<void>;

    [[nodiscard]] auto ResolveDefaultCommand(std::string_view actionName) const
        -> Result<std::optional<editor_framework::CommandId>>;

    [[nodiscard]] auto Execute(editor_framework::CommandId command,
                               editor_framework::Services& services) -> Result<void>;

    [[nodiscard]] auto ExecuteByName(std::string_view stableName,
                                     editor_framework::Services& services) -> Result<void>;

  private:
    [[nodiscard]] auto Validate() const -> Result<void>;
    [[nodiscard]] auto CanDeleteSceneEdit() const noexcept -> bool;
    [[nodiscard]] auto DeleteSceneEdit() -> Result<void>;
    [[nodiscard]] auto UndoSceneEdit() -> Result<void>;
    [[nodiscard]] auto RedoSceneEdit() -> Result<void>;

    CommandRouterDesc desc_{};
};

} // namespace duct::editor
