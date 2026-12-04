#include "engine/ecs/world.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/delete_entity_command.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_documents/scene_group_commands.h"
#include "engine/ui/editor_framework/editor_command_stack.h"

#include <gtest/gtest.h>

#include <array>
#include <memory>

namespace duct::editor_documents {
namespace {

struct GroupCommandTest : ::testing::Test {
    ecs::World ecs;
    scene::World world{ecs};
    SceneCommandContext context{world};
    editor_framework::CommandStack stack;
    const core::SceneEntityId a = *world.GetSceneId(world.CreateEntity().Unwrap());
    const core::SceneEntityId b = *world.GetSceneId(world.CreateEntity().Unwrap());
    const core::SceneEntityId c = *world.GetSceneId(world.CreateEntity().Unwrap());

    template <typename Command, typename Check>
    void RoundTrip(std::unique_ptr<Command> command, Check check) {
        const auto result = stack.Execute(std::move(command), context);
        ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
        check(true);
        ASSERT_TRUE(stack.Undo(context).IsOk());
        check(false);
        ASSERT_TRUE(stack.Redo(context).IsOk());
        check(true);
    }
};

TEST_F(GroupCommandTest, LayerCommandsPreserveIdentityOrderAndMemberAssignments) {
    const auto id = scene::GenerateSceneLayerIdV4();
    const std::array<std::uint8_t, 3> first{1, 2, 3};
    const std::array<std::uint8_t, 3> second{4, 5, 6};
    ASSERT_NO_FATAL_FAILURE(
        RoundTrip(std::make_unique<CreateLayerCommand>(scene::SceneLayer{id, "Stage", first}),
                  [&](bool applied) { EXPECT_EQ(world.FindLayer(id) != nullptr, applied); }));
    const auto later = world.CreateLayer("Background", first).Unwrap();
    ASSERT_NO_FATAL_FAILURE(
        RoundTrip(std::make_unique<RenameLayerCommand>(id, "Lights"), [&](bool applied) {
            EXPECT_EQ(world.FindLayer(id)->name, applied ? "Lights" : "Stage");
        }));
    ASSERT_NO_FATAL_FAILURE(
        RoundTrip(std::make_unique<SetLayerColorCommand>(id, second), [&](bool applied) {
            EXPECT_EQ(world.FindLayer(id)->colorSrgb, applied ? second : first);
        }));
    ASSERT_NO_FATAL_FAILURE(
        RoundTrip(std::make_unique<SetLayerFlagsCommand>(id, true, true), [&](bool applied) {
            EXPECT_EQ(world.FindLayer(id)->hidden, applied);
            EXPECT_EQ(world.FindLayer(id)->locked, applied);
        }));
    ASSERT_TRUE(world.SetEntityLayer(a, later).IsOk());
    const std::array selection{a, b};
    ASSERT_NO_FATAL_FAILURE(
        RoundTrip(std::make_unique<AssignEntitiesLayerCommand>(selection, id), [&](bool applied) {
            EXPECT_EQ(world.GetEntityLayer(a), applied ? id : later);
            EXPECT_EQ(world.GetEntityLayer(b), applied ? id : scene::kDefaultSceneLayerId);
        }));
    ASSERT_NO_FATAL_FAILURE(RoundTrip(std::make_unique<DeleteLayerCommand>(id), [&](bool applied) {
        EXPECT_EQ(world.GetEntityLayer(a), applied ? scene::kDefaultSceneLayerId : id);
        EXPECT_EQ(world.GetEntityLayer(b), applied ? scene::kDefaultSceneLayerId : id);
        ASSERT_EQ(world.GetLayers().size(), applied ? 2u : 3u);
        EXPECT_EQ(world.GetLayers()[1].id, applied ? later : id);
        if (!applied) {
            EXPECT_TRUE(world.FindLayer(id)->locked);
            EXPECT_TRUE(world.FindLayer(id)->hidden);
            EXPECT_EQ(world.FindLayer(id)->colorSrgb, second);
        }
    }));
}

TEST_F(GroupCommandTest, ReorderKeepsGroupMembershipAndSupportsUndoRedo) {
    const auto light = world.CreateLayer("Lights", {1, 2, 3}).Unwrap();
    const auto props = world.CreateLayer("Props", {4, 5, 6}).Unwrap();
    const auto firstSet = world.CreateSelectionSet("First", std::array{a, b}).Unwrap();
    const auto secondSet = world.CreateSelectionSet("Second", std::array{b, c}).Unwrap();
    ASSERT_TRUE(world.SetEntityLayer(a, props).IsOk());
    ASSERT_TRUE(world.SetLayerFlags(props, true, true).IsOk());

    EXPECT_TRUE(world.MoveLayer(scene::kDefaultSceneLayerId, 1).IsErr());
    EXPECT_TRUE(world.MoveLayer(props, 0).IsErr());
    ASSERT_NO_FATAL_FAILURE(
        RoundTrip(std::make_unique<MoveSceneGroupCommand>(props, 1), [&](bool applied) {
            EXPECT_EQ(world.GetLayers()[0].id, scene::kDefaultSceneLayerId);
            EXPECT_EQ(world.GetLayers()[1].id, applied ? props : light);
            EXPECT_EQ(world.GetEntityLayer(a), props);
            EXPECT_TRUE(world.FindLayer(props)->locked);
            EXPECT_TRUE(world.FindLayer(props)->hidden);
        }));
    ASSERT_NO_FATAL_FAILURE(
        RoundTrip(std::make_unique<MoveSceneGroupCommand>(firstSet, 1), [&](bool applied) {
            EXPECT_EQ(world.GetSelectionSets()[0].id, applied ? secondSet : firstSet);
            EXPECT_EQ(world.FindSelectionSet(firstSet)->members, (std::vector{a, b}));
            EXPECT_EQ(world.FindSelectionSet(secondSet)->members, (std::vector{b, c}));
        }));
}

TEST_F(GroupCommandTest, SetCommandsAndMultiDeleteRestoreExactMemberOrder) {
    ASSERT_TRUE(world.InitializeSnapshotCodecs().IsOk());
    const auto id = scene::GenerateSelectionSetIdV4();
    ASSERT_NO_FATAL_FAILURE(RoundTrip(
        std::make_unique<CreateSelectionSetCommand>(scene::SelectionSet{id, "Initial", {c, a}}),
        [&](bool applied) { EXPECT_EQ(world.FindSelectionSet(id) != nullptr, applied); }));
    const auto later = world.CreateSelectionSet("Later", {}).Unwrap();
    ASSERT_NO_FATAL_FAILURE(
        RoundTrip(std::make_unique<RenameSelectionSetCommand>(id, "Actors"), [&](bool applied) {
            EXPECT_EQ(world.FindSelectionSet(id)->name, applied ? "Actors" : "Initial");
        }));
    const std::array adding{a, b};
    ASSERT_NO_FATAL_FAILURE(RoundTrip(
        std::make_unique<ModifySelectionSetMembersCommand>(id, adding, SelectionSetMemberEdit::Add),
        [&](bool applied) {
            EXPECT_EQ(world.FindSelectionSet(id)->members,
                      applied ? (std::vector{c, a, b}) : (std::vector{c, a}));
        }));
    const std::array removing{a};
    ASSERT_NO_FATAL_FAILURE(RoundTrip(std::make_unique<ModifySelectionSetMembersCommand>(
                                          id, removing, SelectionSetMemberEdit::Remove),
                                      [&](bool applied) {
                                          EXPECT_EQ(world.FindSelectionSet(id)->members,
                                                    applied ? (std::vector{c, b})
                                                            : (std::vector{c, a, b}));
                                      }));
    ASSERT_TRUE(stack.Undo(context).IsOk());
    const std::array deleted{a, c};
    auto deleteEntities = CreateDeleteEntitiesCommand(world, deleted);
    ASSERT_TRUE(deleteEntities.IsOk());
    ASSERT_NO_FATAL_FAILURE(RoundTrip(std::move(deleteEntities).Unwrap(), [&](bool applied) {
        EXPECT_EQ(world.FindSelectionSet(id)->members,
                  applied ? (std::vector{b}) : (std::vector{c, a, b}));
    }));
    ASSERT_TRUE(stack.Undo(context).IsOk());
    ASSERT_NO_FATAL_FAILURE(
        RoundTrip(std::make_unique<DeleteSelectionSetCommand>(id), [&](bool applied) {
            EXPECT_EQ(world.GetSelectionSets().front().id, applied ? later : id);
            if (!applied)
                EXPECT_EQ(world.FindSelectionSet(id)->members, (std::vector{c, a, b}));
        }));
}

} // namespace
} // namespace duct::editor_documents
