#include "engine/ui/editor_documents/set_transform_command.h"

#include "engine/core/error/error_code.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_framework/editor_document_types.h"

namespace duct::editor_documents {

SetTransformCommand::SetTransformCommand(core::SceneEntityId entityId,
                                         scene::Transform before,
                                         scene::Transform after)
    : entityId_(entityId), before_(before), after_(after) {}

auto SetTransformCommand::WriteTransform(editor_framework::IEditorCommandContext& ctx,
                                         const scene::Transform& transform) -> Result<void> {
    // Explicit downcast — type mismatch is an error, not a silent fallback.
    if (ctx.DocumentType() != editor_framework::EditorDocumentType::Scene) {
        return Result<void>::Err(
            ErrorCode::ComponentTypeMismatch,
            "SetTransformCommand: expected SceneCommandContext but received a "
            "non-Scene command context (DocumentType=" +
                std::to_string(static_cast<int>(ctx.DocumentType())) + ")");
    }

    auto& sceneCtx = static_cast<SceneCommandContext&>(ctx);
    scene::SceneWorld& world = sceneCtx.World();

    // Resolve EntityHandle from persistent SceneEntityId.
    auto handleOpt = world.FindBySceneId(entityId_);
    if (!handleOpt.has_value()) {
        return Result<void>::Err(
            ErrorCode::EntityNotFound,
            "SetTransformCommand: entity with SceneEntityId not found in SceneWorld — "
            "the entity may have been destroyed after this command was created");
    }

    // SetTransform marks the entity dirty so ComputeWorldTransforms runs next frame.
    auto setResult = world.SetTransform(*handleOpt, transform);
    if (setResult.IsErr()) {
        return Result<void>::Err(setResult.GetError(),
                                 "SetTransformCommand: SetTransform failed: " +
                                     std::string(setResult.GetMessage()));
    }

    return Result<void>::Ok();
}

auto SetTransformCommand::Apply(editor_framework::IEditorCommandContext& ctx) -> Result<void> {
    return WriteTransform(ctx, after_);
}

auto SetTransformCommand::Revert(editor_framework::IEditorCommandContext& ctx) -> Result<void> {
    return WriteTransform(ctx, before_);
}

auto SetTransformCommand::Label() const -> std::string_view {
    return "Set Transform";
}

} // namespace duct::editor_documents
