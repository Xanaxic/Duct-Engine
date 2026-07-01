// Compile-boundary test: editor_gizmo.h must not leak ImGuizmo.h symbols
// into downstream translation units.
//
// This translation unit MUST NOT include ImGuizmo.h.
// If it compiles cleanly (with editor_gizmo.h, editor_view_gizmo.h, editor_tools.h
// all included) without referencing ImGuizmo symbols, the boundary is intact.
//
// Negative: any leak of ImGuizmo types into those public headers would cause a
// compile error here (ImGuizmo.h would be needed to resolve the types).

// ---- Include only public editor-side headers ----

#include "engine/ui/editor_widgets/editor_gizmo.h"
#include "engine/ui/editor_widgets/editor_view_gizmo.h"
#include "engine/ui/editor_widgets/editor_viewport_rect.h"
#include "engine/ui/editor_tools/editor_tools.h"
#include "engine/ui/editor_framework/editor_transaction.h"
#include "engine/ui/editor_documents/set_transform_command.h"
#include "engine/scene/transform_utils.h"

// ---- No ImGuizmo.h inclusion here ----
// If ImGuizmo types (ImGuizmo::OPERATION, ImGuizmo::MODE, ImGuizmo::Style, etc.)
// appeared in any of the above public headers, the compiler would error here
// because ImGuizmo.h is not included.

#include <gtest/gtest.h>
#include <memory>

TEST(ImGuizmoCompileBoundary, PublicHeadersDoNotExposeImGuizmoTypes) {
    // This test exists to exercise the public API surface at compile time.
    // If ImGuizmo.h leaked into public headers, this TU would fail to compile.

    // EditorGizmoOperation / EditorGizmoMode are Duct-defined enums, not ImGuizmo enums.
    static_assert(sizeof(duct::editor_widgets::EditorGizmoOperation) > 0,
                  "EditorGizmoOperation must be defined");
    static_assert(sizeof(duct::editor_widgets::EditorGizmoMode) > 0,
                  "EditorGizmoMode must be defined");

    // EditorGizmoDrawDesc / EditorGizmoResult use only Duct math types.
    duct::editor_widgets::EditorGizmoDrawDesc desc{};
    (void)desc.view;
    (void)desc.projection;
    (void)desc.objectMatrix;
    (void)desc.operation;
    (void)desc.mode;
    (void)desc.viewportRect;
    (void)desc.snapEnabled;
    (void)desc.snapValue;
    (void)desc.theme;

    duct::editor_widgets::EditorGizmoResult result{};
    (void)result.hovered;
    (void)result.active;
    (void)result.started;
    (void)result.changed;
    (void)result.ended;
    (void)result.objectMatrix;

    // EditorViewGizmoDrawDesc uses only Duct math types.
    duct::editor_widgets::EditorViewGizmoDrawDesc vgDesc{};
    (void)vgDesc.view;
    (void)vgDesc.viewportRect;
    (void)vgDesc.widgetSize;
    (void)vgDesc.backgroundColor;

    // EditorTransaction uses no ImGuizmo types.
    duct::editor_framework::EditorTransaction tx;
    EXPECT_FALSE(tx.IsActive());

    SUCCEED(); // compile success is the real assertion
}

TEST(ImGuizmoCompileBoundary, EditorToolsLayerDoesNotExposeImGuizmoTypes) {
    // EditorToolManager must not require ImGuizmo.h to be included by its users.
    duct::editor::EditorToolManager mgr;
    (void)mgr.ActiveToolName();

    // Tool registrations (header-only tools): just check they're constructible.
    auto selectTool    = std::make_unique<duct::editor::SelectTool>();
    auto translateTool = std::make_unique<duct::editor::TranslateTool>();
    auto rotateTool    = std::make_unique<duct::editor::RotateTool>();
    auto scaleTool     = std::make_unique<duct::editor::ScaleTool>();

    EXPECT_EQ(selectTool->Name(),    "select");
    EXPECT_EQ(translateTool->Name(), "translate");
    EXPECT_EQ(rotateTool->Name(),    "rotate");
    EXPECT_EQ(scaleTool->Name(),     "scale");
}
