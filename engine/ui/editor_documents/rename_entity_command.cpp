#include "engine/ui/editor_documents/rename_entity_command.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_support_internal.h"

#include <utility>

namespace duct::editor_documents {

RenameEntityCommand::RenameEntityCommand(core::SceneEntityId entityId, std::string before,
                                         std::string after)
    : entityId_(entityId), before_(std::move(before)), after_(std::move(after)) {}

auto RenameEntityCommand::WriteName(editor_framework::ICommandContext& ctx, const std::string& name)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto* world, detail::ResolveSceneWorld(ctx, "RenameEntityCommand"));
    const auto entity = world->FindBySceneId(entityId_);
    if (!entity) {
        return Result<void>::Err(ErrorCode::EntityNotFound, "Rename target no longer exists",
                                 ErrorSubsystem::Editor);
    }
    return world->SetName(*entity, name);
}

auto RenameEntityCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    return WriteName(ctx, after_);
}

auto RenameEntityCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    return WriteName(ctx, before_);
}

auto RenameEntityCommand::Label() const -> std::string_view {
    return "Rename Entity";
}

} // namespace duct::editor_documents
