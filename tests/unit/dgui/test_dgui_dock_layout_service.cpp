#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_dock_layout_service.h"
#include "engine/ui/dgui/dgui_dock_runtime.h"
#include "engine/ui/editor_framework/editor_layout_manager.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <gtest/gtest.h>

#include <imgui.h>

#include <array>
#include <memory>
#include <string>
#include <utility>

namespace {

class FontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        if (spec.family.empty() || spec.style.empty() || spec.sizePx <= 0.0F) {
            return duct::Result<duct::ui_theme::UiFontBinding>::Err(
                duct::ErrorCode::InvalidData, "FontResolver: invalid font spec",
                duct::ErrorSubsystem::Editor);
        }
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok(duct::ui_theme::UiFontBinding{
            .handle = duct::ui_theme::UiFontHandle{.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

[[nodiscard]] auto MakeDrawContext(duct::ui_theme::UiThemeRuntimeStore& theme,
                                   duct::ui_runtime::UiIconRegistry& icons,
                                   duct::ui_runtime::UiTexturePolicy& texturePolicy)
    -> duct::Result<duct::ui_runtime::UiDrawContext> {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    if (source.IsErr()) {
        return duct::Result<duct::ui_runtime::UiDrawContext>::Err(std::move(source).TakeError());
    }
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    if (tokens.IsErr()) {
        return duct::Result<duct::ui_runtime::UiDrawContext>::Err(std::move(tokens).TakeError());
    }
    auto applied = theme.Apply(tokens.Unwrap());
    if (applied.IsErr()) {
        return duct::Result<duct::ui_runtime::UiDrawContext>::Err(std::move(applied).TakeError());
    }

    std::array<duct::ui_runtime::UiIconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t i = 0; i < atlases.size(); ++i) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[i];
        atlases[i] = duct::ui_runtime::UiIconAtlasDesc{
            .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + i),
            .width = layout.width,
            .height = layout.height,
        };
    }
    auto iconResult = icons.ApplyAtlases(atlases, duct::ui_runtime::GeneratedEditorIconManifest());
    if (iconResult.IsErr()) {
        return duct::Result<duct::ui_runtime::UiDrawContext>::Err(
            std::move(iconResult).TakeError());
    }

    const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
        .role = duct::ui_runtime::UiTextureRole::IconAtlas,
        .availableSlots = 1,
    };
    duct::ui_runtime::UiTexturePolicyDesc policyDesc{};
    policyDesc.availability = &availability;
    policyDesc.availabilityCount = 1;
    auto policyResult = texturePolicy.Initialize(policyDesc);
    if (policyResult.IsErr()) {
        return duct::Result<duct::ui_runtime::UiDrawContext>::Err(
            std::move(policyResult).TakeError());
    }

    return duct::Result<duct::ui_runtime::UiDrawContext>::Ok(duct::ui_runtime::UiDrawContext{
        .theme = &theme,
        .icons = &icons,
        .texturePolicy = &texturePolicy,
    });
}

struct DguiDockFixture {
    duct::ui_theme::UiThemeRuntimeStore theme{};
    duct::ui_runtime::UiIconRegistry icons{};
    duct::ui_runtime::UiTexturePolicy texturePolicy{};
    duct::ui_runtime::UiDrawContext draw{};

    DguiDockFixture() {
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        auto made = MakeDrawContext(theme, icons, texturePolicy);
        EXPECT_TRUE(made.IsOk()) << made.GetError().Message();
        if (made.IsOk()) {
            draw = made.Unwrap();
        }
    }
};

class NullEditorPanel final : public duct::editor_framework::IEditorPanel {
  public:
    explicit NullEditorPanel(duct::editor_framework::EditorPanelDesc desc) : desc_(desc) {}

    [[nodiscard]] auto Desc() const noexcept
        -> const duct::editor_framework::EditorPanelDesc& override {
        return desc_;
    }

    auto Draw(duct::editor_framework::EditorPanelContext&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }

  private:
    duct::editor_framework::EditorPanelDesc desc_;
};

