#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_command_registry.h"

#include <optional>
#include <string_view>

namespace duct::editor_framework {
struct EditContext;
struct EditorServices;
} // namespace duct::editor_framework

namespace duct::editor {

class EditorDocumentController;
class EditorSceneEditCoordinator;
class EditorToolManager;

struct EditorCommandRouterDesc {
    editor_framework::EditorCommandRegistry* commands = nullptr;
    editor_framework::EditContext* editContext = nullptr;
    EditorDocumentController* documents = nullptr;
    EditorToolManager* tools = nullptr;
    EditorSceneEditCoordinator* sceneEdit = nullptr;
};

class EditorCommandRouter {
  public:
    [[nodiscard]] auto Initialize(EditorCommandRouterDesc desc) -> Result<void>;

    [[nodiscard]] auto RegisterBuiltinCommands() -> Result<void>;

    [[nodiscard]] auto ResolveDefaultCommand(std::string_view actionName) const
        -> Result<std::optional<editor_framework::EditorCommandId>>;

    [[nodiscard]] auto Execute(editor_framework::EditorCommandId command,
                               editor_framework::EditorServices& services) -> Result<void>;

    [[nodiscard]] auto ExecuteByName(std::string_view stableName,
                                     editor_framework::EditorServices& services) -> Result<void>;

  private:
    [[nodiscard]] auto Validate() const -> Result<void>;
    [[nodiscard]] auto CanDeleteSceneEdit() const noexcept -> bool;
    [[nodiscard]] auto DeleteSceneEdit() -> Result<void>;
    [[nodiscard]] auto UndoSceneEdit() -> Result<void>;
    [[nodiscard]] auto RedoSceneEdit() -> Result<void>;

    EditorCommandRouterDesc desc_{};
};

} // namespace duct::editor
