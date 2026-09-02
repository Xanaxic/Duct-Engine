#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"

#include "engine/core/error/error_code.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_command_context.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_document_id.h"
#include "engine/ui/editor_framework/editor_transaction.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/editor_tools/select_tool.h"
#include "engine/ui/editor_tools/translate_tool.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>

namespace duct::editor {
namespace {

class FakeCommandContext final : public editor_framework::IEditorCommandContext {
  public:
    [[nodiscard]] auto DocumentType() const noexcept
        -> editor_framework::EditorDocumentType override {
        return editor_framework::EditorDocumentType::Scene;
    }
};

class FakeDocument final : public editor_framework::IEditorDocument {
  public:
    [[nodiscard]] auto Id() const noexcept -> editor_framework::EditorDocumentId override {
        return editor_framework::EditorDocumentId::FromTransient(
            editor_framework::EditorDocumentType::Scene, 1);
    }

    [[nodiscard]] auto Type() const noexcept -> editor_framework::EditorDocumentType override {
        return editor_framework::EditorDocumentType::Scene;
    }

    [[nodiscard]] auto DisplayName() const noexcept -> std::string_view override { return "Fake"; }

    [[nodiscard]] auto SourcePath() const noexcept
        -> std::optional<std::filesystem::path> override {
        return std::nullopt;
    }

    [[nodiscard]] auto Save() -> Result<void> override { return Result<void>::Ok(); }

    [[nodiscard]] auto IsDirty() const noexcept -> bool override { return false; }

    [[nodiscard]] auto CommandStack() noexcept -> editor_framework::EditorCommandStack& override {
        return commandStack_;
    }

    [[nodiscard]] auto CommandContext() noexcept
        -> editor_framework::IEditorCommandContext& override {
        return context_;
    }

  private:
    editor_framework::EditorCommandStack commandStack_{};
    FakeCommandContext context_{};
};

class IntPreviewMutation final : public editor_framework::IEditorPreviewMutation {
  public:
    IntPreviewMutation(int& value, int before, int preview)
        : value_(&value), before_(before), preview_(preview) {}

    [[nodiscard]] auto Apply() -> Result<void> override {
        *value_ = preview_;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto Revert() -> Result<void> override {
        *value_ = before_;
        return Result<void>::Ok();
    }

  private:
    int* value_ = nullptr;
    int before_ = 0;
    int preview_ = 0;
};

class FailRevertMutation final : public editor_framework::IEditorPreviewMutation {
  public:
    FailRevertMutation(int& value, int preview) : value_(&value), preview_(preview) {}

    [[nodiscard]] auto Apply() -> Result<void> override {
        *value_ = preview_;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto Revert() -> Result<void> override {
        return Result<void>::Err(ErrorCode::InvalidData, "preview revert failed",
                                 ErrorSubsystem::Editor);
    }

  private:
    int* value_ = nullptr;
    int preview_ = 0;
};

struct OwnershipHarness {
    editor_framework::EditContext editContext{};
    EditorSceneInteractionSession interaction{};
    EditorSelectionController selection{};
    EditorSceneEditCoordinator coordinator{editContext, interaction, selection};
    FakeDocument document{};
    EditorToolManager tools{};

    OwnershipHarness() {
        coordinator.SetToolManager(&tools);
        EXPECT_TRUE(tools.Register(std::make_unique<SelectTool>()).IsOk());
        EXPECT_TRUE(tools.Register(std::make_unique<TranslateTool>()).IsOk());
        EXPECT_TRUE(tools.Activate("select").IsOk());
    }
};

TEST(EditorSceneEditOwnership, HierarchySelectionWritesOnlyThroughTheController) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    auto created = sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto entity = created.Unwrap();
    const auto id = *sceneWorld.GetSceneId(entity);

    OwnershipHarness harness;
    harness.editContext.sceneWorld = &sceneWorld;
    ASSERT_TRUE(harness.coordinator.BeginFrame().IsOk());
    ASSERT_TRUE(harness.coordinator
                    .RequestSelection(EditorSelectionRequest{
                        .source = EditorSelectionSource::Hierarchy, .target = id})
                    .IsOk());
    ASSERT_TRUE(harness.editContext.selection.primary.has_value());
    EXPECT_EQ(*harness.editContext.selection.primary, entity);
    EXPECT_EQ(harness.coordinator.SelectionGeneration(), 2U);

    ASSERT_TRUE(harness.coordinator
                    .RequestSelection(EditorSelectionRequest{
                        .source = EditorSelectionSource::Hierarchy, .target = id})
                    .IsOk());
    EXPECT_EQ(harness.coordinator.SelectionGeneration(), 2U);

