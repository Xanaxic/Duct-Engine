#pragma once

#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_dock_host.h"
#include "engine/ui/dgui/dgui_dock_pane.h"
#include "engine/ui/dgui/dgui_dock_runtime.h"
#include "engine/ui/dgui/dgui_dock_topology.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::dgui::test_support {

class FontResolver final : public ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const ui_theme::UiFontSpec& spec) -> Result<ui_theme::UiFontBinding> override {
        return Result<ui_theme::UiFontBinding>::Ok(
            {.handle = {.slot = 1, .generation = 1}, .sizePx = spec.sizePx});
    }
};

struct NativeDockFixture {
    ui_theme::UiThemeRuntimeStore theme;
    ui_runtime::UiIconRegistry icons;
    ui_runtime::UiTexturePolicy texturePolicy;
    ui_runtime::UiDrawContext draw;

    explicit NativeDockFixture(float userScale = 1.0F) {
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        FontResolver fonts;
        auto source = ui_theme::MakeThemeSource(ui_theme::UiThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, userScale);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        EXPECT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());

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
        EXPECT_TRUE(icons.ApplyAtlases(atlases, ui_runtime::GeneratedEditorIconManifest()).IsOk());
        const ui_runtime::UiTextureRoleAvailabilityDesc availability{
            .role = ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        };
        ui_runtime::UiTexturePolicyDesc policy{};
        policy.availability = &availability;
        policy.availabilityCount = 1;
        EXPECT_TRUE(texturePolicy.Initialize(policy).IsOk());
        draw = {.theme = &theme,
                .icons = &icons,
                .texturePolicy = &texturePolicy,
                .scale = {.framebufferScale = 1.0F,
                          .userScale = userScale,
                          .fontRasterScale = userScale}};
    }
};

inline void BeginNativeDockWindow(float width = 800.0F, float height = 600.0F) {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F}, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2{width, height}, ImGuiCond_Always);
    ImGui::Begin("DGUI typed dock runtime", nullptr,
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse);
}

inline void EndNativeDockWindow() {
    ImGui::End();
    ImGui::Render();
}

constexpr auto HostId(std::uint64_t value) -> DguiDockHostId {
    return DguiDockHostId{value};
}
constexpr auto PaneId(std::uint64_t value) -> DguiDockPaneId {
    return DguiDockPaneId{value};
}
constexpr auto NodeId(std::uint64_t value) -> DguiDockSemanticNodeId {
    return DguiDockSemanticNodeId{value};
}

inline auto Leaf(std::uint64_t id, std::vector<DguiDockPaneId> tabs,
                 std::optional<DguiDockPaneId> active, bool persistent = false)
    -> DguiDockSemanticNode {
    return {.id = NodeId(id),
            .content = DguiDockLeafNode{
                .tabs = std::move(tabs), .activeTab = active, .persistent = persistent}};
}

inline auto Split(std::uint64_t id, DguiDockSemanticNodeId first, DguiDockSemanticNodeId second,
                  float ratio, DguiDockSplitAxis axis = DguiDockSplitAxis::Vertical)
    -> DguiDockSemanticNode {
    return {.id = NodeId(id),
            .content = DguiDockSplitNode{
                .axis = axis, .firstChild = first, .secondChild = second, .splitRatio = ratio}};
}

inline auto Pane(std::uint64_t id, std::optional<std::uint64_t> node, bool docked,
                 bool rawFloating = false) -> DguiDockPaneTopology {
    return {.id = PaneId(id),
            .semanticNode = node.has_value() ? std::optional<DguiDockSemanticNodeId>{NodeId(*node)}
                                             : std::nullopt,
            .docked = docked,
            .rawFloating = rawFloating};
}

inline auto SinglePaneTopology(DguiDockHostId host, DguiDockPaneId pane,
                               DguiDockSemanticNodeId node) -> DguiDockTopologySnapshot {
    return {.host = host,
            .root = node,
            .nodes = {Leaf(node.Value(), {pane}, pane, true)},
            .panes = {Pane(pane.Value(), node.Value(), true)}};
}

inline auto SubmitPane(DguiDockRuntime& runtime, const DguiContext& context, DguiDockHostId host,
                       DguiDockPaneId pane, DguiDockSemanticNodeId node, std::string_view title,
                       std::string_view stableId) -> Result<DguiDockPaneResult> {
    DUCT_TRY_ASSIGN(auto scope, runtime.BeginPane(context, {.host = host,
                                                            .id = pane,
                                                            .semanticNode = node,
                                                            .title = title,
                                                            .stableWindowId = stableId}));
    return scope.End();
}

inline auto HasEvent(const std::vector<DguiDockTopologyEvent>& events,
                     DguiDockTopologyEventKind kind) -> bool {
    return std::ranges::find(events, kind, &DguiDockTopologyEvent::kind) != events.end();
}

} // namespace duct::dgui::test_support
