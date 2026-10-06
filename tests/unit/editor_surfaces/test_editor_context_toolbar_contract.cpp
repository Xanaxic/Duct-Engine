#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "tests/shared/ui_draw_test_support.h"
#include "tests/support/ui_layout_scale_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <variant>

namespace duct::editor::test {

TEST(EditorContextToolbarContract, DefaultsToTheSceneSelectModel) {
    const SceneContextToolbarModel model{};

    EXPECT_EQ(model.selectedTool, SceneTool::Select);
    EXPECT_EQ(model.coordinateSpace, CoordinateSpace::World);
    EXPECT_EQ(model.pivotPoint, PivotPoint::Median);
    EXPECT_EQ(model.gridSizeIndex, 1U);
    EXPECT_EQ(model.angleStepIndex, 3U);
    EXPECT_TRUE(model.objectModeActive);
    EXPECT_TRUE(model.gridSnap);
    EXPECT_TRUE(model.angleSnap);
    EXPECT_FALSE(model.vertexSnap);
    EXPECT_FALSE(model.surfaceSnap);
    EXPECT_FALSE(model.lockSelection);
}

TEST(EditorContextToolbarContract, DefaultsPageToolbarToMaterialsGraph) {
    const PageContextToolbarDesc desc{
        .uiScale = duct::test::MakeLayoutScale(),
    };

    EXPECT_EQ(desc.page, WorkspacePage::Materials);
    EXPECT_EQ(desc.activeMode, 0U);
    EXPECT_TRUE(desc.interactionEnabled);
}

TEST(EditorContextToolbarContract, StoresEveryTypedIntentWithoutPreviewTypes) {
    const ContextToolbarResult result{
        .intents =
            {
                ActivateObjectModeIntent{},
                SelectCoordinateSpaceIntent{CoordinateSpace::Local},
                SelectPivotPointIntent{PivotPoint::Active},
                SetGridSizeIntent{2U},
                SetAngleStepIntent{4U},
                ToggleSceneContextOptionIntent{SceneContextOption::SurfaceSnap},
                SelectPageModeIntent{WorkspacePage::Profiler, 2U},
            },
    };

    ASSERT_EQ(result.intents.size(), 7U);
    EXPECT_TRUE(std::holds_alternative<ActivateObjectModeIntent>(result.intents[0]));
    EXPECT_TRUE(std::holds_alternative<SelectCoordinateSpaceIntent>(result.intents[1]));
    EXPECT_TRUE(std::holds_alternative<SelectPivotPointIntent>(result.intents[2]));
    EXPECT_TRUE(std::holds_alternative<SetGridSizeIntent>(result.intents[3]));
    EXPECT_TRUE(std::holds_alternative<SetAngleStepIntent>(result.intents[4]));
    EXPECT_TRUE(std::holds_alternative<ToggleSceneContextOptionIntent>(result.intents[5]));
    EXPECT_TRUE(std::holds_alternative<SelectPageModeIntent>(result.intents[6]));
}

namespace {

constexpr const char* kToolbarWindow = "context toolbar interaction";

class ContextToolbarInteraction : public ::testing::TestWithParam<float> {
  protected:
    dgui::test::ImGuiContextGuard native_{1200.0F, 700.0F};
    duct::tests::ui_draw::Context fixture_;
    dgui::Runtime runtime_;
    SceneContextToolbarModel model_{.selectedTool = SceneTool::Move};

    float scale_ = 1.0F;
    void SetUp() override {
        scale_ = GetParam();
        ASSERT_TRUE(fixture_
                        .Initialize({.themeUserScale = scale_,
                                     .drawScale = {.userScale = scale_, .fontRasterScale = scale_}})
                        .IsOk());
    }

