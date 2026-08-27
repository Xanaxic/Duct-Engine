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
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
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
    std::shared_ptr<PaneProviderProbe> assetBrowser;
};

[[nodiscard]] auto MakeRegistry() -> CompositionRegistry {
    auto hierarchy = std::make_shared<PaneProviderProbe>();
    auto inspector = std::make_shared<PaneProviderProbe>();
    auto assetBrowser = std::make_shared<PaneProviderProbe>();
    EditorPaneRegistry registry;
    const auto registerPane = [&](std::string_view key, std::string_view title,
                                  ui_theme::EditorIconRole icon,
                                  std::shared_ptr<PaneProviderProbe> probe,
                                  EditorPaneCategory category = EditorPaneCategory::Panel) {
        return registry.RegisterPane({
            .stableKey = PaneKey(key),
            .title = std::string(title),
            .icon = icon,
            .category = category,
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
    EXPECT_TRUE(registerPane("scene.asset_browser", "Asset Browser",
                             ui_theme::EditorIconRole::EditorAssetBrowser, assetBrowser,
                             EditorPaneCategory::Utility)
                    .IsOk());
    auto frozen = registry.Freeze();
    EXPECT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    return {.registry = std::move(frozen).Unwrap(),
            .hierarchy = std::move(hierarchy),
            .inspector = std::move(inspector),
            .assetBrowser = std::move(assetBrowser)};
}

struct CompositionState {
    EditorWorkspaceAcceptedState accepted;
    EditorWorkspaceNodeId paneGroup;
};

[[nodiscard]] auto AddNode(EditorWorkspaceNodeArena& nodes, EditorWorkspaceNodeContent content)
    -> EditorWorkspaceNodeId {
    return std::move(nodes.AddNode(std::move(content))).Unwrap();
}

[[nodiscard]] auto MakeAcceptedState(bool includeInspector = true, bool showToolStation = false,
                                     float viewportRatio = 0.68F) -> CompositionState {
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
                                         .ratio = viewportRatio,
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

[[nodiscard]] auto MakeBottomStripAcceptedState() -> CompositionState {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto asset = PaneKey("scene.asset_browser");
    const auto bottomStrip =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {asset}, .activePane = asset});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::TopBottom,
                                         .first = viewport,
                                         .second = bottomStrip,
                                         .ratio = 0.7F,
                                     });
    return {
        .accepted =
            {
                .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
                .anchors = {.viewportLeaf = viewport,
                            .mainWorkAreaRoot = viewport,
                            .bottomStrip = SceneWorkspaceBottomStrip{.root = bottomStrip}},
                .toolStation = {.placement = EditorWorkspaceDockedToolStationPlacement{},
                                .visible = false},
            },
        .paneGroup = bottomStrip,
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
        .uiScale = duct::test::MakeUiLayoutScale(),
        .paneTabHeight = 19.0F,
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

[[nodiscard]] auto DockTargetHitPoint(const EditorWorkspaceGeometry& geometry,
                                      EditorWorkspaceNodeId paneGroup, SceneDockPlacement placement)
    -> EditorWorkspaceLogicalPoint {
    const SceneDockTarget target{
        SceneDockPaneLeafTarget{.paneGroup = paneGroup, .placement = placement}};
    const std::array targets{target};
    auto resolved = ResolveWorkspaceDockTargets(geometry, targets);
    EXPECT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    EXPECT_EQ(resolved.Unwrap().size(), 1U);
    return RectCenter(resolved.Unwrap().front().hitRect);
}

[[nodiscard]] auto ForegroundDrawListContainsFilledRect(EditorWorkspaceLogicalRect rect,
                                                        std::size_t firstVertex) -> bool {
    const ImDrawList* drawList = ImGui::GetForegroundDrawList();
    if (drawList == nullptr || firstVertex > static_cast<std::size_t>(drawList->VtxBuffer.Size)) {
        return false;
    }
    constexpr float kTolerance = 0.01F;
    const auto matches = [&](const ImDrawVert& vertex, float x, float y) {
        return std::fabs(vertex.pos.x - x) <= kTolerance &&
               std::fabs(vertex.pos.y - y) <= kTolerance;
    };
    const std::size_t vertexCount = static_cast<std::size_t>(drawList->VtxBuffer.Size);
    for (std::size_t index = firstVertex; index + 3U < vertexCount; ++index) {
        const ImDrawVert* vertices = drawList->VtxBuffer.Data + index;
        if (matches(vertices[0], rect.x, rect.y) &&
            matches(vertices[1], rect.x + rect.width, rect.y) &&
            matches(vertices[2], rect.x + rect.width, rect.y + rect.height) &&
            matches(vertices[3], rect.x, rect.y + rect.height)) {
            return true;
        }
    }
    return false;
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
        .frame = frame,
        .feedback = session.Feedback(),
        .revision = session.Revision(),
        .geometryGeneration = 1U,
        .frameDeltaSeconds = 1.0F / 60.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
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
                                          .frame = frame,
                                          .feedback = session.Feedback(),
                                          .revision = session.Revision(),
                                          .geometryGeneration = 1U,
                                          .frameDeltaSeconds = 1.0F / 60.0F,
                                          .uiScale = duct::test::MakeUiLayoutScale(),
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
static_assert(
    std::same_as<decltype(EditorWorkspaceFrameDesc::feedback), EditorWorkspaceFeedbackView>);
TEST(EditorWorkspaceCompositionContract, PaneProviderReceivesProductContentGeometry) {
    EXPECT_TRUE((std::is_aggregate_v<EditorPaneDrawContext>));
}

TEST(EditorWorkspaceCompositionContract, FrameInputKeepsProductStateReadOnly) {
    EXPECT_TRUE((std::is_aggregate_v<EditorWorkspaceFrameDesc>));
}

TEST(EditorWorkspaceCompositionContract, FrameResultCarriesTypedWorkspaceIntents) {
    EditorWorkspaceFrameResult result;
    result.intents.emplace_back(EditorCancelWorkspaceGestureIntent{});

    ASSERT_EQ(result.intents.size(), 1U);
    EXPECT_NE(std::get_if<EditorCancelWorkspaceGestureIntent>(&result.intents.front()), nullptr);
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

TEST(EditorWorkspaceComposition, PressingAnInactivePaneTabDefersActivationUntilRelease) {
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
    dgui::test::QueueMousePosition(groupRect.x + 116.0F, groupRect.y + 12.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("workspace pane activation", 1100.0F, 760.0F);

    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    ASSERT_EQ(composed.Unwrap().intents.size(), 2U);
    const auto* press = std::get_if<EditorPressPaneTabIntent>(&composed.Unwrap().intents.front());
    ASSERT_NE(press, nullptr);
    EXPECT_EQ(press->sourcePaneGroup, state.paneGroup);
    EXPECT_EQ(press->pane, PaneKey("scene.inspector"));
    EXPECT_EQ(press->baseRevision, session.Revision());
    const auto* move = std::get_if<EditorMovePaneTabIntent>(&composed.Unwrap().intents.back());
    ASSERT_NE(move, nullptr);
    EXPECT_EQ(move->acceptedRevision, session.Revision());
}

TEST(EditorWorkspaceComposition, BottomStripSpanGripPublishesPressOnPointerDown) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    auto state = MakeBottomStripAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    ASSERT_TRUE(geometry.scopes.bottomStripSpanGrip.has_value());
    {
        dgui::test::ImGuiWindowScope window("bottom strip span grip initial", 1100.0F, 760.0F);
        auto initial = DrawComposition(session, registry.registry, geometry, runtime, ui);
        ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    }
    const auto gripCenter = RectCenter(*geometry.scopes.bottomStripSpanGrip);
    dgui::test::QueueMousePosition(gripCenter.x, gripCenter.y);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("bottom strip span grip initial", 1100.0F, 760.0F);

    auto held = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(held.IsOk()) << held.GetError().Message();
    ASSERT_EQ(held.Unwrap().intents.size(), 1U);
    const auto* press =
        std::get_if<EditorPressBottomStripSpanGripIntent>(&held.Unwrap().intents.front());
    ASSERT_NE(press, nullptr);
    EXPECT_EQ(press->baseRevision, session.Revision());
}

TEST(EditorWorkspaceComposition, BottomStripSpanGestureBlocksCompetingSplitterResize) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    auto state = MakeBottomStripAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    ASSERT_TRUE(geometry.scopes.bottomStripSpanGrip.has_value());
    ASSERT_EQ(geometry.tree.splitters.size(), 1U);
    const auto gripCenter = RectCenter(*geometry.scopes.bottomStripSpanGrip);
    ASSERT_TRUE(
        session
            .PressBottomStripSpanGrip(
                {.pointer = gripCenter, .dragThreshold = 6.0F, .baseRevision = session.Revision()})
            .IsOk());
    {
        dgui::test::ImGuiWindowScope window("bottom strip span blocks splitter initial", 1100.0F,
                                            760.0F);
        auto initial = DrawComposition(session, registry.registry, geometry, runtime, ui);
        ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    }
    const auto splitterCenter = RectCenter(geometry.tree.splitters.front().rect);
    dgui::test::QueueMousePosition(splitterCenter.x, splitterCenter.y);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("bottom strip span blocks splitter initial", 1100.0F,
                                        760.0F);

    auto held = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(held.IsOk()) << held.GetError().Message();
    ASSERT_EQ(held.Unwrap().intents.size(), 1U);
    const auto* move =
        std::get_if<EditorMoveBottomStripSpanGripIntent>(&held.Unwrap().intents.front());
    ASSERT_NE(move, nullptr);
    EXPECT_FLOAT_EQ(move->frameDeltaSeconds, 1.0F / 60.0F);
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

TEST(EditorWorkspaceComposition, UnavailablePaneTabStillBeginsTheSameGesture) {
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
    dgui::test::QueueMousePosition(groupRect.x + 116.0F, groupRect.y + 12.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("workspace unavailable pane activation", 1100.0F, 760.0F);

    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    ASSERT_EQ(composed.Unwrap().intents.size(), 2U);
    const auto* press = std::get_if<EditorPressPaneTabIntent>(&composed.Unwrap().intents.front());
    ASSERT_NE(press, nullptr);
    EXPECT_EQ(press->pane, PaneKey("scene.inspector"));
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

TEST(EditorWorkspaceComposition, PressingAnyPaneTabBeginsAThresholdedGesture) {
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
    dgui::test::QueueMousePosition(groupRect.x + 138.0F, groupRect.y + 12.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("workspace pane dock begin", 1100.0F, 760.0F);

    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    ASSERT_EQ(composed.Unwrap().intents.size(), 2U);
    const auto* press = std::get_if<EditorPressPaneTabIntent>(&composed.Unwrap().intents.front());
    ASSERT_NE(press, nullptr);
    EXPECT_EQ(press->pane, PaneKey("scene.inspector"));
    EXPECT_EQ(press->sourcePaneGroup, state.paneGroup);
    EXPECT_EQ(press->baseRevision, session.Revision());
    EXPECT_FLOAT_EQ(press->dragThreshold, 6.0F);
    const auto* move = std::get_if<EditorMovePaneTabIntent>(&composed.Unwrap().intents.back());
    ASSERT_NE(move, nullptr);
    EXPECT_EQ(move->acceptedRevision, session.Revision());
}

TEST(EditorWorkspaceComposition, DraggingPaneTabPublishesMoveBeforeRelease) {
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
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.inspector"),
                                   .sourcePaneGroup = state.paneGroup,
                                   .pointer = {.x = groupRect.x + 90.0F, .y = groupRect.y + 10.0F},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = {.x = groupRect.x + 10.0F, .y = groupRect.y + 10.0F},
                                  .destinationIndex = 0U,
                                  .acceptedRevision = 0U})
                    .IsOk());

    dgui::test::QueueMousePosition(groupRect.x + 10.0F, groupRect.y + 10.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    {
        dgui::test::ImGuiWindowScope window("workspace pane tab drag", 1100.0F, 760.0F);
        auto held = DrawComposition(session, registry.registry, geometry, runtime, ui);
        ASSERT_TRUE(held.IsOk()) << held.GetError().Message();
    }
    dgui::test::QueueMousePosition(groupRect.x + 10.0F, groupRect.y + 10.0F);
    dgui::test::QueuePrimaryMouseButton(false);
    dgui::test::ImGuiWindowScope window("workspace pane tab drag", 1100.0F, 760.0F);

    auto released = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    ASSERT_EQ(released.Unwrap().intents.size(), 2U);
    EXPECT_NE(std::get_if<EditorMovePaneTabIntent>(&released.Unwrap().intents.front()), nullptr);
    EXPECT_NE(std::get_if<EditorReleasePaneTabIntent>(&released.Unwrap().intents.back()), nullptr);
}

TEST(EditorWorkspaceComposition, CrossGroupPaneTabDropPublishesDestinationIntentBeforeRelease) {
    dgui::test::ImGuiContextGuard context(1400.0F, 900.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();

    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto sourceGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {PaneKey("scene.hierarchy")},
                                                .activePane = PaneKey("scene.hierarchy")});
    const auto destinationGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {PaneKey("scene.inspector")},
                                                .activePane = PaneKey("scene.inspector")});
    const auto tabRun = AddNode(nodes, EditorWorkspaceBinarySplit{
                                           .axis = EditorWorkspaceSplitAxis::LeftRight,
                                           .first = sourceGroup,
                                           .second = destinationGroup,
                                           .ratio = 0.5F,
                                       });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::TopBottom,
                                         .first = viewport,
                                         .second = tabRun,
                                         .ratio = 0.45F,
                                     });
    EditorWorkspaceAcceptedState accepted{
        .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
        .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = viewport},
        .toolStation =
            {
                .placement = EditorWorkspaceDockedToolStationPlacement{},
                .visible = false,
            },
    };
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(accepted), registry.registry)).Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    const auto sourceRect = FindNodeRect(geometry, sourceGroup);
    const auto destinationRect = FindNodeRect(geometry, destinationGroup);

    ASSERT_TRUE(
        session
            .PressPaneTab({.pane = PaneKey("scene.hierarchy"),
                           .sourcePaneGroup = sourceGroup,
                           .pointer = {.x = sourceRect.x + 20.0F, .y = sourceRect.y + 10.0F},
                           .dragThreshold = 6.0F,
                           .baseRevision = session.Revision()})
            .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = {.x = sourceRect.x + 40.0F, .y = sourceRect.y + 10.0F},
                                  .destinationIndex = 0U,
                                  .acceptedRevision = session.Revision()})
                    .IsOk());

    {
        dgui::test::QueueMousePosition(sourceRect.x + 20.0F, sourceRect.y + 10.0F);
        dgui::test::QueuePrimaryMouseButton(true);
        dgui::test::ImGuiWindowScope window("workspace cross-group pane tab drop", 1300.0F, 860.0F);
        auto held = DrawComposition(session, registry.registry, geometry, runtime, ui);
        ASSERT_TRUE(held.IsOk()) << held.GetError().Message();
    }

    dgui::test::QueueMousePosition(destinationRect.x + destinationRect.width * 0.5F,
                                   destinationRect.y + 12.0F);
    dgui::test::QueuePrimaryMouseButton(false);
    dgui::test::ImGuiWindowScope window("workspace cross-group pane tab drop", 1300.0F, 860.0F);
    auto released = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    ASSERT_EQ(released.Unwrap().intents.size(), 2U);
    const auto* move = std::get_if<EditorMovePaneTabIntent>(&released.Unwrap().intents[0]);
    ASSERT_NE(move, nullptr);
    ASSERT_TRUE(move->destinationPaneGroup.has_value());
    EXPECT_EQ(*move->destinationPaneGroup, destinationGroup);
    ASSERT_TRUE(move->destinationIndex.has_value());
    EXPECT_EQ(*move->destinationIndex, 1U);
    EXPECT_EQ(move->acceptedRevision, session.Revision());
    const auto* release = std::get_if<EditorReleasePaneTabIntent>(&released.Unwrap().intents[1]);
    ASSERT_NE(release, nullptr);
    EXPECT_FALSE(release->releasedOverSourceTab);
    EXPECT_EQ(release->baseRevision, session.Revision());
}

