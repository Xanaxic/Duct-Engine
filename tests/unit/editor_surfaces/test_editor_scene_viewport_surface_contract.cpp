#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"
#include "tests/shared/ui_draw_test_support.h"
#include "tests/support/ui_layout_scale_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>

namespace {

using namespace duct::editor;

constexpr std::array kCells{
    ::duct::editor::scene_viewport::CellModel{"perspective", "Perspective"},
    ::duct::editor::scene_viewport::CellModel{"top", "Top"},
    ::duct::editor::scene_viewport::CellModel{"front", "Front"},
    ::duct::editor::scene_viewport::CellModel{"right", "Right"},
};
constexpr std::array<std::string_view, 3> kStats{"144 FPS", "2.84 M tris", "1,126 draws"};

[[nodiscard]] auto ValidModel() -> ::duct::editor::scene_viewport::Model {
    return {.cells = kCells,
            .activeCellId = "perspective",
            .stats = kStats,
            .toolLabel = "SELECT",
            .coordinateSummary = "OBJECT · WORLD  /  Grid 16 cm  Angle 15°"};
}

[[nodiscard]] auto ValidLayout() -> ::duct::editor::scene_viewport::Layout {
    return {
        .viewport = {.min = {.x = 100.0F, .y = 100.0F}, .max = {.x = 1100.0F, .y = 700.0F}},
        .cells = {{{.min = {.x = 100.0F, .y = 100.0F}, .max = {.x = 599.0F, .y = 399.0F}},
                   {.min = {.x = 601.0F, .y = 100.0F}, .max = {.x = 1100.0F, .y = 399.0F}},
                   {.min = {.x = 100.0F, .y = 401.0F}, .max = {.x = 599.0F, .y = 700.0F}},
                   {.min = {.x = 601.0F, .y = 401.0F}, .max = {.x = 1100.0F, .y = 700.0F}}}},
    };
}

TEST(EditorSceneViewportContract, RequiresStableCellsAndCompleteHudText) {
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidateModel(ValidModel()).IsOk());

    auto missingActive = ValidModel();
    missingActive.activeCellId = "missing";
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidateModel(missingActive).IsErr());

    constexpr std::array duplicateCells{
        ::duct::editor::scene_viewport::CellModel{"perspective", "Perspective"},
        ::duct::editor::scene_viewport::CellModel{"perspective", "Top"},
        ::duct::editor::scene_viewport::CellModel{"front", "Front"},
        ::duct::editor::scene_viewport::CellModel{"right", "Right"},
    };
    auto duplicate = ValidModel();
    duplicate.cells = duplicateCells;
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidateModel(duplicate).IsErr());

    auto invalidMode = ValidModel();
    invalidMode.layoutMode = static_cast<::duct::editor::scene_viewport::LayoutMode>(255);
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidateModel(invalidMode).IsErr());
}

TEST(EditorSceneViewportContract, SplitRatiosSetCellExtentsAndPreserveTheGap) {
    duct::dgui::test::ImGuiContextGuard native{1200, 800};
    duct::dgui::test::ImGuiWindowScope window{"viewport ratios", 1200, 800};
    for (const auto mode :
         {scene_viewport::LayoutMode::TwoColumns, scene_viewport::LayoutMode::TwoRows,
          scene_viewport::LayoutMode::Three, scene_viewport::LayoutMode::Four}) {
        auto model = ValidModel();
        model.layoutMode = mode;
        const auto built =
            scene_viewport::BuildPaneGeometry({.contentRect = ValidLayout().viewport,
                                               .splitRatios = {0.25F, 0.75F},
                                               .model = model,
                                               .fonts = {.body = {{1, 1}, 11.0F}},
                                               .uiScale = duct::test::MakeLayoutScale()});
        ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
        const auto& cells = built.Unwrap().cells;
        if (mode == scene_viewport::LayoutMode::TwoRows) {
            EXPECT_FLOAT_EQ(cells[0].imageRect.Width(), 1000);
            EXPECT_FLOAT_EQ(cells[0].imageRect.Height(), 448.5F);
            EXPECT_FLOAT_EQ(cells[1].imageRect.Height(), 149.5F);
            EXPECT_FLOAT_EQ(cells[1].imageRect.min.y - cells[0].imageRect.max.y, 2);
        } else {
            EXPECT_FLOAT_EQ(cells[0].imageRect.Width(), 249.5F);
            EXPECT_FLOAT_EQ(cells[1].imageRect.Width(), 748.5F);
            EXPECT_FLOAT_EQ(cells[1].imageRect.min.x - cells[0].imageRect.max.x, 2);
            EXPECT_FLOAT_EQ(cells[0].imageRect.Height(),
                            mode == scene_viewport::LayoutMode::Four ? 448.5F : 600);
            if (mode != scene_viewport::LayoutMode::TwoColumns) {
                EXPECT_FLOAT_EQ(cells[1].imageRect.Height(), 448.5F);
                EXPECT_FLOAT_EQ(cells[2].imageRect.Height(), 149.5F);
                EXPECT_FLOAT_EQ(cells[2].imageRect.min.y - cells[1].imageRect.max.y, 2);
            }
        }
    }
}

