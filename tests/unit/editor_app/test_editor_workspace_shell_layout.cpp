#include "editor-app/app/workspace/editor_workspace_shell_layout.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <random>

namespace duct::editor {
namespace {

[[nodiscard]] auto FiniteNonReversed(const dgui::DguiRect& rect) -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y) && rect.min.x <= rect.max.x && rect.min.y <= rect.max.y;
}

[[nodiscard]] auto Contained(const dgui::DguiRect& outer, const dgui::DguiRect& inner) -> bool {
    return inner.min.x >= outer.min.x && inner.min.y >= outer.min.y && inner.max.x <= outer.max.x &&
           inner.max.y <= outer.max.y;
}

[[nodiscard]] auto OverlapArea(const dgui::DguiRect& left, const dgui::DguiRect& right) -> float {
    return std::max(0.0F, std::min(left.max.x, right.max.x) - std::max(left.min.x, right.min.x)) *
           std::max(0.0F, std::min(left.max.y, right.max.y) - std::max(left.min.y, right.min.y));
}

void ExpectSameRect(const dgui::DguiRect& left, const dgui::DguiRect& right) {
    EXPECT_FLOAT_EQ(left.min.x, right.min.x);
    EXPECT_FLOAT_EQ(left.min.y, right.min.y);
    EXPECT_FLOAT_EQ(left.max.x, right.max.x);
    EXPECT_FLOAT_EQ(left.max.y, right.max.y);
}

[[nodiscard]] auto SplitterPresentationLayout() -> EditorWorkspaceShellLayout {
    return {
        .panelSplitter = {{700.0F, 0.0F}, {704.0F, 800.0F}},
        .utilitySplitter = {{0.0F, 500.0F}, {700.0F, 504.0F}},
    };
}

TEST(EditorWorkspaceShellSplitterPresentation, RestDoesNotEmphasizeEitherSplitter) {
    const auto presentation = ResolveEditorWorkspaceShellSplitterPresentation(
        SplitterPresentationLayout(), {}, {100.0F, 100.0F}, true);

    EXPECT_EQ(presentation, EditorWorkspaceShellSplitterPresentation::None);
}

TEST(EditorWorkspaceShellSplitterPresentation, DisabledInteractionSuppressesPresentation) {
    const auto hovered = ResolveEditorWorkspaceShellSplitterPresentation(
        SplitterPresentationLayout(), {}, {702.0F, 200.0F}, false);
    const auto active = ResolveEditorWorkspaceShellSplitterPresentation(
        SplitterPresentationLayout(), {EditorWorkspaceShellSplitter::Panels}, {702.0F, 200.0F},
        false);

    EXPECT_EQ(hovered, EditorWorkspaceShellSplitterPresentation::None);
    EXPECT_EQ(active, EditorWorkspaceShellSplitterPresentation::None);
}

TEST(EditorWorkspaceShellSplitterPresentation, HoverIdentifiesEachSplitterOrientation) {
    const auto panels = ResolveEditorWorkspaceShellSplitterPresentation(
        SplitterPresentationLayout(), {}, {702.0F, 200.0F}, true);
    const auto utilities = ResolveEditorWorkspaceShellSplitterPresentation(
        SplitterPresentationLayout(), {}, {200.0F, 502.0F}, true);

    EXPECT_EQ(panels, EditorWorkspaceShellSplitterPresentation::PanelsHovered);
    EXPECT_EQ(utilities, EditorWorkspaceShellSplitterPresentation::UtilitiesHovered);
}

TEST(EditorWorkspaceShellSplitterPresentation, ActiveCapturePersistsOutsideTheHitRect) {
    const auto panels = ResolveEditorWorkspaceShellSplitterPresentation(
        SplitterPresentationLayout(), {EditorWorkspaceShellSplitter::Panels}, {100.0F, 100.0F},
        true);
    const auto utilities = ResolveEditorWorkspaceShellSplitterPresentation(
        SplitterPresentationLayout(), {EditorWorkspaceShellSplitter::Utilities}, {100.0F, 100.0F},
        true);

    EXPECT_EQ(panels, EditorWorkspaceShellSplitterPresentation::PanelsActive);
    EXPECT_EQ(utilities, EditorWorkspaceShellSplitterPresentation::UtilitiesActive);
}

