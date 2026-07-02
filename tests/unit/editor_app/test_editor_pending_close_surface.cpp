#include "editor-app/app/workbench/document/editor_pending_close_surface.h"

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
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(1));
        ImGui::GetIO().DisplaySize = ImVec2(1280.0F, 720.0F);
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

} // namespace

TEST(EditorPendingCloseSurface, NoPendingStateDoesNotDrawSurface) {
    ImGuiContextGuard guard;

    auto result =
        duct::editor::DrawEditorPendingCloseSurface(duct::editor::EditorPendingCloseSurfaceDesc{});

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_FALSE(result.Unwrap().visible);
}

TEST(EditorPendingCloseSurface, PendingCloseStateDrawsSurfaceWithoutImmediateAction) {
    ImGuiContextGuard guard;
    duct::editor::EditorPendingCloseState state{
        .source = duct::editor::EditorCloseRequestSource::PlatformClose,
        .requestedAtFrame = 17,
        .errorMessage = "Save failed",
    };

    auto result = duct::editor::DrawEditorPendingCloseSurface(
        duct::editor::EditorPendingCloseSurfaceDesc{.pendingClose = &state});

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_TRUE(result.Unwrap().visible);
    EXPECT_FALSE(result.Unwrap().action.has_value());
}
