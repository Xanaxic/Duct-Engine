#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_surfaces/editor_profiler_surface.h"
#include "tests/shared/ui_draw_test_support.h"
#include "tests/support/ui_layout_scale_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include <gtest/gtest.h>

namespace duct::editor::test {

namespace {
class ProfilerInteractionTest : public ::testing::Test {
  protected:
    dgui::test::ImGuiContextGuard native_{
        1600, 900, 11, DUCT_REPO_ROOT "/resources/engine/ui/fonts/Inter-Regular.ttf", nullptr};
    tests::ui_draw::Context fixture_;
    dgui::Runtime runtime_;
    dgui::Color textColor_ = 0, accentColor_ = 0;
    dgui::Color raisedColor_ = 0, selectedColor_ = 0, borderStrongColor_ = 0;
    const profiler::Frame sample_{
        .serial = 1731000,
        .startMs = 100,
        .intervalMs = 8.6,
        .workMs = 4,
        .gpu = profiler::GpuFrame{.durationMs = .15,
                                  .calibrated = true,
                                  .passes = {{"scene_color/editor.viewport.0",
                                              duct::profiler::Owner::Scene, .07, .001}}}};
    profiler::Model model_{.frames = {&sample_},
                           .displayFrames = {&sample_},
                           .rows = {{.name = "scene_color/editor.viewport.0",
                                     .avg = .001,
                                     .share = 100,
                                     .frameCount = 1,
                                     .instances = {{1731000, profiler::EventKind::Pass, 0}}}},
                           .passRows = {"scene_color/editor.viewport.0"},
                           .range = {1731000, 1731000},
                           .stats = {.intervalMs = 8.6, .workMs = 4, .gpuMs = .15},
                           .mode = "Edit",
                           .backend = "Vulkan",
                           .gpuStatus = profiler::GpuStatus::Ready};

