#include "tests/unit/dgui/dgui_test_frame.h"

#include "editor-app/app/workspace/editor_pane_context.h"
#include "editor-app/app/workspace/editor_workspace_composition.h"
#include "editor-app/app/workspace/editor_workspace_session.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <concepts>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace duct::editor {
namespace {

constexpr auto MakeGeneratedTestAtlases() {
    std::array<ui_runtime::UiIconAtlasDesc, ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t index = 0; index < atlases.size(); ++index) {
        const auto& layout = ui_runtime::kGeneratedEditorIconAtlasLayouts[index];
        atlases[index] = ui_runtime::UiIconAtlasDesc{
            .texture = ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + index),
            .width = layout.width,
            .height = layout.height,
        };
    }
    return atlases;
}

inline constexpr auto kGeneratedTestAtlases = MakeGeneratedTestAtlases();

class TestFontResolver final : public ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const ui_theme::UiFontSpec& spec) -> Result<ui_theme::UiFontBinding> override {
        return Result<ui_theme::UiFontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

struct CompositionUiFixture {
    ui_theme::UiThemeRuntimeStore theme;
    ui_runtime::UiIconRegistry icons;
    ui_runtime::UiTexturePolicy texturePolicy;
    ui_runtime::UiDrawContext ui;

    CompositionUiFixture() {
        TestFontResolver resolver;
        auto source = ui_theme::MakeThemeSource(ui_theme::UiThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = ui_theme::ResolveThemeTokens(source.Unwrap(), resolver, 1.0F, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        EXPECT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());
        EXPECT_TRUE(
            icons.ApplyAtlases(kGeneratedTestAtlases, ui_runtime::GeneratedEditorIconManifest())
                .IsOk());
        const ui_runtime::UiTextureRoleAvailabilityDesc availability{
            .role = ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        };
        ui_runtime::UiTexturePolicyDesc policy{};
        policy.availability = &availability;
        policy.availabilityCount = 1;
        EXPECT_TRUE(texturePolicy.Initialize(policy).IsOk());
        ui = {.theme = &theme, .icons = &icons, .texturePolicy = &texturePolicy};
    }
};

struct PaneProviderProbe {
    std::size_t availabilityCalls = 0;
    std::size_t drawCalls = 0;
    EditorWorkspaceLogicalRect contentRect{};
    EditorSurfaceAvailability availability{.state = EditorSurfaceAvailabilityState::Ready};
    bool failDraw = false;
};

class RecordingPaneProvider final : public IEditorPaneProvider {
  public:
    explicit RecordingPaneProvider(std::shared_ptr<PaneProviderProbe> probe)
        : probe_(std::move(probe)) {}

    [[nodiscard]] auto EvaluateAvailability(const EditorPaneAvailabilityContext&) const
        -> Result<EditorSurfaceAvailability> override {
        ++probe_->availabilityCalls;
        return Result<EditorSurfaceAvailability>::Ok(probe_->availability);
    }