TEST(EditorWorkspaceComposition, MovingPastTabTargetSelectsTheCurrentDockTarget) {
    dgui::test::ImGuiContextGuard context(1400.0F, 900.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();

    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto sourceGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {PaneKey("scene.hierarchy")},
                                                .activePane = PaneKey("scene.hierarchy")});
    const auto destinationGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {PaneKey("scene.inspector")},
                                                .activePane = PaneKey("scene.inspector")});
    const auto tabRun = AddNode(nodes, EditorWorkspaceBinarySplit{
                                           .axis = EditorWorkspaceSplitAxis::LeftRight,
                                           .first = sourceGroup,
                                           .second = destinationGroup,
                                           .ratio = 0.5F,
                                       });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::TopBottom,
                                         .first = viewport,
                                         .second = tabRun,
                                         .ratio = 0.45F,
                                     });
    EditorWorkspaceAcceptedState accepted{
        .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
        .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = viewport},
        .toolStation =
            {
                .placement = EditorWorkspaceDockedToolStationPlacement{},
                .visible = false,
            },
    };
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(accepted), registry.registry)).Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    const auto sourceRect = FindNodeRect(geometry, sourceGroup);
    const auto tabTarget = DockTargetHitPoint(geometry, destinationGroup, SceneDockPlacement::Tab);
    const auto rightTarget =
        DockTargetHitPoint(geometry, destinationGroup, SceneDockPlacement::Right);

    ASSERT_TRUE(
        session
            .PressPaneTab({.pane = PaneKey("scene.hierarchy"),
                           .sourcePaneGroup = sourceGroup,
                           .pointer = {.x = sourceRect.x + 20.0F, .y = sourceRect.y + 10.0F},
                           .dragThreshold = 6.0F,
                           .baseRevision = session.Revision()})
            .IsOk());
    ASSERT_TRUE(
        session
            .MovePaneTab({.pointer = tabTarget, .acceptedRevision = session.Revision()}, &geometry)
            .IsOk());
    const auto* tabFeedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(tabFeedback, nullptr);
    ASSERT_TRUE(tabFeedback->highlightedTarget.has_value());
    const SceneDockTarget expectedTabTarget{SceneDockPaneLeafTarget{
        .paneGroup = destinationGroup,
        .placement = SceneDockPlacement::Tab,
    }};
    EXPECT_EQ(*tabFeedback->highlightedTarget, expectedTabTarget);

    dgui::test::QueueMousePosition(rightTarget.x, rightTarget.y);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("workspace dock target transition", 1300.0F, 860.0F);
    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    ASSERT_EQ(composed.Unwrap().intents.size(), 1U);
    const auto* move = std::get_if<EditorMovePaneTabIntent>(&composed.Unwrap().intents.front());
    ASSERT_NE(move, nullptr);
    EXPECT_FALSE(move->destinationPaneGroup.has_value());
    EXPECT_FALSE(move->destinationIndex.has_value());
    EXPECT_NEAR(move->pointer.x, rightTarget.x, 1.0F);
    EXPECT_NEAR(move->pointer.y, rightTarget.y, 1.0F);

    ASSERT_TRUE(session.MovePaneTab(*move, &geometry).IsOk());
    const auto* rightFeedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(rightFeedback, nullptr);
    ASSERT_TRUE(rightFeedback->highlightedTarget.has_value());
    const SceneDockTarget expectedRightTarget{SceneDockPaneLeafTarget{
        .paneGroup = destinationGroup,
        .placement = SceneDockPlacement::Right,
    }};
    EXPECT_EQ(*rightFeedback->highlightedTarget, expectedRightTarget);
}

