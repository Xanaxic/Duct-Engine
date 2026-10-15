#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "editor-app/app/workspace/editor_pane_context.h"
#include "editor-app/app/workspace/editor_scene_pane_frame_context.h"
#include "editor-app/app/workspace/editor_scene_pane_providers.h"
#include "editor-app/app/workspace/editor_workspace_composition.h"
#include "editor-app/app/workspace/editor_workspace_session.h"
#include "editor_workspace_test_fixture.h"
#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_widgets/duct_pane_tab_style.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <memory>

namespace {

using namespace duct;
using namespace duct::editor;
using namespace duct::editor::test;

struct PaneDrawProbe {
    std::size_t drawCalls = 0;
    ::duct::editor::workspace::LogicalRect contentRect;
    bool fail = false;
    bool focused = false;
};

class ProbePaneProvider final : public IPaneProvider {
  public:
    explicit ProbePaneProvider(std::shared_ptr<PaneDrawProbe> probe) : probe_(std::move(probe)) {}

    [[nodiscard]] auto EvaluateAvailability(const PaneAvailabilityContext&) const
        -> Result<SurfaceAvailability> override {
        return Result<SurfaceAvailability>::Ok({.state = SurfaceAvailabilityState::Ready});
    }

    [[nodiscard]] auto Draw(const PaneDrawContext& context) const -> Result<void> override {
        ++probe_->drawCalls;
        probe_->contentRect = context.contentRect;
        probe_->focused = context.presentation.focused;
        if (probe_->fail) {
            return Result<void>::Err(ErrorCode::InvalidState, "Pane draw failed",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }

  private:
    std::shared_ptr<PaneDrawProbe> probe_;
};

struct ProbeSceneRegistry {
    FrozenPaneRegistry registry;
    std::shared_ptr<PaneDrawProbe> hierarchy;
    std::shared_ptr<PaneDrawProbe> inspector;
    std::shared_ptr<PaneDrawProbe> assetBrowser;
    std::shared_ptr<PaneDrawProbe> console;
    std::shared_ptr<PaneDrawProbe> output;
};

[[nodiscard]] auto MakeProbeSceneRegistry() -> ProbeSceneRegistry {
    const auto keys = ScenePaneKeys();
    auto hierarchy = std::make_shared<PaneDrawProbe>();
    auto inspector = std::make_shared<PaneDrawProbe>();
    auto assetBrowser = std::make_shared<PaneDrawProbe>();
    auto console = std::make_shared<PaneDrawProbe>();
    auto output = std::make_shared<PaneDrawProbe>();
    PaneRegistry registry;
    const auto registerPane = [&](const PaneStableKey& key, PaneCategory category,
                                  const std::shared_ptr<PaneDrawProbe>& probe) {
        return registry.RegisterPane({
            .stableKey = key,
            .title = key.value,
            .icon = ui_theme::EditorIconRole::EditorPanel,
            .category = category,
            .capabilities =
                PaneCapabilities::Close | PaneCapabilities::Tab | PaneCapabilities::Split,
            .sizeContract =
                {
                    .ideal = {.width = 320.0F, .height = 280.0F},
                    .usableMinimum = {.width = 220.0F, .height = 160.0F},
                    .emergencyMinimum = {.width = 160.0F, .height = 100.0F},
                },
            .provider = std::make_unique<ProbePaneProvider>(probe),
        });
    };
    EXPECT_TRUE(registerPane(keys.hierarchy, PaneCategory::Panel, hierarchy).IsOk());
    EXPECT_TRUE(registerPane(keys.inspector, PaneCategory::Panel, inspector).IsOk());
    EXPECT_TRUE(registerPane(keys.assetBrowser, PaneCategory::Utility, assetBrowser).IsOk());
    EXPECT_TRUE(registerPane(keys.console, PaneCategory::Utility, console).IsOk());
    EXPECT_TRUE(registerPane(keys.output, PaneCategory::Utility, output).IsOk());
    auto frozen = registry.Freeze();
    EXPECT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    return {
        .registry = std::move(frozen).Unwrap(),
        .hierarchy = std::move(hierarchy),
        .inspector = std::move(inspector),
        .assetBrowser = std::move(assetBrowser),
        .console = std::move(console),
        .output = std::move(output),
    };
}

[[nodiscard]] auto SolveGeometry(const ::duct::editor::workspace::AcceptedState& state,
                                 const FrozenPaneRegistry& registry)
    -> ::duct::editor::workspace::Geometry {
    auto solved = ::duct::editor::workspace::SolveGeometry({
        .layout = state.layout,
        .paneRegistry = registry,
        .anchors = state.anchors,
        .toolStation = state.toolStation,
        .workspaceRect = {.x = 0.0F, .y = 24.0F, .width = 1000.0F, .height = 700.0F},
        .viewportSizeContract =
            {
                .ideal = {.width = 640.0F, .height = 480.0F},
                .usableMinimum = {.width = 400.0F, .height = 280.0F},
                .emergencyMinimum = {.width = 320.0F, .height = 220.0F},
            },
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeLayoutScale(),
        .paneTabHeight = 28.0F,
    });
    EXPECT_TRUE(solved.IsOk()) << solved.GetError().Message();
    return std::move(solved).Unwrap();
}

[[nodiscard]] auto DrawComposition(::duct::editor::workspace::Session& session,
                                   const FrozenPaneRegistry& registry,
                                   const ::duct::editor::workspace::Geometry& geometry,
                                   dgui::Runtime& runtime, duct::tests::ui_draw::Context& fixture,
                                   std::optional<PaneStableKey> focusedPane = {},
                                   workspace::HostId host = workspace::HostId::Primary())
    -> Result<::duct::editor::workspace::FrameResult> {
    auto frameResult = dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return Result<::duct::editor::workspace::FrameResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto inputResult = dgui::QueryInputState(frame.Context());
    if (inputResult.IsErr()) {
        return Result<::duct::editor::workspace::FrameResult>::Err(
            std::move(inputResult).TakeError());
    }
    const dgui::InputState input = std::move(inputResult).Unwrap();
    auto roots = SceneWorkspaceProductRoots(session.AcceptedState().anchors);
    if (host.kind == workspace::HostKind::Floating) {
        roots.clear();
        for (const auto& floating : session.AcceptedState().layout.floatingRoots) {
            if (floating.windowId == host.floatingWindow)
                roots.push_back(floating.root);
        }
    }
    auto composed = ::duct::editor::workspace::ComposeFrame({
        .paneRegistry = registry,
        .acceptedState = session.AcceptedState(),
        .geometry = geometry,
        .roots = roots,
        .frame = frame,
        .input = input,
        .feedback = session.Feedback(),
        .host = host,
        .pointerHost = host,
        .revision = session.Revision(),
        .geometryGeneration = 7U,
        .frameDeltaSeconds = 1.0F / 60.0F,
        .uiScale = duct::test::MakeLayoutScale(),
        .productShell = host.kind == workspace::HostKind::Primary,
        .focusedPane = focusedPane,
    });
    auto ended = frame.End();
    if (composed.IsErr()) {
        return composed;
    }
    if (ended.IsErr()) {
        return Result<::duct::editor::workspace::FrameResult>::Err(std::move(ended).TakeError());
    }
    return composed;
}

[[nodiscard]] auto Center(const ::duct::editor::workspace::LogicalRect& rect)
    -> ::duct::editor::workspace::LogicalPoint {
    return {.x = rect.x + rect.width * 0.5F, .y = rect.y + rect.height * 0.5F};
}

[[nodiscard]] auto FindPaneGroupContaining(const ::duct::editor::workspace::Layout& layout,
                                           const PaneStableKey& pane)
    -> std::optional<::duct::editor::workspace::NodeId> {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<::duct::editor::workspace::PaneGroup>(&node.content);
        if (group != nullptr && std::ranges::find(group->tabs, pane) != group->tabs.end()) {
            return node.id;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto NodeRect(const ::duct::editor::workspace::Geometry& geometry,
                            ::duct::editor::workspace::NodeId nodeId)
    -> ::duct::editor::workspace::LogicalRect {
    const auto found = std::ranges::find(geometry.tree.nodes, nodeId,
                                         &::duct::editor::workspace::NodeGeometry::nodeId);
    EXPECT_NE(found, geometry.tree.nodes.end());
    return found == geometry.tree.nodes.end() ? ::duct::editor::workspace::LogicalRect{}
                                              : found->rect;
}

[[nodiscard]] auto PaneTargetPoint(const ::duct::editor::workspace::Geometry& geometry,
                                   ::duct::editor::workspace::NodeId paneGroup,
                                   SceneDockPlacement placement)
    -> ::duct::editor::workspace::LogicalPoint {
    const std::array targets{
        SceneDockTarget{SceneDockPaneTarget{
            .paneGroup = paneGroup,
            .placement = SceneDockPlacement::Tab,
        }},
        SceneDockTarget{SceneDockPaneTarget{
            .paneGroup = paneGroup,
            .placement = SceneDockPlacement::Left,
        }},
        SceneDockTarget{SceneDockPaneTarget{
            .paneGroup = paneGroup,
            .placement = SceneDockPlacement::Right,
        }},
        SceneDockTarget{SceneDockPaneTarget{
            .paneGroup = paneGroup,
            .placement = SceneDockPlacement::Top,
        }},
        SceneDockTarget{SceneDockPaneTarget{
            .paneGroup = paneGroup,
            .placement = SceneDockPlacement::Bottom,
        }},
    };
    auto resolved = ::duct::editor::workspace::ResolveDockTargets(geometry, targets);
    EXPECT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    const auto found = std::ranges::find_if(resolved.Unwrap(), [&](const auto& target) {
        const auto* pane = std::get_if<SceneDockPaneTarget>(&target.target);
        return pane != nullptr && pane->paneGroup == paneGroup && pane->placement == placement;
    });
    EXPECT_NE(found, resolved.Unwrap().end());
    return Center(found->hitRect);
}

TEST(EditorWorkspaceComposition, GrowingFloatingPreviewUsesDesktopScopeAndRestoresHostCanvas) {
    namespace ws = duct::editor::workspace;
    dgui::test::ImGuiContextGuard context(1200, 800);
    duct::tests::ui_draw::Context ui;
    auto uiInitialized = ui.Initialize();
    ASSERT_TRUE(uiInitialized.IsOk()) << uiInitialized.GetError().Message();
    dgui::Runtime runtime;
    const auto caps = PaneCapabilities::Tab | PaneCapabilities::Split | PaneCapabilities::Float;
    const auto staying = PaneKey("test.staying");
    const auto moving = PaneKey("test.moving");
    auto registry = MakePaneRegistry({{.key = staying.value, .capabilities = caps},
                                      {.key = moving.value, .capabilities = caps}});
    auto state = BuildFloatingWorkspace({.tabs = {staying, moving}, .activePane = moving},
                                        {.x = 600, .y = 100, .width = 300, .height = 280});
    const auto group = state.layout.floatingRoots.front().root;
    auto created = ws::Session::Create(std::move(state), registry);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto session = std::move(created).Unwrap();
    auto geometry = SolveGeometry(session.AcceptedState(), registry);
    geometry.floatingHosts.front().contentWorkArea = ws::LogicalRect{0, 28, 1200, 772};
    const auto host =
        ws::HostId::Floating(session.AcceptedState().layout.floatingRoots.front().windowId);
    const std::array targets{SceneDockTarget{
        SceneDockPaneTarget{.paneGroup = group, .placement = SceneDockPlacement::Right}}};
    auto target = ws::ResolveDockTargets(geometry, targets);
    ASSERT_TRUE(target.IsOk()) << target.GetError().Message();
    ASSERT_FALSE(target.Unwrap().empty());
    const auto pointer = Center(target.Unwrap().front().hitRect);
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = moving,
                                   .sourcePaneGroup = group,
                                   .pointer = {650, 110},
                                   .dragThreshold = 1,
                                   .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = pointer, .pointerHost = host, .acceptedRevision = 0},
                                 &geometry)
                    .IsOk());
    ASSERT_TRUE(session.Feedback().PaneTabGesture()->preview.has_value());
    ImGui::GetIO().AddMousePosEvent(pointer.x, pointer.y);
    ImGui::GetIO().AddMouseButtonEvent(0, true);
    dgui::test::ImGuiWindowScope window("floating host", 1100, 760);
    const auto composed = DrawComposition(session, registry, geometry, runtime, ui, {}, host);
    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    EXPECT_EQ(session.Revision(), 0U);
}

TEST(EditorWorkspaceComposition, ShellSplitterEmitsTypedShellResizeIntent) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    duct::tests::ui_draw::Context ui;
    auto uiInitialized = ui.Initialize();
    ASSERT_TRUE(uiInitialized.IsOk()) << uiInitialized.GetError().Message();
    dgui::Runtime runtime;
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry);
    const auto shell = std::ranges::find(
        geometry.shellSplitters, ::duct::editor::workspace::ShellSplitter::RightSide,
        &::duct::editor::workspace::ShellSplitterGeometry::splitter);
    ASSERT_NE(shell, geometry.shellSplitters.end());
    const auto pointer = Center(shell->rect);
    {
        dgui::test::ImGuiWindowScope window("shell splitter", 1100.0F, 760.0F);
        ASSERT_TRUE(DrawComposition(session, registry, geometry, runtime, ui).IsOk());
    }
    dgui::test::QueueMousePosition(pointer.x, pointer.y);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("shell splitter", 1100.0F, 760.0F);