    [[nodiscard]] auto Draw(const EditorPaneDrawContext& context) const -> Result<void> override {
        ++probe_->drawCalls;
        probe_->contentRect = context.contentRect;
        if (probe_->failDraw) {
            return Result<void>::Err(ErrorCode::InvalidState, "Provider draw failed",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }

  private:
    std::shared_ptr<PaneProviderProbe> probe_;
};

[[nodiscard]] auto PaneKey(std::string_view value) -> EditorPaneStableKey {
    return {.value = std::string(value)};
}

struct CompositionRegistry {
    FrozenEditorPaneRegistry registry;
    std::shared_ptr<PaneProviderProbe> hierarchy;
    std::shared_ptr<PaneProviderProbe> inspector;
};

[[nodiscard]] auto MakeRegistry() -> CompositionRegistry {
    auto hierarchy = std::make_shared<PaneProviderProbe>();
    auto inspector = std::make_shared<PaneProviderProbe>();
    EditorPaneRegistry registry;
    const auto registerPane = [&](std::string_view key, std::string_view title,
                                  ui_theme::EditorIconRole icon,
                                  std::shared_ptr<PaneProviderProbe> probe) {
        return registry.RegisterPane({
            .stableKey = PaneKey(key),
            .title = std::string(title),
            .icon = icon,
            .category = EditorPaneCategory::Panel,
            .capabilities = EditorPaneCapabilities::Close | EditorPaneCapabilities::Tab |
                            EditorPaneCapabilities::Split | EditorPaneCapabilities::Float,
            .sizeContract =
                {
                    .ideal = {.width = 300.0F, .height = 360.0F},
                    .usableMinimum = {.width = 220.0F, .height = 180.0F},
                    .emergencyMinimum = {.width = 160.0F, .height = 120.0F},
                },
            .provider = std::make_unique<RecordingPaneProvider>(std::move(probe)),
        });
    };
    EXPECT_TRUE(registerPane("scene.hierarchy", "Hierarchy",
                             ui_theme::EditorIconRole::EditorCollection, hierarchy)
                    .IsOk());
    EXPECT_TRUE(registerPane("scene.inspector", "Inspector", ui_theme::EditorIconRole::EditorPanel,
                             inspector)
                    .IsOk());
    auto frozen = registry.Freeze();
    EXPECT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    return {.registry = std::move(frozen).Unwrap(),
            .hierarchy = std::move(hierarchy),
            .inspector = std::move(inspector)};
}

struct CompositionState {
    EditorWorkspaceAcceptedState accepted;
    EditorWorkspaceNodeId paneGroup;
};

[[nodiscard]] auto AddNode(EditorWorkspaceNodeArena& nodes, EditorWorkspaceNodeContent content)
    -> EditorWorkspaceNodeId {
    return std::move(nodes.AddNode(std::move(content))).Unwrap();
}

[[nodiscard]] auto MakeAcceptedState(bool includeInspector = true, bool showToolStation = false)
    -> CompositionState {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto inspector = PaneKey("scene.inspector");
    std::vector<EditorPaneStableKey> tabs{hierarchy};
    if (includeInspector) {
        tabs.push_back(inspector);
    }
    const auto paneGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = std::move(tabs), .activePane = hierarchy});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = paneGroup,
                                         .ratio = 0.68F,
                                     });
    return {
        .accepted =
            {
                .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
                .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = viewport},
                .toolStation =
                    {
                        .placement = EditorWorkspaceDockedToolStationPlacement{},
                        .visible = showToolStation,
                    },
            },
        .paneGroup = paneGroup,
    };
}

[[nodiscard]] auto SolveGeometry(const EditorWorkspaceAcceptedState& accepted,
                                 const FrozenEditorPaneRegistry& registry)
    -> EditorWorkspaceGeometry {
    auto geometry = SolveWorkspaceGeometry({
        .layout = accepted.layout,
        .paneRegistry = registry,
        .anchors = accepted.anchors,
        .toolStation = accepted.toolStation,
        .workspaceRect = {.x = 0.0F, .y = 24.0F, .width = 1000.0F, .height = 700.0F},
        .viewportSizeContract =
            {
                .ideal = {.width = 640.0F, .height = 480.0F},
                .usableMinimum = {.width = 320.0F, .height = 240.0F},
                .emergencyMinimum = {.width = 240.0F, .height = 160.0F},
            },
        .splitterThickness = 4.0F,
    });
    EXPECT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    return std::move(geometry).Unwrap();
}

[[nodiscard]] auto FindNodeRect(const EditorWorkspaceGeometry& geometry,
                                EditorWorkspaceNodeId nodeId) -> EditorWorkspaceLogicalRect {
    for (const auto& node : geometry.tree.nodes) {
        if (node.nodeId == nodeId) {
            return node.rect;
        }
    }
    ADD_FAILURE() << "Missing node geometry";
    return {};
}

[[nodiscard]] auto RectCenter(const EditorWorkspaceLogicalRect& rect)
    -> EditorWorkspaceLogicalPoint {
    return {.x = rect.x + rect.width * 0.5F, .y = rect.y + rect.height * 0.5F};
}

