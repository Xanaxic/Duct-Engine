#include "imgui_viewport_callbacks_internal.h"

#include "imgui_platform_backend_state.h"

namespace duct::imgui_backend::detail {
namespace {

[[nodiscard]] auto CurrentOwner() noexcept -> ImGuiViewportCallbackOwner* {
    ImGuiIO& io = ImGui::GetIO();
    auto* shared = static_cast<ImGuiPlatformBackendUserData*>(io.BackendPlatformUserData);
    return shared != nullptr ? static_cast<ImGuiViewportCallbackOwner*>(shared->viewportOwner)
                             : nullptr;
}

void PlatformCreateWindow(ImGuiViewport* viewport) {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        owner->OnPlatformCreateWindow(viewport);
    }
}

void PlatformDestroyWindow(ImGuiViewport* viewport) {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        owner->OnPlatformDestroyWindow(viewport);
    }
}

void PlatformShowWindow(ImGuiViewport* viewport) {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        owner->OnPlatformShowWindow(viewport);
    }
}

void PlatformSetWindowPosition(ImGuiViewport* viewport, ImVec2 position) {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        owner->OnPlatformSetWindowPosition(viewport, position);
    }
}

[[nodiscard]] auto PlatformGetWindowPosition(ImGuiViewport* viewport) -> ImVec2 {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        return owner->OnPlatformGetWindowPosition(viewport);
    }
    return {};
}

void PlatformSetWindowSize(ImGuiViewport* viewport, ImVec2 size) {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        owner->OnPlatformSetWindowSize(viewport, size);
    }
}

[[nodiscard]] auto PlatformGetWindowSize(ImGuiViewport* viewport) -> ImVec2 {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        return owner->OnPlatformGetWindowSize(viewport);
    }
    return {};
}

[[nodiscard]] auto PlatformGetFramebufferScale(ImGuiViewport* viewport) -> ImVec2 {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        return owner->OnPlatformGetFramebufferScale(viewport);
    }
    return ImVec2(1.0F, 1.0F);
}

void PlatformSetWindowFocus(ImGuiViewport* viewport) {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        owner->OnPlatformSetWindowFocus(viewport);
    }
}

[[nodiscard]] bool PlatformGetWindowFocus(ImGuiViewport* viewport) {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        return owner->OnPlatformGetWindowFocus(viewport);
    }
    return false;
}

[[nodiscard]] bool PlatformGetWindowMinimized(ImGuiViewport* viewport) {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        return owner->OnPlatformGetWindowMinimized(viewport);
    }
    return false;
}

void PlatformSetWindowTitle(ImGuiViewport* viewport, const char* title) {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        owner->OnPlatformSetWindowTitle(viewport, title);
    }
}

void PlatformSetWindowAlpha(ImGuiViewport* viewport, float alpha) {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        owner->OnPlatformSetWindowAlpha(viewport, alpha);
    }
}

void PlatformUpdateWindow(ImGuiViewport* viewport) {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        owner->OnPlatformUpdateWindow(viewport);
    }
}

[[nodiscard]] float PlatformGetWindowDpiScale(ImGuiViewport* viewport) {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        return owner->OnPlatformGetWindowDpiScale(viewport);
    }
    return 1.0F;
}

void RendererCreateWindow(ImGuiViewport* viewport) {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        owner->OnRendererCreateWindow(viewport);
    }
}

void RendererDestroyWindow(ImGuiViewport* viewport) {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        owner->OnRendererDestroyWindow(viewport);
    }
}

void RendererSetWindowSize(ImGuiViewport* viewport, ImVec2 size) {
    if (auto* owner = CurrentOwner(); owner != nullptr) {
        owner->OnRendererSetWindowSize(viewport, size);
    }
}

} // namespace

void InstallImGuiViewportCallbacks() noexcept {
    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    platformIo.Platform_CreateWindow = &PlatformCreateWindow;
    platformIo.Platform_DestroyWindow = &PlatformDestroyWindow;
    platformIo.Platform_ShowWindow = &PlatformShowWindow;
    platformIo.Platform_SetWindowPos = &PlatformSetWindowPosition;
    platformIo.Platform_GetWindowPos = &PlatformGetWindowPosition;
    platformIo.Platform_SetWindowSize = &PlatformSetWindowSize;
    platformIo.Platform_GetWindowSize = &PlatformGetWindowSize;
    platformIo.Platform_GetWindowFramebufferScale = &PlatformGetFramebufferScale;
    platformIo.Platform_SetWindowFocus = &PlatformSetWindowFocus;
    platformIo.Platform_GetWindowFocus = &PlatformGetWindowFocus;
    platformIo.Platform_GetWindowMinimized = &PlatformGetWindowMinimized;
    platformIo.Platform_SetWindowTitle = &PlatformSetWindowTitle;
    platformIo.Platform_SetWindowAlpha = &PlatformSetWindowAlpha;
    platformIo.Platform_UpdateWindow = &PlatformUpdateWindow;
    platformIo.Platform_GetWindowDpiScale = &PlatformGetWindowDpiScale;
    platformIo.Renderer_CreateWindow = &RendererCreateWindow;
    platformIo.Renderer_DestroyWindow = &RendererDestroyWindow;
    platformIo.Renderer_SetWindowSize = &RendererSetWindowSize;
}

void ClearImGuiViewportCallbacks() noexcept {
    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    platformIo.ClearRendererHandlers();
    platformIo.ClearPlatformHandlers();
}

} // namespace duct::imgui_backend::detail