    const auto composed = DrawComposition(session, registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    ASSERT_EQ(composed.Unwrap().intents.size(), 1U);
    const auto* resize = std::get_if<::duct::editor::workspace::PressResizeIntent>(
        &composed.Unwrap().intents.front());
    ASSERT_NE(resize, nullptr);
    const auto* target =
        std::get_if<::duct::editor::workspace::ShellSplitterTarget>(&resize->target);
    ASSERT_NE(target, nullptr);
    EXPECT_EQ(target->splitter, ::duct::editor::workspace::ShellSplitter::RightSide);
    EXPECT_EQ(resize->baseRevision, session.Revision());
    EXPECT_EQ(resize->geometryGeneration, 7U);
}

TEST(EditorWorkspaceComposition, ClippedHierarchyRowLeavesSplitterAndInspectorTabInteractive) {
    namespace ws = duct::editor::workspace;
    for (const bool clickTab : {false, true}) {
        SCOPED_TRACE(clickTab ? "Inspector Tab bottom edge" : "half-visible Hierarchy row");
        dgui::test::ImGuiContextGuard context(1200, 800);
        duct::tests::ui_draw::Context ui;
        ASSERT_TRUE(ui.Initialize().IsOk());
        dgui::Runtime runtime;
        ScenePaneFrameContext paneContext;
        PaneRegistry mutableRegistry;
        auto registered = RegisterScenePanes(mutableRegistry, paneContext);
        ASSERT_TRUE(registered.IsOk());
        auto frozen = mutableRegistry.Freeze();
        ASSERT_TRUE(frozen.IsOk());
        auto registry = std::move(frozen).Unwrap();
        auto built =
            BuildDefaultSceneWorkspaceLayout(registry, registered.Unwrap(), DefaultMetrics());
        ASSERT_TRUE(built.IsOk());
        auto defaults = std::move(built).Unwrap();
        auto created = ws::Session::Create(
            {.layout = std::move(defaults.layout), .anchors = defaults.anchors}, registry);
        ASSERT_TRUE(created.IsOk());
        auto session = std::move(created).Unwrap();
        const auto geometry = SolveGeometry(session.AcceptedState(), registry);
        const auto hierarchyGroup =
            FindPaneGroupContaining(session.AcceptedState().layout, registered.Unwrap().hierarchy);
        const auto inspectorGroup =
            FindPaneGroupContaining(session.AcceptedState().layout, registered.Unwrap().inspector);
        ASSERT_TRUE(hierarchyGroup.has_value());
        ASSERT_TRUE(inspectorGroup.has_value());
        const auto hierarchyRect = NodeRect(geometry, *hierarchyGroup);
        const auto inspectorRect = NodeRect(geometry, *inspectorGroup);
        ASSERT_EQ(geometry.tree.splitters.size(), 1U);
        const auto splitter = geometry.tree.splitters.front();
        EXPECT_FLOAT_EQ(splitter.rect.height, 4.0F);
        auto tabStyle = editor_widgets::ResolvePaneTabStyle(*ui.theme.Current());
        ASSERT_TRUE(tabStyle.IsOk());
        const float tabHeight = tabStyle.Unwrap().tabHeight;
        // The content joins the Tab by 1px; end the last visible 23px row halfway.
        const float viewportHeight = hierarchyRect.height - (tabHeight - 1.0F) - 59.0F;
        const float scroll = std::fmod(11.5F - std::fmod(viewportHeight, 23.0F) + 23.0F, 23.0F);
        std::array<hierarchy::RowModel, 40> rows;
        for (std::size_t index = 0; index < rows.size(); ++index) {
            rows[index] = {.key = UiKey{index + 1}, .label = "Object"};
        }
        const auto& fonts = ui.theme.Current()->fonts;
        const auto bodyFont = fonts[static_cast<std::size_t>(ui_theme::FontRole::Body)];
        const auto annotation = fonts[static_cast<std::size_t>(ui_theme::FontRole::Annotation)];
        const auto title = fonts[static_cast<std::size_t>(ui_theme::FontRole::PanelTitle)];
        auto pointer =
            clickTab ? ws::LogicalPoint{inspectorRect.x + 70, inspectorRect.y + tabHeight - 0.5F}
                     : ws::LogicalPoint{splitter.rect.x + 70,
                                        splitter.rect.y + splitter.rect.height * 0.5F};
        bool tabPressed = false;
        bool resizePressed = false;
        bool resizeMoved = false;
        bool resizeReleased = false;
        for (int step = 0; step < 5; ++step) {
            dgui::test::QueueMousePosition(pointer.x + (step >= 3 && !clickTab ? 16 : 0),
                                           pointer.y + (step >= 3 && !clickTab ? 16 : 0));
            dgui::test::QueuePrimaryMouseButton(step == 2 || step == 3);
            dgui::test::ImGuiWindowScope window("clipped workspace", 1100, 760);
            auto begun = dgui::test::BeginFrame(runtime, ui.ui);
            ASSERT_TRUE(begun.IsOk());
            auto frame = std::move(begun).Unwrap();
            auto input = dgui::QueryInputState(frame.Context());
            ASSERT_TRUE(input.IsOk());
            ScenePaneIntentCollector intents;
            const ScenePaneFrame paneFrame{
                .frameSerial = frame.HostToken().Serial(),
                .hierarchy =
                    SceneHierarchyPaneFrame{
                        .surface = {.model = {.rows = rows, .scrollOffset = scroll},
                                    .fonts = {.body = bodyFont, .annotation = annotation},
                                    .input = input.Unwrap()}},
                .inspector =
                    InspectorPaneFrame{.surface = {.model = {.emptyMessage = "No selection"},
                                                   .fonts = {.body = bodyFont, .panelTitle = title},
                                                   .input = input.Unwrap()}},
                .intents = intents};
            ASSERT_TRUE(paneContext.BeginFrame(paneFrame).IsOk());
            const auto roots = SceneWorkspaceProductRoots(session.AcceptedState().anchors);
            auto composed = ws::ComposeFrame({.paneRegistry = registry,
                                              .acceptedState = session.AcceptedState(),
                                              .geometry = geometry,
                                              .roots = roots,
                                              .frame = frame,
                                              .input = input.Unwrap(),
                                              .feedback = session.Feedback(),
                                              .revision = session.Revision(),
                                              .geometryGeneration = 7,
                                              .frameDeltaSeconds = 1.0F / 60.0F,
                                              .uiScale = duct::test::MakeLayoutScale(),
                                              .productShell = true});
            ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
            for (const auto& intent : intents.hierarchy)
                EXPECT_FALSE(std::holds_alternative<hierarchy::SelectRowIntent>(intent));
            for (const auto& intent : composed.Unwrap().intents) {
                if (const auto* pressed = std::get_if<ws::PressResizeIntent>(&intent)) {
                    resizePressed = true;
                    EXPECT_EQ(step, 2);
                    ASSERT_TRUE(session.PressResize(*pressed, geometry).IsOk());
                }
                if (const auto* pressed = std::get_if<ws::PressPaneTabIntent>(&intent)) {
                    tabPressed = true;
                    EXPECT_EQ(pressed->pane, registered.Unwrap().inspector);
                }
                resizeMoved |= std::holds_alternative<ws::MoveResizeIntent>(intent);
                resizeReleased |= std::holds_alternative<ws::ReleaseResizeIntent>(intent);
            }
            ASSERT_TRUE(paneContext.FinishFrame(frame.HostToken().Serial()).IsOk());
            ASSERT_TRUE(frame.End().IsOk());
        }
        EXPECT_EQ(tabPressed, clickTab);
        EXPECT_EQ(resizePressed, !clickTab);
        EXPECT_EQ(resizeMoved, !clickTab);
        EXPECT_EQ(resizeReleased, !clickTab);
    }
}

TEST(EditorWorkspaceComposition, BottomStripShellResizeIntentRequiresExpandedState) {
    bool expandedEmittedResize = false;
    {
        dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
        duct::tests::ui_draw::Context ui;
        auto uiInitialized = ui.Initialize();
        ASSERT_TRUE(uiInitialized.IsOk()) << uiInitialized.GetError().Message();
        dgui::Runtime runtime;
        auto registry = MakeScenePaneRegistry();
        auto state = BuildDefaultWorkspace(registry);
        auto session =
            std::move(::duct::editor::workspace::Session::Create(std::move(state), registry))
                .Unwrap();
        const auto geometry = SolveGeometry(session.AcceptedState(), registry);
        const auto shell = std::ranges::find(
            geometry.shellSplitters, ::duct::editor::workspace::ShellSplitter::BottomStrip,
            &::duct::editor::workspace::ShellSplitterGeometry::splitter);
        ASSERT_NE(shell, geometry.shellSplitters.end());
        {
            dgui::test::ImGuiWindowScope window("expanded bottom shell splitter", 1100.0F, 760.0F);
            ASSERT_TRUE(DrawComposition(session, registry, geometry, runtime, ui).IsOk());
        }
        const auto pointer = Center(shell->rect);
        dgui::test::QueueMousePosition(pointer.x, pointer.y);
        dgui::test::QueuePrimaryMouseButton(true);
        dgui::test::ImGuiWindowScope window("expanded bottom shell splitter", 1100.0F, 760.0F);

        const auto composed = DrawComposition(session, registry, geometry, runtime, ui);

        ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
        expandedEmittedResize =
            std::ranges::any_of(composed.Unwrap().intents, [](const auto& intent) {
                const auto* resize =
                    std::get_if<::duct::editor::workspace::PressResizeIntent>(&intent);
                const auto* target =
                    resize == nullptr ? nullptr
                                      : std::get_if<::duct::editor::workspace::ShellSplitterTarget>(
                                            &resize->target);
                return target != nullptr &&
                       target->splitter == ::duct::editor::workspace::ShellSplitter::BottomStrip;
            });
    }

    bool collapsedEmittedResize = false;
    {
        dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
        duct::tests::ui_draw::Context ui;
        auto uiInitialized = ui.Initialize();
        ASSERT_TRUE(uiInitialized.IsOk()) << uiInitialized.GetError().Message();
        dgui::Runtime runtime;
        auto registry = MakeScenePaneRegistry();
        auto state = BuildDefaultWorkspace(registry);
        state.anchors.bottomStrip.collapsed = true;
        auto session =
            std::move(::duct::editor::workspace::Session::Create(std::move(state), registry))
                .Unwrap();
        const auto geometry = SolveGeometry(session.AcceptedState(), registry);
        const auto shell = std::ranges::find(
            geometry.shellSplitters, ::duct::editor::workspace::ShellSplitter::BottomStrip,
            &::duct::editor::workspace::ShellSplitterGeometry::splitter);
        ASSERT_NE(shell, geometry.shellSplitters.end());
        {
            dgui::test::ImGuiWindowScope window("collapsed bottom shell splitter", 1100.0F, 760.0F);
            ASSERT_TRUE(DrawComposition(session, registry, geometry, runtime, ui).IsOk());
        }
        const auto pointer = Center(shell->rect);
        dgui::test::QueueMousePosition(pointer.x, pointer.y);
        dgui::test::QueuePrimaryMouseButton(true);
        dgui::test::ImGuiWindowScope window("collapsed bottom shell splitter", 1100.0F, 760.0F);

        const auto composed = DrawComposition(session, registry, geometry, runtime, ui);

        ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
        collapsedEmittedResize =
            std::ranges::any_of(composed.Unwrap().intents, [](const auto& intent) {
                const auto* resize =
                    std::get_if<::duct::editor::workspace::PressResizeIntent>(&intent);
                const auto* target =
                    resize == nullptr ? nullptr
                                      : std::get_if<::duct::editor::workspace::ShellSplitterTarget>(
                                            &resize->target);
                return target != nullptr &&
                       target->splitter == ::duct::editor::workspace::ShellSplitter::BottomStrip;
            });
    }

    EXPECT_TRUE(expandedEmittedResize);
    EXPECT_FALSE(collapsedEmittedResize);
}

TEST(EditorWorkspaceComposition, BottomStripSpanGripEmitsTypedPressIntent) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    duct::tests::ui_draw::Context ui;
    auto uiInitialized = ui.Initialize();
    ASSERT_TRUE(uiInitialized.IsOk()) << uiInitialized.GetError().Message();
    dgui::Runtime runtime;
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.scopes.bottomStripSpanGrip.has_value());
    {
        dgui::test::ImGuiWindowScope window("bottom span grip", 1100.0F, 760.0F);
        ASSERT_TRUE(DrawComposition(session, registry, geometry, runtime, ui).IsOk());
    }
    const auto pointer = Center(*geometry.scopes.bottomStripSpanGrip);
    dgui::test::QueueMousePosition(pointer.x, pointer.y);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("bottom span grip", 1100.0F, 760.0F);

    const auto composed = DrawComposition(session, registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    const auto pressed = std::ranges::find_if(composed.Unwrap().intents, [](const auto& intent) {
        return std::holds_alternative<::duct::editor::workspace::PressBottomStripSpanGripIntent>(
            intent);
    });
    ASSERT_NE(pressed, composed.Unwrap().intents.end());
    const auto& intent =
        std::get<::duct::editor::workspace::PressBottomStripSpanGripIntent>(*pressed);
    EXPECT_EQ(intent.baseRevision, session.Revision());
    EXPECT_FLOAT_EQ(intent.pointer.x, pointer.x);
    EXPECT_FLOAT_EQ(intent.pointer.y, pointer.y);
}