TEST(EditorSceneViewportContract, PassiveShrinkKeepsRatiosAndNonnegativeCells) {
    duct::dgui::test::ImGuiContextGuard native{1200, 800};
    duct::dgui::test::ImGuiWindowScope window{"viewport shrink", 1200, 800};
    for (const float width : {1.0F, 20.0F, 200.0F}) {
        auto model = ValidModel();
        model.layoutMode = scene_viewport::LayoutMode::Four;
        const auto built =
            scene_viewport::BuildPaneGeometry({.contentRect = {{100, 100}, {100 + width, 110}},
                                               .splitRatios = {0.2F, 0.8F},
                                               .model = model,
                                               .fonts = {.body = {{1, 1}, 11.0F}},
                                               .uiScale = duct::test::MakeLayoutScale()});
        ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
        for (const auto& cell : built.Unwrap().cells) {
            EXPECT_GE(cell.imageRect.Width(), 0);
            EXPECT_GE(cell.imageRect.Height(), 0);
        }
        EXPECT_NEAR(built.Unwrap().cells[0].imageRect.Width(), std::max(0.0F, width - 2.0F) * 0.2F,
                    0.00001F);
    }
}

TEST(EditorSceneViewportContract, CapturedCrossClampsBothAxesBeforeDrawingAndReleasesOnce) {
    duct::dgui::test::ImGuiContextGuard native{1200, 800};
    duct::tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture
                    .Initialize({.themeUserScale = 1.5F,
                                 .drawScale = {.userScale = 1.5F, .fontRasterScale = 1.5F}})
                    .IsOk());
    duct::dgui::Runtime runtime;
    duct::dgui::test::ImGuiWindowScope window{"viewport cross", 1200, 800};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk());
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk());
    auto canvas = std::move(canvasResult).Unwrap();
    auto model = ValidModel();
    model.layoutMode = scene_viewport::LayoutMode::Four;
    const auto font = frame.Context().ResolveFont(duct::ui_theme::FontRole::Body).Unwrap();
    const auto drawn = scene_viewport::DrawPane(
        canvas, {.contentRect = ValidLayout().viewport,
                 .splitterGesture =
                     scene_viewport::SplitterGesture{.layoutMode = scene_viewport::LayoutMode::Four,
                                                     .axes = scene_viewport::SplitterAxes::Both,
                                                     .anchorPointer = {600, 400}},
                 .model = model,
                 .fonts = {.body = font},
                 .uiScale = duct::test::MakeLayoutScale(duct::ui_runtime::UserScale::Percent150),
                 .input = {.primaryPointerReleased = true,
                           .pointerPositionValid = true,
                           .pointerPosition = {-500, 2000}},
                 .context = &frame.Context()});
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_NEAR(drawn.Unwrap().cells[0].imageRect.Width(), 180, 0.0001F);
    EXPECT_NEAR(drawn.Unwrap().cells[2].imageRect.Height(), 180, 0.0001F);
    EXPECT_TRUE(drawn.Unwrap().chromePointerClaimed);
    ASSERT_EQ(drawn.Unwrap().intents.size(), 1U);
    const auto* committed =
        std::get_if<scene_viewport::ResizeSplitterIntent>(&drawn.Unwrap().intents[0]);
    ASSERT_NE(committed, nullptr);
    EXPECT_EQ(committed->phase, scene_viewport::SplitterPhase::Commit);
    EXPECT_EQ(committed->gesture.axes, scene_viewport::SplitterAxes::Both);
    EXPECT_EQ(GImGui->MouseCursor, ImGuiMouseCursor_ResizeAll);
    ASSERT_TRUE(frame.End().IsOk());
}