[[nodiscard]] auto FindTarget(const EditorWorkspaceSession& session, SceneDockPlacement placement)
    -> const EditorWorkspaceDockTargetGeometry* {
    const auto found =
        std::ranges::find_if(session.InteractionState().targets, [&](const auto& target) {
            const auto* viewport = std::get_if<SceneDockViewportTarget>(&target.target);
            return viewport != nullptr && viewport->placement == placement;
        });
    return found == session.InteractionState().targets.end() ? nullptr : &*found;
}

void ActivateViewportDockFeedback(EditorWorkspaceSession& session,
                                  const EditorWorkspaceGeometry& geometry,
                                  EditorWorkspaceNodeId sourcePaneGroup) {
    const auto startedAt = std::chrono::steady_clock::time_point{};
    ASSERT_TRUE(session
                    .BeginPaneDock({.pane = PaneKey("scene.hierarchy"),
                                    .sourcePaneGroup = sourcePaneGroup,
                                    .baseRevision = session.Revision()})
                    .IsOk());
    const auto point = RectCenter(geometry.scopes.viewport);
    ASSERT_TRUE(session
                    .UpdatePaneDock({.pointer = point,
                                     .observedAt = startedAt,
                                     .acceptedRevision = session.Revision(),
                                     .geometryGeneration = 1U},
                                    geometry)
                    .IsOk());
    ASSERT_TRUE(session
                    .UpdatePaneDock({.pointer = point,
                                     .observedAt = startedAt + std::chrono::milliseconds(50),
                                     .acceptedRevision = session.Revision(),
                                     .geometryGeneration = 1U},
                                    geometry)
                    .IsOk());
    ASSERT_TRUE(session.DockFeedback().ActiveScope().has_value());
}