TEST(EditorWorkspaceComposition, BottomStripCollapseControlEmitsTypedIntent) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    duct::tests::ui_draw::Context ui;
    auto uiInitialized = ui.Initialize();
    ASSERT_TRUE(uiInitialized.IsOk()) << uiInitialized.GetError().Message();
    dgui::Runtime runtime;
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.scopes.bottomStripCollapse.has_value());
    {
        dgui::test::ImGuiWindowScope window("bottom collapse", 1100.0F, 760.0F);
        ASSERT_TRUE(DrawComposition(session, registry, geometry, runtime, ui).IsOk());
    }
    const auto pointer = Center(*geometry.scopes.bottomStripCollapse);
    dgui::test::QueueMousePosition(pointer.x, pointer.y);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("bottom collapse", 1100.0F, 760.0F);

    const auto composed = DrawComposition(session, registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    const auto collapsed = std::ranges::find_if(composed.Unwrap().intents, [](const auto& intent) {
        return std::holds_alternative<::duct::editor::workspace::SetBottomStripCollapsedIntent>(
            intent);
    });
    ASSERT_NE(collapsed, composed.Unwrap().intents.end());
    const auto& intent =
        std::get<::duct::editor::workspace::SetBottomStripCollapsedIntent>(*collapsed);
    EXPECT_TRUE(intent.collapsed);
    EXPECT_EQ(intent.baseRevision, session.Revision());
    EXPECT_EQ(intent.geometryGeneration, 7U);
}

