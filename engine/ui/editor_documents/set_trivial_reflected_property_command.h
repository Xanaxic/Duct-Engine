#pragma once

#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/component_editor_registry.h"
#include "engine/ui/editor_framework/editor_command.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <variant>

namespace duct::scene {
class World;
} // namespace duct::scene

namespace duct::editor_documents {

/// Command that writes a trivial (Bool/Int32/Float32/Float3/Quat/AssetId/Enum) reflected
/// property value, capturing the old value at creation time so undo can restore
/// it.
///
/// Apply/Revert receive an ICommandContext and require a SceneCommandContext
/// to access the live SceneWorld.
class SetTrivialReflectedPropertyCommand final : public editor_framework::ICommand {
  private:
    struct ConstructionToken {};

  public:
    struct PropertyValue {
        core::PropertyType type = core::PropertyType::Unknown;
        std::size_t enumSize = 0;
        std::variant<std::monostate, bool, std::int32_t, float, duct::math::float3,
                     duct::math::Quat, core::AssetId, std::uint64_t>
            value{};
        bool operator==(const PropertyValue&) const = default;
    };

    SetTrivialReflectedPropertyCommand(ConstructionToken,
                                       const ecs::ComponentEditorRegistry& editors,
                                       core::SceneEntityId sceneId, std::uint64_t componentTypeHash,
                                       core::PropertyInfo property, PropertyValue oldValue,
                                       PropertyValue newValue);

    [[nodiscard]] static auto Create(scene::World& sceneWorld,
                                     const ecs::ComponentEditorRegistry& editors,
                                     core::SceneEntityId sceneId, std::uint64_t componentTypeHash,
                                     core::PropertyInfo property, const void* newValue)
        -> Result<std::unique_ptr<SetTrivialReflectedPropertyCommand>>;

    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto MergeWith(const editor_framework::ICommand& other) -> bool override;
    [[nodiscard]] auto Label() const -> std::string_view override;
    [[nodiscard]] auto WritesDistinctValue() const noexcept -> bool;

  private:
    const ecs::ComponentEditorRegistry* editors_ = nullptr;
    // Undo/redo commands outlive the UI frame that created them, so persistent
    // SceneEntityId is the command identity; runtime handles are resolved late.
    core::SceneEntityId sceneId_{};
    std::uint64_t componentTypeHash_ = 0;
    core::PropertyInfo property_{};
    PropertyValue oldValue_{};
    PropertyValue newValue_{};
};

} // namespace duct::editor_documents