[[nodiscard]] auto DrawComposition(EditorWorkspaceSession& session,
                                   const FrozenEditorPaneRegistry& registry,
                                   const EditorWorkspaceGeometry& geometry,
                                   dgui::DguiRuntime& runtime, CompositionUiFixture& fixture)
    -> Result<EditorWorkspaceFrameResult> {
    auto frameResult = dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return Result<EditorWorkspaceFrameResult>::Err(std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto composed = ComposeEditorWorkspaceFrame({
        .paneRegistry = registry,
        .acceptedState = session.AcceptedState(),
        .geometry = geometry,
        .dockFeedback = session.DockFeedback(),
        .frame = frame,
        .revision = session.Revision(),
        .geometryGeneration = 1U,
        .uiScale = 1.0F,
    });
    auto ended = frame.End();
    if (composed.IsErr()) {
        return composed;
    }
    if (ended.IsErr()) {
        return Result<EditorWorkspaceFrameResult>::Err(std::move(ended).TakeError());
    }
    return composed;
}

[[nodiscard]] auto ObservePaneTabRect(EditorWorkspaceSession& session,
                                      const FrozenEditorPaneRegistry& registry,
                                      const EditorWorkspaceGeometry& geometry,
                                      dgui::DguiRuntime& runtime, CompositionUiFixture& fixture,
                                      std::string_view targetId) -> Result<dgui::DguiRect> {
    auto frameResult = dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return Result<dgui::DguiRect>::Err(std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    DUCT_TRY(frame.ObserveSemanticTarget(targetId));
    DUCT_TRY_ASSIGN(auto composition, ComposeEditorWorkspaceFrame({
                                          .paneRegistry = registry,
                                          .acceptedState = session.AcceptedState(),
                                          .geometry = geometry,
                                          .dockFeedback = session.DockFeedback(),
                                          .frame = frame,
                                          .revision = session.Revision(),
                                          .geometryGeneration = 1U,
                                          .uiScale = 1.0F,
                                      }));
    static_cast<void>(composition);
    DUCT_TRY_ASSIGN(auto target, frame.ObservedSemanticTarget());
    DUCT_TRY_ASSIGN(auto ended, frame.End());
    static_cast<void>(ended);
    return Result<dgui::DguiRect>::Ok(target.logicalRect);
}

static_assert(
    std::same_as<decltype(EditorPaneDrawContext::contentRect), EditorWorkspaceLogicalRect>);
static_assert(std::same_as<decltype(EditorPaneDrawContext::canvas), dgui::DguiCanvas&>);
static_assert(std::same_as<decltype(EditorPaneDrawContext::foregroundCanvas), dgui::DguiCanvas&>);
static_assert(std::same_as<decltype(EditorPaneDrawContext::dguiContext), const dgui::DguiContext&>);

static_assert(std::same_as<decltype(EditorWorkspaceFrameDesc::paneRegistry),
                           const FrozenEditorPaneRegistry&>);
static_assert(std::same_as<decltype(EditorWorkspaceFrameDesc::acceptedState),
                           const EditorWorkspaceAcceptedState&>);
static_assert(
    std::same_as<decltype(EditorWorkspaceFrameDesc::geometry), const EditorWorkspaceGeometry&>);
static_assert(std::same_as<decltype(EditorWorkspaceFrameDesc::dockFeedback),
                           EditorWorkspaceDockFeedbackView>);
static_assert(std::same_as<decltype(EditorWorkspaceFrameDesc::observedAt),
                           std::chrono::steady_clock::time_point>);

TEST(EditorWorkspaceCompositionContract, PaneProviderReceivesProductContentGeometry) {
    EXPECT_TRUE((std::is_aggregate_v<EditorPaneDrawContext>));
}

TEST(EditorWorkspaceCompositionContract, FrameInputKeepsProductStateReadOnly) {
    EXPECT_TRUE((std::is_aggregate_v<EditorWorkspaceFrameDesc>));
}

TEST(EditorWorkspaceCompositionContract, FrameResultCarriesTypedWorkspaceIntents) {
    EditorWorkspaceFrameResult result;
    result.intents.emplace_back(EditorCancelPaneDockIntent{});

    ASSERT_EQ(result.intents.size(), 1U);
    EXPECT_NE(std::get_if<EditorCancelPaneDockIntent>(&result.intents.front()), nullptr);
}

TEST(EditorWorkspaceComposition, DrawsOnlyTheActivePaneWithGeometryOwnedContentRect) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    dgui::test::ImGuiWindowScope window("workspace composition", 1100.0F, 760.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    auto state = MakeAcceptedState();
    auto sessionResult =
        EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);

    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    EXPECT_TRUE(composed.Unwrap().intents.empty());
    EXPECT_EQ(registry.hierarchy->availabilityCalls, 1U);
    EXPECT_EQ(registry.inspector->availabilityCalls, 1U);
    EXPECT_EQ(registry.hierarchy->drawCalls, 1U);
    EXPECT_EQ(registry.inspector->drawCalls, 0U);
    const auto groupRect = FindNodeRect(geometry, state.paneGroup);
    EXPECT_FLOAT_EQ(registry.hierarchy->contentRect.x, groupRect.x);
    EXPECT_GT(registry.hierarchy->contentRect.y, groupRect.y);
    EXPECT_FLOAT_EQ(registry.hierarchy->contentRect.width, groupRect.width);
    EXPECT_FLOAT_EQ(registry.hierarchy->contentRect.y + registry.hierarchy->contentRect.height,
                    groupRect.y + groupRect.height);
}

TEST(EditorWorkspaceComposition, PressingAnInactivePaneTabRequestsActivation) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    auto state = MakeAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    const auto groupRect = FindNodeRect(geometry, state.paneGroup);
    {
        dgui::test::ImGuiWindowScope window("workspace pane activation", 1100.0F, 760.0F);
        auto initial = DrawComposition(session, registry.registry, geometry, runtime, ui);
        ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    }
    dgui::test::QueueMousePosition(groupRect.x + 90.0F, groupRect.y + 12.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("workspace pane activation", 1100.0F, 760.0F);

    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    ASSERT_EQ(composed.Unwrap().intents.size(), 1U);
    const auto* activation =
        std::get_if<EditorActivatePaneTabIntent>(&composed.Unwrap().intents.front());
    ASSERT_NE(activation, nullptr);
    EXPECT_EQ(activation->paneGroup, state.paneGroup);
    EXPECT_EQ(activation->pane, PaneKey("scene.inspector"));
    EXPECT_EQ(activation->baseRevision, session.Revision());
}

TEST(EditorWorkspaceComposition, AdjacentPaneTabsKeepAVisibleGap) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    auto state = MakeAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    const std::string prefix =
        "editor.workspace.pane_tab." + std::to_string(state.paneGroup.Value()) + ".";

    auto hierarchy = [&] {
        dgui::test::ImGuiWindowScope window("workspace pane tab gap", 1100.0F, 760.0F);
        return ObservePaneTabRect(session, registry.registry, geometry, runtime, ui,
                                  prefix + "scene.hierarchy");
    }();
    ASSERT_TRUE(hierarchy.IsOk()) << hierarchy.GetError().Message();
    auto inspector = [&] {
        dgui::test::ImGuiWindowScope window("workspace pane tab gap", 1100.0F, 760.0F);
        return ObservePaneTabRect(session, registry.registry, geometry, runtime, ui,
                                  prefix + "scene.inspector");
    }();

    ASSERT_TRUE(inspector.IsOk()) << inspector.GetError().Message();
    EXPECT_FLOAT_EQ(inspector.Unwrap().min.x - hierarchy.Unwrap().max.x, 4.0F);
}