TEST(EditorWorkspaceComposition, ActiveBottomStripSpanFeedbackEmitsCurrentMoveIntent) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    duct::tests::ui_draw::Context ui;
    auto uiInitialized = ui.Initialize();
    ASSERT_TRUE(uiInitialized.IsOk()) << uiInitialized.GetError().Message();
    dgui::Runtime runtime;
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.scopes.bottomStripSpanGrip.has_value());
    ASSERT_TRUE(geometry.scopes.bottomStrip.has_value());
    const auto targets = ::duct::editor::workspace::ResolveBottomStripCoverageTargets(
        geometry, kBottomStripCoverages);
    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    const auto full =
        std::ranges::find(targets.Unwrap(), BottomStripCoverage::Full,
                          &::duct::editor::workspace::BottomStripCoverageTargetGeometry::coverage);
    ASSERT_NE(full, targets.Unwrap().end());
    const auto pointer = Center(full->hitRect);
    ASSERT_TRUE(
        session
            .PressBottomStripSpanGrip({.pointer = Center(*geometry.scopes.bottomStripSpanGrip),
                                       .dragThreshold = 1.0F,
                                       .baseRevision = 0})
            .IsOk());
    ASSERT_TRUE(
        session
            .MoveBottomStripSpanGrip(
                {.pointer = pointer, .acceptedRevision = 0, .frameDeltaSeconds = 0.3F}, geometry)
            .IsOk());
    const auto* feedback = session.Feedback().BottomStripSpanGesture();
    ASSERT_NE(feedback, nullptr);
    EXPECT_EQ(feedback->state, ::duct::editor::workspace::GestureState::Dragging);
    ASSERT_EQ(feedback->targets.size(), kBottomStripCoverages.size());
    ASSERT_TRUE(feedback->highlightedCoverage.has_value());
    EXPECT_EQ(*feedback->highlightedCoverage, BottomStripCoverage::Full);
    ASSERT_TRUE(feedback->preview.has_value());
    EXPECT_GT(feedback->preview->incomingRect.width, geometry.scopes.bottomStrip->width);
    dgui::test::QueueMousePosition(pointer.x, pointer.y);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("active bottom span feedback", 1100.0F, 760.0F);

    const auto composed = DrawComposition(session, registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    const auto moved = std::ranges::find_if(composed.Unwrap().intents, [](const auto& intent) {
        return std::holds_alternative<::duct::editor::workspace::MoveBottomStripSpanGripIntent>(
            intent);
    });
    ASSERT_NE(moved, composed.Unwrap().intents.end());
    const auto& intent = std::get<::duct::editor::workspace::MoveBottomStripSpanGripIntent>(*moved);
    EXPECT_EQ(intent.acceptedRevision, session.Revision());
    EXPECT_FLOAT_EQ(intent.pointer.x, pointer.x);
    EXPECT_FLOAT_EQ(intent.pointer.y, pointer.y);
}