[[nodiscard]] auto MakeEditorPanels() -> duct::editor_framework::EditorPanelRegistry {
    duct::editor_framework::EditorPanelRegistry panels;
    auto viewport =
        panels.Register(std::make_unique<NullEditorPanel>(duct::editor_framework::EditorPanelDesc{
            .stableName = "duct.viewport",
            .displayTitle = "Viewport",
            .defaultDockSlot = duct::editor_framework::EditorDockSlot::Center,
            .openByDefault = true}));
    EXPECT_TRUE(viewport.IsOk()) << viewport.GetError().Message();
    auto inspector =
        panels.Register(std::make_unique<NullEditorPanel>(duct::editor_framework::EditorPanelDesc{
            .stableName = "duct.inspector",
            .displayTitle = "Inspector",
            .defaultDockSlot = duct::editor_framework::EditorDockSlot::Right,
            .openByDefault = true}));
    EXPECT_TRUE(inspector.IsOk()) << inspector.GetError().Message();
    return panels;
}

void BeginNativeWindow() {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{480.0F, 320.0F});
    ImGui::Begin("DGUI dock layout");
}

void EndNativeWindow() {
    ImGui::End();
    ImGui::Render();
}

[[nodiscard]] auto DefaultPlacements() -> std::array<duct::dgui::DguiDockPanelPlacement, 4> {
    return std::array<duct::dgui::DguiDockPanelPlacement, 4>{
        duct::dgui::DguiDockPanelPlacement{.stablePanelId = "Viewport###duct.viewport",
                                           .placement = duct::dgui::DguiDockPlacement::Center,
                                           .open = true},
        duct::dgui::DguiDockPanelPlacement{.stablePanelId = "Hierarchy###duct.hierarchy",
                                           .placement = duct::dgui::DguiDockPlacement::Left,
                                           .open = true},
        duct::dgui::DguiDockPanelPlacement{.stablePanelId = "Inspector###duct.inspector",
                                           .placement = duct::dgui::DguiDockPlacement::Right,
                                           .open = true},
        duct::dgui::DguiDockPanelPlacement{.stablePanelId = "Project###duct.project",
                                           .placement = duct::dgui::DguiDockPlacement::Bottom,
                                           .open = false},
    };
}

} // namespace

TEST(DguiDockRuntime, HostAndPaneScopesProduceTypedNativeSnapshot) {
    duct::dgui::test::ImGuiContextGuard guard;
    DguiDockFixture fixture;
    duct::dgui::DguiRuntime frameRuntime;
    duct::dgui::DguiDockRuntime dockRuntime;
    const duct::dgui::DguiDockHostId hostId{1};
    const duct::dgui::DguiDockPaneId paneId{101};
    const duct::dgui::DguiDockSemanticNodeId nodeId{10};
    const duct::dgui::DguiDockTopologySnapshot topology{
        .host = hostId,
        .root = nodeId,
        .nodes = {duct::dgui::DguiDockSemanticNode{
            .id = nodeId,
            .content = duct::dgui::DguiDockLeafNode{.tabs = {paneId},
                                                    .activeTab = paneId,
                                                    .persistent = true}}},
        .panes = {duct::dgui::DguiDockPaneTopology{
            .id = paneId, .semanticNode = nodeId, .docked = true}},
    };

    BeginNativeWindow();
    auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto host = dockRuntime.BeginHost(
        frame.Context(), duct::dgui::DguiDockHostDesc{.id = hostId,
                                                      .stableId = "duct.test.typed_dock",
                                                      .size = {.x = 440.0F, .y = 280.0F},
                                                      .topology = topology});
    ASSERT_TRUE(host.IsOk()) << host.GetError().Message();

    auto prematureFrameEnd = frame.End();
    EXPECT_TRUE(prematureFrameEnd.IsErr());

    auto pane = dockRuntime.BeginPane(
        frame.Context(), duct::dgui::DguiDockPaneDesc{.host = hostId,
                                                      .id = paneId,
                                                      .semanticNode = nodeId,
                                                      .title = "Typed Pane",
                                                      .stableWindowId = "duct.test.typed_pane"});
    ASSERT_TRUE(pane.IsOk()) << pane.GetError().Message();
    EXPECT_TRUE(pane.Unwrap().FrameResult().platformViewport.IsValid());
    EXPECT_GT(pane.Unwrap().FrameResult().dpiScale, 0.0F);
    auto paneEnded = pane.Unwrap().End();
    ASSERT_TRUE(paneEnded.IsOk()) << paneEnded.GetError().Message();
    EXPECT_TRUE(paneEnded.Unwrap().docked);

    auto hostEnded = host.Unwrap().End();
    ASSERT_TRUE(hostEnded.IsOk()) << hostEnded.GetError().Message();
    auto captured = dockRuntime.Topology(hostId);
    ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
    ASSERT_EQ(captured.Unwrap().panes.size(), 1U);
    EXPECT_EQ(captured.Unwrap().panes.front().id, paneId);
    EXPECT_TRUE(captured.Unwrap().panes.front().docked);

    auto ended = frame.End();
    ASSERT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndNativeWindow();
}

