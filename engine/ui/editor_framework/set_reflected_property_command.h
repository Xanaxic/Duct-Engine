#pragma once

#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/component_editor_registry.h"
#include "engine/ui/editor_framework/editor_command.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace duct::editor_framework {

class SetReflectedPropertyCommand final : public IEditorCommand {
  public:
    [[nodiscard]] static auto Create(scene::SceneWorld& sceneWorld,
                                     const ecs::ComponentEditorRegistry& editors,
                                     core::SceneEntityId sceneId,
                                     std::uint64_t componentTypeHash,
                                     core::PropertyInfo property, const void* newValue)
        -> Result<std::unique_ptr<SetReflectedPropertyCommand>>;

    auto Apply(scene::SceneWorld& sceneWorld) -> Result<void> override;
    auto Revert(scene::SceneWorld& sceneWorld) -> Result<void> override;
    auto MergeWith(const IEditorCommand& other) -> bool override;
    [[nodiscard]] auto Label() const -> std::string_view override;

  private:
    SetReflectedPropertyCommand(const ecs::ComponentEditorRegistry& editors,
                                core::SceneEntityId sceneId, std::uint64_t componentTypeHash,
                                core::PropertyInfo property, std::vector<std::byte> oldValue,
                                std::vector<std::byte> newValue);

    const ecs::ComponentEditorRegistry* editors_ = nullptr;
    // Undo/redo commands outlive the UI frame that created them, so persistent
    // SceneEntityId is the command identity; runtime handles are resolved late.
    core::SceneEntityId sceneId_{};
    std::uint64_t componentTypeHash_ = 0;
    core::PropertyInfo property_{};
    std::vector<std::byte> oldValue_{};
    std::vector<std::byte> newValue_{};
};

} // namespace duct::editor_framework