TEST(EditorWorkspaceComposition, NodeSplitterEmitsInternalSplitResizeIntent) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    duct::tests::ui_draw::Context ui;
    auto uiInitialized = ui.Initialize();
    ASSERT_TRUE(uiInitialized.IsOk()) << uiInitialized.GetError().Message();
    dgui::Runtime runtime;
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_EQ(geometry.tree.splitters.size(), 1U);
    const auto pointer = Center(geometry.tree.splitters.front().rect);
    {
        dgui::test::ImGuiWindowScope window("node splitter", 1100.0F, 760.0F);
        ASSERT_TRUE(DrawComposition(session, registry, geometry, runtime, ui).IsOk());
    }
    dgui::test::QueueMousePosition(pointer.x, pointer.y);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("node splitter", 1100.0F, 760.0F);

    const auto composed = DrawComposition(session, registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    ASSERT_EQ(composed.Unwrap().intents.size(), 1U);
    const auto* resize = std::get_if<::duct::editor::workspace::PressResizeIntent>(
        &composed.Unwrap().intents.front());
    ASSERT_NE(resize, nullptr);
    const auto* target =
        std::get_if<::duct::editor::workspace::TreeSplitterTarget>(&resize->target);
    ASSERT_NE(target, nullptr);
    EXPECT_EQ(target->splitNode, geometry.tree.splitters.front().splitNodeId);
    EXPECT_EQ(resize->geometryGeneration, 7U);
}

