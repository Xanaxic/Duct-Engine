#include "tests/unit/dgui/dgui_test_frame.h"

#include "editor-app/app/workspace/editor_pane_context.h"
#include "editor-app/app/workspace/editor_workspace_composition.h"
#include "editor-app/app/workspace/editor_workspace_session.h"
#include "editor_workspace_test_fixture.h"
#include "engine/core/error/error_code.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <memory>

namespace {

using namespace duct;
using namespace duct::editor;
using namespace duct::editor::test;

constexpr auto MakeGeneratedTestAtlases() {
    std::array<ui_runtime::IconAtlasDesc, ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t index = 0; index < atlases.size(); ++index) {
        const auto& layout = ui_runtime::kGeneratedEditorIconAtlasLayouts[index];
        atlases[index] = ui_runtime::IconAtlasDesc{
            .texture = ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + index),
            .width = layout.width,
            .height = layout.height,
        };
    }
    return atlases;
}

inline constexpr auto kGeneratedTestAtlases = MakeGeneratedTestAtlases();

class TestFontResolver final : public ui_theme::IFontResolver {
  public:
    auto ResolveFont(const ui_theme::FontSpec& spec) -> Result<ui_theme::FontBinding> override {
        return Result<ui_theme::FontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

struct PaneDrawProbe {
    std::size_t drawCalls = 0;
    ::duct::editor::workspace::LogicalRect contentRect;
    bool fail = false;
};

class ProbePaneProvider final : public IPaneProvider {
  public:
    explicit ProbePaneProvider(std::shared_ptr<PaneDrawProbe> probe) : probe_(std::move(probe)) {}

    [[nodiscard]] auto EvaluateAvailability(const PaneAvailabilityContext&) const
        -> Result<SurfaceAvailability> override {
        return Result<SurfaceAvailability>::Ok(
            {.state = SurfaceAvailabilityState::Ready});
    }

    [[nodiscard]] auto Draw(const PaneDrawContext& context) const -> Result<void> override {
        ++probe_->drawCalls;
        probe_->contentRect = context.contentRect;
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
            .capabilities = PaneCapabilities::Close | PaneCapabilities::Tab |
                            PaneCapabilities::Split,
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

struct CompositionUiFixture {
    ui_theme::RuntimeStore theme;
    ui_runtime::IconRegistry icons;
    ui_runtime::TexturePolicy texturePolicy;
    ui_runtime::UiDrawContext ui;

    CompositionUiFixture() {
        TestFontResolver resolver;
        auto source = ui_theme::MakeThemeSource(ui_theme::ThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk());
        auto tokens = ui_theme::ResolveThemeTokens(source.Unwrap(), resolver, 1.0F, 1.0F);
        EXPECT_TRUE(tokens.IsOk());
        EXPECT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());
        EXPECT_TRUE(
            icons.ApplyAtlases(kGeneratedTestAtlases, ui_runtime::GeneratedEditorIconManifest())
                .IsOk());
        const ui_runtime::TextureRoleAvailabilityDesc availability{
            .role = ui_runtime::TextureRole::IconAtlas,
            .availableSlots = 1,
        };
        ui_runtime::TexturePolicyDesc policy{};
        policy.availability = &availability;
        policy.availabilityCount = 1;
        EXPECT_TRUE(texturePolicy.Initialize(policy).IsOk());
        ui = {.theme = &theme, .icons = &icons, .texturePolicy = &texturePolicy};
    }
};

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
                                   dgui::Runtime& runtime, CompositionUiFixture& fixture)
    -> Result<::duct::editor::workspace::FrameResult> {
    auto frameResult = dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return Result<::duct::editor::workspace::FrameResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    const auto roots = SceneWorkspaceProductRoots(session.AcceptedState().anchors);
    auto composed = ::duct::editor::workspace::ComposeFrame({
        .paneRegistry = registry,
        .acceptedState = session.AcceptedState(),
        .geometry = geometry,
        .roots = roots,
        .frame = frame,
        .feedback = session.Feedback(),
        .revision = session.Revision(),
        .geometryGeneration = 7U,
        .frameDeltaSeconds = 1.0F / 60.0F,
        .uiScale = duct::test::MakeLayoutScale(),
        .productShell = true,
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

TEST(EditorWorkspaceComposition, ShellSplitterEmitsTypedShellResizeIntent) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    CompositionUiFixture ui;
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

TEST(EditorWorkspaceComposition, BottomStripShellResizeIntentRequiresExpandedState) {
    bool expandedEmittedResize = false;
    {
        dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
        CompositionUiFixture ui;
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
        CompositionUiFixture ui;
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
    CompositionUiFixture ui;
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
    CompositionUiFixture ui;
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
    CompositionUiFixture ui;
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
    CompositionUiFixture ui;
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
    CompositionUiFixture ui;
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
    CompositionUiFixture ui;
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

TEST(EditorWorkspaceComposition, PropagatesActivePaneDrawFailure) {
    dgui::test::ImGuiContextGuard context(1200.0F, 800.0F);
    CompositionUiFixture ui;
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
    CompositionUiFixture ui;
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

} // namespace
