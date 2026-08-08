#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_product_frame_snapshot.h"

#include "engine/application/engine_context.h"
#include "engine/ui/editor_framework/editor_layout_manager.h"

#include <gtest/gtest.h>

#include <array>
#include <string>

namespace duct::editor {
namespace {

[[nodiscard]] auto MakeValidInput(std::string_view documentName,
                                  std::span<const core::SceneEntityId> selected,
                                  std::optional<core::SceneEntityId> primary,
                                  std::span<const EditorProductPaneFrameInput> panes)
    -> EditorProductFrameInput {
    return EditorProductFrameInput{
        .frameSerial = 7,
        .activeDocumentName = documentName,
        .activeDocumentType = editor_framework::EditorDocumentType::Scene,
        .activeDocumentDirty = true,
        .selectedEntities = selected,
        .primarySelection = primary,
        .activeToolName = "translate",
        .viewportCamera = {},
        .viewportSize = EditorViewportSize{.width = 1920, .height = 1080},
        .viewportDiagnostic = EditorViewportPreviewDiagnosticState::Ready,
        .panes = panes,
    };
}

TEST(EditorProductProjection, OwnsProjectedStringsAndArraysAcrossSourceMutation) {
    std::string documentName = "Foundry Blockout";
    std::string unavailableReason = "Profiler is disconnected";
    const std::array selected{
        core::SceneEntityId{0x10, 0x20},
        core::SceneEntityId{0x30, 0x40},
    };
    const std::array panes{
        EditorProductPaneFrameInput{
            .uiKey = EditorUiKey{101},
            .pane = EditorPaneInstanceId{201},
            .kind = EditorPaneKind::SceneViewport,
        },
        EditorProductPaneFrameInput{
            .uiKey = EditorUiKey{102},
            .pane = EditorPaneInstanceId{202},
            .kind = EditorPaneKind::Hotspots,
            .availability = EditorProductPaneAvailability::Unavailable,
            .unavailableReason = unavailableReason,
        },
    };

    auto captured = EditorProductFrameSnapshot::Capture(
        MakeValidInput(documentName, selected, selected.front(), panes));
    ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
    auto snapshot = std::move(captured).Unwrap();

    documentName.assign("mutated");
    unavailableReason.assign("mutated");
    const auto view = snapshot.View();
    EXPECT_EQ(view.activeDocumentName, "Foundry Blockout");
    ASSERT_EQ(view.selectedEntities.size(), 2U);
    EXPECT_EQ(view.selectedEntities[1], selected[1]);
    ASSERT_EQ(view.panes.size(), 2U);
    EXPECT_EQ(view.panes[1].unavailableReason, "Profiler is disconnected");
}

TEST(EditorProductProjection, RejectsDuplicateUiKeysAndPaneIds) {
    const std::array panes{
        EditorProductPaneFrameInput{
            .uiKey = EditorUiKey{101},
            .pane = EditorPaneInstanceId{201},
            .kind = EditorPaneKind::SceneViewport,
        },
        EditorProductPaneFrameInput{
            .uiKey = EditorUiKey{101},
            .pane = EditorPaneInstanceId{202},
            .kind = EditorPaneKind::Inspector,
        },
    };

    const auto captured = EditorProductFrameSnapshot::Capture(
        MakeValidInput("Foundry Blockout", {}, std::nullopt, panes));
    ASSERT_TRUE(captured.IsErr());
    EXPECT_EQ(captured.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorProductProjection, RejectsInconsistentPaneAndViewportStates) {
    const std::array panes{
        EditorProductPaneFrameInput{
            .uiKey = EditorUiKey{101},
            .pane = EditorPaneInstanceId{201},
            .kind = EditorPaneKind::Hotspots,
            .availability = EditorProductPaneAvailability::Unavailable,
        },
    };
    auto input = MakeValidInput("Foundry Blockout", {}, std::nullopt, panes);
    input.viewportDiagnostic = EditorViewportPreviewDiagnosticState::DeviceLost;

    const auto captured = EditorProductFrameSnapshot::Capture(input);
    ASSERT_TRUE(captured.IsErr());
    EXPECT_EQ(captured.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorProductProjection, DomainSessionRejectsMissingRequiredEngineServices) {
    app::EngineContext engine{};
    editor_framework::EditorLayoutManager layout;
    EditorDomainSession domain;

    const auto initialized = domain.Initialize(engine, layout);
    ASSERT_TRUE(initialized.IsErr());
    EXPECT_EQ(initialized.GetError().Code(), ErrorCode::InvalidData);
}

} // namespace
} // namespace duct::editor