TEST(EditorWorkspaceComposition, ActiveResizeEmitsMoveThenReleaseIntents) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    duct::tests::ui_draw::Context ui;
    auto uiInitialized = ui.Initialize();
    ASSERT_TRUE(uiInitialized.IsOk()) << uiInitialized.GetError().Message();
    dgui::Runtime runtime;
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_EQ(geometry.tree.splitters.size(), 1U);
    const auto pointer = Center(geometry.tree.splitters.front().rect);
    dgui::test::QueueMousePosition(pointer.x, pointer.y);
    dgui::test::QueuePrimaryMouseButton(true);
    {
        dgui::test::ImGuiWindowScope window("prime active resize", 1100.0F, 760.0F);
        ASSERT_TRUE(DrawComposition(session, registry, geometry, runtime, ui).IsOk());
    }
    ASSERT_TRUE(session
                    .PressResize({.target =
                                      ::duct::editor::workspace::TreeSplitterTarget{
                                          .splitNode = geometry.tree.splitters.front().splitNodeId},
                                  .pointer = pointer,
                                  .baseRevision = 0,
                                  .geometryGeneration = 7},
                                 geometry)
                    .IsOk());

    dgui::test::QueueMousePosition(pointer.x + 20.0F, pointer.y);
    dgui::test::QueuePrimaryMouseButton(true);
    {
        dgui::test::ImGuiWindowScope window("active resize move", 1100.0F, 760.0F);
        const auto composed = DrawComposition(session, registry, geometry, runtime, ui);
        ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
        const auto move = std::ranges::find_if(composed.Unwrap().intents, [](const auto& intent) {
            return std::holds_alternative<::duct::editor::workspace::MoveResizeIntent>(intent);
        });
        ASSERT_NE(move, composed.Unwrap().intents.end());
        EXPECT_EQ(std::get<::duct::editor::workspace::MoveResizeIntent>(*move).acceptedRevision,
                  session.Revision());
    }

    dgui::test::QueueMousePosition(pointer.x + 20.0F, pointer.y);
    dgui::test::QueuePrimaryMouseButton(false);
    dgui::test::ImGuiWindowScope window("active resize release", 1100.0F, 760.0F);
    const auto composed = DrawComposition(session, registry, geometry, runtime, ui);
    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    const auto release = std::ranges::find_if(composed.Unwrap().intents, [](const auto& intent) {
        return std::holds_alternative<::duct::editor::workspace::ReleaseResizeIntent>(intent);
    });
    ASSERT_NE(release, composed.Unwrap().intents.end());
    EXPECT_EQ(std::get<::duct::editor::workspace::ReleaseResizeIntent>(*release).acceptedRevision,
              session.Revision());
}

TEST(EditorWorkspaceComposition, DrawsOnlyTheActivePaneInEachGroup) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    duct::tests::ui_draw::Context ui;
    auto uiInitialized = ui.Initialize();
    ASSERT_TRUE(uiInitialized.IsOk()) << uiInitialized.GetError().Message();
    dgui::Runtime runtime;
    auto registry = MakeProbeSceneRegistry();
    auto state = BuildDefaultWorkspace(registry.registry);
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry.registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    dgui::test::ImGuiWindowScope window("active pane draw", 1100.0F, 760.0F);

    const auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    EXPECT_EQ(registry.hierarchy->drawCalls, 1U);
    EXPECT_EQ(registry.inspector->drawCalls, 1U);
    EXPECT_EQ(registry.assetBrowser->drawCalls, 1U);
    EXPECT_EQ(registry.console->drawCalls, 0U);
    EXPECT_EQ(registry.output->drawCalls, 0U);
    EXPECT_GT(registry.assetBrowser->contentRect.width, 0.0F);
    EXPECT_GT(registry.assetBrowser->contentRect.height, 0.0F);
}

TEST(EditorWorkspaceComposition, NativeScopesAndPresentationFocusBelongToDrawnPanes) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    duct::tests::ui_draw::Context ui;
    auto uiInitialized = ui.Initialize();
    ASSERT_TRUE(uiInitialized.IsOk()) << uiInitialized.GetError().Message();
    dgui::Runtime runtime;
    auto registry = MakeProbeSceneRegistry();
    auto state = BuildDefaultWorkspace(registry.registry);
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry.registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    dgui::test::ImGuiWindowScope window("pane keyboard focus", 1100.0F, 760.0F);
    const auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui,
                                          ScenePaneKeys().assetBrowser);
    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    EXPECT_TRUE(registry.assetBrowser->focused);
    EXPECT_FALSE(registry.hierarchy->focused);
    EXPECT_FALSE(registry.inspector->focused);
    const auto observations = runtime.InputObservations();
    EXPECT_TRUE(std::ranges::any_of(observations, [](const auto& observation) {
        return observation.scope == ScenePaneKeys().assetBrowser.value;
    }));
    EXPECT_TRUE(std::ranges::any_of(observations, [](const auto& observation) {
        return observation.scope == ScenePaneKeys().console.value;
    }));
}