    ASSERT_TRUE(
        harness.coordinator
            .RequestSelection(EditorSelectionRequest{.source = EditorSelectionSource::Hierarchy})
            .IsOk());
    EXPECT_FALSE(harness.editContext.selection.HasSelection());
    EXPECT_EQ(harness.coordinator.SelectionGeneration(), 3U);
}

TEST(EditorSceneEditOwnership, MissingTargetDoesNotLeaveAPartialSelection) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    OwnershipHarness harness;
    harness.editContext.sceneWorld = &sceneWorld;
    const auto missing = core::GenerateSceneEntityIdV4();
    const auto result = harness.coordinator.RequestSelection(
        EditorSelectionRequest{.source = EditorSelectionSource::Viewport, .target = missing});
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::EntityNotFound);
    EXPECT_FALSE(harness.editContext.selection.HasSelection());
}

TEST(EditorSceneEditOwnership, AbortFrameCancelsToolPreviewTransaction) {
    OwnershipHarness harness;
    ASSERT_TRUE(harness.coordinator.BeginFrame().IsOk());
    ASSERT_TRUE(
        harness.tools.Transaction()
            .Begin(harness.document, editor_framework::EditorTransactionDesc{.label = "Preview"})
            .IsOk());
    int preview = 0;
    ASSERT_TRUE(harness.tools.Transaction()
                    .Preview(std::make_unique<IntPreviewMutation>(preview, 0, 7))
                    .IsOk());
    EXPECT_EQ(preview, 7);
    EXPECT_TRUE(harness.tools.Transaction().IsActive());

    ASSERT_TRUE(harness.coordinator.AbortFrame(EditorInteractionCancelReason::FrameAborted).IsOk());
    EXPECT_FALSE(harness.tools.Transaction().IsActive());
    EXPECT_FALSE(harness.coordinator.HasActiveInteraction());
    EXPECT_EQ(preview, 0);
}

TEST(EditorSceneEditOwnership, CancelErrorStillReleasesToolTransaction) {
    OwnershipHarness harness;
    ASSERT_TRUE(
        harness.tools.Transaction()
            .Begin(harness.document, editor_framework::EditorTransactionDesc{.label = "Preview"})
            .IsOk());
    int preview = 0;
    ASSERT_TRUE(harness.tools.Transaction()
                    .Preview(std::make_unique<FailRevertMutation>(preview, 4))
                    .IsOk());

    const auto cancelled = harness.coordinator.CancelActive(EditorInteractionCancelReason::Escape);
    ASSERT_TRUE(cancelled.IsErr());
    EXPECT_FALSE(harness.tools.Transaction().IsActive());
    EXPECT_EQ(preview, 4);
}

TEST(EditorSceneEditOwnership, RequestToolCancelsThenActivates) {
    OwnershipHarness harness;
    ASSERT_TRUE(
        harness.tools.Transaction()
            .Begin(harness.document, editor_framework::EditorTransactionDesc{.label = "Preview"})
            .IsOk());
    ASSERT_TRUE(harness.coordinator.RequestTool(EditorToolId::Move).IsOk());
    EXPECT_FALSE(harness.tools.Transaction().IsActive());
    EXPECT_EQ(harness.tools.ActiveToolName(), "translate");
}

TEST(EditorSceneEditOwnership, RequestToolSameToolDoesNotCancelActiveTransaction) {
    OwnershipHarness harness;
    ASSERT_TRUE(harness.coordinator.RequestTool(EditorToolId::Move).IsOk());
    ASSERT_TRUE(
        harness.tools.Transaction()
            .Begin(harness.document, editor_framework::EditorTransactionDesc{.label = "Preview"})
            .IsOk());
    ASSERT_TRUE(harness.coordinator.RequestTool(EditorToolId::Move).IsOk());
    EXPECT_TRUE(harness.tools.Transaction().IsActive());
    EXPECT_EQ(harness.tools.ActiveToolName(), "translate");
}

TEST(EditorSceneEditOwnership, DocumentLifecycleClearBumpsSelectionGeneration) {
    OwnershipHarness harness;
    const auto generation = harness.coordinator.SelectionGeneration();
    ASSERT_TRUE(harness.coordinator
                    .RequestSelection(EditorSelectionRequest{
                        .source = EditorSelectionSource::DocumentLifecycle})
                    .IsOk());
    EXPECT_FALSE(harness.editContext.selection.HasSelection());
    EXPECT_EQ(harness.coordinator.SelectionGeneration(), generation + 1U);
}

} // namespace
} // namespace duct::editor
