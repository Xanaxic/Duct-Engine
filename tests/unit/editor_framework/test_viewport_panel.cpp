// Unit tests for editor_framework::ViewportPanel (spec §E3).
//
// ViewportPanel::Draw's success path calls into Dear ImGui and therefore needs a
// live ImGui context + frame, which is exercised by the GPU smoke / integration
// path rather than here. What IS unit-testable without a context is the contract
// guard: an invalid EditorTextureId must be rejected with an explicit Err BEFORE any
// ImGui call, and the panel must report zero content size until it has drawn.
//
// The real "panel size drives offscreen render resolution" behavior is asserted
// in the GPU-gated integration test (tests/integration/rendering), since it
// requires a real device + swapchain.

#include "engine/ui/editor_framework/viewport_panel.h"

#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

namespace {

using duct::editor_framework::EditorTextureId;
using duct::editor_framework::ViewportPanel;

TEST(ViewportPanel, RejectsInvalidTextureIdBeforeTouchingImGui) {
    ViewportPanel panel;
    // A default EditorTextureId is invalid (raw id 0). Draw must fail fast with an
    // explicit error and must not have recorded any content this frame. Because
    // the guard returns before ImGui::Begin, this is safe without a context.
    auto result = panel.Draw(EditorTextureId{});
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(ViewportPanel, ContentSizeIsZeroBeforeFirstSuccessfulDraw) {
    ViewportPanel panel;
    EXPECT_EQ(panel.ContentWidth(), 0u);
    EXPECT_EQ(panel.ContentHeight(), 0u);
    EXPECT_FALSE(panel.MouseInside());

    // A rejected Draw must not fabricate content state.
    (void)panel.Draw(EditorTextureId{});
    EXPECT_EQ(panel.ContentWidth(), 0u);
    EXPECT_EQ(panel.ContentHeight(), 0u);
    EXPECT_FALSE(panel.MouseInside());
}

} // namespace