TEST(EditorWorkspaceComposition, PropagatesActivePaneDrawFailure) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    duct::tests::ui_draw::Context ui;
    auto uiInitialized = ui.Initialize();
    ASSERT_TRUE(uiInitialized.IsOk()) << uiInitialized.GetError().Message();
    dgui::Runtime runtime;
    auto registry = MakeProbeSceneRegistry();
    registry.assetBrowser->fail = true;
    auto state = BuildDefaultWorkspace(registry.registry);
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry.registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    dgui::test::ImGuiWindowScope window("pane draw failure", 1100.0F, 760.0F);

    const auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    EXPECT_TRUE(composed.IsErr());
    EXPECT_EQ(registry.assetBrowser->drawCalls, 1U);
}

TEST(EditorWorkspaceComposition, EscapeDoesNotPublishAWorkspaceIntent) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    duct::tests::ui_draw::Context ui;
    auto uiInitialized = ui.Initialize();
    ASSERT_TRUE(uiInitialized.IsOk()) << uiInitialized.GetError().Message();
    dgui::Runtime runtime;
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto utilityGroup = *state.anchors.bottomStrip.root;
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().console,
                                   .sourcePaneGroup = utilityGroup,
                                   .pointer = {.x = 10.0F, .y = 10.0F},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0})
                    .IsOk());
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    dgui::test::ImGuiWindowScope window("gesture cancel", 1100.0F, 760.0F);

    const auto composed = DrawComposition(session, registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    EXPECT_TRUE(composed.Unwrap().intents.empty());
}

TEST(EditorWorkspaceComposition, TabDragOverDestinationStripEmitsTargetedMoveIntent) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    duct::tests::ui_draw::Context ui;
    auto uiInitialized = ui.Initialize();
    ASSERT_TRUE(uiInitialized.IsOk()) << uiInitialized.GetError().Message();
    dgui::Runtime runtime;
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry);
    const auto sourceGroup =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().hierarchy);
    const auto destinationGroup =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().inspector);
    ASSERT_TRUE(sourceGroup.has_value());
    ASSERT_TRUE(destinationGroup.has_value());
    const auto destinationRect = NodeRect(geometry, *destinationGroup);

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().hierarchy,
                                   .sourcePaneGroup = *sourceGroup,
                                   .pointer = {.x = 0.0F, .y = 0.0F},
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = PaneTargetPoint(geometry, *destinationGroup,
                                                             SceneDockPlacement::Tab),
                                  .acceptedRevision = 0},
                                 &geometry)
                    .IsOk());
    const auto* feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    EXPECT_EQ(feedback->state, ::duct::editor::workspace::GestureState::Dragging);
    ASSERT_EQ(feedback->destinationPaneGroup, destinationGroup);
    ASSERT_TRUE(feedback->destinationIndex.has_value());

    const auto stripPointer = ::duct::editor::workspace::LogicalPoint{
        .x = destinationRect.x + destinationRect.width * 0.5F, .y = destinationRect.y + 10.0F};
    dgui::test::QueueMousePosition(stripPointer.x, stripPointer.y);
    {
        dgui::test::ImGuiWindowScope window("tab drag warm up", 1100.0F, 760.0F);
        ASSERT_TRUE(DrawComposition(session, registry, geometry, runtime, ui).IsOk());
    }
    dgui::test::QueueMousePosition(stripPointer.x, stripPointer.y);
    dgui::test::QueuePrimaryMouseButton(true);
    {
        dgui::test::ImGuiWindowScope window("tab drag over destination strip", 1100.0F, 760.0F);

        const auto composed = DrawComposition(session, registry, geometry, runtime, ui);

        ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
        const auto move = std::ranges::find_if(composed.Unwrap().intents, [](const auto& intent) {
            return std::holds_alternative<::duct::editor::workspace::MovePaneTabIntent>(intent);
        });
        ASSERT_NE(move, composed.Unwrap().intents.end());
        const auto& intent = std::get<::duct::editor::workspace::MovePaneTabIntent>(*move);
        EXPECT_EQ(intent.destinationPaneGroup, destinationGroup);
        ASSERT_TRUE(intent.destinationIndex.has_value());
        EXPECT_LE(*intent.destinationIndex, 1U);
        EXPECT_EQ(intent.acceptedRevision, session.Revision());
    }

    // The destination Tab-strip rect is half-open: a pointer exactly on its max edge is outside
    // the drop target, so the hit above is a deliberate normalization rather than a closed rect.
    // The retained move must then carry no destination.
    const auto edgePointer = ::duct::editor::workspace::LogicalPoint{
        .x = destinationRect.x + destinationRect.width, .y = stripPointer.y};
    dgui::test::QueueMousePosition(edgePointer.x, edgePointer.y);
    {
        dgui::test::ImGuiWindowScope edgeWarmup("tab drag max edge warm up", 1100.0F, 760.0F);
        ASSERT_TRUE(DrawComposition(session, registry, geometry, runtime, ui).IsOk());
    }
    dgui::test::QueueMousePosition(edgePointer.x, edgePointer.y);
    dgui::test::QueuePrimaryMouseButton(true);
    {
        dgui::test::ImGuiWindowScope edgeWindow("tab drag over destination strip max edge", 1100.0F,
                                                760.0F);

        const auto edgeComposed = DrawComposition(session, registry, geometry, runtime, ui);

        ASSERT_TRUE(edgeComposed.IsOk()) << edgeComposed.GetError().Message();
        const bool targetedAtMaxEdge =
            std::ranges::any_of(edgeComposed.Unwrap().intents, [&](const auto& edgeIntent) {
                const auto* edgeMove =
                    std::get_if<::duct::editor::workspace::MovePaneTabIntent>(&edgeIntent);
                return edgeMove != nullptr && edgeMove->destinationPaneGroup == destinationGroup;
            });
        EXPECT_FALSE(targetedAtMaxEdge) << "Tab-strip drop hit must exclude the max edge";
    }
}