TEST(DguiDockLayoutService, BuiltInLayoutSaveResetLoadRoundTrip) {
    duct::dgui::test::ImGuiContextGuard guard;
    DguiDockFixture fixture;
    duct::dgui::DguiRuntime runtime;
    duct::dgui::DguiDockLayoutService service;

    BeginNativeWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.draw);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto dockspace = service.BeginDockspace(
        frame.Context(), duct::dgui::DguiDockspaceDesc{.stableId = "duct.test.dockspace",
                                                       .size = {.x = 440.0F, .y = 280.0F},
                                                       .deferSubmissionForLayout = true});
    ASSERT_TRUE(dockspace.IsOk()) << dockspace.GetError().Message();
    EXPECT_TRUE(dockspace.Unwrap().IsValid());

    auto placements = DefaultPlacements();
    auto applied = service.ApplyBuiltInLayout(frame.Context(), dockspace.Unwrap(), placements);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    auto saved = service.SaveLayout();
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_NE(saved.Unwrap().nativePayload.find("[Docking][Data]"), std::string::npos);

    const std::array<duct::dgui::DguiDockPanelPlacement, 1> resetPlacements{
        duct::dgui::DguiDockPanelPlacement{.stablePanelId = "Viewport###duct.viewport",
                                           .placement = duct::dgui::DguiDockPlacement::Center,
                                           .open = true},
    };
    auto reset = service.ResetLayout(frame.Context(), dockspace.Unwrap(), resetPlacements);
    ASSERT_TRUE(reset.IsOk()) << reset.GetError().Message();

    auto ended = frame.End();
    ASSERT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndNativeWindow();

    // The reset requested after a dockspace has been submitted is applied at
    // the next pre-submission boundary, where DockBuilder is legal again.
    BeginNativeWindow();
    auto nextFrameResult = duct::dgui::test::BeginFrame(runtime, fixture.draw);
    ASSERT_TRUE(nextFrameResult.IsOk()) << nextFrameResult.GetError().Message();
    auto nextFrame = std::move(nextFrameResult).Unwrap();
    auto resetDockspace = service.BeginDockspace(
        nextFrame.Context(), duct::dgui::DguiDockspaceDesc{.stableId = "duct.test.dockspace",
                                                           .size = {.x = 440.0F, .y = 280.0F}});
    ASSERT_TRUE(resetDockspace.IsOk()) << resetDockspace.GetError().Message();
    auto afterReset = service.SaveLayout();
    ASSERT_TRUE(afterReset.IsOk()) << afterReset.GetError().Message();
    auto nextEnded = nextFrame.End();
    ASSERT_TRUE(nextEnded.IsOk()) << nextEnded.GetError().Message();
    EndNativeWindow();

    auto loaded = service.LoadLayout(saved.Unwrap());
    EXPECT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
}