    void SetUp() override {
        ASSERT_TRUE(fixture_.Initialize().IsOk());
        model_.passDisplayNames = {
            {"scene_color/editor.viewport.0", "scene_color/editor.viewport.0"}};
    }
    auto Draw(profiler::State state, dgui::InputState input = {}, float width = 1600)
        -> Result<profiler::DrawResult> {
        dgui::test::ImGuiWindowScope window{"profiler interaction", 1600, 900,
                                            ImGuiWindowFlags_NoScrollbar |
                                                ImGuiWindowFlags_NoScrollWithMouse};
        DUCT_TRY_ASSIGN(auto frame, dgui::test::BeginFrame(runtime_, fixture_.ui));
        DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
        DUCT_TRY_ASSIGN(auto tooltipCanvas,
                        dgui::Canvas::Create(frame, dgui::CanvasLayer::Foreground));
        DUCT_TRY_ASSIGN(textColor_,
                        frame.Context().ResolveColor(ui_theme::ColorRole::SurfaceChrome));
        DUCT_TRY_ASSIGN(accentColor_, frame.Context().ResolveColor(ui_theme::ColorRole::Accent));
        DUCT_TRY_ASSIGN(raisedColor_,
                        frame.Context().ResolveColor(ui_theme::ColorRole::SurfaceRaised));
        DUCT_TRY_ASSIGN(selectedColor_,
                        frame.Context().ResolveColor(ui_theme::ColorRole::SurfaceSelected));
        DUCT_TRY_ASSIGN(borderStrongColor_,
                        frame.Context().ResolveColor(ui_theme::ColorRole::BorderStrong));
        auto result = profiler::Draw(canvas, frame.Context(),
                                     {.rect = {{.25F, .25F}, {width + .25F, 900}},
                                      .model = &model_,
                                      .state = std::move(state),
                                      .input = input,
                                      .scale = duct::test::MakeLayoutScale(),
                                      .keyboardFocused = true,
                                      .tooltipCanvas = &tooltipCanvas});
        DUCT_TRY_ASSIGN(auto ended, frame.End());
        (void)ended;
        return result;
    }
    auto State() const -> profiler::State {
        return {.timelineSerial = sample_.serial, .axisStartMs = 100, .axisSpanMs = 8.6};
    }
    auto DrawHover(profiler::State state, dgui::InputState input) -> Result<profiler::DrawResult> {
        dgui::test::SetFrameDelta(0.1F);
        for (int i = 0; i < 5; ++i) {
            DUCT_TRY_ASSIGN([[maybe_unused]] auto frame, Draw(state, input));
            EXPECT_EQ(dgui::test::ForegroundDrawListVertexCount(), 0U);
        }
        return Draw(std::move(state), input);
    }
};
} // namespace

TEST_F(ProfilerInteractionTest, SplitterFeedbackIsHiddenAtRestAndUsesWorkspaceHoverAndDragStates) {
    dgui::test::QueueMousePosition(-20, -20);
    auto initial = Draw(State());
    ASSERT_TRUE(initial.IsOk());
    const auto splitter = initial.Unwrap().geometry.splitters[1];
    const auto hasFeedback = [&](dgui::Color color) {
        const auto colors = dgui::test::WindowDrawListColors("profiler interaction");
        for (std::size_t i = 0; i + 3 < colors.size(); ++i) {
            const auto quad = dgui::test::WindowDrawListQuadAt("profiler interaction", i);
            if (quad && colors[i] == color && quad->topLeft.x >= splitter.min.x &&
                quad->bottomRight.x <= splitter.max.x &&
                std::abs(quad->topLeft.y - splitter.min.y) < 1 &&
                std::abs(quad->bottomRight.y - splitter.max.y) < 1)
                return true;
        }
        return false;
    };
    EXPECT_FALSE(hasFeedback(borderStrongColor_));
    const dgui::Vec2 point{(splitter.min.x + splitter.max.x) * .5F,
                           (splitter.min.y + splitter.max.y) * .5F};
    const dgui::InputState hover{.pointerPositionValid = true, .pointerPosition = point};
    dgui::test::QueueMousePosition(point.x, point.y);
    ASSERT_TRUE(Draw(State(), hover).IsOk());
    EXPECT_TRUE(hasFeedback(borderStrongColor_));
    auto dragging = State();
    dragging.gesture = profiler::Gesture::Sidebar;
    ASSERT_TRUE(Draw(dragging, hover).IsOk());
    EXPECT_TRUE(hasFeedback(accentColor_));
}

TEST_F(ProfilerInteractionTest, TinyGpuPassAcceptsHoverClickAndFocusedZoom) {
    auto state = State();
    auto warmup = Draw(state);
    ASSERT_TRUE(warmup.IsOk());
    const auto timeline = warmup.Unwrap().geometry.timeline;
    const float left = timeline.min.x + state.trackWidth + 4;
    const float center =
        left + static_cast<float>((.07 + .0005) / 8.6) * (timeline.max.x - left - 12);
    const dgui::Vec2 point{center + 2.5F, timeline.min.y + 28 + 20 + 19 + 18 + 9};
    const dgui::InputState input{.pointerPositionValid = true, .pointerPosition = point};
    dgui::test::QueueMousePosition(point.x, point.y);
    auto hovered = DrawHover(state, input);
    ASSERT_TRUE(hovered.IsOk());
    EXPECT_GT(dgui::test::ForegroundDrawListVertexCount(), 0U);
    dgui::test::QueuePrimaryMouseButton(true);
    auto pressed = Draw(hovered.Unwrap().state, input);
    ASSERT_TRUE(pressed.IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto clicked = Draw(pressed.Unwrap().state, input);
    ASSERT_TRUE(clicked.IsOk());
    ASSERT_TRUE(clicked.Unwrap().state.event);
    EXPECT_EQ(clicked.Unwrap().state.event->kind, profiler::EventKind::Pass);
    EXPECT_EQ(clicked.Unwrap().state.event->serial, sample_.serial);
    dgui::test::QueueKey(ImGuiKey_F, true);
    auto zoomed = Draw(clicked.Unwrap().state, input);
    ASSERT_TRUE(zoomed.IsOk());
    EXPECT_DOUBLE_EQ(zoomed.Unwrap().state.axisSpanMs, .05);
}

TEST_F(ProfilerInteractionTest, TimelineClipsEventBeforeMinimumDrawAndHitExpansion) {
    struct Case {
        double start, duration, min, max;
        bool visible;
    };
    for (const auto test :
         {Case{-10, 12, 0, 2, true}, Case{8, 12, 8, 10, true}, Case{-10, 30, 0, 10, true},
          Case{-10, 9, 0, 0, false}, Case{10, 1, 0, 0, false}, Case{5, .0001, 5, 5.0001, true}}) {
        SCOPED_TRACE(test.start);
        SCOPED_TRACE(test.duration);
        auto frame = sample_;
        // All passes remain inside a real 30ms GPU frame; the displayed window is [100,110].
        frame.startMs = 90;
        frame.intervalMs = 30;
        frame.gpu->durationMs = 30;
        frame.gpu->passes.front().startMs = test.start + 10;
        frame.gpu->passes.front().durationMs = test.duration;
        model_.frames = model_.displayFrames = {&frame};
        auto state = State();
        state.axisSpanMs = 10;
        dgui::test::QueueMousePosition(-20, -20);
        auto drawn = Draw(state);
        ASSERT_TRUE(drawn.IsOk());
        const auto timeline = drawn.Unwrap().geometry.timeline;
        const float left = timeline.min.x + state.trackWidth + 4, right = timeline.max.x - 12;
        const float y = timeline.min.y + 28 + 20 + 19 + 18 + 9;
        const auto vertices = dgui::test::WindowDrawListVertices("profiler interaction");
        ASSERT_TRUE(vertices.has_value());
        float minX = right, maxX = left;
        bool found = false;
        for (const auto& vertex : *vertices) {
            if (vertex.col == selectedColor_ && std::abs(vertex.pos.y - y) < 8) {
                found = true;
                minX = std::min(minX, vertex.pos.x);
                maxX = std::max(maxX, vertex.pos.x);
            }
        }
        EXPECT_EQ(found, test.visible);
        if (test.visible) {
            const auto width =
                std::max(2.0F, static_cast<float>(test.max - test.min) / 10 * (right - left));
            EXPECT_NEAR(minX, left + static_cast<float>(test.min) / 10 * (right - left), 2);
            EXPECT_NEAR(maxX - minX, width, 2);
        }
        // A left-clipped event ends at 2ms; it must not steal a hover at 5ms.
        const dgui::Vec2 point{left + (right - left) * .5F, y};
        dgui::test::QueueMousePosition(point.x, point.y);
        auto hovered = DrawHover(state, {.pointerPositionValid = true, .pointerPosition = point});
        ASSERT_TRUE(hovered.IsOk());
        const bool containsMiddle = test.visible && test.min <= 5 && test.max >= 5;
        EXPECT_EQ(dgui::test::ForegroundDrawListVertexCount() > 0, containsMiddle);
    }
}

TEST_F(ProfilerInteractionTest, GpuPassLabelSelectsTheSameStatisticsIdentityAsHotspots) {
    auto warmup = Draw(State());
    ASSERT_TRUE(warmup.IsOk());
    const auto timeline = warmup.Unwrap().geometry.timeline;
    const dgui::Vec2 point{timeline.min.x + 70, timeline.min.y + 28 + 20 + 19 + 18 + 9};
    dgui::test::QueueMousePosition(point.x, point.y);
    ASSERT_TRUE(Draw(State()).IsOk());
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(Draw(State()).IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto selected = Draw(State());
    ASSERT_TRUE(selected.IsOk());
    EXPECT_EQ(selected.Unwrap().state.selectedPass, model_.rows[0].name);
    EXPECT_FALSE(selected.Unwrap().state.event);
}

TEST_F(ProfilerInteractionTest, PassNameHasNeutralHoverAndSelectionBackgroundWithoutAccentStripe) {
    auto warmup = Draw(State());
    ASSERT_TRUE(warmup.IsOk());
    const auto timeline = warmup.Unwrap().geometry.timeline;
    const dgui::Rect row{{timeline.min.x, timeline.min.y + 28 + 20 + 19 + 18},
                         {timeline.min.x + State().trackWidth, timeline.min.y + 28 + 20 + 19 + 36}};
    const dgui::Vec2 point{row.min.x + 70, row.min.y + 9};
    dgui::test::QueueMousePosition(point.x, point.y);
    const auto checkBackground = [&](dgui::Color color) {
        const auto colors = dgui::test::WindowDrawListColors("profiler interaction");
        bool found = false;
        for (std::size_t i = 0; i + 3 < colors.size(); ++i) {
            const auto quad = dgui::test::WindowDrawListQuadAt("profiler interaction", i);
            ASSERT_TRUE(quad);
            const auto a = quad->topLeft, b = quad->bottomRight;
            if (std::abs(a.x - row.min.x) <= 1 && std::abs(a.y - row.min.y) <= 1 &&
                std::abs(b.x - row.max.x) <= 1 && std::abs(b.y - row.max.y) <= 1 &&
                colors[i] == color)
                found = true;
            if (a.x >= row.min.x && a.x < row.max.x && a.y >= row.min.y && a.y < row.max.y)
                EXPECT_NE(colors[i], accentColor_);
        }
        EXPECT_TRUE(found);
    };
    ASSERT_TRUE(Draw(State()).IsOk());
    ASSERT_TRUE(Draw(State()).IsOk());
    checkBackground(raisedColor_);
    auto selected = State();
    selected.selectedPass = model_.rows[0].name;
    ASSERT_TRUE(Draw(selected).IsOk());
    checkBackground(selectedColor_);
}

TEST_F(ProfilerInteractionTest,
       EvictingTheSelectedTimelineFrameClearsItsPassSelectionAndResumesFollow) {
    auto state = State();
    state.timelineSerial = sample_.serial - 1;
    state.selectedPass = model_.rows[0].name;
    state.axisStartMs = 0;
    auto result = Draw(state);
    ASSERT_TRUE(result.IsOk());
    EXPECT_FALSE(result.Unwrap().state.HasSelection());
    EXPECT_DOUBLE_EQ(result.Unwrap().state.axisStartMs, sample_.startMs);
    EXPECT_DOUBLE_EQ(result.Unwrap().state.axisSpanMs, model_.axisCeilingMs);
}

TEST_F(ProfilerInteractionTest, FollowingKeepsTheAxisBandWhenFrameDurationChanges) {
    auto first = Draw({});
    ASSERT_TRUE(first.IsOk());
    EXPECT_DOUBLE_EQ(first.Unwrap().state.axisSpanMs, 16.67);
    auto next = sample_;
    next.serial++;
    next.startMs += 8.6;
    next.intervalMs = 12;
    model_.frames.push_back(&next);
    auto intermediate = Draw(first.Unwrap().state);
    ASSERT_TRUE(intermediate.IsOk());
    EXPECT_DOUBLE_EQ(intermediate.Unwrap().state.axisStartMs, sample_.startMs);
    model_.displayFrames.push_back(&next);
    auto refreshed = Draw(intermediate.Unwrap().state);
    ASSERT_TRUE(refreshed.IsOk());
    EXPECT_DOUBLE_EQ(refreshed.Unwrap().state.axisStartMs, next.startMs);
    EXPECT_DOUBLE_EQ(refreshed.Unwrap().state.axisSpanMs, 16.67);
}

TEST_F(ProfilerInteractionTest,
       SearchSelectsFirstMatchOnlyInTheDisplayedFrameAndAlwaysShowsPosition) {
    auto other = sample_;
    other.serial++;
    other.startMs += 8.6;
    model_.frames.push_back(&other);
    model_.displayFrames.push_back(&other);
    auto state = State();
    state.search = "ScEnE";
    auto result = Draw(state);
    ASSERT_TRUE(result.IsOk());
    ASSERT_TRUE(result.Unwrap().state.event);
    EXPECT_EQ(result.Unwrap().state.event->serial, sample_.serial);
    EXPECT_EQ(result.Unwrap().state.event->kind, profiler::EventKind::Pass);
    EXPECT_EQ(result.Unwrap().state.searchIndex, 0U);
    EXPECT_FALSE(
        dgui::test::RecordWindowLabelDrawCommands("1/1", 11, "profiler interaction").empty());
    for (const auto query : {"", "missing"}) {
        state = State();
        state.search = query;
        auto empty = Draw(state);
        ASSERT_TRUE(empty.IsOk());
        EXPECT_FALSE(empty.Unwrap().state.searchIndex);
        EXPECT_FALSE(
            dgui::test::RecordWindowLabelDrawCommands("0/0", 11, "profiler interaction").empty());
    }
}

TEST_F(ProfilerInteractionTest, ShareAndRangeSummaryFitAtTheMinimumSidebarWidth) {
    for (const float width : {1600.0F, 1280.0F}) {
        auto state = State();
        state.sidebarWidth = 320;
        auto result = Draw(state, {}, width);
        ASSERT_TRUE(result.IsOk());
        for (const auto label : {"Share", "Frame 1731000"}) {
            const auto records =
                dgui::test::RecordWindowLabelDrawCommands(label, 11, "profiler interaction");
            ASSERT_FALSE(records.empty()) << label;
            bool foundInSidebar = false;
            for (const auto& record : records) {
                if (record.bounds[0] < result.Unwrap().geometry.hotspots.min.x)
                    continue;
                foundInSidebar = true;
                EXPECT_GE(record.bounds[0], record.clipRect[0]) << label;
                EXPECT_LE(record.bounds[2], record.clipRect[2]) << label;
                EXPECT_LE(record.bounds[2], result.Unwrap().geometry.hotspots.max.x - 8) << label;
            }
            EXPECT_TRUE(foundInSidebar) << label;
        }
    }
}

TEST_F(ProfilerInteractionTest, CpuWorkerTinyScopeUsesTheSharedHitAndZoomPath) {
    auto sample = sample_;
    sample.scopes = {{"Editor UI", 0, 0, 101, 2, 1, duct::profiler::Owner::Editor},
                     {"FrustumCull", 1, 0, 103, .001, .001, duct::profiler::Owner::Scene}};
    model_.frames = {&sample};
    model_.displayFrames = {&sample};
    model_.cpuTracks = {{0, 0}, {1, 0}};
    auto state = State();
    auto initial = Draw(state);
    ASSERT_TRUE(initial.IsOk());
    const auto timeline = initial.Unwrap().geometry.timeline;
    const float left = timeline.min.x + state.trackWidth + 4;
    const float center = left + static_cast<float>(3.0005 / 8.6) * (timeline.max.x - left - 12);
    const dgui::Vec2 point{center + 2.5F, timeline.min.y + 28 + 20 + 37 + 9};
    const dgui::InputState input{.pointerPositionValid = true, .pointerPosition = point};
    dgui::test::QueueMousePosition(point.x, point.y);
    auto hovered = DrawHover(state, input);
    ASSERT_TRUE(hovered.IsOk());
    EXPECT_GT(dgui::test::ForegroundDrawListVertexCount(), 0U);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(Draw(hovered.Unwrap().state, input).IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto clicked = Draw(hovered.Unwrap().state, input);
    ASSERT_TRUE(clicked.IsOk());
    ASSERT_TRUE(clicked.Unwrap().state.event);
    EXPECT_EQ(clicked.Unwrap().state.event->kind, profiler::EventKind::Scope);
    EXPECT_EQ(clicked.Unwrap().state.selectedScope, (profiler::ScopeIdentity{"FrustumCull", 1}));
    EXPECT_TRUE(clicked.Unwrap().state.cpuTab);
    dgui::test::QueueKey(ImGuiKey_F, true);
    auto zoomed = Draw(clicked.Unwrap().state, input);
    ASSERT_TRUE(zoomed.IsOk());
    EXPECT_DOUBLE_EQ(zoomed.Unwrap().state.axisSpanMs, .05);
}

TEST_F(ProfilerInteractionTest, CpuInstanceNavigationKeepsTheFlatRowsThreadIdentity) {
    auto sample = sample_;
    sample.scopes = {{"Render prepare", 0, 0, 101, 1, 1},
                     {"Render prepare", 0, 1, 104, 1, 1},
                     {"Render prepare", 2, 0, 102, 1, 1}};
    model_.frames = {&sample};
    model_.displayFrames = {&sample};
    model_.cpuTracks = {{0, 1}, {2, 0}};
    model_.cpuRows = {{.name = "Render prepare",
                       .avg = 1,
                       .instances = {{sample.serial, profiler::EventKind::Scope, 0},
                                     {sample.serial, profiler::EventKind::Scope, 1}},
                       .thread = 0,
                       .exclAvg = 1},
                      {.name = "Render prepare",
                       .avg = 1,
                       .instances = {{sample.serial, profiler::EventKind::Scope, 2}},
                       .thread = 2,
                       .exclAvg = 1}};
    auto state = State();
    state.cpuTab = true;
    state.selectedScope = profiler::ScopeIdentity{"Render prepare", 0};
    auto initial = Draw(state);
    ASSERT_TRUE(initial.IsOk());
    const auto details = initial.Unwrap().geometry.details;
    const dgui::Vec2 point{details.max.x - 22, details.min.y + 17};
    dgui::test::QueueMousePosition(point.x, point.y);
    for (std::size_t index = 0; index < 2; ++index) {
        ASSERT_TRUE(Draw(state).IsOk());
        dgui::test::QueuePrimaryMouseButton(true);
        ASSERT_TRUE(Draw(state).IsOk());
        dgui::test::QueuePrimaryMouseButton(false);
        auto next = Draw(state);
        ASSERT_TRUE(next.IsOk());
        state = next.Unwrap().state;
        ASSERT_TRUE(state.event);
        EXPECT_EQ(state.event->index, index);
        EXPECT_EQ(state.selectedScope->thread, 0U);
    }
    state.event.reset();
    state.selectedScope = profiler::ScopeIdentity{"Render prepare", 2};
    ASSERT_TRUE(Draw(state).IsOk());
    EXPECT_TRUE(
        dgui::test::RecordWindowLabelDrawCommands("2 / 2", 11, "profiler interaction").empty());
    EXPECT_FALSE(
        dgui::test::RecordWindowLabelDrawCommands("CPU · Worker 1", 11, "profiler interaction")
            .empty());
    state.search = "render prepare";
    auto searched = Draw(state);
    ASSERT_TRUE(searched.IsOk());
    ASSERT_TRUE(searched.Unwrap().state.event);
    EXPECT_EQ(searched.Unwrap().state.event->serial, sample.serial);
    EXPECT_FALSE(
        dgui::test::RecordWindowLabelDrawCommands("1/3", 11, "profiler interaction").empty());
}

TEST_F(ProfilerInteractionTest, CpuFlatHeadersAndTruncationFitAndDefaultSortUsesExclusiveTime) {
    model_.gpuStatus = profiler::GpuStatus::Unavailable;
    model_.cpuRows = {{.name = "Inclusive", .avg = 9, .max = 9, .thread = 0, .exclAvg = 1},
                      {.name = "Exclusive", .avg = 4, .max = 4, .thread = 2, .exclAvg = 4}};
    model_.cpuTruncated = true;
    auto full = State();
    full.cpuTab = true;
    full.sidebarWidth = 520;
    ASSERT_TRUE(Draw(full).IsOk());
    const auto exclusive =
        dgui::test::RecordWindowLabelDrawCommands("Exclusive", 11, "profiler interaction");
    const auto inclusive =
        dgui::test::RecordWindowLabelDrawCommands("Inclusive", 11, "profiler interaction");
    ASSERT_FALSE(exclusive.empty());
    ASSERT_FALSE(inclusive.empty());
    EXPECT_LT(exclusive.front().bounds[1], inclusive.front().bounds[1]);

    for (const float width : {1600.0F, 1280.0F}) {
        auto state = State();
        state.cpuTab = true;
        state.sidebarWidth = 320;
        auto drawn = Draw(state, {}, width);
        ASSERT_TRUE(drawn.IsOk());
        for (const auto label : {"Scope", "Thread", "Incl avg", "Excl avg", "Max", "Calls",
                                 "Frame 1731000", "truncated"}) {
            const auto records =
                dgui::test::RecordWindowLabelDrawCommands(label, 11, "profiler interaction");
            ASSERT_FALSE(records.empty()) << label;
            for (const auto& record : records) {
                if (record.bounds[0] < drawn.Unwrap().geometry.hotspots.min.x)
                    continue;
                EXPECT_GE(record.bounds[0], record.clipRect[0]) << label;
                EXPECT_LE(record.bounds[2], record.clipRect[2]) << label;
                EXPECT_LE(record.bounds[2], drawn.Unwrap().geometry.hotspots.max.x - 8) << label;
            }
        }
        EXPECT_TRUE(
            dgui::test::RecordWindowLabelDrawCommands("Unattributed", 11, "profiler interaction")
                .empty());
    }
}

TEST_F(ProfilerInteractionTest, ResumeUsesAccentFillAndChromeContent) {
    model_.paused = true;
    ASSERT_TRUE(Draw(State()).IsOk());
    const auto records =
        dgui::test::RecordWindowLabelDrawCommands("Resume", 11, "profiler interaction");
    ASSERT_EQ(records.size(), 1U);
    EXPECT_EQ(records[0].textColor, textColor_);
    const auto colors = dgui::test::WindowDrawListColors("profiler interaction");
    EXPECT_NE(std::ranges::find(colors, accentColor_), colors.end());
}

TEST(EditorProfilerSurface, DrawsTheLivePageWithAndWithoutGpuDataAtBothSupportedSizes) {
    for (const auto size : {dgui::Vec2{1600, 900}, dgui::Vec2{1280, 720}}) {
        dgui::test::ImGuiContextGuard native{size.x, size.y};
        tests::ui_draw::Context fixture;
        ASSERT_TRUE(fixture.Initialize().IsOk());
        dgui::Runtime runtime;
        for (const auto status : {profiler::GpuStatus::Unavailable, profiler::GpuStatus::Waiting,
                                  profiler::GpuStatus::Ready}) {
            for (int selection = -2; selection <= 3; ++selection) {
                dgui::test::ImGuiWindowScope window{"profiler", size.x, size.y};
                auto begun = dgui::test::BeginFrame(runtime, fixture.ui);
                ASSERT_TRUE(begun.IsOk());
                auto frame = std::move(begun).Unwrap();
                auto created = dgui::Canvas::Create(frame);
                ASSERT_TRUE(created.IsOk());
                auto canvas = std::move(created).Unwrap();
                const profiler::Frame sample{
                    .serial = 17,
                    .startMs = 100,
                    .intervalMs = 20,
                    .workMs = 17,
                    .waits = {{{1, 2}, {18, 1}}},
                    .gpu = status == profiler::GpuStatus::Ready
                               ? std::optional{profiler::GpuFrame{
                                     .durationMs = 10,
                                     .passes = {{"scene_presentation", duct::profiler::Owner::Scene,
                                                 5, 1}}}}
                               : std::nullopt};
                auto second = sample;
                second.serial = 18;
                second.startMs += 20;
                const profiler::Model model{
                    .frames = selection == -2
                                  ? std::vector<const profiler::Frame*>{}
                                  : std::vector<const profiler::Frame*>{&sample, &second},
                    .displayFrames = selection == -2
                                         ? std::vector<const profiler::Frame*>{}
                                         : std::vector<const profiler::Frame*>{&sample, &second},
                    .rows = {{.name = "scene_presentation",
                              .avg = 1,
                              .frameCount = 2,
                              .instances = {{17, profiler::EventKind::Pass, 0},
                                            {18, profiler::EventKind::Pass, 0}},
                              .maximum = {17, profiler::EventKind::Pass, 0}}},
                    .passRows = {"scene_presentation"},
                    .range = {17, 18},
                    .stats = {.intervalMs = 20,
                              .workMs = 17,
                              .gpuMs = status == profiler::GpuStatus::Ready ? std::optional{10.0}
                                                                            : std::nullopt},
                    .mode = "Edit",
                    .backend = "Vulkan",
                    .gpuStatus = status,
                    .passDisplayNames = {{"scene_presentation", "scene_presentation"}}};
                profiler::State state;
                if (selection >= 0 && selection < 3)
                    state.event = profiler::EventId{17,
                                                    selection == 0   ? profiler::EventKind::CpuFrame
                                                    : selection == 1 ? profiler::EventKind::Wait
                                                                     : profiler::EventKind::Pass,
                                                    0};
                if (selection == 3)
                    state.selectedPass = "scene_presentation";
                const auto drawn = profiler::Draw(canvas, frame.Context(),
                                                  {.rect = {{0, 0}, size},
                                                   .model = &model,
                                                   .state = state,
                                                   .scale = duct::test::MakeLayoutScale()});
                ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
                EXPECT_GT(drawn.Unwrap().geometry.viewport.Width(), 0);
                EXPECT_GT(drawn.Unwrap().geometry.timeline.Height(), 0);
                ASSERT_TRUE(frame.End().IsOk());
            }
        }
    }
}

TEST(EditorProfilerSurface, SpaceTogglesPauseOnlyWithProfilerKeyboardFocusOutsideTextInput) {
    for (const bool focused : {false, true})
        for (const bool textEditing : {false, true}) {
            dgui::test::ImGuiContextGuard native{1600, 900};
            tests::ui_draw::Context fixture;
            ASSERT_TRUE(fixture.Initialize().IsOk());
            dgui::Runtime runtime;
            dgui::test::QueueKey(ImGuiKey_Space, true);
            dgui::test::ImGuiWindowScope window{"profiler keyboard", 1600, 900};
            auto begun = dgui::test::BeginFrame(runtime, fixture.ui);
            ASSERT_TRUE(begun.IsOk());
            auto frame = std::move(begun).Unwrap();
            auto created = dgui::Canvas::Create(frame);
            ASSERT_TRUE(created.IsOk());
            auto canvas = std::move(created).Unwrap();
            const profiler::Model model{.mode = "Edit", .backend = "Vulkan"};
            const auto drawn = profiler::Draw(canvas, frame.Context(),
                                              {.rect = {{0, 0}, {1600, 900}},
                                               .model = &model,
                                               .input = {.textInputActive = textEditing},
                                               .scale = duct::test::MakeLayoutScale(),
                                               .keyboardFocused = focused});
            ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
            EXPECT_EQ(drawn.Unwrap().togglePause, focused && !textEditing);
            ASSERT_TRUE(frame.End().IsOk());
        }
}

TEST_F(ProfilerInteractionTest, ReadablePassNamePreservesIdentityAndSearchCountsEachEventOnce) {
    model_.passDisplayNames.at("scene_color/editor.viewport.0") = "Scene color";
    for (const auto query : {"Scene color", "editor.viewport.0", "scene"}) {
        auto state = State();
        state.search = query;
        auto result = Draw(state);
        ASSERT_TRUE(result.IsOk());
        ASSERT_TRUE(result.Unwrap().state.event);
        EXPECT_EQ(result.Unwrap().state.event->kind, profiler::EventKind::Pass);
        EXPECT_EQ(result.Unwrap().state.selectedPass, "scene_color/editor.viewport.0");
        EXPECT_EQ(result.Unwrap().state.searchIndex, 0U);
        EXPECT_FALSE(
            dgui::test::RecordWindowLabelDrawCommands("1/1", 11, "profiler interaction").empty());
        EXPECT_FALSE(
            dgui::test::RecordWindowLabelDrawCommands("Scene color", 11, "profiler interaction")
                .empty());
    }
}

} // namespace duct::editor::test