TEST(EditorSceneViewportContract, CapturedSplitterWithoutAreaReleasesWithoutResizeFeedback) {
    duct::dgui::test::ImGuiContextGuard native{1200, 800};
    duct::tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    duct::dgui::Runtime runtime;
    duct::dgui::test::ImGuiWindowScope window{"viewport narrow column", 1200, 800};
    auto frame = duct::dgui::test::BeginFrame(runtime, fixture.ui).Unwrap();
    auto canvas = duct::dgui::Canvas::Create(frame).Unwrap();
    auto model = ValidModel();
    model.layoutMode = scene_viewport::LayoutMode::Three;
    // Passive shrinking removes the right column's area while its Y splitter is captured.
    const auto drawn = scene_viewport::DrawPane(
        canvas,
        {.contentRect = {{100, 100}, {101, 700}},
         .splitterGesture =
             scene_viewport::SplitterGesture{.layoutMode = scene_viewport::LayoutMode::Three,
                                             .axes = scene_viewport::SplitterAxes::Y,
                                             .anchorPointer = {100, 400}},
         .model = model,
         .fonts = {.body = frame.Context().ResolveFont(duct::ui_theme::FontRole::Body).Unwrap()},
         .uiScale = duct::test::MakeLayoutScale(),
         .input = {.primaryPointerReleased = true,
                   .pointerPositionValid = true,
                   .pointerPosition = {100, 400}},
         .context = &frame.Context()});
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_EQ(drawn.Unwrap().cells[1].imageRect.Width(), 0.0F);
    EXPECT_TRUE(drawn.Unwrap().chromePointerClaimed);
    ASSERT_EQ(drawn.Unwrap().intents.size(), 1U);
    EXPECT_EQ(std::get<scene_viewport::ResizeSplitterIntent>(drawn.Unwrap().intents[0]).phase,
              scene_viewport::SplitterPhase::Commit);
    EXPECT_EQ(GImGui->MouseCursor, ImGuiMouseCursor_Arrow);
    ASSERT_TRUE(frame.End().IsOk());
}

TEST(EditorSceneViewportContract, RequiresFourContainedNonOverlappingCells) {
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidateLayout(ValidLayout()).IsOk());

    auto overlapping = ValidLayout();
    overlapping.cells[1].min.x = 500.0F;
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidateLayout(overlapping).IsErr());

    auto outside = ValidLayout();
    outside.cells[3].max.x = 1101.0F;
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidateLayout(outside).IsErr());
}

TEST(EditorSceneViewportContract, LayoutChromeOccupiesPointerAndCanvasCenterDoesNot) {
    duct::dgui::test::ImGuiContextGuard native{1200, 800};
    duct::dgui::test::ImGuiWindowScope window{"viewport chrome", 1200, 800};
    const auto layout = ValidLayout();
    auto model = ValidModel();
    model.layoutControlEnabled = false;
    const auto scale = duct::test::MakeLayoutScale();
    const auto built =
        scene_viewport::BuildChromeRects(layout, model, {.body = {{1, 1}, 11.0F}}, scale);
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    const auto& chrome = built.Unwrap();

    EXPECT_TRUE(::duct::editor::scene_viewport::ChromeContainsPointer(
        chrome, {.x = layout.viewport.max.x - 30.0F, .y = layout.viewport.min.y + 10.0F}));
    EXPECT_FALSE(::duct::editor::scene_viewport::ChromeContainsPointer(
        chrome, {.x = layout.viewport.min.x + layout.viewport.Width() * 0.5F,
                 .y = layout.viewport.min.y + 10.0F}));
    EXPECT_FALSE(::duct::editor::scene_viewport::ChromeContainsPointer(
        chrome, {.x = layout.viewport.min.x + layout.viewport.Width() * 0.5F,
                 .y = layout.viewport.min.y + layout.viewport.Height() * 0.5F}));
}