    auto Draw() -> Result<ContextToolbarResult> {
        dgui::test::ImGuiWindowScope window{kToolbarWindow, 1200.0F, 700.0F};
        DUCT_TRY_ASSIGN(auto frame, dgui::test::BeginFrame(runtime_, fixture_.ui));
        DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
        DUCT_TRY_ASSIGN(auto tooltipCanvas,
                        dgui::Canvas::Create(frame, dgui::CanvasLayer::Foreground));
        const auto& theme = *fixture_.theme.Current();
        DUCT_TRY_ASSIGN(
            auto result,
            DrawSceneContextToolbar(
                canvas, frame.Context(),
                {.rect = {{10.0F * scale_, 10.0F * scale_}, {790.0F * scale_, 42.0F * scale_}},
                 .model = model_,
                 .fonts = {.body = theme.fonts[static_cast<std::size_t>(ui_theme::FontRole::Body)],
                           .annotation = theme.fonts[static_cast<std::size_t>(
                               ui_theme::FontRole::Annotation)]},
                 .tooltipCanvas = &tooltipCanvas,
                 .uiScale = duct::test::MakeLayoutScale(scale_ == 1.0F
                                                            ? ui_runtime::UserScale::Percent100
                                                            : ui_runtime::UserScale::Percent150)}));
        DUCT_TRY_ASSIGN([[maybe_unused]] auto ended, frame.End());
        return Result<ContextToolbarResult>::Ok(std::move(result));
    }

    auto IconRect(ui_theme::EditorIconRole role, const char* windowName = kToolbarWindow)
        -> std::optional<dgui::Rect> {
        const auto icon = fixture_.icons.Icon(role);
        if (icon.IsErr())
            return std::nullopt;
        const auto& uv = icon.Unwrap().uv;
        return dgui::test::FindWindowIconRect(windowName, {uv.u0, uv.v0, uv.u1, uv.v1});
    }

