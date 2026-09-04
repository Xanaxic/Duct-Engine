#include "editor-app/app/workbench/document/editor_dirty_document_dialog.h"
#include "editor-app/app/workbench/document/editor_pending_close_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <utility>

namespace {

constexpr auto MakeGeneratedTestAtlases() {
    std::array<duct::ui_runtime::UiIconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t index = 0; index < atlases.size(); ++index) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[index];
        atlases[index] = duct::ui_runtime::UiIconAtlasDesc{
            .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + index),
            .width = layout.width,
            .height = layout.height,
        };
    }
    return atlases;
}

inline constexpr auto kGeneratedTestAtlases = MakeGeneratedTestAtlases();

class TestFontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

struct DirtyDialogFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;

    DirtyDialogFixture() {
        TestFontResolver resolver;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), resolver, 1.0F, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        EXPECT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());
        EXPECT_TRUE(icons
                        .ApplyAtlases(kGeneratedTestAtlases,
                                      duct::ui_runtime::GeneratedEditorIconManifest())
                        .IsOk());
        const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::UiTexturePolicyDesc policy{};
        policy.availability = &availability;
        policy.availabilityCount = 1;
        EXPECT_TRUE(texturePolicy.Initialize(policy).IsOk());
        ui = {.theme = &theme, .icons = &icons, .texturePolicy = &texturePolicy};
    }
};

[[nodiscard]] auto DrawDialog(duct::dgui::DguiRuntime& runtime, DirtyDialogFixture& fixture,
                              duct::editor::EditorDirtyDocumentDialogDesc desc)
    -> duct::Result<duct::editor::EditorDirtyDocumentDialogResult> {
    duct::dgui::test::ImGuiWindowScope window{"dirty document host", 640.0F, 400.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor::EditorDirtyDocumentDialogResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    desc.frame = &frame;
    auto result = duct::editor::DrawEditorDirtyDocumentDialog(desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor::EditorDirtyDocumentDialogResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

[[nodiscard]] auto DrawPending(duct::dgui::DguiRuntime& runtime, DirtyDialogFixture& fixture,
                               duct::editor::EditorPendingCloseSurfaceDesc desc)
    -> duct::Result<duct::editor::EditorPendingCloseSurfaceResult> {
    duct::dgui::test::ImGuiWindowScope window{"dirty document host", 640.0F, 400.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor::EditorPendingCloseSurfaceResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    desc.frame = &frame;
    auto result = duct::editor::DrawEditorPendingCloseSurface(desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor::EditorPendingCloseSurfaceResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

} // namespace

TEST(EditorPendingCloseSurface, StaysIdleWhenNoPendingDecision) {
    const auto result = duct::editor::DrawEditorPendingCloseSurface({});
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().visible);
    EXPECT_FALSE(result.Unwrap().action.has_value());
}

TEST(EditorPendingCloseSurface, RequiresFrameWhenPending) {
    duct::editor::EditorPendingCloseState pending{};
    const auto result = duct::editor::DrawEditorPendingCloseSurface({.pendingClose = &pending});
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorPendingCloseSurface, DrawsCloseAndOpenScenePromptsWithoutAction) {
    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    DirtyDialogFixture fixture;
    duct::dgui::DguiRuntime runtime;

    duct::editor::EditorPendingCloseState pendingClose{};
    auto closeResult = DrawPending(
        runtime, fixture, {.pendingClose = &pendingClose, .documentName = "Scene.ductscene"});
    ASSERT_TRUE(closeResult.IsOk()) << closeResult.GetError().Message();
    EXPECT_TRUE(closeResult.Unwrap().visible);
    EXPECT_FALSE(closeResult.Unwrap().action.has_value());

    duct::editor::EditorPendingDocumentActionState pendingOpen{};
    auto openResult =
        DrawPending(runtime, fixture,
                    {.pendingDocumentAction = &pendingOpen, .documentName = "Scene.ductscene"});
    ASSERT_TRUE(openResult.IsOk()) << openResult.GetError().Message();
    EXPECT_TRUE(openResult.Unwrap().visible);
    EXPECT_FALSE(openResult.Unwrap().action.has_value());
}

TEST(EditorDirtyDocumentDialog, MapsEnterToSaveAndEscapeToCancel) {
    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    DirtyDialogFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const duct::editor::EditorDirtyDocumentDialogDesc desc{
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
    EXPECT_EQ(*enter.Unwrap().action, duct::editor::EditorDirtyDecisionAction::SaveAndContinue);

    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    auto escape = DrawDialog(runtime, fixture, desc);
    ASSERT_TRUE(escape.IsOk()) << escape.GetError().Message();
    ASSERT_TRUE(escape.Unwrap().action.has_value());
    EXPECT_EQ(*escape.Unwrap().action, duct::editor::EditorDirtyDecisionAction::Cancel);
}

TEST(EditorDirtyDocumentDialog, EnterDoesNotSelectDiscardAndErrorStaysVisible) {
    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    DirtyDialogFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const duct::editor::EditorDirtyDocumentDialogDesc desc{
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
    EXPECT_EQ(*enter.Unwrap().action, duct::editor::EditorDirtyDecisionAction::SaveAndContinue);
    EXPECT_NE(*enter.Unwrap().action, duct::editor::EditorDirtyDecisionAction::DiscardChanges);
}

TEST(EditorDirtyDocumentDialog, RejectsMissingPrompt) {
    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    DirtyDialogFixture fixture;
    duct::dgui::DguiRuntime runtime;
    duct::dgui::test::ImGuiWindowScope window{"dirty document host", 640.0F, 400.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    const auto result = duct::editor::DrawEditorDirtyDocumentDialog(
        {.frame = &frame, .documentName = "Scene.ductscene"});
    EXPECT_TRUE(frame.End().IsOk());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}
