// Unit tests for editor_framework::ViewportPanel (spec §E3).
//
// ViewportPanel::Draw's success path calls into Dear ImGui and therefore needs a
// live ImGui context + frame, which is exercised by the GPU smoke / integration
// path rather than here. What IS unit-testable without a context is the missing
// texture state: the panel must not fabricate a render size before a texture can
// be drawn.
//
// The real "panel size drives offscreen render resolution" behavior is asserted
// in the GPU-gated integration test (tests/integration/rendering), since it
// requires a real device + swapchain.

#include "engine/ui/editor_framework/viewport_panel.h"

#include "engine/ui/editor_framework/editor_services.h"

#include <imgui.h>

#include <gtest/gtest.h>

namespace {

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        ctx_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(ctx_);
        ImGui::GetIO().Fonts->AddFontDefault();
        unsigned char* px = nullptr;
        int w = 0;
        int h = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&px, &w, &h);
        ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(1));
        ImGui::GetIO().DisplaySize = ImVec2(640.0F, 480.0F);
        ImGui::GetIO().DeltaTime = 1.0F / 60.0F;
        ImGui::NewFrame();
    }

    ~ImGuiContextGuard() {
        if (ctx_ != nullptr) {
            ImGui::SetCurrentContext(ctx_);
            ImGui::EndFrame();
            ImGui::DestroyContext(ctx_);
        }
    }

    ImGuiContextGuard(const ImGuiContextGuard&) = delete;
    auto operator=(const ImGuiContextGuard&) -> ImGuiContextGuard& = delete;

  private:
    ImGuiContext* ctx_ = nullptr;
};

using duct::ErrorCode;
using duct::editor_framework::EditorPanelContext;
using duct::editor_framework::EditorTextureId;
using duct::editor_framework::ViewportPanel;

TEST(ViewportPanel, InvalidTextureIdReturnsErrAndDoesNotFabricateContentSize) {
    ViewportPanel panel;

    auto result = panel.Draw(EditorTextureId{});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
    EXPECT_EQ(panel.ContentWidth(), 0u);
    EXPECT_EQ(panel.ContentHeight(), 0u);
    EXPECT_FALSE(panel.MouseInside());
}

TEST(ViewportPanel, ContentSizeIsZeroBeforeFirstSuccessfulDraw) {
    ViewportPanel panel;
    EXPECT_EQ(panel.ContentWidth(), 0u);
    EXPECT_EQ(panel.ContentHeight(), 0u);
    EXPECT_FALSE(panel.MouseInside());

    auto result = panel.Draw(EditorTextureId{});
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(panel.ContentWidth(), 0u);
    EXPECT_EQ(panel.ContentHeight(), 0u);
    EXPECT_FALSE(panel.MouseInside());
}

TEST(ViewportPanel, PanelContextMissingTextureReturnsErrAndResetsContentState) {
    ImGuiContextGuard guard;
    ViewportPanel panel;
    EditorPanelContext ctx{.viewportTextureAvailable = false};

    auto result = panel.Draw(ctx);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
    EXPECT_EQ(panel.ContentWidth(), 0u);
    EXPECT_EQ(panel.ContentHeight(), 0u);
    EXPECT_FALSE(panel.MouseInside());
}

TEST(ViewportPanel, OverlayDrawPathSubmitsValidImGuiCursorRestoreItem) {
    ImGuiContextGuard guard;
    ViewportPanel panel;
    bool overlayDrawn = false;

    ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
    auto result = panel.Draw(EditorTextureId{1}, [&overlayDrawn]() {
        overlayDrawn = true;
        ImGui::TextUnformatted("FOV");
    });

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_TRUE(overlayDrawn);
    EXPECT_GT(panel.ContentWidth(), 0u);
    EXPECT_GT(panel.ContentHeight(), 0u);
}

} // namespace