TEST(EditorSceneViewportContract, IconOnlyLayoutControlDrawsItsNameAfterDwell) {
    duct::dgui::test::ImGuiContextGuard native{1200, 800};
    duct::tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    duct::dgui::Runtime runtime;
    duct::dgui::Rect target;
    const auto draw = [&]() -> duct::Result<void> {
        duct::dgui::test::ImGuiWindowScope window{"viewport tooltip", 1200, 800};
        DUCT_TRY_ASSIGN(auto frame, duct::dgui::test::BeginFrame(runtime, fixture.ui));
        DUCT_TRY(frame.ObserveSemanticTarget("editor.scene_viewport.layout"));
        DUCT_TRY_ASSIGN(auto canvas, duct::dgui::Canvas::Create(frame));
        DUCT_TRY_ASSIGN(auto body, frame.Context().ResolveFont(duct::ui_theme::FontRole::Body));
        DUCT_TRY_ASSIGN(auto drawn,
                        scene_viewport::Draw(canvas, {.layout = ValidLayout(),
                                                      .model = ValidModel(),
                                                      .fonts = {.body = body},
                                                      .uiScale = duct::test::MakeLayoutScale(),
                                                      .context = frame.Context()}));
        EXPECT_TRUE(drawn.intents.empty());
        DUCT_TRY_ASSIGN(const auto observed, frame.ObservedSemanticTarget());
        target = observed.logicalRect;
        DUCT_TRY_ASSIGN([[maybe_unused]] auto ended, frame.End());
        return duct::Result<void>::Ok();
    };
    ASSERT_TRUE(draw().IsOk());
    duct::dgui::test::SetFrameDelta(0.1F);
    duct::dgui::test::QueueMousePosition((target.min.x + target.max.x) / 2,
                                         (target.min.y + target.max.y) / 2);
    for (int i = 0; i < 5; ++i) {
        ASSERT_TRUE(draw().IsOk());
        EXPECT_EQ(duct::dgui::test::ForegroundDrawListVertexCount(), 0U);
    }
    ASSERT_TRUE(draw().IsOk());
    EXPECT_GT(duct::dgui::test::ForegroundDrawListVertexCount(), 0U);
}

TEST(EditorSceneViewportContract, HiddenSplitControlDoesNotClaimItsFormerHitArea) {
    duct::dgui::test::ImGuiContextGuard native{1200, 800};
    duct::dgui::test::ImGuiWindowScope window{"viewport chrome", 1200, 800};
    const auto layout = ValidLayout();
    auto model = ValidModel();
    model.splitLayoutControlEnabled = false;
    const auto built = scene_viewport::BuildChromeRects(layout, model, {.body = {{1, 1}, 11.0F}},
                                                        duct::test::MakeLayoutScale());
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    EXPECT_FALSE(scene_viewport::ChromeContainsPointer(
        built.Unwrap(), {.x = layout.viewport.max.x - 30, .y = layout.viewport.min.y + 10}));
    EXPECT_TRUE(scene_viewport::ChromeContainsPointer(
        built.Unwrap(), {.x = layout.viewport.min.x + 20, .y = layout.viewport.min.y + 10}));
}

TEST(EditorSceneViewportContract, CellImageDoesNotClaimChrome) {
    duct::dgui::test::ImGuiContextGuard native{1200, 800};
    duct::dgui::test::ImGuiWindowScope window{"viewport chrome", 1200, 800};
    const auto layout = ValidLayout();
    auto model = ValidModel();
    model.layoutMode = ::duct::editor::scene_viewport::LayoutMode::Four;
    model.layoutControlEnabled = false;
    const auto scale = duct::test::MakeLayoutScale();
    const auto built =
        scene_viewport::BuildChromeRects(layout, model, {.body = {{1, 1}, 11.0F}}, scale);
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    const auto& chrome = built.Unwrap();
    const duct::dgui::Vec2 cellCenter{
        .x = (layout.cells[0].min.x + layout.cells[0].max.x) * 0.5F,
        .y = (layout.cells[0].min.y + layout.cells[0].max.y) * 0.5F,
    };

    EXPECT_FALSE(::duct::editor::scene_viewport::ChromeContainsPointer(chrome, cellCenter));

    model.layoutControlEnabled = true;
    EXPECT_FALSE(::duct::editor::scene_viewport::ChromeContainsPointer(chrome, cellCenter));
    EXPECT_TRUE(::duct::editor::scene_viewport::ChromeContainsPointer(
        chrome, {.x = layout.cells[1].min.x + 12.0F, .y = layout.cells[1].min.y + 12.0F}));
}

