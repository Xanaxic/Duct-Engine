#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_surfaces/editor_global_toolbar_surface.h"
#include "tests/shared/ui_draw_test_support.h"
#include "tests/support/ui_layout_scale_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include <gtest/gtest.h>

#include <array>
#include <variant>

namespace duct::editor::test {

TEST(EditorGlobalToolbarContract, DefaultsToSceneAndClosedSettings) {
    const GlobalToolbarModel model{};

    EXPECT_EQ(model.activePage, WorkspacePage::Scene);
    EXPECT_FALSE(model.settingsOpen);
    EXPECT_FALSE(model.runningMode);
    EXPECT_FALSE(model.startSessionAvailable);
    EXPECT_FALSE(model.stopSessionAvailable);
    EXPECT_TRUE(model.saveDocumentAvailable);
    EXPECT_TRUE(model.undoAvailable);
    EXPECT_TRUE(model.redoAvailable);
}

TEST(EditorGlobalToolbarContract, StoresProjectedCommandAvailability) {
    const GlobalToolbarModel model{
        .saveDocumentAvailable = false,
        .undoAvailable = true,
        .redoAvailable = false,
    };

    EXPECT_FALSE(model.saveDocumentAvailable);
    EXPECT_TRUE(model.undoAvailable);
    EXPECT_FALSE(model.redoAvailable);
}

TEST(EditorGlobalToolbarContract, StoresCallerOwnedShellAnchors) {
    const GlobalToolbarShellAnchors anchors{
        .primaryDividerX = 190.0F,
        .primaryContentX = 204.0F,
    };

    EXPECT_FLOAT_EQ(anchors.primaryDividerX, 190.0F);
    EXPECT_FLOAT_EQ(anchors.primaryContentX, 204.0F);
}

TEST(EditorGlobalToolbarContract, StoresThemeOwnedWorkspaceTabColors) {
    const GlobalToolbarStyle style{
        .raised = 0x01020304U,
        .text = 0x11121314U,
        .secondary = 0x21222324U,
        .accent = 0x31323334U,
    };

    EXPECT_EQ(style.raised, 0x01020304U);
    EXPECT_EQ(style.text, 0x11121314U);
    EXPECT_EQ(style.secondary, 0x21222324U);
    EXPECT_EQ(style.accent, 0x31323334U);
}

TEST(EditorGlobalToolbarContract, StoresEveryTypedIntentWithoutPreviewTypes) {
    const GlobalToolbarResult result{
        .intents =
            {
                GlobalCommandIntent{GlobalCommand::SaveDocument},
                SelectWorkspacePageIntent{WorkspacePage::Materials},
                GlobalCommandIntent{GlobalCommand::Play},
                GlobalCommandIntent{GlobalCommand::Simulate},
                OpenSettingsIntent{},
            },
    };

    ASSERT_EQ(result.intents.size(), 5U);
    EXPECT_TRUE(std::holds_alternative<GlobalCommandIntent>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<SelectWorkspacePageIntent>(result.intents[1]));
    ASSERT_TRUE(std::holds_alternative<GlobalCommandIntent>(result.intents[2]));
    EXPECT_EQ(std::get<GlobalCommandIntent>(result.intents[2]).command, GlobalCommand::Play);
    ASSERT_TRUE(std::holds_alternative<GlobalCommandIntent>(result.intents[3]));
    EXPECT_EQ(std::get<GlobalCommandIntent>(result.intents[3]).command, GlobalCommand::Simulate);
    EXPECT_TRUE(std::holds_alternative<OpenSettingsIntent>(result.intents[4]));
}

TEST(EditorGlobalToolbarContract, SessionTogglesFollowWorkspaceTabsAtBothScales) {
    constexpr std::array targets{"editor.global_toolbar.workspace.profiler",
                                 "editor.global_toolbar.session.play",
                                 "editor.global_toolbar.session.simulate"};
    for (const auto userScale :
         {ui_runtime::UserScale::Percent100, ui_runtime::UserScale::Percent150}) {
        const auto scale = duct::test::MakeLayoutScale(userScale);
        dgui::test::ImGuiContextGuard native{2200, 300};
        tests::ui_draw::Context fixture;
        ASSERT_TRUE(fixture
                        .Initialize({.themeUserScale = scale.Value(),
                                     .drawScale = {.userScale = scale.Value(),
                                                   .fontRasterScale = scale.Value()}})
                        .IsOk());
        dgui::Runtime runtime;
        std::array<dgui::Rect, 3> rects{};
        for (std::size_t index = 0; index < targets.size(); ++index) {
            dgui::test::ImGuiWindowScope window{"session geometry", 2200, 300};
            auto begun = dgui::test::BeginFrame(runtime, fixture.ui);
            ASSERT_TRUE(begun.IsOk());
            auto frame = std::move(begun).Unwrap();
            ASSERT_TRUE(frame.ObserveSemanticTarget(targets[index]).IsOk());
            auto created = dgui::Canvas::Create(frame);
            ASSERT_TRUE(created.IsOk());
            auto canvas = std::move(created).Unwrap();
            const auto font = frame.Context().ResolveFont(ui_theme::FontRole::Body).Unwrap();
            ASSERT_TRUE(DrawGlobalToolbar(frame, canvas,
                                          {.rect = {{0, 0}, {2200, 36 * scale.Value()}},
                                           .fonts = {.label = font, .body = font},
                                           .uiScale = scale})
                            .IsOk());
            const auto observed = frame.ObservedSemanticTarget();
            ASSERT_TRUE(observed.IsOk());
            rects[index] = observed.Unwrap().logicalRect;
            ASSERT_TRUE(frame.End().IsOk());
        }
        EXPECT_FLOAT_EQ(rects[1].Width(), 28 * scale.Value());
        EXPECT_FLOAT_EQ(rects[1].Height(), 28 * scale.Value());
        EXPECT_FLOAT_EQ(rects[2].Width(), 28 * scale.Value());
        EXPECT_FLOAT_EQ(rects[2].min.x - rects[1].max.x, 4 * scale.Value());
        EXPECT_FLOAT_EQ(rects[1].min.x - rects[0].max.x, 25 * scale.Value());
    }
}

TEST(EditorGlobalToolbarContract, GearShowsSelectionOnlyWhileSettingsIsOpen) {
    dgui::test::ImGuiContextGuard native{1500, 300};
    tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    for (const bool open : {false, true, false}) {
        dgui::test::ImGuiWindowScope window{"settings gear", 1500, 300,
                                            ImGuiWindowFlags_NoTitleBar};
        auto frame = dgui::test::BeginFrame(runtime, fixture.ui).Unwrap();
        ASSERT_TRUE(frame.ObserveSemanticTarget("editor.global_toolbar.settings").IsOk());
        auto canvas = dgui::Canvas::Create(frame).Unwrap();
        const auto font = frame.Context().ResolveFont(ui_theme::FontRole::Body).Unwrap();
        const auto accent = frame.Context().ResolveColor(ui_theme::ColorRole::Accent).Unwrap();
        auto result = DrawGlobalToolbar(frame, canvas,
                                        {.rect = {{0, 0}, {1500, 36}},
                                         .model = {.settingsOpen = open},
                                         .fonts = {.label = font, .body = font},
                                         .style = {.accent = accent},
                                         .uiScale = duct::test::MakeLayoutScale(),
                                         .interactionEnabled = !open});
        ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
        EXPECT_TRUE(result.Unwrap().intents.empty());
        const auto target = frame.ObservedSemanticTarget().Unwrap().logicalRect;
        bool accentInsideGear = false;
        const auto vertices = dgui::test::WindowDrawListVertices("settings gear");
        ASSERT_TRUE(vertices.has_value());
        for (const auto& v : *vertices) {
            if (v.col == accent && v.pos.x >= target.min.x && v.pos.x <= target.max.x &&
                v.pos.y >= target.min.y && v.pos.y <= target.max.y)
                accentInsideGear = true;
        }
        EXPECT_EQ(accentInsideGear, open);
        ASSERT_TRUE(frame.End().IsOk());
    }
}

TEST(EditorGlobalToolbarContract, IconOnlyFileButtonShowsTooltipOnlyAfterDwell) {
    dgui::test::ImGuiContextGuard native{1500, 300};
    tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    dgui::Rect target;
    const auto draw = [&]() -> Result<void> {
        dgui::test::ImGuiWindowScope window{"toolbar tooltip", 1500, 300,
                                            ImGuiWindowFlags_NoTitleBar};
        DUCT_TRY_ASSIGN(auto frame, dgui::test::BeginFrame(runtime, fixture.ui));
        DUCT_TRY(frame.ObserveSemanticTarget("editor.global_toolbar.file.save"));
        DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
        DUCT_TRY_ASSIGN(auto font, frame.Context().ResolveFont(ui_theme::FontRole::Body));
        auto drawn = DrawGlobalToolbar(frame, canvas,
                                       {.rect = {{0, 0}, {1500, 36}},
                                        .model = {.saveDocumentAvailable = false},
                                        .fonts = {.label = font, .body = font},
                                        .shortcuts = {.save = "Ctrl+S"},
                                        .uiScale = duct::test::MakeLayoutScale()});
        auto observed = frame.ObservedSemanticTarget();
        DUCT_TRY_ASSIGN([[maybe_unused]] auto ended, frame.End());
        DUCT_TRY_ASSIGN(const auto value, std::move(drawn));
        EXPECT_TRUE(value.intents.empty());
        DUCT_TRY_ASSIGN(const auto recorded, std::move(observed));
        target = recorded.logicalRect;
        return Result<void>::Ok();
    };
    const auto first = draw();
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    dgui::test::SetFrameDelta(0.1F);
    dgui::test::QueueMousePosition((target.min.x + target.max.x) / 2,
                                   (target.min.y + target.max.y) / 2);
    for (int i = 0; i < 5; ++i) {
        ASSERT_TRUE(draw().IsOk());
        EXPECT_EQ(dgui::test::ForegroundDrawListVertexCount(), 0U);
    }
    ASSERT_TRUE(draw().IsOk());
    EXPECT_GT(dgui::test::ForegroundDrawListVertexCount(), 0U);
}

} // namespace duct::editor::test
