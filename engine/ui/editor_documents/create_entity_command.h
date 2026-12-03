#pragma once

#include "engine/core/identity/scene_entity_id.h"
#include "engine/scene/components/transform.h"
#include "engine/ui/editor_framework/editor_command.h"

#include <optional>
#include <string>

namespace duct::editor_documents {

enum class LocalLightKind { Point, Spot, Rectangle };
inline constexpr float kDefaultLocalLightCandela = 2.0F;

/// Creates one scene entity through SceneWorld using an identity allocated when
/// the command is constructed. Apply and redo consume the same persistent id;
/// runtime EntityHandle values never enter command history. Create Empty and
/// Create Empty Child use this command through the scene edit coordinator.
class CreateEntityCommand final : public editor_framework::ICommand {
  public:
    explicit CreateEntityCommand(std::optional<core::SceneEntityId> parentId = std::nullopt,
                                 std::string initialName = {});

    [[nodiscard]] auto EntityId() const noexcept -> core::SceneEntityId { return entityId_; }

    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

  private:
    core::SceneEntityId entityId_{};
    std::optional<core::SceneEntityId> parentId_{};
    std::string initialName_{};
};

/// Creates a directional light with the component defaults and one persistent identity.
/// Shadow editing then uses the same Inspector/property commands as loaded scene entities.
class CreateDirectionalLightCommand final : public editor_framework::ICommand {
  public:
    explicit CreateDirectionalLightCommand(math::float3 position = {});

    [[nodiscard]] auto EntityId() const noexcept -> core::SceneEntityId { return entityId_; }

    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

  private:
    core::SceneEntityId entityId_{};
    scene::Transform transform_{};
};

class CreateLocalLightCommand final : public editor_framework::ICommand {
  public:
    CreateLocalLightCommand(LocalLightKind kind, scene::Transform transform);

    [[nodiscard]] auto EntityId() const noexcept -> core::SceneEntityId { return entityId_; }
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

  private:
    core::SceneEntityId entityId_;
    LocalLightKind kind_;
    scene::Transform transform_;
    std::string initialName_;
};

// Creates a root probe at the origin with a 10m world-axis box.
class CreateReflectionProbeCommand final : public editor_framework::ICommand {
  public:
    CreateReflectionProbeCommand();

    [[nodiscard]] auto EntityId() const noexcept -> core::SceneEntityId { return entityId_; }

    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

  private:
    core::SceneEntityId entityId_{};
    scene::Transform transform_{};
    std::string initialName_;
};

class CreateIrradianceVolumeCommand final : public editor_framework::ICommand {
  public:
    CreateIrradianceVolumeCommand();
    [[nodiscard]] auto EntityId() const noexcept -> core::SceneEntityId { return entityId_; }
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

  private:
    core::SceneEntityId entityId_{};
    std::string initialName_;
};

class CreateEnvironmentCommand final : public editor_framework::ICommand {
  public:
    CreateEnvironmentCommand();
    [[nodiscard]] auto EntityId() const noexcept -> core::SceneEntityId { return entityId_; }
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

  private:
    core::SceneEntityId entityId_;
};

class CreateOceanCommand final : public editor_framework::ICommand {
  public:
    CreateOceanCommand();
    [[nodiscard]] auto EntityId() const noexcept -> core::SceneEntityId { return entityId_; }
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

  private:
    core::SceneEntityId entityId_;
};

} // namespace duct::editor_documents
