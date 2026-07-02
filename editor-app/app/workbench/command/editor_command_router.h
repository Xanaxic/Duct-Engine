#pragma once

#include "engine/core/error/result.h"

#include <string_view>

namespace duct::editor_framework {
class EditorCommandRegistry;
class EditorLayoutManager;
class EditorMenuRegistry;
struct EditContext;
struct EditorServices;
} // namespace duct::editor_framework

namespace duct::editor {

class EditorDocumentController;
class EditorToolManager;

struct EditorCommandRouterDesc {
    editor_framework::EditorCommandRegistry* commands = nullptr;
    editor_framework::EditorMenuRegistry* menus = nullptr;
    editor_framework::EditContext* editContext = nullptr;
    EditorDocumentController* documents = nullptr;
    editor_framework::EditorLayoutManager* layout = nullptr;
    EditorToolManager* tools = nullptr;
};

class EditorCommandRouter {
  public:
    [[nodiscard]] auto Initialize(EditorCommandRouterDesc desc) -> Result<void>;

    [[nodiscard]] auto RegisterBuiltinCommandsAndMenus() -> Result<void>;

    [[nodiscard]] auto ExecuteByName(std::string_view stableName,
                                     editor_framework::EditorServices& services)
        -> Result<void>;

  private:
    [[nodiscard]] auto Validate() const -> Result<void>;
    [[nodiscard]] auto UndoSceneEdit() -> Result<void>;
    [[nodiscard]] auto RedoSceneEdit() -> Result<void>;

    EditorCommandRouterDesc desc_{};
};

} // namespace duct::editor
