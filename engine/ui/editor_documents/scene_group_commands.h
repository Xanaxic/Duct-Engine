#pragma once
#include "engine/scene/scene_groups.h"
#include "engine/ui/editor_framework/editor_command.h"

#include <cstddef>
#include <span>
#include <utility>
#include <variant>

namespace duct::editor_documents {

enum class SelectionSetMemberEdit { Add, Remove };

class MoveSceneGroupCommand final : public editor_framework::ICommand {
  public:
    using Target = std::variant<scene::SceneLayerId, scene::SelectionSetId>;
    MoveSceneGroupCommand(Target target, std::size_t index) : target_(target), index_(index) {}
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override { return "Reorder Scene Group"; }

  private:
    Target target_;
    std::size_t index_;
    std::size_t before_ = 0;
};

class CreateLayerCommand final : public editor_framework::ICommand {
  public:
    explicit CreateLayerCommand(scene::SceneLayer layer) : layer_(std::move(layer)) {}
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override { return "Create Layer"; }

  private:
    scene::SceneLayer layer_;
};

class DeleteLayerCommand final : public editor_framework::ICommand {
  public:
    explicit DeleteLayerCommand(scene::SceneLayerId id) : id_(id) {}
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override { return "Delete Layer"; }

  private:
    scene::SceneLayerId id_;
    scene::SceneLayer removed_{};
    std::size_t index_ = 0;
    std::vector<core::SceneEntityId> members_;
};

class RenameLayerCommand final : public editor_framework::ICommand {
  public:
    RenameLayerCommand(scene::SceneLayerId id, std::string name)
        : id_(id), name_(std::move(name)) {}
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override { return "Rename Layer"; }

  private:
    scene::SceneLayerId id_;
    std::string name_;
    std::string before_;
};

class SetLayerColorCommand final : public editor_framework::ICommand {
  public:
    SetLayerColorCommand(scene::SceneLayerId id, std::array<std::uint8_t, 3> colorSrgb)
        : id_(id), colorSrgb_(colorSrgb) {}
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override { return "Set Layer Color"; }

  private:
    scene::SceneLayerId id_;
    std::array<std::uint8_t, 3> colorSrgb_;
    std::array<std::uint8_t, 3> before_{};
};

class SetLayerFlagsCommand final : public editor_framework::ICommand {
  public:
    SetLayerFlagsCommand(scene::SceneLayerId id, bool hidden, bool locked)
        : id_(id), hidden_(hidden), locked_(locked) {}
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override { return "Set Layer Flags"; }

  private:
    scene::SceneLayerId id_;
    bool hidden_;
    bool locked_;
    bool beforeHidden_ = false;
    bool beforeLocked_ = false;
};

class AssignEntitiesLayerCommand final : public editor_framework::ICommand {
  public:
    AssignEntitiesLayerCommand(std::span<const core::SceneEntityId> entities,
                               scene::SceneLayerId layer)
        : entities_(entities.begin(), entities.end()), layer_(layer) {}
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override {
        return "Assign Entities to Layer";
    }

  private:
    std::vector<core::SceneEntityId> entities_;
    scene::SceneLayerId layer_;
    std::vector<scene::SceneLayerId> before_;
};

class CreateSelectionSetCommand final : public editor_framework::ICommand {
  public:
    explicit CreateSelectionSetCommand(scene::SelectionSet set) : set_(std::move(set)) {}
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override { return "Create Selection Set"; }

  private:
    scene::SelectionSet set_;
};

class DeleteSelectionSetCommand final : public editor_framework::ICommand {
  public:
    explicit DeleteSelectionSetCommand(scene::SelectionSetId id) : id_(id) {}
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override { return "Delete Selection Set"; }

  private:
    scene::SelectionSetId id_;
    scene::SelectionSet removed_{};
    std::size_t index_ = 0;
};

class RenameSelectionSetCommand final : public editor_framework::ICommand {
  public:
    RenameSelectionSetCommand(scene::SelectionSetId id, std::string name)
        : id_(id), name_(std::move(name)) {}
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override { return "Rename Selection Set"; }

  private:
    scene::SelectionSetId id_;
    std::string name_;
    std::string before_;
};

class ModifySelectionSetMembersCommand final : public editor_framework::ICommand {
  public:
    ModifySelectionSetMembersCommand(scene::SelectionSetId id,
                                     std::span<const core::SceneEntityId> members,
                                     SelectionSetMemberEdit edit)
        : id_(id), members_(members.begin(), members.end()), edit_(edit) {}
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override {
        return "Modify Selection Set Members";
    }

  private:
    scene::SelectionSetId id_;
    std::vector<core::SceneEntityId> members_;
    SelectionSetMemberEdit edit_;
    std::vector<core::SceneEntityId> before_;
};

} // namespace duct::editor_documents
