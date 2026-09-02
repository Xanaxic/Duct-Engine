#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"

#include "engine/core/identity/scene_entity_id.h"
#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_document_id.h"
#include "engine/ui/editor_tools/create_tool.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/editor_tools/select_tool.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_set>

namespace duct::editor {
namespace {

class SceneEditDocument final : public editor_framework::IEditorDocument {
  public:
    explicit SceneEditDocument(scene::SceneWorld& world) : context_(world) {}

    [[nodiscard]] auto Id() const noexcept -> editor_framework::EditorDocumentId override {
        return editor_framework::EditorDocumentId::FromTransient(
            editor_framework::EditorDocumentType::Scene, 1);
    }
    [[nodiscard]] auto Type() const noexcept -> editor_framework::EditorDocumentType override {
        return editor_framework::EditorDocumentType::Scene;
    }
    [[nodiscard]] auto DisplayName() const noexcept -> std::string_view override { return "Scene"; }
    [[nodiscard]] auto SourcePath() const noexcept
        -> std::optional<std::filesystem::path> override {
        return std::nullopt;
    }
    [[nodiscard]] auto Save() -> Result<void> override { return Result<void>::Ok(); }
    [[nodiscard]] auto IsDirty() const noexcept -> bool override { return commandStack_.IsDirty(); }
    [[nodiscard]] auto CommandStack() noexcept -> editor_framework::EditorCommandStack& override {
        return commandStack_;
    }
    [[nodiscard]] auto CommandContext() noexcept
        -> editor_framework::IEditorCommandContext& override {
        return context_;
    }

  private:
    editor_documents::SceneCommandContext context_;
    editor_framework::EditorCommandStack commandStack_{};
};

struct BoxPlacementHarness {
    ecs::World world{};
    scene::SceneWorld sceneWorld{world};
    editor_framework::EditContext editContext{};
    EditorSceneInteractionSession interaction{};
    EditorSelectionController selection{};
    EditorSceneEditCoordinator coordinator{editContext, interaction, selection};
    SceneEditDocument document{sceneWorld};
    EditorToolManager tools{};

    BoxPlacementHarness() {
        editContext.sceneWorld = &sceneWorld;
        coordinator.SetToolManager(&tools);
        coordinator.SetActiveDocument(&document);
        EXPECT_TRUE(tools.Register(std::make_unique<SelectTool>()).IsOk());
        EXPECT_TRUE(tools.Register(std::make_unique<CreateTool>()).IsOk());
        EXPECT_TRUE(tools.Activate("select").IsOk());
    }
};

} // namespace

TEST(EditorSceneEditingClosure, RepeatedBoxPlacementUsesAFreshEntityId) {
    BoxPlacementHarness harness;
    ASSERT_TRUE(harness.coordinator.RequestTool(EditorToolId::Create).IsOk());
    EXPECT_EQ(harness.tools.ActiveToolName(), "create");

    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> ids;
    for (int index = 0; index < 10; ++index) {
        ASSERT_TRUE(harness.coordinator
                        .PlaceBox(EditorBoxPlacementRequest{
                            .worldPosition = {static_cast<float>(index), 0.0F, 0.0F}})
                        .IsOk());
        ASSERT_TRUE(harness.editContext.selection.primary.has_value());
        const auto id = harness.sceneWorld.GetSceneId(*harness.editContext.selection.primary);
        ASSERT_TRUE(id.has_value());
        EXPECT_TRUE(ids.insert(*id).second);
        auto renderer =
            harness.world.GetComponent<scene::MeshRenderer>(*harness.editContext.selection.primary);
        ASSERT_TRUE(renderer.IsOk()) << renderer.GetError().Message();
        EXPECT_EQ(renderer.Unwrap().get().meshRef.assetId, scene_renderer::kEditorBoxMeshAssetId);
        EXPECT_NE(renderer.Unwrap().get().meshRef.assetId, scene_renderer::kPreviewMeshAssetId);
        EXPECT_EQ(harness.tools.ActiveToolName(), "create");
    }
    EXPECT_EQ(ids.size(), 10U);
}

TEST(EditorBoxPlacement, UndoReconcilesSelectionAndRedoDoesNotStealIt) {
    BoxPlacementHarness harness;
    ASSERT_TRUE(harness.coordinator.RequestTool(EditorToolId::Create).IsOk());
    ASSERT_TRUE(harness.coordinator.PlaceBox(EditorBoxPlacementRequest{.worldPosition = {1.0F, 0.0F, 0.0F}})
                    .IsOk());
    const auto firstId =
        *harness.sceneWorld.GetSceneId(*harness.editContext.selection.primary);
    ASSERT_TRUE(harness.coordinator.PlaceBox(EditorBoxPlacementRequest{.worldPosition = {2.0F, 0.0F, 0.0F}})
                    .IsOk());
    const auto secondId =
        *harness.sceneWorld.GetSceneId(*harness.editContext.selection.primary);

    ASSERT_TRUE(harness.document.CommandStack().Undo(harness.document.CommandContext()).IsOk());
    ASSERT_TRUE(harness.coordinator.ReconcileSelection().IsOk());
    EXPECT_FALSE(harness.sceneWorld.FindBySceneId(secondId).has_value());
    EXPECT_FALSE(harness.editContext.selection.HasSelection());

    ASSERT_TRUE(harness.coordinator
                    .RequestSelection(EditorSelectionRequest{
                        .source = EditorSelectionSource::Hierarchy,
                        .target = firstId,
                    })
                    .IsOk());
    ASSERT_TRUE(harness.document.CommandStack().Redo(harness.document.CommandContext()).IsOk());
    ASSERT_TRUE(harness.coordinator.ReconcileSelection().IsOk());
    EXPECT_TRUE(harness.sceneWorld.FindBySceneId(secondId).has_value());
    ASSERT_TRUE(harness.editContext.selection.primary.has_value());
    EXPECT_EQ(harness.sceneWorld.GetSceneId(*harness.editContext.selection.primary), firstId);
    EXPECT_EQ(harness.tools.ActiveToolName(), "create");
}

TEST(EditorBoxPlacement, PlaceBoxDoesNotReadContextDeckExpanded) {
    BoxPlacementHarness harness;
    ASSERT_TRUE(harness.coordinator.RequestTool(EditorToolId::Create).IsOk());
    ASSERT_TRUE(harness.coordinator.PlaceBox(EditorBoxPlacementRequest{.worldPosition = {0.0F, 0.0F, 0.0F}})
                    .IsOk());
    EXPECT_EQ(harness.sceneWorld.GetSceneEntityCount(), 1U);
    EXPECT_EQ(harness.tools.ActiveToolName(), "create");
}

} // namespace duct::editor