TEST(EditorSceneViewportContract, RenderModeMenuCommitsOnlyAvailableChoices) {
    for (const bool available : {false, true}) {
        SCOPED_TRACE(available);
        duct::dgui::test::ImGuiContextGuard native{1200, 800};
        duct::tests::ui_draw::Context fixture;
        ASSERT_TRUE(fixture.Initialize().IsOk());
        duct::dgui::Runtime runtime;
        auto model = ValidModel();
        model.wireframeAvailable = available;
        float triggerX = 0;
        float headingHeight = 0;
        const auto draw = [&]() -> duct::Result<scene_viewport::DrawResult> {
            duct::dgui::test::ImGuiWindowScope window{"viewport render modes", 1200, 800};
            DUCT_TRY_ASSIGN(auto frame, duct::dgui::test::BeginFrame(runtime, fixture.ui));
            DUCT_TRY_ASSIGN(auto canvas, duct::dgui::Canvas::Create(frame));
            DUCT_TRY_ASSIGN(auto font, frame.Context().ResolveFont(duct::ui_theme::FontRole::Body));
            DUCT_TRY_ASSIGN(auto projectionSize, canvas.MeasureText(font, "Perspective"));
            DUCT_TRY_ASSIGN(auto modeSize, canvas.MeasureText(font, "Lit"));
            DUCT_TRY_ASSIGN(auto annotation,
                            frame.Context().ResolveFont(duct::ui_theme::FontRole::Annotation));
            headingHeight = annotation.sizePx + 8.0F;
            triggerX = ValidLayout().viewport.min.x + 8 + projectionSize.x + 19 + 4 +
                       (modeSize.x + 19) * 0.5F;
            auto result = scene_viewport::Draw(canvas, {.layout = ValidLayout(),
                                                        .model = model,
                                                        .fonts = {.body = font},
                                                        .uiScale = duct::test::MakeLayoutScale(),
                                                        .context = frame.Context()});
            DUCT_TRY_ASSIGN(auto completed, frame.End());
            (void)completed;
            return result;
        };
        ASSERT_TRUE(draw().IsOk());
        duct::dgui::test::QueueMousePosition(triggerX, 117);
        duct::dgui::test::QueuePrimaryMouseButton(true);
        ASSERT_TRUE(draw().IsOk());
        duct::dgui::test::QueuePrimaryMouseButton(false);
        ASSERT_TRUE(draw().IsOk());
        ASSERT_TRUE(draw().IsOk());
        const ImGuiWindow* popup = nullptr;
        for (const auto* window : GImGui->Windows) {
            if ((window->Flags & ImGuiWindowFlags_Popup) != 0) {
                popup = window;
                break;
            }
        }
        ASSERT_NE(popup, nullptr);
        const float x = (popup->WorkRect.Min.x + popup->WorkRect.Max.x) * 0.5F;
        const float y = popup->Pos.y + 4.0F + headingHeight + 24.0F * 1.5F;
        duct::dgui::test::QueueMousePosition(x, y);
        duct::dgui::test::QueuePrimaryMouseButton(true);
        ASSERT_TRUE(draw().IsOk());
        duct::dgui::test::QueuePrimaryMouseButton(false);
        auto result = draw();
        ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
        if (available) {
            ASSERT_EQ(result.Unwrap().intents.size(), 1U);
            const auto* mode =
                std::get_if<scene_viewport::SetRenderModeIntent>(&result.Unwrap().intents.front());
            ASSERT_NE(mode, nullptr);
            EXPECT_EQ(mode->slot, 0U);
            EXPECT_EQ(mode->renderMode, scene_viewport::RenderMode::Wireframe);
        } else {
            EXPECT_TRUE(result.Unwrap().intents.empty());
        }
    }
}