TEST(EditorWorkspaceComposition, DockPreviewDrawsThinLinesThroughTheSplitters) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    auto state = MakeAcceptedState(true, false, 0.5F);
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    const auto groupRect = FindNodeRect(geometry, state.paneGroup);
    const auto rightTarget =
        DockTargetHitPoint(geometry, state.paneGroup, SceneDockPlacement::Right);

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.inspector"),
                                   .sourcePaneGroup = state.paneGroup,
                                   .pointer = {.x = groupRect.x + 90.0F, .y = groupRect.y + 10.0F},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = session.Revision()})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = rightTarget, .acceptedRevision = session.Revision()},
                                 &geometry)
                    .IsOk());
    const auto* feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_TRUE(feedback->preview.has_value());
    ASSERT_EQ(feedback->preview->splitterRects.size(), 2U);

    dgui::test::QueueMousePosition(rightTarget.x, rightTarget.y);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("workspace thin dock preview splitter", 1100.0F, 760.0F);
    const std::size_t firstVertex =
        static_cast<std::size_t>(ImGui::GetForegroundDrawList()->VtxBuffer.Size);
    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    for (const auto& splitter : feedback->preview->splitterRects) {
        const EditorWorkspaceLogicalRect centerLine{
            .x = splitter.x + (splitter.width - 1.0F) * 0.5F,
            .y = splitter.y,
            .width = 1.0F,
            .height = splitter.height,
        };
        EXPECT_FALSE(ForegroundDrawListContainsFilledRect(splitter, firstVertex));
        EXPECT_TRUE(ForegroundDrawListContainsFilledRect(centerLine, firstVertex));
    }
}

