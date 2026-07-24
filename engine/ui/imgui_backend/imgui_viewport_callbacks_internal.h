#pragma once

#include <imgui.h>

namespace duct::imgui_backend::detail {

class ImGuiViewportCallbackOwner {
  public:
    virtual ~ImGuiViewportCallbackOwner() = default;

    virtual void OnPlatformCreateWindow(ImGuiViewport* viewport) = 0;
    virtual void OnPlatformDestroyWindow(ImGuiViewport* viewport) = 0;
    virtual void OnPlatformShowWindow(ImGuiViewport* viewport) = 0;
    virtual void OnPlatformSetWindowPosition(ImGuiViewport* viewport, ImVec2 position) = 0;
    [[nodiscard]] virtual auto OnPlatformGetWindowPosition(ImGuiViewport* viewport) -> ImVec2 = 0;
    virtual void OnPlatformSetWindowSize(ImGuiViewport* viewport, ImVec2 size) = 0;
    [[nodiscard]] virtual auto OnPlatformGetWindowSize(ImGuiViewport* viewport) -> ImVec2 = 0;
    [[nodiscard]] virtual auto OnPlatformGetFramebufferScale(ImGuiViewport* viewport) -> ImVec2 = 0;
    virtual void OnPlatformSetWindowFocus(ImGuiViewport* viewport) = 0;
    [[nodiscard]] virtual bool OnPlatformGetWindowFocus(ImGuiViewport* viewport) = 0;
    [[nodiscard]] virtual bool OnPlatformGetWindowMinimized(ImGuiViewport* viewport) = 0;
    virtual void OnPlatformSetWindowTitle(ImGuiViewport* viewport, const char* title) = 0;
    virtual void OnPlatformSetWindowAlpha(ImGuiViewport* viewport, float alpha) = 0;
    virtual void OnPlatformUpdateWindow(ImGuiViewport* viewport) = 0;
    [[nodiscard]] virtual float OnPlatformGetWindowDpiScale(ImGuiViewport* viewport) = 0;
    virtual void OnRendererCreateWindow(ImGuiViewport* viewport) = 0;
    virtual void OnRendererDestroyWindow(ImGuiViewport* viewport) = 0;
    virtual void OnRendererSetWindowSize(ImGuiViewport* viewport, ImVec2 size) = 0;
};

void InstallImGuiViewportCallbacks() noexcept;
void ClearImGuiViewportCallbacks() noexcept;

} // namespace duct::imgui_backend::detail