[[nodiscard]] auto BuildGroupDragWorkspace() -> ::duct::editor::workspace::AcceptedState {
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    const auto sourceGroup = AddNode(
        state.layout.nodes, ::duct::editor::workspace::PaneGroup{
                                .tabs = {ScenePaneKeys().hierarchy, ScenePaneKeys().inspector},
                                .activePane = ScenePaneKeys().hierarchy});
    const auto localPanel = PaneKey("test.scene.local_panel");
    const auto destinationGroup =
        AddNode(state.layout.nodes, ::duct::editor::workspace::PaneGroup{.tabs = {localPanel},
                                                                         .activePane = localPanel});
    state.anchors.rightSideRoot =
        AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                        .axis = ::duct::editor::workspace::SplitAxis::TopBottom,
                                        .first = sourceGroup,
                                        .second = destinationGroup,
                                        .ratio = 0.5F});
    const auto utilityGroup = AddNode(
        state.layout.nodes,
        ::duct::editor::workspace::PaneGroup{
            .tabs = {ScenePaneKeys().assetBrowser, ScenePaneKeys().console, ScenePaneKeys().output},
            .activePane = ScenePaneKeys().assetBrowser});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.bottomStrip = {.root = utilityGroup, .rememberedHeight = 220.0F};
    state.anchors.leftSideRememberedWidth = 320.0F;
    state.anchors.rightSideRememberedWidth = 320.0F;
    return state;
}

TEST(EditorWorkspaceComposition, GroupDragOverDestinationStripEmitsTargetedMoveIntent) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    duct::tests::ui_draw::Context ui;
    auto uiInitialized = ui.Initialize();
    ASSERT_TRUE(uiInitialized.IsOk()) << uiInitialized.GetError().Message();
    dgui::Runtime runtime;
    auto registry = MakePaneRegistry({
        {.key = "test.scene.hierarchy", .category = PaneCategory::Panel},
        {.key = "test.scene.inspector", .category = PaneCategory::Panel},
        {.key = "test.scene.local_panel", .category = PaneCategory::Panel},
        {.key = "test.scene.asset_browser", .category = PaneCategory::Utility},
        {.key = "test.scene.console", .category = PaneCategory::Utility},
        {.key = "test.scene.output", .category = PaneCategory::Utility},
    });
    auto session =
        std::move(::duct::editor::workspace::Session::Create(BuildGroupDragWorkspace(), registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry);
    const auto sourceGroup =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().hierarchy);
    const auto destinationGroup =
        FindPaneGroupContaining(session.AcceptedState().layout, PaneKey("test.scene.local_panel"));
    ASSERT_TRUE(sourceGroup.has_value());
    ASSERT_TRUE(destinationGroup.has_value());
    const auto destinationRect = NodeRect(geometry, *destinationGroup);

    ASSERT_TRUE(session
                    .PressPaneGroupDrag({.sourcePaneGroup = *sourceGroup,
                                         .pointer = {.x = 0.0F, .y = 0.0F},
                                         .dragThreshold = 1.0F,
                                         .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = PaneTargetPoint(geometry, *destinationGroup,
                                                                   SceneDockPlacement::Tab),
                                        .acceptedRevision = 0},
                                       &geometry)
                    .IsOk());
    const auto* feedback = session.Feedback().PaneGroupDragGesture();
    ASSERT_NE(feedback, nullptr);
    EXPECT_EQ(feedback->state, ::duct::editor::workspace::GestureState::Dragging);
    ASSERT_EQ(feedback->destinationPaneGroup, destinationGroup);
    ASSERT_TRUE(feedback->destinationIndex.has_value());

    const auto stripPointer = ::duct::editor::workspace::LogicalPoint{
        .x = destinationRect.x + destinationRect.width * 0.5F, .y = destinationRect.y + 10.0F};
    dgui::test::QueueMousePosition(stripPointer.x, stripPointer.y);
    {
        dgui::test::ImGuiWindowScope window("group drag warm up", 1100.0F, 760.0F);
        ASSERT_TRUE(DrawComposition(session, registry, geometry, runtime, ui).IsOk());
    }
    dgui::test::QueueMousePosition(stripPointer.x, stripPointer.y);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("group drag over destination strip", 1100.0F, 760.0F);

    const auto composed = DrawComposition(session, registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    const auto move = std::ranges::find_if(composed.Unwrap().intents, [](const auto& intent) {
        return std::holds_alternative<::duct::editor::workspace::MovePaneGroupDragIntent>(intent);
    });
    ASSERT_NE(move, composed.Unwrap().intents.end());
    const auto& intent = std::get<::duct::editor::workspace::MovePaneGroupDragIntent>(*move);
    EXPECT_EQ(intent.destinationPaneGroup, destinationGroup);
    ASSERT_TRUE(intent.destinationIndex.has_value());
    EXPECT_LE(*intent.destinationIndex, 1U);
    EXPECT_EQ(intent.acceptedRevision, session.Revision());
}

TEST(EditorWorkspaceComposition, ActiveSpanGripDisablesCollapseControlIntent) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    duct::tests::ui_draw::Context ui;
    auto uiInitialized = ui.Initialize();
    ASSERT_TRUE(uiInitialized.IsOk()) << uiInitialized.GetError().Message();
    dgui::Runtime runtime;
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.scopes.bottomStripCollapse.has_value());
    ASSERT_TRUE(geometry.scopes.bottomStripSpanGrip.has_value());
    ASSERT_TRUE(
        session
            .PressBottomStripSpanGrip({.pointer = Center(*geometry.scopes.bottomStripSpanGrip),
                                       .dragThreshold = 1.0F,
                                       .baseRevision = 0})
            .IsOk());
    const auto pointer = Center(*geometry.scopes.bottomStripCollapse);
    {
        dgui::test::ImGuiWindowScope window("span grip disabled warm up", 1100.0F, 760.0F);
        ASSERT_TRUE(DrawComposition(session, registry, geometry, runtime, ui).IsOk());
    }
    dgui::test::QueueMousePosition(pointer.x, pointer.y);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("span grip disabled collapse control", 1100.0F, 760.0F);

    const auto composed = DrawComposition(session, registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    EXPECT_FALSE(std::ranges::any_of(composed.Unwrap().intents, [](const auto& intent) {
        return std::holds_alternative<::duct::editor::workspace::SetBottomStripCollapsedIntent>(
            intent);
    }));
}

} // namespace