TEST(EditorWorkspaceComposition, EscapeCancelsPaneTabGestureWithoutPublishingMovement) {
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
                    .PressPaneTab({.pane = PaneKey("scene.hierarchy"),
                                   .sourcePaneGroup = state.paneGroup,
                                   .pointer = {.x = 10.0F, .y = 10.0F},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    dgui::test::ImGuiWindowScope window("workspace pane tab cancel", 1100.0F, 760.0F);

    auto composed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(composed.IsOk()) << composed.GetError().Message();
    ASSERT_EQ(composed.Unwrap().intents.size(), 1U);
    EXPECT_NE(std::get_if<EditorCancelWorkspaceGestureIntent>(&composed.Unwrap().intents.front()),
              nullptr);
}

TEST(EditorWorkspaceComposition, BottomStripCollapsePublishesClickIntent) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    CompositionUiFixture ui;
    dgui::DguiRuntime runtime;
    auto registry = MakeRegistry();
    auto state = MakeBottomStripAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(state.accepted), registry.registry))
            .Unwrap();
    const auto geometry = SolveGeometry(session.AcceptedState(), registry.registry);
    ASSERT_TRUE(geometry.scopes.bottomStripCollapse.has_value());
    {
        dgui::test::ImGuiWindowScope window("bottom strip collapse", 1100.0F, 760.0F);
        auto initial = DrawComposition(session, registry.registry, geometry, runtime, ui);
        ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    }
    const auto controlCenter = RectCenter(*geometry.scopes.bottomStripCollapse);
    dgui::test::QueueMousePosition(controlCenter.x, controlCenter.y);
    dgui::test::QueuePrimaryMouseButton(true);
    dgui::test::ImGuiWindowScope window("bottom strip collapse", 1100.0F, 760.0F);

    auto pressed = DrawComposition(session, registry.registry, geometry, runtime, ui);

    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    ASSERT_FALSE(pressed.Unwrap().intents.empty());
    const auto* collapse = std::get_if<EditorSetBottomStripCollapsedIntent>(
        &pressed.Unwrap().intents.front());
    ASSERT_NE(collapse, nullptr);
    EXPECT_TRUE(collapse->collapsed);
    EXPECT_EQ(collapse->baseRevision, session.Revision());
}

} // namespace
} // namespace duct::editor
