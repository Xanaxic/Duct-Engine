#include "engine/ui/imgui_backend/imgui_platform_backend_state.h"
#include "engine/ui/imgui_backend/imgui_viewport_callbacks_internal.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>

namespace {

class ScopedImGuiContext final {
  public:
    ScopedImGuiContext() : context_(ImGui::CreateContext()) { ImGui::SetCurrentContext(context_); }
    ~ScopedImGuiContext() { ImGui::DestroyContext(context_); }

    ScopedImGuiContext(const ScopedImGuiContext&) = delete;
    auto operator=(const ScopedImGuiContext&) -> ScopedImGuiContext& = delete;

  private:
    ImGuiContext* context_ = nullptr;
};

class RecordingCallbackOwner final
    : public duct::imgui_backend::detail::ImGuiViewportCallbackOwner {
  public:
    void OnPlatformCreateWindow(ImGuiViewport* viewport) override {
        lastViewport = viewport;
        ++platformCreateCalls;
    }
    void OnPlatformDestroyWindow(ImGuiViewport* viewport) override {
        lastViewport = viewport;
        ++platformDestroyCalls;
    }
    void OnPlatformShowWindow(ImGuiViewport* viewport) override {
        lastViewport = viewport;
        ++platformShowCalls;
    }
    void OnPlatformSetWindowPosition(ImGuiViewport* viewport, ImVec2 position) override {
        lastViewport = viewport;
        lastPosition = position;
        ++platformSetPositionCalls;
    }
    [[nodiscard]] auto OnPlatformGetWindowPosition(ImGuiViewport* viewport) -> ImVec2 override {
        lastViewport = viewport;
        ++platformGetPositionCalls;
        return ImVec2(11.0F, 12.0F);
    }
    void OnPlatformSetWindowSize(ImGuiViewport* viewport, ImVec2 size) override {
        lastViewport = viewport;
        lastSize = size;
        ++platformSetSizeCalls;
    }
    [[nodiscard]] auto OnPlatformGetWindowSize(ImGuiViewport* viewport) -> ImVec2 override {
        lastViewport = viewport;
        ++platformGetSizeCalls;
        return ImVec2(21.0F, 22.0F);
    }
    [[nodiscard]] auto OnPlatformGetFramebufferScale(ImGuiViewport* viewport) -> ImVec2 override {
        lastViewport = viewport;
        ++platformGetFramebufferScaleCalls;
        return ImVec2(1.5F, 2.0F);
    }
    void OnPlatformSetWindowFocus(ImGuiViewport* viewport) override {
        lastViewport = viewport;
        ++platformSetFocusCalls;
    }
    [[nodiscard]] bool OnPlatformGetWindowFocus(ImGuiViewport* viewport) override {
        lastViewport = viewport;
        ++platformGetFocusCalls;
        return true;
    }
    [[nodiscard]] bool OnPlatformGetWindowMinimized(ImGuiViewport* viewport) override {
        lastViewport = viewport;
        ++platformGetMinimizedCalls;
        return true;
    }
    void OnPlatformSetWindowTitle(ImGuiViewport* viewport, const char* title) override {
        lastViewport = viewport;
        lastTitle = title != nullptr ? title : "";
        ++platformSetTitleCalls;
    }
    void OnPlatformSetWindowAlpha(ImGuiViewport* viewport, float alpha) override {
        lastViewport = viewport;
        lastAlpha = alpha;
        ++platformSetAlphaCalls;
    }
    void OnPlatformUpdateWindow(ImGuiViewport* viewport) override {
        lastViewport = viewport;
        ++platformUpdateCalls;
    }
    [[nodiscard]] float OnPlatformGetWindowDpiScale(ImGuiViewport* viewport) override {
        lastViewport = viewport;
        ++platformGetDpiScaleCalls;
        return 1.25F;
    }
    void OnRendererCreateWindow(ImGuiViewport* viewport) override {
        lastViewport = viewport;
        ++rendererCreateCalls;
    }
    void OnRendererDestroyWindow(ImGuiViewport* viewport) override {
        lastViewport = viewport;
        ++rendererDestroyCalls;
    }
    void OnRendererSetWindowSize(ImGuiViewport* viewport, ImVec2 size) override {
        lastViewport = viewport;
        lastSize = size;
        ++rendererSetSizeCalls;
    }

    ImGuiViewport* lastViewport = nullptr;
    ImVec2 lastPosition{};
    ImVec2 lastSize{};
    std::string lastTitle;
    float lastAlpha = 0.0F;
    std::uint32_t platformCreateCalls = 0;
    std::uint32_t platformDestroyCalls = 0;
    std::uint32_t platformShowCalls = 0;
    std::uint32_t platformSetPositionCalls = 0;
    std::uint32_t platformGetPositionCalls = 0;
    std::uint32_t platformSetSizeCalls = 0;
    std::uint32_t platformGetSizeCalls = 0;
    std::uint32_t platformGetFramebufferScaleCalls = 0;
    std::uint32_t platformSetFocusCalls = 0;
    std::uint32_t platformGetFocusCalls = 0;
    std::uint32_t platformGetMinimizedCalls = 0;
    std::uint32_t platformSetTitleCalls = 0;
    std::uint32_t platformSetAlphaCalls = 0;
    std::uint32_t platformUpdateCalls = 0;
    std::uint32_t platformGetDpiScaleCalls = 0;
    std::uint32_t rendererCreateCalls = 0;
    std::uint32_t rendererDestroyCalls = 0;
    std::uint32_t rendererSetSizeCalls = 0;
};

TEST(ImGuiViewportCallbacks, InstalledCallbacksForwardOnlyToCurrentOwner) {
    ScopedImGuiContext context;
    RecordingCallbackOwner owner;
    duct::imgui_backend::detail::ImGuiPlatformBackendUserData shared;
    shared.viewportOwner =
        static_cast<duct::imgui_backend::detail::ImGuiViewportCallbackOwner*>(&owner);
    ImGui::GetIO().BackendPlatformUserData = &shared;
    duct::imgui_backend::detail::InstallImGuiViewportCallbacks();

    ImGuiViewport viewport;
    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    platformIo.Platform_CreateWindow(&viewport);
    platformIo.Platform_DestroyWindow(&viewport);
    platformIo.Platform_ShowWindow(&viewport);
    platformIo.Platform_SetWindowPos(&viewport, ImVec2(31.0F, 32.0F));
    const ImVec2 position = platformIo.Platform_GetWindowPos(&viewport);
    platformIo.Platform_SetWindowSize(&viewport, ImVec2(41.0F, 42.0F));
    const ImVec2 size = platformIo.Platform_GetWindowSize(&viewport);
    const ImVec2 framebufferScale = platformIo.Platform_GetWindowFramebufferScale(&viewport);
    platformIo.Platform_SetWindowFocus(&viewport);
    const bool focused = platformIo.Platform_GetWindowFocus(&viewport);
    const bool minimized = platformIo.Platform_GetWindowMinimized(&viewport);
    platformIo.Platform_SetWindowTitle(&viewport, "adapter title");
    platformIo.Platform_SetWindowAlpha(&viewport, 0.75F);
    platformIo.Platform_UpdateWindow(&viewport);
    const float dpiScale = platformIo.Platform_GetWindowDpiScale(&viewport);
    platformIo.Renderer_CreateWindow(&viewport);
    platformIo.Renderer_DestroyWindow(&viewport);
    platformIo.Renderer_SetWindowSize(&viewport, ImVec2(51.0F, 52.0F));

    EXPECT_EQ(owner.lastViewport, &viewport);
    EXPECT_EQ(owner.platformCreateCalls, 1U);
    EXPECT_EQ(owner.platformDestroyCalls, 1U);
    EXPECT_EQ(owner.platformShowCalls, 1U);
    EXPECT_EQ(owner.platformSetPositionCalls, 1U);
    EXPECT_EQ(owner.platformGetPositionCalls, 1U);
    EXPECT_EQ(owner.platformSetSizeCalls, 1U);
    EXPECT_EQ(owner.platformGetSizeCalls, 1U);
    EXPECT_EQ(owner.platformGetFramebufferScaleCalls, 1U);
    EXPECT_EQ(owner.platformSetFocusCalls, 1U);
    EXPECT_EQ(owner.platformGetFocusCalls, 1U);
    EXPECT_EQ(owner.platformGetMinimizedCalls, 1U);
    EXPECT_EQ(owner.platformSetTitleCalls, 1U);
    EXPECT_EQ(owner.platformSetAlphaCalls, 1U);
    EXPECT_EQ(owner.platformUpdateCalls, 1U);
    EXPECT_EQ(owner.platformGetDpiScaleCalls, 1U);
    EXPECT_EQ(owner.rendererCreateCalls, 1U);
    EXPECT_EQ(owner.rendererDestroyCalls, 1U);
    EXPECT_EQ(owner.rendererSetSizeCalls, 1U);
    EXPECT_FLOAT_EQ(owner.lastPosition.x, 31.0F);
    EXPECT_FLOAT_EQ(owner.lastPosition.y, 32.0F);
    EXPECT_FLOAT_EQ(owner.lastSize.x, 51.0F);
    EXPECT_FLOAT_EQ(owner.lastSize.y, 52.0F);
    EXPECT_FLOAT_EQ(position.x, 11.0F);
    EXPECT_FLOAT_EQ(position.y, 12.0F);
    EXPECT_FLOAT_EQ(size.x, 21.0F);
    EXPECT_FLOAT_EQ(size.y, 22.0F);
    EXPECT_FLOAT_EQ(framebufferScale.x, 1.5F);
    EXPECT_FLOAT_EQ(framebufferScale.y, 2.0F);
    EXPECT_TRUE(focused);
    EXPECT_TRUE(minimized);
    EXPECT_EQ(owner.lastTitle, "adapter title");
    EXPECT_FLOAT_EQ(owner.lastAlpha, 0.75F);
    EXPECT_FLOAT_EQ(dpiScale, 1.25F);

    duct::imgui_backend::detail::ClearImGuiViewportCallbacks();
    EXPECT_EQ(platformIo.Platform_CreateWindow, nullptr);
    EXPECT_EQ(platformIo.Platform_GetWindowPos, nullptr);
    EXPECT_EQ(platformIo.Renderer_CreateWindow, nullptr);
    ImGui::GetIO().BackendPlatformUserData = nullptr;
}

TEST(ImGuiViewportCallbacks, MissingOwnerUsesOnlyDocumentedNativeFallbacks) {
    ScopedImGuiContext context;
    duct::imgui_backend::detail::ImGuiPlatformBackendUserData shared;
    ImGui::GetIO().BackendPlatformUserData = &shared;
    duct::imgui_backend::detail::InstallImGuiViewportCallbacks();

    ImGuiViewport viewport;
    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    platformIo.Platform_CreateWindow(&viewport);
    const ImVec2 position = platformIo.Platform_GetWindowPos(&viewport);
    const ImVec2 size = platformIo.Platform_GetWindowSize(&viewport);
    const ImVec2 framebufferScale = platformIo.Platform_GetWindowFramebufferScale(&viewport);
    EXPECT_FLOAT_EQ(position.x, 0.0F);
    EXPECT_FLOAT_EQ(position.y, 0.0F);
    EXPECT_FLOAT_EQ(size.x, 0.0F);
    EXPECT_FLOAT_EQ(size.y, 0.0F);
    EXPECT_FLOAT_EQ(framebufferScale.x, 1.0F);
    EXPECT_FLOAT_EQ(framebufferScale.y, 1.0F);
    EXPECT_FALSE(platformIo.Platform_GetWindowFocus(&viewport));
    EXPECT_FALSE(platformIo.Platform_GetWindowMinimized(&viewport));
    EXPECT_FLOAT_EQ(platformIo.Platform_GetWindowDpiScale(&viewport), 1.0F);

    duct::imgui_backend::detail::ClearImGuiViewportCallbacks();
    ImGui::GetIO().BackendPlatformUserData = nullptr;
}

} // namespace
