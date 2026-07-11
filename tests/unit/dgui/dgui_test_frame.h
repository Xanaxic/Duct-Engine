#pragma once

#include "engine/ui/dgui/dgui_frame.h"

#include <imgui.h>

#include <atomic>

namespace duct::ui_runtime::detail {

class UiFrameContractTestAccess final {
  public:
    [[nodiscard]] static constexpr auto MakeHost(std::uint64_t serial) noexcept
        -> UiHostFrameToken {
        return UiHostFrameToken{serial};
    }
};

} // namespace duct::ui_runtime::detail

namespace duct::dgui::test {

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        context_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(context_);
        ImGui::GetIO().Fonts->AddFontDefault();
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(1));
        ImGui::GetIO().DisplaySize = ImVec2{360.0F, 240.0F};
    }

    ~ImGuiContextGuard() {
        if (context_ != nullptr) {
            ImGui::DestroyContext(context_);
        }
    }

    ImGuiContextGuard(const ImGuiContextGuard&) = delete;
    auto operator=(const ImGuiContextGuard&) -> ImGuiContextGuard& = delete;

  private:
    ImGuiContext* context_ = nullptr;
};

class ImGuiWindowScope {
  public:
    explicit ImGuiWindowScope(const char* title, float width = 320.0F, float height = 180.0F) {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
        ImGui::SetNextWindowSize(ImVec2{width, height});
        ImGui::Begin(title);
    }

    ~ImGuiWindowScope() {
        ImGui::End();
        ImGui::Render();
    }

    ImGuiWindowScope(const ImGuiWindowScope&) = delete;
    auto operator=(const ImGuiWindowScope&) -> ImGuiWindowScope& = delete;

  private:
    int sentinel_ = 0;
};

[[nodiscard]] inline auto BeginFrame(DguiRuntime& runtime,
                                     const ui_runtime::UiDrawContext& ui)
    -> Result<DguiFrame> {
    static std::atomic<std::uint64_t> nextSerial{1};
    return runtime.BeginFrame(
        ui_runtime::detail::UiFrameContractTestAccess::MakeHost(
            nextSerial.fetch_add(1, std::memory_order_relaxed)),
        ui);
}

} // namespace duct::dgui::test
