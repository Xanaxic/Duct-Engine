#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_surfaces/project_manager_surface.h"
#include "engine/ui/editor_surfaces/project_manager_surface_controls.h"
#include "engine/ui/editor_surfaces/project_manager_surface_layout.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#ifndef DUCT_REPO_ROOT
#error "DUCT_REPO_ROOT must identify the source checkout used by this repo-run test"
#endif

namespace {

[[nodiscard]] auto InterRegularFontPath() -> std::string {
    return (std::filesystem::path{DUCT_REPO_ROOT} / "resources/engine/ui/fonts/Inter-Regular.ttf")
        .string();
}

struct ControlsFixture : duct::tests::ui_draw::Context {
    duct::editor::project_manager::SurfaceColors colors{};
    duct::editor::project_manager::SurfaceFonts fonts{};
    auto Initialize(float dpiScale = 1.0F) -> duct::Result<void> {
        DUCT_TRY(duct::tests::ui_draw::Context::Initialize(
            {.themeUserScale = dpiScale, .themeFramebufferScale = dpiScale}));
        DUCT_TRY_ASSIGN(colors, duct::editor::project_manager::ResolveSurfaceColors(theme));
        DUCT_TRY_ASSIGN(fonts, duct::editor::project_manager::ResolveSurfaceFonts(theme));
        return duct::Result<void>::Ok();
    }
};

template <typename ResultType, typename Draw>
[[nodiscard]] auto DrawControlFrame(duct::dgui::Runtime& runtime, ControlsFixture& fixture,
                                    Draw&& draw) -> duct::Result<ResultType> {
    duct::dgui::test::ImGuiWindowScope window{"project manager surface controls", 760.0F, 720.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<ResultType>::Err(std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        static_cast<void>(frame.Abort());
        return duct::Result<ResultType>::Err(std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto layoutScale = frame.Context().LayoutScale();
    if (layoutScale.IsErr()) {
        static_cast<void>(frame.Abort());
        return duct::Result<ResultType>::Err(std::move(layoutScale).TakeError());
    }
    const duct::editor::project_manager::CanvasContext context{
        .dgui = &frame.Context(),
        .canvas = canvas,
        .colors = fixture.colors,
        .fonts = fixture.fonts,
        .uiScale = layoutScale.Unwrap(),
    };
    auto result = draw(context);
    if (result.IsOk()) {
        auto ended = frame.End();
        EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    } else {
        auto aborted = frame.Abort();
        EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    }
    return result;
}

template <typename ResultType, typename Draw>
[[nodiscard]] auto ClickControl(duct::dgui::Runtime& runtime, ControlsFixture& fixture, float x,
                                float y, Draw&& draw) -> duct::Result<ResultType> {
    auto baseline = DrawControlFrame<ResultType>(runtime, fixture, draw);
    if (baseline.IsErr()) {
        return baseline;
    }
    duct::dgui::test::QueueMousePosition(x, y);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    auto pressed = DrawControlFrame<ResultType>(runtime, fixture, draw);
    if (pressed.IsErr()) {
        return pressed;
    }
    duct::dgui::test::QueueMousePosition(x, y);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    return DrawControlFrame<ResultType>(runtime, fixture, draw);
}

} // namespace

TEST(ProjectManagerControls, ProjectToolbarReturnsImportAndScanClicks) {
    duct::dgui::test::ImGuiContextGuard guard{800.0F, 760.0F};
    ControlsFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    char search[128]{};
    constexpr std::array actions{
        duct::editor::project_manager::ToolbarActionDesc{
            .stableId = "new", .label = "New", .width = 100.0F},
        duct::editor::project_manager::ToolbarActionDesc{
            .stableId = "import", .label = "Import", .width = 100.0F},
        duct::editor::project_manager::ToolbarActionDesc{
            .stableId = "scan", .label = "Scan", .width = 100.0F},
    };
    const auto draw = [&](const duct::editor::project_manager::CanvasContext& context) {
        return duct::editor::project_manager::DrawProjectToolbar(
            context, duct::editor::project_manager::ProjectToolbarDesc{
                         .min = duct::dgui::Vec2{0.0F, 0.0F},
                         .max = duct::dgui::Vec2{700.0F, 100.0F},
                         .actions = actions,
                         .outerMargin = 10.0F,
                         .searchBuffer = search,
                         .searchBufferSize = sizeof(search),
                     });
    };

    auto import = ClickControl<duct::editor::project_manager::ProjectToolbarResult>(
        runtime, fixture, 168.0F, 38.0F, draw);
    ASSERT_TRUE(import.IsOk()) << import.GetError().Message();
    EXPECT_TRUE(import.Unwrap().importProjectClicked);

    auto scan = ClickControl<duct::editor::project_manager::ProjectToolbarResult>(
        runtime, fixture, 276.0F, 38.0F, draw);
    ASSERT_TRUE(scan.IsOk()) << scan.GetError().Message();
    EXPECT_TRUE(scan.Unwrap().scanFolderClicked);
}

TEST(ProjectManagerControls, ProjectToolbarExpandsMinimumWidthForDpiScaledLabel) {
    duct::dgui::test::ImGuiContextGuard guard{1360.0F, 980.0F};
    ControlsFixture fixture;
    auto fixtureInitialized = fixture.Initialize(1.5F);
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    char search[128]{};
    constexpr std::array actions{
        duct::editor::project_manager::ToolbarActionDesc{
            .stableId = "new", .label = "New Project", .width = 164.0F},
    };
    const auto draw = [&](const duct::editor::project_manager::CanvasContext& context) {
        return duct::editor::project_manager::DrawProjectToolbar(
            context, duct::editor::project_manager::ProjectToolbarDesc{
                         .min = duct::dgui::Vec2{0.0F, 0.0F},
                         .max = duct::dgui::Vec2{1360.0F, 100.0F},
                         .actions = actions,
                         .outerMargin = 32.0F,
                         .searchBuffer = search,
                         .searchBufferSize = sizeof(search),
                     });
    };

    auto result = DrawControlFrame<duct::editor::project_manager::ProjectToolbarResult>(
        runtime, fixture, draw);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
}

TEST(ProjectManagerControls, ProjectDetailReturnsEveryNonModalActionClick) {
    duct::dgui::test::ImGuiContextGuard guard{800.0F, 760.0F};
    ControlsFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    const auto draw = [](const duct::editor::project_manager::CanvasContext& context) {
        return duct::editor::project_manager::DrawProjectDetail(
            context, duct::editor::project_manager::ProjectDetailDesc{
                         .name = "Project",
                         .path = "D:/project",
                         .engineVersion = "Duct",
                         .created = "Today",
                         .lastEdited = "Today",
                         .projectType = "C++",
                         .min = duct::dgui::Vec2{0.0F, 0.0F},
                         .max = duct::dgui::Vec2{360.0F, 600.0F},
                     });
    };

    auto open = ClickControl<duct::editor::project_manager::ProjectDetailResult>(
        runtime, fixture, 180.0F, 135.0F, draw);
    ASSERT_TRUE(open.IsOk()) << open.GetError().Message();
    EXPECT_TRUE(open.Unwrap().openProjectClicked);
    auto folder = ClickControl<duct::editor::project_manager::ProjectDetailResult>(
        runtime, fixture, 180.0F, 195.0F, draw);
    ASSERT_TRUE(folder.IsOk()) << folder.GetError().Message();
    EXPECT_TRUE(folder.Unwrap().openProjectFolderClicked);
    auto duplicate = ClickControl<duct::editor::project_manager::ProjectDetailResult>(
        runtime, fixture, 180.0F, 255.0F, draw);
    ASSERT_TRUE(duplicate.IsOk()) << duplicate.GetError().Message();
    EXPECT_TRUE(duplicate.Unwrap().duplicateProjectClicked);
    auto rename = ClickControl<duct::editor::project_manager::ProjectDetailResult>(
        runtime, fixture, 180.0F, 375.0F, draw);
    ASSERT_TRUE(rename.IsOk()) << rename.GetError().Message();
    EXPECT_TRUE(rename.Unwrap().renameProjectClicked);
}

TEST(ProjectManagerControls, DisabledProjectDetailActionDoesNotReturnClick) {
    duct::dgui::test::ImGuiContextGuard guard{800.0F, 760.0F};
    ControlsFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    const auto draw = [](const duct::editor::project_manager::CanvasContext& context) {
        return duct::editor::project_manager::DrawProjectDetail(
            context, duct::editor::project_manager::ProjectDetailDesc{
                         .name = "Project",
                         .path = "D:/project",
                         .engineVersion = "Duct",
                         .created = "—",
                         .lastEdited = "—",
                         .projectType = "—",
                         .min = duct::dgui::Vec2{0.0F, 0.0F},
                         .max = duct::dgui::Vec2{360.0F, 600.0F},
                         .duplicateProjectEnabled = false,
                     });
    };

    auto duplicate = ClickControl<duct::editor::project_manager::ProjectDetailResult>(
        runtime, fixture, 180.0F, 255.0F, draw);

    ASSERT_TRUE(duplicate.IsOk()) << duplicate.GetError().Message();
    EXPECT_FALSE(duplicate.Unwrap().duplicateProjectClicked);
}

TEST(ProjectManagerControls, NavigationPropagatesCenteredLayoutRootErrorWhenLabelOverflows) {
    duct::dgui::test::ImGuiContextGuard guard{800.0F, 760.0F};
    ControlsFixture fixture;
    auto fixtureInitialized = fixture.Initialize(6.0F);
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    constexpr std::array tabs{
        duct::editor::project_manager::NavigationTabDesc{
            .stableId = "templates",
            .label = "Templates",
            .width = 120.0F,
            .index = 0,
        },
    };
    const auto draw = [&](const duct::editor::project_manager::CanvasContext& context) {
        return duct::editor::project_manager::DrawNavigation(
            context, duct::editor::project_manager::NavigationDesc{
                         .min = duct::dgui::Vec2{0.0F, 0.0F},
                         .max = duct::dgui::Vec2{760.0F, 52.0F},
                         .tabs = tabs,
                         .outerMargin = 16.0F,
                         .activeTab = 0,
                     });
    };

    auto result =
        DrawControlFrame<duct::editor::project_manager::NavigationResult>(runtime, fixture, draw);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(result.GetError().Subsystem(), duct::ErrorSubsystem::Editor);
    EXPECT_EQ(result.GetError().Message(),
              "ProjectManager surface cannot center icon and text content");
}

TEST(ProjectManagerControls, NavigationPropagatesVerticalLayoutRootErrorWhenHeightIsTight) {
    duct::dgui::test::ImGuiContextGuard guard{800.0F, 760.0F};
    ControlsFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    constexpr std::array tabs{
        duct::editor::project_manager::NavigationTabDesc{
            .stableId = "templates",
            .label = "Templates",
            .width = 120.0F,
            .index = 0,
        },
    };
    const auto draw = [&](const duct::editor::project_manager::CanvasContext& context) {
        return duct::editor::project_manager::DrawNavigation(
            context, duct::editor::project_manager::NavigationDesc{
                         .min = duct::dgui::Vec2{0.0F, 0.0F},
                         .max = duct::dgui::Vec2{760.0F, 4.0F},
                         .tabs = tabs,
                         .outerMargin = 16.0F,
                         .activeTab = 0,
                     });
    };

    auto result =
        DrawControlFrame<duct::editor::project_manager::NavigationResult>(runtime, fixture, draw);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(result.GetError().Subsystem(), duct::ErrorSubsystem::Editor);
    EXPECT_EQ(result.GetError().Message(),
              "ProjectManager surface button content cannot be vertically centered");
}

TEST(ProjectManagerControls, TemplateDetailReturnsOpenFolderClick) {
    duct::dgui::test::ImGuiContextGuard guard{800.0F, 760.0F};
    ControlsFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto layout =
        duct::editor::project_manager::ResolveTemplateDetailActionsLayout(360.0F, 600.0F, false);
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    const auto draw = [](const duct::editor::project_manager::CanvasContext& context) {
        return duct::editor::project_manager::DrawTemplateDetail(
            context, duct::editor::project_manager::TemplateDetailDesc{
                         .name = "Template",
                         .category = "Core",
                         .descriptionLine1 = "Description",
                         .descriptionLine2 = "Continued",
                         .engineVersion = "Duct",
                         .min = duct::dgui::Vec2{0.0F, 0.0F},
                         .max = duct::dgui::Vec2{360.0F, 600.0F},
                         .hasTemplate = true,
                     });
    };
    const auto& openFolder = layout.Unwrap().openFolder;
    auto result = ClickControl<duct::editor::project_manager::TemplateDetailResult>(
        runtime, fixture, openFolder.x + openFolder.width * 0.5F,
        openFolder.y + openFolder.height * 0.5F, draw);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(result.Unwrap().openTemplateFolderClicked);
}

TEST(ProjectManagerControls, PathFieldReturnsBrowseClickWithoutChangingText) {
    duct::dgui::test::ImGuiContextGuard guard{800.0F, 760.0F};
    ControlsFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    const std::string expected =
        "D:/Projects/\xE9\xA1\xB9\xE7\x9B\xAE/\xF0\x9F\x98\x80/" + std::string(300, 'x');
    std::string path = expected;
    const auto draw = [&](const duct::editor::project_manager::CanvasContext& context) {
        return duct::editor::project_manager::DrawPathField(
            context, "path", path, duct::dgui::Vec2{10.0F, 10.0F}, duct::dgui::Vec2{310.0F, 54.0F});
    };

    auto result = ClickControl<duct::editor::project_manager::PathFieldResult>(runtime, fixture,
                                                                               288.0F, 32.0F, draw);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(result.Unwrap().browseClicked);
    EXPECT_EQ(path, expected);
}

TEST(ProjectManagerSurface, ProjectScrollbarKeepsItsThumbSizeWhileDraggingAcrossRows) {
    using namespace duct::editor::project_manager;
    duct::dgui::test::ImGuiContextGuard guard{1200.0F, 800.0F};
    ControlsFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    duct::dgui::Runtime runtime;
    SurfaceState state{};
    std::array<std::string, 12> ids;
    std::array<ProjectView, 12> projects{};
    for (std::size_t i = 0; i < projects.size(); ++i) {
        ids[i] = "project." + std::to_string(i);
        projects[i] = {.stableId = ids[i],
                       .name = "Sample project",
                       .path = "D:/Sample",
                       .meta = "Recently opened",
                       .engineVersion = "Duct",
                       .created = "Today",
                       .lastEdited = "Today",
                       .projectType = "Scene"};
    }

    constexpr std::array templates{TemplateView{.stableId = "empty-project",
                                                .name = "Empty Project",
                                                .category = "Built-in",
                                                .descriptionLine1 = "An empty scene",
                                                .descriptionLine2 = "Ready to edit",
                                                .engineVersion = "Duct"}};
    constexpr SummaryView summary{.statusEngineText = "Duct",
                                  .projectCountText = "Recent projects",
                                  .lastScanText = "Recent projects index",
                                  .updateActionLabel = "Check for Updates",
                                  .templateCountText = "1 template",
                                  .newProjectEngineText = "Duct",
                                  .customTemplateEngineText = "Duct"};
    constexpr std::string_view kThumb = "pm.project_list.scrollbar.thumb";
    const auto draw = [&](std::span<const ProjectView> visibleProjects,
                          std::optional<duct::dgui::Rect>& thumb) {
        duct::dgui::test::ImGuiWindowScope window{"project manager scrollbar", 1200.0F, 800.0F};
        auto begun = duct::dgui::test::BeginFrame(runtime, fixture.ui);
        ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
        auto frame = std::move(begun).Unwrap();
        ASSERT_TRUE(frame.ObserveSemanticTarget(kThumb).IsOk());
        auto drawn = DrawSurface(
            frame, fixture.fonts,
            ContentView{.projects = visibleProjects, .templates = templates, .summary = summary},
            state, std::nullopt, 0.0F);
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        auto observed = frame.ObservedSemanticTarget();
        thumb = observed.IsOk() ? std::optional{observed.Unwrap().logicalRect} : std::nullopt;
        EXPECT_TRUE(frame.End().IsOk());
    };

    std::optional<duct::dgui::Rect> thumb;
    ASSERT_NO_FATAL_FAILURE(draw(projects, thumb));
    ASSERT_NO_FATAL_FAILURE(draw(projects, thumb));
    ASSERT_TRUE(thumb);
    const auto initial = *thumb;
    const float x = (initial.min.x + initial.max.x) * 0.5F;
    const float y = (initial.min.y + initial.max.y) * 0.5F;
    duct::dgui::test::QueueMousePosition(x, y);
    ASSERT_NO_FATAL_FAILURE(draw(projects, thumb));
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_NO_FATAL_FAILURE(draw(projects, thumb));

    float previousY = initial.min.y;
    for (const float delta : {25.0F, 75.0F, 150.0F, 250.0F}) {
        SCOPED_TRACE(delta);
        duct::dgui::test::QueueMousePosition(x, y + delta);
        ASSERT_NO_FATAL_FAILURE(draw(projects, thumb));
        ASSERT_TRUE(thumb);
        EXPECT_FLOAT_EQ(thumb->Height(), initial.Height());
        EXPECT_GT(thumb->min.y, previousY);
        previousY = thumb->min.y;
    }

    duct::dgui::test::QueuePrimaryMouseButton(false);
    ASSERT_NO_FATAL_FAILURE(draw(projects, thumb));
    const auto oneProject = std::span<const ProjectView>{projects}.first(1);
    ASSERT_NO_FATAL_FAILURE(draw(oneProject, thumb));
    ASSERT_NO_FATAL_FAILURE(draw(oneProject, thumb));
    EXPECT_FALSE(thumb);
}

TEST(ProjectManagerSurface, DrawsEmptyProjectCollectionWithoutInvalidSelection) {
    duct::dgui::test::ImGuiContextGuard guard{1200.0F, 800.0F};
    duct::dgui::test::ImGuiWindowScope window{"project manager empty", 1200.0F, 800.0F};
    ControlsFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    const std::array<std::string_view, 1> kIncludes{{"Default Scene"}};
    const std::array<duct::editor::project_manager::TemplateView, 1> kTemplates{{
        duct::editor::project_manager::TemplateView{
            .stableId = "empty-project",
            .name = "Empty Project",
            .category = "Built-in",
            .descriptionLine1 = "A clean project.",
            .descriptionLine2 = "Start with the foundation.",
            .engineVersion = "Duct 0.1.0-dev",
            .includes = kIncludes,
        },
    }};
    const duct::editor::project_manager::ContentView content{
        .projects = {},
        .templates = kTemplates,
        .summary =
            duct::editor::project_manager::SummaryView{
                .statusEngineText = "Duct 0.1.0-dev",
                .projectCountText = "0 projects",
                .lastScanText = "Recent projects index",
                .updateActionLabel = "Check for Updates",
                .templateCountText = "1 built-in template",
                .newProjectEngineText = "Duct 0.1.0-dev",
                .customTemplateEngineText = "Duct 0.1.0-dev",
            },
    };
    duct::editor::project_manager::SurfaceState state{};
    state.operationFeedbackOpen = true;
    state.operationFeedbackDetailScrollResetPending = true;
    const duct::editor::project_manager::OperationFeedbackView feedback{
        .title = "Recent Projects List Is Unavailable",
        .summary = "Duct couldn't read the recent projects list.",
        .detail = "D:/Config/recent_projects.toml",
        .recovery = duct::editor::project_manager::RecoveryAction::ResetRecentProjects,
    };

    auto drawn = duct::editor::project_manager::DrawSurface(frame, fixture.fonts, content, state,
                                                            std::nullopt, 0.0F, feedback);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().intents.empty());
    EXPECT_EQ(state.selectedIndex, -1);
    EXPECT_TRUE(state.operationFeedbackOpen);
    EXPECT_FALSE(state.operationFeedbackDetailScrollResetPending);
    EXPECT_TRUE(frame.End().IsOk());
}

TEST(ProjectManagerSurface, OperationFeedbackDismissButtonEmitsTypedDismissIntent) {
    constexpr float kCanvasWidth = 1200.0F;
    constexpr float kCanvasHeight = 800.0F;
    duct::dgui::test::ImGuiContextGuard guard{kCanvasWidth, kCanvasHeight};
    ControlsFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    const std::array<duct::editor::project_manager::TemplateView, 1> templates{{
        duct::editor::project_manager::TemplateView{
            .stableId = "empty-project",
            .name = "Empty Project",
            .category = "Built-in",
            .descriptionLine1 = "A clean project.",
            .descriptionLine2 = "Start with the foundation.",
            .engineVersion = "Duct 0.1.0-dev",
        },
    }};
    const duct::editor::project_manager::ContentView content{
        .projects = {},
        .templates = templates,
        .summary =
            duct::editor::project_manager::SummaryView{
                .statusEngineText = "Duct 0.1.0-dev",
                .projectCountText = "0 projects",
                .lastScanText = "Recent projects index",
                .updateActionLabel = "Check for Updates",
                .templateCountText = "1 built-in template",
                .newProjectEngineText = "Duct 0.1.0-dev",
                .customTemplateEngineText = "Duct 0.1.0-dev",
            },
    };
    duct::editor::project_manager::SurfaceState state{};
    state.operationFeedbackOpen = true;
    const duct::editor::project_manager::OperationFeedbackView feedback{
        .title = "Open Project Failed",
        .summary = "Project path does not exist.",
        .detail = "D:/Missing/Project.ductproj",
    };
    struct FrameOutcome {
        duct::editor::project_manager::SurfaceResult surface;
        std::optional<duct::dgui::Rect> observedTarget{};
    };
    const auto drawFrame = [&](bool observeTarget) -> duct::Result<FrameOutcome> {
        duct::dgui::test::ImGuiWindowScope window{"project manager feedback dismiss", kCanvasWidth,
                                                  kCanvasHeight};
        auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
        if (frameResult.IsErr()) {
            return duct::Result<FrameOutcome>::Err(std::move(frameResult).TakeError());
        }
        auto frame = std::move(frameResult).Unwrap();
        if (observeTarget) {
            auto observed = frame.ObserveSemanticTarget("pm_operation_feedback_primary");
            if (observed.IsErr()) {
                return duct::Result<FrameOutcome>::Err(std::move(observed).TakeError());
            }
        }
        auto drawn = duct::editor::project_manager::DrawSurface(
            frame, fixture.fonts, content, state, std::nullopt, 0.0F, feedback);
        if (drawn.IsErr()) {
            return duct::Result<FrameOutcome>::Err(std::move(drawn).TakeError());
        }
        FrameOutcome outcome{.surface = std::move(drawn).Unwrap()};
        if (observeTarget) {
            auto observed = frame.ObservedSemanticTarget();
            if (observed.IsErr()) {
                return duct::Result<FrameOutcome>::Err(std::move(observed).TakeError());
            }
            outcome.observedTarget = observed.Unwrap().logicalRect;
        }
        auto ended = frame.End();
        if (ended.IsErr()) {
            return duct::Result<FrameOutcome>::Err(std::move(ended).TakeError());
        }
        return duct::Result<FrameOutcome>::Ok(std::move(outcome));
    };

    auto initial = drawFrame(true);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    ASSERT_TRUE(initial.Unwrap().observedTarget.has_value());
    const auto target = *initial.Unwrap().observedTarget;
    const float targetX = (target.min.x + target.max.x) * 0.5F;
    const float targetY = (target.min.y + target.max.y) * 0.5F;

    auto settled = drawFrame(false);
    ASSERT_TRUE(settled.IsOk()) << settled.GetError().Message();
    EXPECT_TRUE(settled.Unwrap().surface.intents.empty());

    duct::dgui::test::QueueMousePosition(targetX, targetY);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    auto pressed = drawFrame(false);
    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    EXPECT_TRUE(pressed.Unwrap().surface.intents.empty());

    duct::dgui::test::QueueMousePosition(targetX, targetY);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto released = drawFrame(false);

    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    ASSERT_EQ(released.Unwrap().surface.intents.size(), 1U);
    EXPECT_TRUE(std::holds_alternative<duct::editor::project_manager::DismissOperationFeedback>(
        released.Unwrap().surface.intents.front()));
    EXPECT_FALSE(state.operationFeedbackOpen);
}

TEST(ProjectManagerSurface, LongOperationFeedbackSummaryIsClippedToSummaryRegion) {
    constexpr float kCanvasWidth = 1200.0F;
    constexpr float kCanvasHeight = 800.0F;
    duct::dgui::test::ImGuiContextGuard guard{kCanvasWidth, kCanvasHeight};
    duct::dgui::test::ImGuiWindowScope window{"project manager long feedback", kCanvasWidth,
                                              kCanvasHeight};
    ControlsFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    const std::array<duct::editor::project_manager::TemplateView, 1> kTemplates{{
        duct::editor::project_manager::TemplateView{
            .stableId = "empty-project",
            .name = "Empty Project",
            .category = "Built-in",
            .descriptionLine1 = "A clean project.",
            .descriptionLine2 = "Start with the foundation.",
            .engineVersion = "Duct 0.1.0-dev",
        },
    }};
    const duct::editor::project_manager::ContentView content{
        .projects = {},
        .templates = kTemplates,
        .summary =
            duct::editor::project_manager::SummaryView{
                .statusEngineText = "Duct 0.1.0-dev",
                .projectCountText = "0 projects",
                .lastScanText = "Recent projects index",
                .updateActionLabel = "Check for Updates",
                .templateCountText = "1 built-in template",
                .newProjectEngineText = "Duct 0.1.0-dev",
                .customTemplateEngineText = "Duct 0.1.0-dev",
            },
    };
    duct::editor::project_manager::SurfaceState state{};
    state.operationFeedbackOpen = true;
    const duct::editor::project_manager::OperationFeedbackView feedback{
        .title = "Create Project Failed",
        .summary = "CreateProjectFromTemplate: target directory already exists: "
                   "C:/Users/Administrator/AppData/Local/Temp/duct-r02/R02ExistingEmpty",
        .detail = "[Editor/AlreadyExists] CreateProjectFromTemplate: target directory already "
                  "exists",
    };

    auto drawn = duct::editor::project_manager::DrawSurface(frame, fixture.fonts, content, state,
                                                            std::nullopt, 0.0F, feedback);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    const auto layoutResult =
        duct::editor::project_manager::ResolveFeedbackModalLayout(kCanvasWidth, kCanvasHeight);
    ASSERT_TRUE(layoutResult.IsOk()) << layoutResult.GetError().Message();
    const auto summary = layoutResult.Unwrap().summary;
    EXPECT_TRUE(duct::dgui::test::WindowDrawListContainsClipRect(
        "Project Manager Feedback##pm_operation_feedback_modal", summary.x, summary.y,
        summary.x + summary.width, summary.y + summary.height))
        << "operation feedback summary draw command must be clipped to its layout region";
    EXPECT_TRUE(frame.End().IsOk());
}

TEST(ProjectManagerSurface, ApprovedOneHundredPercentModalContentKeepsDeclaredGeometry) {
    const std::string interRegularPath = InterRegularFontPath();
    duct::dgui::test::ImGuiContextGuard guard{1360.0F, 980.0F, 19.0F, interRegularPath.c_str()};
    duct::dgui::test::ImGuiWindowScope window{"project manager approved geometry", 1360.0F, 980.0F};
    ControlsFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();

    auto saveLabel = duct::dgui::MeasureText(fixture.fonts.ui, "Save Template");
    ASSERT_TRUE(saveLabel.IsOk()) << saveLabel.GetError().Message();
    auto saveWidth =
        duct::editor::project_manager::ResolveTextButtonWidth(132.0F, saveLabel.Unwrap().x, 5.0F);
    ASSERT_TRUE(saveWidth.IsOk()) << saveWidth.GetError().Message();
    EXPECT_FLOAT_EQ(saveWidth.Unwrap(), 132.0F);

    auto deleteLabel = duct::dgui::MeasureText(fixture.fonts.ui, "Delete Template");
    ASSERT_TRUE(deleteLabel.IsOk()) << deleteLabel.GetError().Message();
    auto deleteWidth =
        duct::editor::project_manager::ResolveTextButtonWidth(132.0F, deleteLabel.Unwrap().x, 5.0F);
    ASSERT_TRUE(deleteWidth.IsOk()) << deleteWidth.GetError().Message();
    EXPECT_FLOAT_EQ(deleteWidth.Unwrap(), 132.0F);

    auto longestDescription = duct::dgui::MeasureText(
        fixture.fonts.small, "The source project and projects created from this template");
    ASSERT_TRUE(longestDescription.IsOk()) << longestDescription.GetError().Message();
    EXPECT_LE(longestDescription.Unwrap().x + 40.0F,
              duct::editor::project_manager::kConfirmationModalWidth);
}

TEST(ProjectManagerSurface,
     DpiScaledSaveTemplateActionExpandsBeyondApprovedOneHundredPercentWidth) {
    constexpr float kCanvasWidth = 2040.0F;
    constexpr float kCanvasHeight = 1470.0F;
    duct::dgui::test::ImGuiContextGuard guard{kCanvasWidth, kCanvasHeight, 21.0F};
    duct::dgui::test::ImGuiWindowScope window{"project manager scaled save template", kCanvasWidth,
                                              kCanvasHeight};
    ControlsFixture fixture;
    auto fixtureInitialized = fixture.Initialize(21.0F / 19.0F);
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    ASSERT_TRUE(frame.ObserveSemanticTarget("pm_save_template_save").IsOk());

    const std::array<duct::editor::project_manager::ProjectView, 1> projects{{
        duct::editor::project_manager::ProjectView{
            .stableId = "project.fft-ocean",
            .name = "FFT Ocean",
            .path = "D:/project/FFT OCEAN",
            .meta = "Edited today",
            .engineVersion = "Duct 0.1.0-dev",
            .created = "Today",
            .lastEdited = "Today",
            .projectType = "C++",
        },
    }};
    const std::array<duct::editor::project_manager::TemplateView, 1> templates{{
        duct::editor::project_manager::TemplateView{
            .stableId = "template.empty-project",
            .name = "Empty Project",
            .category = "Built-in",
            .descriptionLine1 = "A clean project.",
            .descriptionLine2 = "Start with the foundation.",
            .engineVersion = "Duct 0.1.0-dev",
        },
    }};
    const duct::editor::project_manager::ContentView content{
        .projects = projects,
        .templates = templates,
        .summary =
            duct::editor::project_manager::SummaryView{
                .statusEngineText = "Duct 0.1.0-dev",
                .projectCountText = "1 project",
                .lastScanText = "Recent projects index",
                .updateActionLabel = "Check for Updates",
                .templateCountText = "1 template",
                .newProjectEngineText = "Duct 0.1.0-dev",
                .customTemplateEngineText = "Duct 0.1+",
            },
    };
    duct::editor::project_manager::SurfaceState state{};
    state.saveTemplateOpen = true;
    constexpr std::string_view kTemplateName = "FFT Ocean Template";
    kTemplateName.copy(state.saveTemplateName, kTemplateName.size());

    auto drawn = duct::editor::project_manager::DrawSurface(frame, fixture.fonts, content, state,
                                                            std::nullopt, 0.0F);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    auto target = frame.ObservedSemanticTarget();
    ASSERT_TRUE(target.IsOk()) << target.GetError().Message();
    EXPECT_GT(target.Unwrap().logicalRect.max.x - target.Unwrap().logicalRect.min.x, 132.0F);
    EXPECT_TRUE(frame.End().IsOk());
}

TEST(ProjectManagerSurface, DpiScaledDeleteConfirmationMeasuresBodyAndActionContent) {
    constexpr float kCanvasWidth = 2040.0F;
    constexpr float kCanvasHeight = 1470.0F;
    duct::dgui::test::ImGuiContextGuard guard{kCanvasWidth, kCanvasHeight, 21.0F};
    duct::dgui::test::ImGuiWindowScope window{"project manager scaled delete confirmation",
                                              kCanvasWidth, kCanvasHeight};
    ControlsFixture fixture;
    auto fixtureInitialized = fixture.Initialize(21.0F / 19.0F);
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    ASSERT_TRUE(frame.ObserveSemanticTarget("pm_confirmation_confirm").IsOk());

    const std::array<duct::editor::project_manager::TemplateView, 1> templates{{
        duct::editor::project_manager::TemplateView{
            .stableId = "template.empty-project",
            .name = "Empty Project",
            .category = "Custom",
            .descriptionLine1 = "A clean project.",
            .descriptionLine2 = "Start with the foundation.",
            .engineVersion = "Duct 0.1.0-dev",
        },
    }};
    const duct::editor::project_manager::ContentView content{
        .projects = {},
        .templates = templates,
        .summary =
            duct::editor::project_manager::SummaryView{
                .statusEngineText = "Duct 0.1.0-dev",
                .projectCountText = "0 projects",
                .lastScanText = "Recent projects index",
                .updateActionLabel = "Check for Updates",
                .templateCountText = "1 template",
                .newProjectEngineText = "Duct 0.1.0-dev",
                .customTemplateEngineText = "Duct 0.1+",
            },
    };
    duct::editor::project_manager::SurfaceState state{};
    state.confirmationOpen = true;
    state.pendingConfirmation = duct::editor::project_manager::Confirmation::DeleteCustomTemplate;

    auto drawn = duct::editor::project_manager::DrawSurface(frame, fixture.fonts, content, state,
                                                            std::nullopt, 0.0F);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    auto target = frame.ObservedSemanticTarget();
    ASSERT_TRUE(target.IsOk()) << target.GetError().Message();
    const auto observed = target.Unwrap();
    EXPECT_GT(observed.logicalRect.max.x - observed.logicalRect.min.x, 132.0F);
    const float approvedModalRightEdge =
        (kCanvasWidth + duct::editor::project_manager::kConfirmationModalWidth) * 0.5F;
    EXPECT_GT(observed.logicalRect.max.x, approvedModalRightEdge - 20.0F);
    EXPECT_TRUE(frame.End().IsOk());
}

TEST(ProjectManagerSurface, NoSearchMatchClearsSourceSelectionWithoutEmittingIntent) {
    duct::dgui::test::ImGuiContextGuard guard{1200.0F, 800.0F};
    duct::dgui::test::ImGuiWindowScope window{"project manager no match", 1200.0F, 800.0F};
    ControlsFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    const std::array<duct::editor::project_manager::ProjectView, 1> projects{{
        duct::editor::project_manager::ProjectView{
            .stableId = "project.alpha",
            .name = "Alpha",
            .path = "D:/Alpha",
            .meta = "Last opened 2026-07-15 00:00 UTC",
            .engineVersion = "0.1.0-dev",
            .created = "—",
            .lastEdited = "—",
            .projectType = "—",
        },
    }};
    const std::array<duct::editor::project_manager::TemplateView, 1> templates{{
        duct::editor::project_manager::TemplateView{
            .stableId = "empty-project",
            .name = "Empty Project",
            .category = "Built-in",
            .descriptionLine1 = "A clean project.",
            .descriptionLine2 = "Start with the foundation.",
            .engineVersion = "Duct 0.1.0-dev",
        },
    }};
    const duct::editor::project_manager::ContentView content{
        .projects = projects,
        .templates = templates,
        .summary =
            duct::editor::project_manager::SummaryView{
                .statusEngineText = "Duct 0.1.0-dev",
                .projectCountText = "1 project",
                .lastScanText = "Recent projects index",
                .updateActionLabel = "Check for Updates",
                .templateCountText = "1 built-in template",
                .newProjectEngineText = "Duct 0.1.0-dev",
                .customTemplateEngineText = "Duct 0.1.0-dev",
            },
    };
    duct::editor::project_manager::SurfaceState state{};
    constexpr std::string_view kSearch = "not-present";
    kSearch.copy(state.searchBuffer, kSearch.size());

    auto drawn = duct::editor::project_manager::DrawSurface(frame, fixture.fonts, content, state,
                                                            std::nullopt, 0.0F);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().intents.empty());
    EXPECT_EQ(state.selectedIndex, -1);
    EXPECT_TRUE(frame.End().IsOk());
}