TEST(EditorSceneViewportContract, ProjectionRowsAndLayoutSelectShareTheTopBaseline) {
    const auto layout = ValidLayout();
    auto model = ValidModel();
    model.layoutMode = scene_viewport::LayoutMode::Four;
    for (const auto userScale :
         {duct::ui_runtime::UserScale::Percent100, duct::ui_runtime::UserScale::Percent150}) {
        const auto scale = duct::test::MakeLayoutScale(userScale);
        duct::dgui::test::ImGuiContextGuard native{1200, 800};
        duct::tests::ui_draw::Context fixture;
        ASSERT_TRUE(fixture
                        .Initialize({.themeUserScale = scale.Value(),
                                     .drawScale = {.userScale = scale.Value(),
                                                   .fontRasterScale = scale.Value()}})
                        .IsOk());
        duct::dgui::Runtime runtime;
        duct::dgui::test::ImGuiWindowScope window{"viewport chrome", 1200, 800};
        auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
        ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
        auto frame = std::move(frameResult).Unwrap();
        const auto font = frame.Context().ResolveFont(duct::ui_theme::FontRole::Body);
        ASSERT_TRUE(font.IsOk());
        auto canvasResult = duct::dgui::Canvas::Create(frame);
        ASSERT_TRUE(canvasResult.IsOk());
        auto canvas = std::move(canvasResult).Unwrap();
        for (const auto& active : kCells) {
            model.activeCellId = active.stableId;
            const auto built =
                scene_viewport::BuildChromeRects(layout, model, {.body = font.Unwrap()}, scale);
            ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
            const auto& chrome = built.Unwrap();
            EXPECT_FLOAT_EQ(layout.viewport.max.x - chrome[0].max.x, 10.0F * scale.Value());
            EXPECT_FLOAT_EQ(chrome[0].Width(), 40.0F * scale.Value());
            EXPECT_FLOAT_EQ(chrome[1].min.y, chrome[0].min.y);
            EXPECT_FLOAT_EQ(chrome[2].min.y, chrome[0].min.y);
            EXPECT_FLOAT_EQ(chrome[3].min.y - layout.cells[2].min.y,
                            chrome[0].min.y - layout.viewport.min.y);
            EXPECT_FLOAT_EQ(chrome[4].min.y - layout.cells[3].min.y,
                            chrome[0].min.y - layout.viewport.min.y);
            EXPECT_FLOAT_EQ(chrome[0].Height(), 18.0F * scale.Value());
            const auto top = canvas.MeasureText(font.Unwrap(), "Top");
            const auto lit = canvas.MeasureText(font.Unwrap(), "Lit");
            ASSERT_TRUE(top.IsOk());
            ASSERT_TRUE(lit.IsOk());
            if (active.stableId != "top") {
                EXPECT_NEAR(chrome[2].Width(),
                            top.Unwrap().x + lit.Unwrap().x +
                                (19.0F + 4.0F + 19.0F) * scale.Value(),
                            0.001F);
                EXPECT_FALSE(scene_viewport::ChromeContainsPointer(
                    chrome, {chrome[2].max.x + 2.0F, chrome[2].min.y + 9.0F * scale.Value()}));
            }
            EXPECT_FALSE(scene_viewport::ChromeContainsPointer(chrome, {.x = 600, .y = 110}));
            const auto drawn = scene_viewport::Draw(canvas, {.layout = layout,
                                                             .model = model,
                                                             .fonts = {.body = font.Unwrap()},
                                                             .uiScale = scale,
                                                             .context = frame.Context()});
            ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
            const auto records =
                duct::dgui::test::RecordWindowLabelDrawCommands("Top", font.Unwrap().sizePx);
            ASSERT_FALSE(records.empty());
            EXPECT_NEAR(records.back().clipRect[0], layout.cells[1].min.x + 8.0F * scale.Value(),
                        1.0F);
            EXPECT_NEAR(records.back().clipRect[2] - records.back().clipRect[0],
                        top.Unwrap().x + 4.0F * scale.Value(), 1.0F);
        }
        ASSERT_TRUE(frame.End().IsOk());
    }
}

} // namespace