TEST(DguiDockLayoutService, HandleCannotCrossRuntimeGenerationAfterReset) {
    duct::dgui::DguiDockLayoutService service;
    duct::dgui::DguiRuntime runtime;
    duct::dgui::DguiDockspaceHandle oldHandle{};

    {
        duct::dgui::test::ImGuiContextGuard firstGuard;
        DguiDockFixture fixture;
        BeginNativeWindow();
        auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.draw);
        ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
        auto frame = std::move(frameResult).Unwrap();
        auto dockspace = service.BeginDockspace(
            frame.Context(), duct::dgui::DguiDockspaceDesc{.stableId = "duct.test.stale",
                                                           .size = {.x = 440.0F, .y = 280.0F}});
        ASSERT_TRUE(dockspace.IsOk()) << dockspace.GetError().Message();
        oldHandle = dockspace.Unwrap();
        ASSERT_TRUE(frame.Abort().IsOk());
        EndNativeWindow();
    }

    runtime.Reset();
    duct::dgui::test::ImGuiContextGuard secondGuard;
    DguiDockFixture fixture;
    BeginNativeWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.draw);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    const std::array<duct::dgui::DguiDockPanelPlacement, 1> panels{
        duct::dgui::DguiDockPanelPlacement{.stablePanelId = "Viewport###duct.viewport",
                                           .placement = duct::dgui::DguiDockPlacement::Center,
                                           .open = true},
    };
    auto stale = service.ApplyBuiltInLayout(frame.Context(), oldHandle, panels);
    EXPECT_TRUE(stale.IsErr());
    EXPECT_EQ(stale.GetError().Code(), duct::ErrorCode::InvalidData);

    ASSERT_TRUE(frame.Abort().IsOk());
    EndNativeWindow();
}

TEST(EditorLayoutSnapshot, RestoresDockAndPanelStateAcrossDguiGeneration) {
    duct::editor_framework::EditorLayoutManager layout;
    auto panels = MakeEditorPanels();
    duct::dgui::DguiDockLayoutService service;
    duct::editor_framework::EditorLayoutSnapshot snapshot;

    {
        duct::dgui::test::ImGuiContextGuard firstGuard;
        DguiDockFixture fixture;
        duct::dgui::DguiRuntime runtime;
        BeginNativeWindow();
        auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.draw);
        ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
        auto frame = std::move(frameResult).Unwrap();
        auto dockspace =
            service.BeginDockspace(frame.Context(), duct::dgui::DguiDockspaceDesc{
                                                        .stableId = "duct.test.snapshot",
                                                        .size = {.x = 440.0F, .y = 280.0F},
                                                        .deferSubmissionForLayout = true,
                                                    });
        ASSERT_TRUE(dockspace.IsOk()) << dockspace.GetError().Message();
        auto applied = layout.ApplyBuiltInDefaultLayout(
            duct::editor_framework::EditorBuiltInDefaultLayoutDesc{.context = &frame.Context(),
                                                                   .dockspace = dockspace.Unwrap(),
                                                                   .dockService = &service,
                                                                   .panels = &panels});
        ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();

        auto inspector = panels.Find("duct.inspector");
        ASSERT_TRUE(inspector.IsOk()) << inspector.GetError().Message();
        ASSERT_TRUE(panels.SetOpen(inspector.Unwrap(), false).IsOk());
        auto captured = layout.CaptureSnapshot(service, panels);
        ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
        snapshot = std::move(captured).Unwrap();

        ASSERT_TRUE(frame.End().IsOk());
        EndNativeWindow();
    }

    ASSERT_NE(snapshot.dockLayout.nativePayload.find("[Docking][Data]"), std::string::npos);
    ASSERT_EQ(snapshot.panelStates.size(), 2U);

    {
        duct::dgui::test::ImGuiContextGuard secondGuard;
        DguiDockFixture fixture;
        auto inspector = panels.Find("duct.inspector");
        ASSERT_TRUE(inspector.IsOk()) << inspector.GetError().Message();
        ASSERT_TRUE(panels.SetOpen(inspector.Unwrap(), true).IsOk());

        auto restored = layout.RestoreSnapshot(snapshot, service, panels);
        ASSERT_TRUE(restored.IsOk()) << restored.GetError().Message();
        EXPECT_FALSE(panels.IsOpen(inspector.Unwrap()).Unwrap());

        duct::dgui::DguiRuntime runtime;
        BeginNativeWindow();
        auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.draw);
        ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
        auto frame = std::move(frameResult).Unwrap();
        auto dockspace = service.BeginDockspace(
            frame.Context(), duct::dgui::DguiDockspaceDesc{.stableId = "duct.test.snapshot",
                                                           .size = {.x = 440.0F, .y = 280.0F}});
        ASSERT_TRUE(dockspace.IsOk()) << dockspace.GetError().Message();
        ASSERT_TRUE(frame.End().IsOk());
        EndNativeWindow();
    }
}
