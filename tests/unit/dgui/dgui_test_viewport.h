#pragma once

#include <imgui.h>

namespace duct::dgui::test {

// Native viewport routing with in-memory platform callbacks; no OS windows are created.
class PlatformViewportFixture {
  public:
    PlatformViewportFixture() {
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
        io.BackendFlags |=
            ImGuiBackendFlags_PlatformHasViewports | ImGuiBackendFlags_RendererHasViewports;

        ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
        platform.Platform_CreateWindow = [](ImGuiViewport* viewport) {
            viewport->PlatformHandle = viewport;
        };
        platform.Platform_DestroyWindow = [](ImGuiViewport* viewport) {
            viewport->PlatformHandle = nullptr;
        };
        platform.Platform_ShowWindow = [](ImGuiViewport*) {};
        platform.Platform_SetWindowTitle = [](ImGuiViewport*, const char*) {};
        platform.Platform_SetWindowFocus = [](ImGuiViewport*) {};
        platform.Platform_GetWindowFocus = [](ImGuiViewport*) { return false; };
        platform.Platform_GetWindowMinimized = [](ImGuiViewport*) { return false; };
        platform.Platform_GetWindowPos = [](ImGuiViewport* viewport) { return viewport->Pos; };
        platform.Platform_SetWindowPos = [](ImGuiViewport* viewport, ImVec2 position) {
            viewport->Pos = position;
        };
        platform.Platform_GetWindowSize = [](ImGuiViewport* viewport) { return viewport->Size; };
        platform.Platform_SetWindowSize = [](ImGuiViewport* viewport, ImVec2 size) {
            viewport->Size = size;
        };
        ImGuiPlatformMonitor monitor;
        monitor.MainPos = {0.0F, 0.0F};
        monitor.MainSize = {3840.0F, 2160.0F};
        monitor.WorkPos = {0.0F, 0.0F};
        monitor.WorkSize = {3840.0F, 2160.0F};
        monitor.DpiScale = 1.0F;
        platform.Monitors.push_back(monitor);
        ImGui::GetMainViewport()->PlatformHandle = ImGui::GetMainViewport();
    }

    ~PlatformViewportFixture() { ImGui::DestroyPlatformWindows(); }
};

} // namespace duct::dgui::test