TEST(EditorWorkspaceShellSplitterInteraction, PanelDragStopsLiveAtLogicalFloorAcrossScale) {
    const dgui::DguiRect workspace{{0.0F, 0.0F}, {1'920.0F, 1'000.0F}};
    for (const float scale : {1.0F, 1.25F, 1.5F}) {
        SCOPED_TRACE(scale);
        auto clamped = ResolveEditorWorkspaceShellPanelDragWidth(
            workspace, workspace.max.x - 8.0F * scale, scale);
        ASSERT_TRUE(clamped.IsOk()) << clamped.GetError().Message();
        EXPECT_FLOAT_EQ(clamped.Unwrap(), 120.0F);

        auto unconstrained = ResolveEditorWorkspaceShellPanelDragWidth(
            workspace, workspace.max.x - 240.0F * scale, scale);
        ASSERT_TRUE(unconstrained.IsOk()) << unconstrained.GetError().Message();
        EXPECT_FLOAT_EQ(unconstrained.Unwrap(), 240.0F);
    }
}

TEST(EditorWorkspaceShellSplitterInteraction, PassiveHostResizeMayUndersizePanelFloor) {
    const EditorWorkspaceShellLayoutRequest request{
        .rect = {.min = {0.0F, 0.0F}, .max = {160.0F, 100.0F}},
        .state = {.panelWidthLogical = 60.0F},
        .uiScale = 1.0F,
        .hasPanelPanes = true,
        .hasUtilityPanes = false,
    };

    auto resolved = ResolveEditorWorkspaceShellLayout(request);
    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    EXPECT_FLOAT_EQ(resolved.Unwrap().panels.Width(), 60.0F);
}