TEST(EditorWorkspaceComposition, SinglePaneTabLeavesTheRemainingStripAvailable) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    auto state = MakeAcceptedState(false);
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    const auto groupRect = FindNodeRect(geometry, state.paneGroup);
    {
        dgui::test::ImGuiWindowScope window("workspace compact pane tab", 1100.0F, 760.0F);
        auto initial = DrawComposition(session, registry.registry, geometry, runtime, ui);
        ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    }
    dgui::test::QueueMousePosition(groupRect.x + groupRect.width * 0.75F, groupRect.y + 24.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("workspace compact pane tab", 1100.0F, 760.0F);

    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    EXPECT_TRUE(composed.Unwrap().intents.empty());
}

TEST(EditorWorkspaceComposition, UnavailablePaneTabStillRequestsActivation) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    registry.inspector->availability = {
        .state = EditorSurfaceAvailabilityState::Unavailable,
        .reason = "Inspector service is unavailable.",
    };
    auto state = MakeAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    const auto groupRect = FindNodeRect(geometry, state.paneGroup);
    {
        dgui::test::ImGuiWindowScope window("workspace unavailable pane activation", 1100.0F,
                                            760.0F);
        auto initial = DrawComposition(session, registry.registry, geometry, runtime, ui);
        ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    }
    dgui::test::QueueMousePosition(groupRect.x + 90.0F, groupRect.y + 12.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("workspace unavailable pane activation", 1100.0F, 760.0F);

    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    ASSERT_EQ(composed.Unwrap().intents.size(), 1U);
    const auto* activation =
        std::get_if<EditorActivatePaneTabIntent>(&composed.Unwrap().intents.front());
    ASSERT_NE(activation, nullptr);
    EXPECT_EQ(activation->pane, PaneKey("scene.inspector"));
}

TEST(EditorWorkspaceComposition, ActiveUnavailablePaneKeepsItsContentProviderIdle) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    dgui::test::ImGuiWindowScope window("workspace unavailable pane content", 1100.0F, 760.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    registry.inspector->availability = {
        .state = EditorSurfaceAvailabilityState::Unavailable,
        .reason = "Inspector service is unavailable.",
    };
    auto state = MakeAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry))
            .Unwrap();
    ASSERT_TRUE(session
                    .ActivatePaneTab({.paneGroup = state.paneGroup,
                                      .pane = PaneKey("scene.inspector"),
                                      .baseRevision = session.Revision()})
                    .IsOk());
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);

    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    EXPECT_EQ(registry.inspector->drawCalls, 0U);
}

