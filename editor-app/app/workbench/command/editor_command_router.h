#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_command_registry.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace duct::editor_framework {
struct EditContext;
struct Services;
} // namespace duct::editor_framework

namespace duct::resource {
class AssetRegistry;
class Registry;
} // namespace duct::resource

namespace duct::scene {
class World;
}

namespace duct::editor {

enum class PlayMode : std::uint8_t;

class DocumentController;
class DomainSession;
class SceneEditCoordinator;
class ToolManager;
class ViewportController;

struct CommandRouterDesc {
    editor_framework::CommandRegistry* commands = nullptr;
    editor_framework::EditContext* editContext = nullptr;
    DocumentController* documents = nullptr;
    ToolManager* tools = nullptr;
    SceneEditCoordinator* sceneEdit = nullptr;
    // Borrowed from the domain session; optional in hosts without a scene viewport.
    ViewportController* viewport = nullptr;
    resource::AssetRegistry* assets = nullptr;
    resource::Registry* resources = nullptr;
    const bool* navigationCaptured = nullptr;
    // Mode belongs to DomainSession. Other hosts without Play leave this borrow empty.
    const PlayMode* playMode = nullptr;
    const std::optional<PlayMode>* pendingPlayMode = nullptr;
    const scene::World* const* frameWorld = nullptr;
    DomainSession* lighting = nullptr;
};

class CommandRouter {
  public:
    [[nodiscard]] auto Initialize(CommandRouterDesc desc) -> Result<void>;

    [[nodiscard]] auto RegisterBuiltinCommands() -> Result<void>;

    [[nodiscard]] auto CanExecute() const -> editor_framework::CommandAvailability;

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
    [[nodiscard]] auto CanFrameScene(bool selectedOnly) const
        -> editor_framework::CommandAvailability;
    [[nodiscard]] auto FrameScene(bool selectedOnly) -> Result<void>;

    CommandRouterDesc desc_{};
};

} // namespace duct::editor