TEST(EditorWorkspaceShellLayout, NestsUtilitiesBelowTheCompleteLeftWorkArea) {
    const EditorWorkspaceShellLayoutRequest request{
        .rect = {.min = {0.0F, 0.0F}, .max = {1'920.0F, 1'000.0F}},
        .state = {.contextDeckOpen = true,
                  .utilitiesOpen = true,
                  .panelWidthLogical = 334.0F,
                  .utilityHeightLogical = 420.0F},
        .uiScale = 1.0F,
        .hasPanelPanes = true,
        .hasUtilityPanes = true,
        .collapsedUtilityHeight = 30.0F,
    };

    auto resolved = ResolveEditorWorkspaceShellLayout(request);
    ASSERT_TRUE(resolved.IsOk());
    const auto& layout = resolved.Unwrap();

    ExpectSameRect(layout.toolRail, {{0.0F, 0.0F}, {263.0F, 576.0F}});
    ExpectSameRect(layout.documents, {{263.0F, 0.0F}, {1'582.0F, 576.0F}});
    ExpectSameRect(layout.utilities, {{0.0F, 580.0F}, {1'582.0F, 1'000.0F}});
    ExpectSameRect(layout.utilitySplitter, {{0.0F, 576.0F}, {1'582.0F, 580.0F}});
    ExpectSameRect(layout.panels, {{1'586.0F, 0.0F}, {1'920.0F, 1'000.0F}});
    ExpectSameRect(layout.panelSplitter, {{1'582.0F, 0.0F}, {1'586.0F, 1'000.0F}});
}

TEST(EditorWorkspaceShellLayout, IsTotalAndDeterministicAcrossFiniteGeometry) {
    std::mt19937 random{0xD0C5E11U};
    std::uniform_real_distribution<float> width(0.0F, 4'096.0F);
    std::uniform_real_distribution<float> height(0.0F, 2'160.0F);
    std::uniform_real_distribution<float> origin(-2'000.0F, 2'000.0F);
    std::uniform_real_distribution<float> preference(0.001F, 20'000.0F);
    constexpr std::array scales{1.0F, 1.25F, 1.5F};

    for (std::size_t sample = 0; sample < 4'096; ++sample) {
        const float x = origin(random);
        const float y = origin(random);
        const EditorWorkspaceShellState state{
            .contextDeckOpen = (sample & 1U) != 0U,
            .utilitiesOpen = (sample & 2U) != 0U,
            .panelWidthLogical = preference(random),
            .utilityHeightLogical = preference(random),
        };
        const EditorWorkspaceShellLayoutRequest request{
            .rect = {.min = {x, y}, .max = {x + width(random), y + height(random)}},
            .state = state,
            .uiScale = scales[sample % scales.size()],
            .hasPanelPanes = (sample & 4U) != 0U,
            .hasUtilityPanes = (sample & 8U) != 0U,
            .collapsedUtilityHeight = static_cast<float>(sample % 42U),
        };
        auto first = ResolveEditorWorkspaceShellLayout(request);
        auto second = ResolveEditorWorkspaceShellLayout(request);
        ASSERT_TRUE(first.IsOk()) << sample;
        ASSERT_TRUE(second.IsOk()) << sample;
        const auto& layout = first.Unwrap();
        const auto& repeated = second.Unwrap();
        const std::array rects{layout.toolRail,  layout.documents,     layout.panels,
                               layout.utilities, layout.panelSplitter, layout.utilitySplitter};
        for (const auto& rect : rects) {
            EXPECT_TRUE(FiniteNonReversed(rect)) << sample;
            EXPECT_TRUE(Contained(request.rect, rect)) << sample;
        }
        ExpectSameRect(layout.toolRail, repeated.toolRail);
        ExpectSameRect(layout.documents, repeated.documents);
        ExpectSameRect(layout.panels, repeated.panels);
        ExpectSameRect(layout.utilities, repeated.utilities);
        ExpectSameRect(layout.panelSplitter, repeated.panelSplitter);
        ExpectSameRect(layout.utilitySplitter, repeated.utilitySplitter);

        EXPECT_FLOAT_EQ(OverlapArea(layout.toolRail, layout.documents), 0.0F) << sample;
        EXPECT_FLOAT_EQ(OverlapArea(layout.toolRail, layout.panels), 0.0F) << sample;
        EXPECT_FLOAT_EQ(OverlapArea(layout.toolRail, layout.utilities), 0.0F) << sample;
        EXPECT_FLOAT_EQ(OverlapArea(layout.documents, layout.panels), 0.0F) << sample;
        EXPECT_FLOAT_EQ(OverlapArea(layout.documents, layout.utilities), 0.0F) << sample;
        EXPECT_FLOAT_EQ(OverlapArea(layout.panels, layout.utilities), 0.0F) << sample;

        const float leftWorkAreaWidth = layout.utilities.Width();
        EXPECT_NEAR(leftWorkAreaWidth + layout.panelSplitter.Width() + layout.panels.Width(),
                    request.rect.Width(), 0.001F)
            << sample;
        EXPECT_NEAR(layout.toolRail.Width() + layout.documents.Width(), leftWorkAreaWidth, 0.001F)
            << sample;
        EXPECT_NEAR(layout.documents.Height() + layout.utilitySplitter.Height() +
                        layout.utilities.Height(),
                    request.rect.Height(), 0.001F)
            << sample;
        EXPECT_FLOAT_EQ(layout.toolRail.Height(), layout.documents.Height()) << sample;
        if (layout.panels.Width() > 0.0F) {
            EXPECT_FLOAT_EQ(layout.panels.Height(), request.rect.Height()) << sample;
        }
        EXPECT_EQ(request.state.contextDeckOpen, state.contextDeckOpen);
        EXPECT_EQ(request.state.utilitiesOpen, state.utilitiesOpen);
        EXPECT_FLOAT_EQ(request.state.panelWidthLogical, state.panelWidthLogical);
        EXPECT_FLOAT_EQ(request.state.utilityHeightLogical, state.utilityHeightLogical);
    }
}

TEST(EditorWorkspaceShellLayout, RejectsOnlyProgrammerDomainErrors) {
    EXPECT_TRUE(
        ResolveEditorWorkspaceShellLayout({.rect = {.min = {1.0F, 0.0F}, .max = {0.0F, 1.0F}}})
            .IsErr());
    EXPECT_TRUE(ResolveEditorWorkspaceShellLayout({.uiScale = 0.0F}).IsErr());
    EXPECT_TRUE(ResolveEditorWorkspaceShellLayout(
                    {.state = {.panelWidthLogical = std::numeric_limits<float>::infinity()}})
                    .IsErr());
}

} // namespace
} // namespace duct::editor