TEST(EditorWorkspaceComposition, HoldingAWorkspaceSplitterRequestsResize) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    auto state = MakeAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    ASSERT_EQ(geometry.tree.splitters.size(), 1U);
    const auto& splitter = geometry.tree.splitters.front();
    const auto pointer = RectCenter(splitter.rect);
    {
        dgui::test::ImGuiWindowScope window("workspace splitter resize", 1100.0F, 760.0F);
        auto initial = DrawComposition(session, registry.registry, geometry, runtime, ui);
        ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    }
    dgui::test::QueueMousePosition(pointer.x, pointer.y);
    dgui::test::QueuePrimaryMouseButton(true);
    {
        dgui::test::ImGuiWindowScope window("workspace splitter resize", 1100.0F, 760.0F);
        auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

        ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
        ASSERT_EQ(composed.Unwrap().intents.size(), 1U);
        const auto* resize =
            std::get_if<EditorResizeWorkspaceSplitIntent>(&composed.Unwrap().intents.front());
        ASSERT_NE(resize, nullptr);
        EXPECT_EQ(resize->splitNode, splitter.splitNodeId);
        EXPECT_NEAR(resize->pointer.x, pointer.x, 1.0F);
        EXPECT_NEAR(resize->pointer.y, pointer.y, 1.0F);
        EXPECT_EQ(resize->acceptedRevision, session.Revision());
        EXPECT_EQ(resize->geometryGeneration, 1U);
        EXPECT_EQ(resize->sizeTier, EditorWorkspaceSizeTier::UsableMinimum);
    }

    constexpr EditorWorkspaceLogicalPoint kOutsidePointer{.x = 100.0F, .y = 100.0F};
    dgui::test::QueueMousePosition(kOutsidePointer.x, kOutsidePointer.y);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("workspace splitter resize", 1100.0F, 760.0F);
    auto captured = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
    ASSERT_EQ(captured.Unwrap().intents.size(), 1U);
    const auto* capturedResize =
        std::get_if<EditorResizeWorkspaceSplitIntent>(&captured.Unwrap().intents.front());
    ASSERT_NE(capturedResize, nullptr);
    EXPECT_FLOAT_EQ(capturedResize->pointer.x, kOutsidePointer.x);
    EXPECT_FLOAT_EQ(capturedResize->pointer.y, kOutsidePointer.y);
}

TEST(EditorWorkspaceComposition, PropagatesActivePaneProviderFailure) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    dgui::test::ImGuiWindowScope window("workspace provider failure", 1100.0F, 760.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    registry.hierarchy->failDraw = true;
    auto state = MakeAcceptedState();
    auto sessionResult =
        EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);

    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsErr());
    EXPECT_EQ(composed.GetError().Code(), ErrorCode::InvalidState);
    EXPECT_EQ(registry.hierarchy->drawCalls, 1U);
    EXPECT_EQ(registry.inspector->drawCalls, 0U);
}

TEST(EditorWorkspaceComposition, DrawsASingleTabGroupWithoutConsultingAbsentTabs) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    dgui::test::ImGuiWindowScope window("single workspace tab", 1100.0F, 760.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    auto state = MakeAcceptedState(false);
    auto sessionResult =
        EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);

    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    EXPECT_EQ(registry.hierarchy->availabilityCalls, 1U);
    EXPECT_EQ(registry.inspector->availabilityCalls, 0U);
    EXPECT_EQ(registry.hierarchy->drawCalls, 1U);
}