    auto Click(dgui::Rect rect) -> Result<ContextToolbarResult> {
        dgui::test::QueueMousePosition((rect.min.x + rect.max.x) * 0.5F,
                                       (rect.min.y + rect.max.y) * 0.5F);
        DUCT_TRY_ASSIGN(auto hovered, Draw());
        EXPECT_TRUE(hovered.intents.empty());
        dgui::test::QueuePrimaryMouseButton(true);
        DUCT_TRY_ASSIGN(auto pressed, Draw());
        EXPECT_TRUE(pressed.intents.empty());
        dgui::test::QueuePrimaryMouseButton(false);
        return Draw();
    }
};

TEST_P(ContextToolbarInteraction, SpaceToggleDisplaysStateAndCommitsOppositeSpaceOnce) {
    for (const auto space : {CoordinateSpace::World, CoordinateSpace::Local}) {
        model_.coordinateSpace = space;
        ASSERT_TRUE(Draw().IsOk());
        const auto role = space == CoordinateSpace::World ? ui_theme::EditorIconRole::EditorWorld
                                                          : ui_theme::EditorIconRole::EditorLocal;
        const auto rect = IconRect(role);
        ASSERT_TRUE(rect.has_value());
        EXPECT_FLOAT_EQ(rect->Width(), 18.0F * scale_);
        const auto pivot = IconRect(ui_theme::EditorIconRole::EditorPivotMedian);
        ASSERT_TRUE(pivot.has_value());
        EXPECT_LT(pivot->max.x - rect->min.x, 70.0F * scale_);
        auto clicked = Click(*rect);
        ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
        ASSERT_EQ(clicked.Unwrap().intents.size(), 1U);
        const auto* intent = std::get_if<SelectCoordinateSpaceIntent>(&clicked.Unwrap().intents[0]);
        ASSERT_NE(intent, nullptr);
        EXPECT_EQ(intent->space, space == CoordinateSpace::World ? CoordinateSpace::Local
                                                                 : CoordinateSpace::World);
        EXPECT_EQ(model_.coordinateSpace, space);
        auto following = Draw();
        ASSERT_TRUE(following.IsOk());
        EXPECT_TRUE(following.Unwrap().intents.empty());
    }
}

TEST_P(ContextToolbarInteraction, PivotPopupShowsIconsAndFullLabelsAndCommitsSelectionOnce) {
    ASSERT_TRUE(Draw().IsOk());
    const auto trigger = IconRect(ui_theme::EditorIconRole::EditorPivotMedian);
    ASSERT_TRUE(trigger.has_value());
    auto opened = Click(*trigger);
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_TRUE(opened.Unwrap().intents.empty());
    ASSERT_TRUE(Draw().IsOk());
    const auto popup = dgui::test::OpenPopupWindowName();
    ASSERT_TRUE(popup.has_value());
    const auto& theme = *fixture_.theme.Current();
    const float fontSize = theme.fonts[static_cast<std::size_t>(ui_theme::FontRole::Body)].sizePx;
    const auto textColor =
        dgui::PackColor(theme.colors[static_cast<std::size_t>(ui_theme::ColorRole::TextPrimary)]);
    for (const auto label : {"Median Point", "Active Element", "Individual Origins"}) {
        const auto records =
            dgui::test::RecordWindowLabelDrawCommands(label, fontSize, popup->c_str());
        ASSERT_EQ(records.size(), 1U) << label;
        EXPECT_EQ(records[0].textColor, textColor);
        EXPECT_FLOAT_EQ(records[0].clipRect[3] - records[0].clipRect[1], 24.0F * scale_);
    }
    for (const auto role :
         {ui_theme::EditorIconRole::EditorPivotMedian, ui_theme::EditorIconRole::EditorPivotActive,
          ui_theme::EditorIconRole::EditorPivotIndividual})
        EXPECT_TRUE(IconRect(role, popup->c_str()).has_value());
    const auto rows =
        dgui::test::RecordWindowLabelDrawCommands("Active Element", fontSize, popup->c_str());
    ASSERT_EQ(rows.size(), 1U);
    const auto& row = rows[0].clipRect;
    auto selected = Click({{row[0], row[1]}, {row[2], row[3]}});
    ASSERT_TRUE(selected.IsOk()) << selected.GetError().Message();
    ASSERT_EQ(selected.Unwrap().intents.size(), 1U);
    const auto* intent = std::get_if<SelectPivotPointIntent>(&selected.Unwrap().intents[0]);
    ASSERT_NE(intent, nullptr);
    EXPECT_EQ(intent->point, PivotPoint::Active);
    EXPECT_EQ(model_.pivotPoint, PivotPoint::Median);
    auto following = Draw();
    ASSERT_TRUE(following.IsOk());
    EXPECT_TRUE(following.Unwrap().intents.empty());
    EXPECT_FALSE(dgui::test::HasOpenPopup());
    model_.pivotPoint = intent->point;
    ASSERT_TRUE(Draw().IsOk());
    EXPECT_TRUE(IconRect(ui_theme::EditorIconRole::EditorPivotActive).has_value());
}

TEST_P(ContextToolbarInteraction, DisabledSpaceAndPivotDoNotSubmitOrOpenPopup) {
    model_.coordinateSpaceEnabled = false;
    model_.pivotPointEnabled = false;
    ASSERT_TRUE(Draw().IsOk());
    for (const auto role :
         {ui_theme::EditorIconRole::EditorWorld, ui_theme::EditorIconRole::EditorPivotMedian}) {
        const auto rect = IconRect(role);
        ASSERT_TRUE(rect.has_value());
        auto clicked = Click(*rect);
        ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
        EXPECT_TRUE(clicked.Unwrap().intents.empty());
        EXPECT_FALSE(dgui::test::HasOpenPopup());
    }
}

INSTANTIATE_TEST_SUITE_P(UiScale, ContextToolbarInteraction, ::testing::Values(1.0F, 1.5F));

} // namespace

} // namespace duct::editor::test
