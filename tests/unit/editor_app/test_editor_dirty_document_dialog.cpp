#include "editor-app/app/workbench/document/editor_dirty_document_dialog.h"
#include "editor-app/app/workbench/document/editor_pending_close_surface.h"
#include "tests/shared/ui_draw_test_support.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <utility>

namespace {

[[nodiscard]] auto DrawDialog(duct::dgui::Runtime& runtime, duct::tests::ui_draw::Context& fixture,
                              duct::editor::DirtyDocumentDialogDesc desc)
    -> duct::Result<duct::editor::DirtyDocumentDialogResult> {
    duct::dgui::test::ImGuiWindowScope window{"dirty document host", 640.0F, 400.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor::DirtyDocumentDialogResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    desc.frame = &frame;
    auto result = duct::editor::DrawDirtyDocumentDialog(desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor::DirtyDocumentDialogResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

[[nodiscard]] auto DrawPending(duct::dgui::Runtime& runtime, duct::tests::ui_draw::Context& fixture,
                               duct::editor::PendingCloseSurfaceDesc desc)
    -> duct::Result<duct::editor::PendingCloseSurfaceResult> {
    duct::dgui::test::ImGuiWindowScope window{"dirty document host", 640.0F, 400.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor::PendingCloseSurfaceResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    desc.frame = &frame;
    auto result = duct::editor::DrawPendingCloseSurface(desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor::PendingCloseSurfaceResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

} // namespace

TEST(EditorPendingCloseSurface, StaysIdleWhenNoPendingDecision) {
    const auto result = duct::editor::DrawPendingCloseSurface({});
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().visible);
    EXPECT_FALSE(result.Unwrap().action.has_value());
}

TEST(EditorPendingCloseSurface, RequiresFrameWhenPending) {
    duct::editor::PendingCloseState pending{};
    const auto result = duct::editor::DrawPendingCloseSurface({.pendingClose = &pending});
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorPendingCloseSurface, DrawsCloseAndOpenScenePromptsWithoutAction) {
    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;

    duct::editor::PendingCloseState pendingClose{};
    auto closeResult = DrawPending(
        runtime, fixture, {.pendingClose = &pendingClose, .documentName = "Scene.ductscene"});
    ASSERT_TRUE(closeResult.IsOk()) << closeResult.GetError().Message();
    EXPECT_TRUE(closeResult.Unwrap().visible);
    EXPECT_FALSE(closeResult.Unwrap().action.has_value());

    duct::editor::PendingDocumentActionState pendingOpen{};
    auto openResult =
        DrawPending(runtime, fixture,
                    {.pendingDocumentAction = &pendingOpen, .documentName = "Scene.ductscene"});
    ASSERT_TRUE(openResult.IsOk()) << openResult.GetError().Message();
    EXPECT_TRUE(openResult.Unwrap().visible);
    EXPECT_FALSE(openResult.Unwrap().action.has_value());
}

TEST(EditorDirtyDocumentDialog, MapsEnterToSaveAndEscapeToCancel) {
    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    const duct::editor::DirtyDocumentDialogDesc desc{
        .documentName = "Scene.ductscene",
        .prompt = "This scene has unsaved changes.",
    };

    auto idle = DrawDialog(runtime, fixture, desc);
    ASSERT_TRUE(idle.IsOk()) << idle.GetError().Message();
    EXPECT_FALSE(idle.Unwrap().action.has_value());

    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
    auto enter = DrawDialog(runtime, fixture, desc);
    ASSERT_TRUE(enter.IsOk()) << enter.GetError().Message();
    ASSERT_TRUE(enter.Unwrap().action.has_value());
    EXPECT_EQ(*enter.Unwrap().action, duct::editor::DirtyDecisionAction::SaveAndContinue);

    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    auto escape = DrawDialog(runtime, fixture, desc);
    ASSERT_TRUE(escape.IsOk()) << escape.GetError().Message();
    ASSERT_TRUE(escape.Unwrap().action.has_value());
    EXPECT_EQ(*escape.Unwrap().action, duct::editor::DirtyDecisionAction::Cancel);
}

TEST(EditorDirtyDocumentDialog, EnterDoesNotSelectDiscardAndErrorStaysVisible) {
    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    const duct::editor::DirtyDocumentDialogDesc desc{
        .documentName = "Scene.ductscene",
        .prompt = "Save changes before opening another scene?",
        .errorMessage = "Save before close failed: disk is full",
    };

    auto idle = DrawDialog(runtime, fixture, desc);
    ASSERT_TRUE(idle.IsOk()) << idle.GetError().Message();
    EXPECT_FALSE(idle.Unwrap().action.has_value());

    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
    auto enter = DrawDialog(runtime, fixture, desc);
    ASSERT_TRUE(enter.IsOk()) << enter.GetError().Message();
    ASSERT_TRUE(enter.Unwrap().action.has_value());
    EXPECT_EQ(*enter.Unwrap().action, duct::editor::DirtyDecisionAction::SaveAndContinue);
    EXPECT_NE(*enter.Unwrap().action, duct::editor::DirtyDecisionAction::DiscardChanges);
}

TEST(EditorDirtyDocumentDialog, RejectsMissingPrompt) {
    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    duct::dgui::test::ImGuiWindowScope window{"dirty document host", 640.0F, 400.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    const auto result =
        duct::editor::DrawDirtyDocumentDialog({.frame = &frame, .documentName = "Scene.ductscene"});
    EXPECT_TRUE(frame.End().IsOk());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}
