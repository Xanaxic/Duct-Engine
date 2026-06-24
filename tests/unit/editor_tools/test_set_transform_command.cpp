// Tests for SetTransformCommand (PR 9 — batch-e6-pr9).
//
// Coverage:
//   - Apply() writes after Transform; Revert() restores before Transform.
//   - Addressing by SceneEntityId (not EntityHandle).
//   - Non-SceneCommandContext → Err with ComponentTypeMismatch.
//   - Entity not found in SceneWorld → Err with EntityNotFound.

#include "engine/ui/editor_documents/set_transform_command.h"

#include "engine/core/error/error_code.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_framework/editor_command_context.h"
#include "engine/ui/editor_framework/editor_document_types.h"

#include <gtest/gtest.h>

#include <memory>

namespace {

using namespace duct;
using namespace duct::editor_documents;
using namespace duct::editor_framework;

// A non-Scene command context (for the type-mismatch test).
class MaterialCommandContext final : public IEditorCommandContext {
public:
    [[nodiscard]] auto DocumentType() const noexcept -> EditorDocumentType override {
        return EditorDocumentType::Material;
    }
};

// ---- Fixture ---------------------------------------------------------------

class SetTransformCommandTest : public ::testing::Test {
protected:
    void SetUp() override {
        world_ = std::make_unique<ecs::World>();
        sceneWorld_ = std::make_unique<scene::SceneWorld>(*world_);
    }

    auto CreateEntity() -> ecs::EntityHandle {
        auto result = sceneWorld_->CreateEntity();
        EXPECT_TRUE(result.IsOk()) << result.GetMessage();
        return result.Unwrap();
    }

    core::SceneEntityId GetSceneId(ecs::EntityHandle entity) {
        auto idOpt = sceneWorld_->GetSceneId(entity);
        EXPECT_TRUE(idOpt.has_value());
        return *idOpt;
    }

    ecs::World& World() { return *world_; }
    scene::SceneWorld& SceneWorld() { return *sceneWorld_; }

    SceneCommandContext MakeCtx() { return SceneCommandContext(*sceneWorld_); }

private:
    std::unique_ptr<ecs::World>        world_;
    std::unique_ptr<scene::SceneWorld> sceneWorld_;
};

// ---- Apply writes after_; Revert restores before_ --------------------------

TEST_F(SetTransformCommandTest, ApplyWritesAfterTransform) {
    auto entity = CreateEntity();
    auto sceneId = GetSceneId(entity);

    scene::Transform before;
    before.position = {0.0F, 0.0F, 0.0F};

    scene::Transform after;
    after.position = {5.0F, 3.0F, 1.0F};
    after.scale    = {2.0F, 2.0F, 2.0F};

    SetTransformCommand cmd(sceneId, before, after);
    auto ctx = MakeCtx();

    auto applyResult = cmd.Apply(ctx);
    ASSERT_TRUE(applyResult.IsOk()) << applyResult.GetMessage();

    const auto* transform = World().TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(transform, nullptr);
    EXPECT_FLOAT_EQ(transform->position.x, 5.0F);
    EXPECT_FLOAT_EQ(transform->position.y, 3.0F);
    EXPECT_FLOAT_EQ(transform->position.z, 1.0F);
    EXPECT_FLOAT_EQ(transform->scale.x, 2.0F);
}

TEST_F(SetTransformCommandTest, RevertRestoresBeforeTransform) {
    auto entity = CreateEntity();
    auto sceneId = GetSceneId(entity);

    scene::Transform before;
    before.position = {1.0F, 2.0F, 3.0F};

    scene::Transform after;
    after.position = {99.0F, 99.0F, 99.0F};

    SetTransformCommand cmd(sceneId, before, after);
    auto ctx = MakeCtx();

    // Apply then revert.
    (void)cmd.Apply(ctx);
    auto revertResult = cmd.Revert(ctx);
    ASSERT_TRUE(revertResult.IsOk()) << revertResult.GetMessage();

    const auto* transform = World().TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(transform, nullptr);
    EXPECT_FLOAT_EQ(transform->position.x, 1.0F);
    EXPECT_FLOAT_EQ(transform->position.y, 2.0F);
    EXPECT_FLOAT_EQ(transform->position.z, 3.0F);
}

// ---- Label ------------------------------------------------------------------

TEST_F(SetTransformCommandTest, LabelIsNonEmpty) {
    auto entity = CreateEntity();
    auto sceneId = GetSceneId(entity);

    SetTransformCommand cmd(sceneId, {}, {});
    EXPECT_FALSE(cmd.Label().empty());
}

// ---- Context type mismatch → Err -------------------------------------------

TEST_F(SetTransformCommandTest, NonSceneContextReturnsErr) {
    auto entity = CreateEntity();
    auto sceneId = GetSceneId(entity);

    SetTransformCommand cmd(sceneId, {}, {});
    MaterialCommandContext materialCtx;

    auto applyResult = cmd.Apply(materialCtx);
    EXPECT_TRUE(applyResult.IsErr());
    EXPECT_EQ(applyResult.GetError(), ErrorCode::ComponentTypeMismatch);

    auto revertResult = cmd.Revert(materialCtx);
    EXPECT_TRUE(revertResult.IsErr());
    EXPECT_EQ(revertResult.GetError(), ErrorCode::ComponentTypeMismatch);
}

// ---- Entity not found → Err ------------------------------------------------

TEST_F(SetTransformCommandTest, EntityNotFoundReturnsErr) {
    // Create a SceneEntityId that no entity in the world maps to.
    core::SceneEntityId phantomId = core::GenerateSceneEntityIdV4();

    SetTransformCommand cmd(phantomId, {}, {});
    auto ctx = MakeCtx();

    auto applyResult = cmd.Apply(ctx);
    EXPECT_TRUE(applyResult.IsErr());
    EXPECT_EQ(applyResult.GetError(), ErrorCode::EntityNotFound);
}

// ---- SceneEntityId addressing (round-trip via FindBySceneId) ---------------

TEST_F(SetTransformCommandTest, AddressingBySceneEntityId) {
    // Create two entities; ensure the command operates on the correct one.
    auto entity1 = CreateEntity();
    auto entity2 = CreateEntity();
    auto sceneId1 = GetSceneId(entity1);
    auto sceneId2 = GetSceneId(entity2);

    scene::Transform after1;
    after1.position = {10.0F, 0.0F, 0.0F};

    scene::Transform after2;
    after2.position = {20.0F, 0.0F, 0.0F};

    // Issue command for entity1 only.
    SetTransformCommand cmd(sceneId1, {}, after1);
    auto ctx = MakeCtx();
    (void)cmd.Apply(ctx);

    // entity1 gets after1.
    const auto* t1 = World().TryGetComponent<scene::Transform>(entity1);
    ASSERT_NE(t1, nullptr);
    EXPECT_FLOAT_EQ(t1->position.x, 10.0F);

    // entity2 is unchanged (still at default {0, 0, 0}).
    const auto* t2 = World().TryGetComponent<scene::Transform>(entity2);
    ASSERT_NE(t2, nullptr);
    EXPECT_FLOAT_EQ(t2->position.x, 0.0F);

    (void)sceneId2; // used to confirm we have a separate id
}

} // namespace
