#include "engine/ui/dgui/dgui_frame_stats.h"

#include <gtest/gtest.h>
#include <imgui.h>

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
        ImGui::GetIO().DisplaySize = ImVec2{320.0F, 240.0F};
    }

    ~ImGuiContextGuard() {
        if (ctx_ != nullptr) {
            ImGui::DestroyContext(ctx_);
        }
    }

    ImGuiContextGuard(const ImGuiContextGuard&) = delete;
    auto operator=(const ImGuiContextGuard&) -> ImGuiContextGuard& = delete;

  private:
    ImGuiContext* ctx_ = nullptr;
};

} // namespace

TEST(DguiFrameStats, WithoutCurrentContextReturnsErr) {
    ImGui::SetCurrentContext(nullptr);

    auto stats = duct::dgui::CollectDguiFrameStats();

    ASSERT_TRUE(stats.IsErr());
    EXPECT_EQ(stats.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DguiFrameStats, WithoutRenderedDrawDataReturnsErr) {
    ImGuiContextGuard guard;

    auto stats = duct::dgui::CollectDguiFrameStats();

    ASSERT_TRUE(stats.IsErr());
    EXPECT_EQ(stats.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DguiFrameStats, RenderedFrameReturnsCounts) {
    ImGuiContextGuard guard;
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{120.0F, 80.0F});
    ImGui::Begin("DGUI stats");
    ImGui::TextUnformatted("hello");
    ImGui::End();
    ImGui::Render();

    auto stats = duct::dgui::CollectDguiFrameStats();

    ASSERT_TRUE(stats.IsOk()) << stats.GetError().Message();
    EXPECT_GE(stats.Unwrap().cmdLists, 0);
    EXPECT_GE(stats.Unwrap().drawCommands, 0);
    EXPECT_GE(stats.Unwrap().totalVertices, 0);
    EXPECT_GE(stats.Unwrap().totalIndices, 0);
    EXPECT_GE(stats.Unwrap().textureSwitches, 0);
    EXPECT_EQ(stats.Unwrap().offscreenPasses, 0);
}
