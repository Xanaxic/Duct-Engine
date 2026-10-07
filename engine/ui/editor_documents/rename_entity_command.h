#pragma once

#include "engine/core/identity/scene_entity_id.h"
#include "engine/ui/editor_framework/editor_command.h"

#include <string>

namespace duct::editor_documents {

class RenameEntityCommand final : public editor_framework::ICommand {
  public:
    RenameEntityCommand(core::SceneEntityId entityId, std::string before, std::string after);
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

  private:
    [[nodiscard]] auto WriteName(editor_framework::ICommandContext& ctx, const std::string& name)
        -> Result<void>;
    core::SceneEntityId entityId_{};
    std::string before_;
    std::string after_;
};

} // namespace duct::editor_documents
