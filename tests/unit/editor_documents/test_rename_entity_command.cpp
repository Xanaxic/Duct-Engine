#include "engine/ecs/world.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/rename_entity_command.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"

#include <gtest/gtest.h>

#include <memory>

namespace {
TEST(RenameEntityCommand, ExecuteUndoRedoRestoresUnnamedEntity) {
    duct::ecs::World ecs;
    duct::scene::World world{ecs};
    const auto created = world.CreateEntity();
    ASSERT_TRUE(created.IsOk());
    const auto entity = created.Unwrap();
    const auto id = *world.GetSceneId(entity);
    duct::editor_documents::SceneCommandContext context{world};
    duct::editor_framework::CommandStack stack;
    ASSERT_TRUE(
        stack
            .Execute(std::make_unique<duct::editor_documents::RenameEntityCommand>(id, "", "Lamp"),
                     context)
            .IsOk());
    EXPECT_EQ(world.GetName(entity), "Lamp");
    ASSERT_TRUE(stack.Undo(context).IsOk());
    EXPECT_EQ(world.GetName(entity), "");
    ASSERT_TRUE(stack.Redo(context).IsOk());
    EXPECT_EQ(world.GetName(entity), "Lamp");
}
} // namespace