TEST(EditorWorkspaceComposition, DrawsTheSolvedDockedToolStationRectangle) {
    constexpr std::string_view kWindowName = "workspace tool station";
    dgui::test::ImGuiContextGuard context(1400.0F, 900.0F);
    dgui::test::ImGuiWindowScope window(kWindowName.data(), 1300.0F, 860.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    auto state = MakeAcceptedState(true, true);
    auto sessionResult =
        EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    ASSERT_TRUE(geometry.scopes.toolStation.has_value());
    const auto verticesBefore = dgui::test::WindowDrawListVertexCount(kWindowName.data());
    ASSERT_TRUE(verticesBefore.has_value());

    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    const auto quad = dgui::test::WindowDrawListQuadAt(kWindowName.data(), *verticesBefore);
    ASSERT_TRUE(quad.has_value());
    const auto& station = *geometry.scopes.toolStation;
    EXPECT_FLOAT_EQ(quad->topLeft.x, station.x);
    EXPECT_FLOAT_EQ(quad->topLeft.y, station.y);
    EXPECT_FLOAT_EQ(quad->bottomRight.x, station.x + station.width);
    EXPECT_FLOAT_EQ(quad->bottomRight.y, station.y + station.height);
}

TEST(EditorWorkspaceComposition, PressingTheActivePaneTabBeginsAndUpdatesTypedDocking) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    auto state = MakeAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    const auto groupRect = FindNodeRect(geometry, state.paneGroup);
    {
        dgui::test::ImGuiWindowScope window("workspace pane dock begin", 1100.0F, 760.0F);
        auto initial = DrawComposition(session, registry.registry, geometry, runtime, ui);
        ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    }
    dgui::test::QueueMousePosition(groupRect.x + 32.0F, groupRect.y + 12.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("workspace pane dock begin", 1100.0F, 760.0F);

    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    ASSERT_EQ(composed.Unwrap().intents.size(), 2U);
    const auto* begin = std::get_if<EditorBeginPaneDockIntent>(&composed.Unwrap().intents.front());
    ASSERT_NE(begin, nullptr);
    EXPECT_EQ(begin->pane, PaneKey("scene.hierarchy"));
    EXPECT_EQ(begin->sourcePaneGroup, state.paneGroup);
    EXPECT_EQ(begin->baseRevision, session.Revision());
    const auto* update = std::get_if<EditorUpdatePaneDockIntent>(&composed.Unwrap().intents.back());
    ASSERT_NE(update, nullptr);
    EXPECT_EQ(update->acceptedRevision, session.Revision());
    EXPECT_EQ(update->geometryGeneration, 1U);
}

TEST(EditorWorkspaceComposition, ActivePaneDockEmitsUpdateWithoutOwningDragState) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    auto state = MakeAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    ASSERT_TRUE(session
                    .BeginPaneDock({.pane = PaneKey("scene.hierarchy"),
                                    .sourcePaneGroup = state.paneGroup,
                                    .baseRevision = 0U})
                    .IsOk());
    dgui::test::QueueMousePosition(300.0F, 300.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("workspace pane dock update", 1100.0F, 760.0F);

    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    ASSERT_EQ(composed.Unwrap().intents.size(), 1U);
    EXPECT_NE(std::get_if<EditorUpdatePaneDockIntent>(&composed.Unwrap().intents.front()), nullptr);
}

TEST(EditorWorkspaceComposition, DockTargetSemanticHitAreaUsesGeometryHitRect) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    dgui::test::ImGuiWindowScope window("workspace dock targets", 1100.0F, 760.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    auto state = MakeAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    ActivateViewportDockFeedback(session, geometry, state.paneGroup);
    const auto* target = FindTarget(session, SceneDockPlacement::Left);
    ASSERT_NE(target, nullptr);
    auto frame = std::move(dgui::test::BeginFrame(runtime, ui.ui)).Unwrap();
    ASSERT_TRUE(frame.ObserveSemanticTarget("editor.workspace.dock_target.viewport.left").IsOk());

    auto composed = ComposeEditorWorkspaceFrame({
        .paneRegistry = registry.registry,
        .acceptedState = session.AcceptedState(),
        .geometry = geometry,
        .dockFeedback = session.DockFeedback(),
        .frame = frame,
        .geometryGeneration = 1U,
    });
    auto observed = frame.ObservedSemanticTarget();
    auto ended = frame.End();

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();
    ASSERT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EXPECT_FLOAT_EQ(observed.Unwrap().logicalRect.min.x, target->hitRect.x);
    EXPECT_FLOAT_EQ(observed.Unwrap().logicalRect.min.y, target->hitRect.y);
    EXPECT_FLOAT_EQ(observed.Unwrap().logicalRect.max.x, target->hitRect.x + target->hitRect.width);
    EXPECT_FLOAT_EQ(observed.Unwrap().logicalRect.max.y,
                    target->hitRect.y + target->hitRect.height);
    EXPECT_FLOAT_EQ(target->visibleRect.width, 32.0F);
    EXPECT_FLOAT_EQ(target->visibleRect.height, 32.0F);
    EXPECT_FLOAT_EQ(target->hitRect.width, 40.0F);
    EXPECT_FLOAT_EQ(target->hitRect.height, 40.0F);
}

TEST(EditorWorkspaceComposition, ReleasingVisiblePreparedTargetEmitsCommit) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    auto state = MakeAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    ActivateViewportDockFeedback(session, geometry, state.paneGroup);
    const auto* target = FindTarget(session, SceneDockPlacement::Left);
    ASSERT_NE(target, nullptr);
    const auto pointer = RectCenter(target->hitRect);
    ASSERT_TRUE(session
                    .UpdatePaneDock({.pointer = pointer,
                                     .observedAt = std::chrono::steady_clock::time_point{} +
                                                   std::chrono::milliseconds(51),
                                     .acceptedRevision = 0U,
                                     .geometryGeneration = 1U},
                                    geometry)
                    .IsOk());
    ASSERT_TRUE(session.DockFeedback().PreviewRect().has_value());
    dgui::test::QueueMousePosition(pointer.x, pointer.y);
    dgui::test::QueuePrimaryMouseButton(true);
    {
        dgui::test::ImGuiWindowScope window("workspace dock commit", 1100.0F, 760.0F);
    }
    dgui::test::QueueMousePosition(pointer.x, pointer.y);
    dgui::test::QueuePrimaryMouseButton(false);
    dgui::test::ImGuiWindowScope window("workspace dock commit", 1100.0F, 760.0F);

    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    ASSERT_EQ(composed.Unwrap().intents.size(), 1U);
    const auto* commit =
        std::get_if<EditorCommitPaneDockIntent>(&composed.Unwrap().intents.front());
    ASSERT_NE(commit, nullptr);
    EXPECT_EQ(commit->baseRevision, 0U);
    EXPECT_EQ(commit->geometryGeneration, 1U);
}

