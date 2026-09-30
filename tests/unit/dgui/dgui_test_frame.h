#pragma once

#include "engine/ui/dgui/dgui_frame.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

namespace duct::ui_runtime::detail {

class FrameContractTestAccess final {
  public:
    [[nodiscard]] static constexpr auto MakeHost(std::uint64_t serial) noexcept -> HostFrameToken {
        return HostFrameToken{serial};
    }
};

} // namespace duct::ui_runtime::detail

namespace duct::dgui::test {

inline void AddLogicalTestFont(float sizePixels = 0.0F, const char* fontPath = nullptr) {
    ImFontConfig config{};
    config.SizePixels = sizePixels;
    const std::string key =
        ui_theme::FontHandleKey(ui_theme::FontHandle{.slot = 1, .generation = 1});
    const int written = std::snprintf(config.Name, sizeof(config.Name), "%s", key.c_str());
    const bool nameWritten =
        written >= 0 && static_cast<std::size_t>(written) < sizeof(config.Name);
    if (!nameWritten) {
        IM_ASSERT(nameWritten);
        std::fprintf(stderr, "Failed to write the logical DGUI test font name\n");
        std::abort();
    }
    if (fontPath == nullptr) {
        ImGui::GetIO().Fonts->AddFontDefault(&config);
    } else {
        if (sizePixels <= 0.0F) {
            IM_ASSERT(sizePixels > 0.0F);
            std::fprintf(stderr, "DGUI test font size must be positive\n");
            std::abort();
        }
        ImFont* font = ImGui::GetIO().Fonts->AddFontFromFileTTF(fontPath, sizePixels, &config);
        if (font == nullptr) {
            IM_ASSERT(font != nullptr);
            std::fprintf(stderr, "Failed to load the DGUI test font\n");
            std::abort();
        }
    }
}

class ImGuiContextGuard {
  public:
    explicit ImGuiContextGuard(float displayWidth = 360.0F, float displayHeight = 240.0F,
                               float fontSizePixels = 0.0F, const char* fontPath = nullptr,
                               const char* settingsFile = "imgui.ini") {
        IMGUI_CHECKVERSION();
        context_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(context_);
        ImGui::GetIO().IniFilename = settingsFile;
        AddLogicalTestFont(fontSizePixels, fontPath);
        unsigned char* pixels = nullptr;
        int fontWidth = 0;
        int fontHeight = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &fontWidth, &fontHeight);
        ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(1));
        ImGui::GetIO().DisplaySize = ImVec2{displayWidth, displayHeight};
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
};

struct DrawListPositionSnapshot {
    float x = 0.0F;
    float y = 0.0F;
};

struct DrawListQuadSnapshot {
    DrawListPositionSnapshot topLeft{};
    DrawListPositionSnapshot topRight{};
    DrawListPositionSnapshot bottomRight{};
    DrawListPositionSnapshot bottomLeft{};
    std::uint8_t topLeftAlpha = 0;
    std::uint8_t topRightAlpha = 0;
    std::uint8_t bottomRightAlpha = 0;
    std::uint8_t bottomLeftAlpha = 0;
};

[[nodiscard]] inline auto WindowDrawListContainsClipRect(const char* windowName, float minX,
                                                         float minY, float maxX, float maxY,
                                                         float tolerance = 0.01F) -> bool {
    if (windowName == nullptr || ImGui::GetCurrentContext() == nullptr) {
        return false;
    }
    const ImGuiWindow* window = ImGui::FindWindowByName(windowName);
    if (window == nullptr) {
        return false;
    }
    for (const ImDrawCmd& command : window->DrawList->CmdBuffer) {
        if (std::fabs(command.ClipRect.x - minX) <= tolerance &&
            std::fabs(command.ClipRect.y - minY) <= tolerance &&
            std::fabs(command.ClipRect.z - maxX) <= tolerance &&
            std::fabs(command.ClipRect.w - maxY) <= tolerance) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] inline auto WindowDrawListVertexCount(const char* windowName)
    -> std::optional<std::size_t> {
    if (windowName == nullptr || ImGui::GetCurrentContext() == nullptr) {
        return std::nullopt;
    }
    const ImGuiWindow* window = ImGui::FindWindowByName(windowName);
    if (window == nullptr || window->DrawList == nullptr) {
        return std::nullopt;
    }

    return static_cast<std::size_t>(window->DrawList->VtxBuffer.Size);
}

[[nodiscard]] inline auto WindowDrawListQuadAt(const char* windowName, std::size_t baseIndex)
    -> std::optional<DrawListQuadSnapshot> {
    const auto vertexCount = WindowDrawListVertexCount(windowName);
    if (!vertexCount.has_value() || baseIndex > *vertexCount || *vertexCount - baseIndex < 4U) {
        return std::nullopt;
    }

    const ImGuiWindow* window = ImGui::FindWindowByName(windowName);
    if (window == nullptr || window->DrawList == nullptr) {
        return std::nullopt;
    }

    const ImDrawVert* vertices = window->DrawList->VtxBuffer.Data + baseIndex;
    const auto alpha = [](ImU32 color) noexcept -> std::uint8_t {
        return static_cast<std::uint8_t>((color >> 24U) & 0xFFU);
    };
    return DrawListQuadSnapshot{
        .topLeft = {.x = vertices[0].pos.x, .y = vertices[0].pos.y},
        .topRight = {.x = vertices[1].pos.x, .y = vertices[1].pos.y},
        .bottomRight = {.x = vertices[2].pos.x, .y = vertices[2].pos.y},
        .bottomLeft = {.x = vertices[3].pos.x, .y = vertices[3].pos.y},
        .topLeftAlpha = alpha(vertices[0].col),
        .topRightAlpha = alpha(vertices[1].col),
        .bottomRightAlpha = alpha(vertices[2].col),
        .bottomLeftAlpha = alpha(vertices[3].col),
    };
}

[[nodiscard]] inline auto BeginFrame(Runtime& runtime, const ui_runtime::UiDrawContext& ui)
    -> Result<Frame> {
    static std::atomic<std::uint64_t> nextSerial{1};
    return runtime.BeginFrame(ui_runtime::detail::FrameContractTestAccess::MakeHost(
                                  nextSerial.fetch_add(1, std::memory_order_relaxed)),
                              ui);
}

inline void QueueMousePosition(float x, float y) {
    ImGui::GetIO().AddMousePosEvent(x, y);
}

inline void QueuePrimaryMouseButton(bool down) {
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, down);
}

inline void BeginNativeFrame() {
    ImGui::NewFrame();
}

inline void EndNativeFrame() {
    ImGui::Render();
}

[[nodiscard]] inline auto FirstContentLineRect(std::string_view nativeWindowTitle)
    -> std::optional<Rect> {
    const std::string title{nativeWindowTitle};
    const ImGuiWindow* window = ImGui::FindWindowByName(title.c_str());
    if (window == nullptr) {
        return std::nullopt;
    }
    return Rect{
        .min = Vec2{.x = window->DC.CursorStartPos.x, .y = window->DC.CursorStartPos.y},
        .max =
            Vec2{.x = window->WorkRect.Max.x, .y = window->DC.CursorStartPos.y + GImGui->FontSize},
    };
}

} // namespace duct::dgui::test