TEST(EditorWorkspaceComposition, ReleasingOutsidePreparedTargetEmitsCancel) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    auto state = MakeAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    ActivateViewportDockFeedback(session, geometry, state.paneGroup);
    const auto* target = FindTarget(session, SceneDockPlacement::Left);
    ASSERT_NE(target, nullptr);
    const auto preparedPointer = RectCenter(target->hitRect);
    ASSERT_TRUE(session
                    .UpdatePaneDock({.pointer = preparedPointer,
                                     .observedAt = std::chrono::steady_clock::time_point{} +
                                                   std::chrono::milliseconds(51),
                                     .acceptedRevision = 0U,
                                     .geometryGeneration = 1U},
                                    geometry)
                    .IsOk());
    constexpr dgui::DguiVec2 kOutsidePointer{.x = 1080.0F, .y = 740.0F};
    dgui::test::QueueMousePosition(preparedPointer.x, preparedPointer.y);
    dgui::test::QueuePrimaryMouseButton(true);
    {
        dgui::test::ImGuiWindowScope window("workspace dock cancel", 1100.0F, 760.0F);
    }
    dgui::test::QueueMousePosition(kOutsidePointer.x, kOutsidePointer.y);
    dgui::test::QueuePrimaryMouseButton(false);
    dgui::test::ImGuiWindowScope window("workspace dock cancel", 1100.0F, 760.0F);

    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    ASSERT_EQ(composed.Unwrap().intents.size(), 1U);
    EXPECT_NE(std::get_if<EditorCancelPaneDockIntent>(&composed.Unwrap().intents.front()), nullptr);
}

} // namespace
} // namespace duct::editor
