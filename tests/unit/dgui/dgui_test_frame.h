#pragma once

#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_frame.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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
    explicit ImGuiWindowScope(const char* title, float width = 320.0F, float height = 180.0F,
                              ImGuiWindowFlags flags = ImGuiWindowFlags_None) {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
        ImGui::SetNextWindowSize(ImVec2{width, height});
        ImGui::Begin(title, nullptr, flags);
    }

    ~ImGuiWindowScope() {
        ImGui::End();
        ImGui::Render();
    }

    ImGuiWindowScope(const ImGuiWindowScope&) = delete;
    auto operator=(const ImGuiWindowScope&) -> ImGuiWindowScope& = delete;
};

struct LabelDrawCommandRecord {
    std::uint32_t textColor = 0;
    std::uint32_t followingIconColor = 0;
    std::vector<std::uint32_t> precedingColors{};
    std::array<float, 4> clipRect{};
    std::array<float, 4> bounds{};
};

// Identify clipped text commands by glyph UVs at the requested font size, not screen pixels.
// The adjacent command records retain the trigger chrome and following icon colors.
inline auto RecordWindowLabelDrawCommands(std::string_view label, float fontSize,
                                          const char* windowName = nullptr)
    -> std::vector<LabelDrawCommandRecord> {
    std::vector<LabelDrawCommandRecord> records;
    const auto* window =
        windowName == nullptr ? ImGui::GetCurrentWindow() : ImGui::FindWindowByName(windowName);
    if (window == nullptr)
        return records;
    const auto& list = *window->DrawList;
    // Canvas text uses the guard's logical font. A static atlas uses its preloaded size while
    // locked during drawing; asking for another size after Render would bake different UVs.
    const auto key = ui_theme::FontHandleKey({.slot = 1, .generation = 1});
    const auto& fonts = ImGui::GetIO().Fonts->Fonts;
    ImFont* logicalFont = nullptr;
    for (auto* candidate : fonts) {
        if (key == candidate->GetDebugName()) {
            logicalFont = candidate;
            break;
        }
    }
    if (logicalFont == nullptr)
        return records;
    auto* font = logicalFont->GetFontBaked(
        ImGui::GetIO().Fonts->RendererHasTextures ? fontSize : logicalFont->LegacySize);
    std::vector<ImWchar> characters;
    for (const char* at = label.data(); at < label.data() + label.size();) {
        unsigned int codepoint = 0;
        at += ImTextCharFromUtf8(&codepoint, at, label.data() + label.size());
        characters.push_back(static_cast<ImWchar>(codepoint));
    }
    unsigned int glyphCount = 0;
    for (const auto character : characters) {
        if (font->FindGlyph(character)->Visible)
            ++glyphCount;
    }
    for (int commandIndex = 1; commandIndex < list.CmdBuffer.Size; ++commandIndex) {
        const auto& command = list.CmdBuffer[commandIndex];
        if (command.ElemCount != glyphCount * 6U)
            continue;
        bool matches = true;
        unsigned int glyphIndex = 0;
        for (const auto character : characters) {
            const auto* glyph = font->FindGlyph(character);
            if (!glyph->Visible)
                continue;
            const auto index = command.IdxOffset + glyphIndex * 6U;
            const auto& first = list.VtxBuffer[command.VtxOffset + list.IdxBuffer[index]];
            const auto& third = list.VtxBuffer[command.VtxOffset + list.IdxBuffer[index + 2U]];
            if (first.uv.x != glyph->U0 || first.uv.y != glyph->V0 || third.uv.x != glyph->U1 ||
                third.uv.y != glyph->V1) {
                matches = false;
                break;
            }
            ++glyphIndex;
        }
        if (!matches)
            continue;
        const auto& before = list.CmdBuffer[commandIndex - 1];
        LabelDrawCommandRecord record{
            .textColor = list.VtxBuffer[command.VtxOffset + list.IdxBuffer[command.IdxOffset]].col,
            .clipRect = {command.ClipRect.x, command.ClipRect.y, command.ClipRect.z,
                         command.ClipRect.w},
        };
        const auto& firstVertex =
            list.VtxBuffer[command.VtxOffset + list.IdxBuffer[command.IdxOffset]];
        record.bounds = {firstVertex.pos.x, firstVertex.pos.y, firstVertex.pos.x,
                         firstVertex.pos.y};
        for (unsigned int index = command.IdxOffset; index < command.IdxOffset + command.ElemCount;
             ++index) {
            const auto& position = list.VtxBuffer[command.VtxOffset + list.IdxBuffer[index]].pos;
            record.bounds[0] = std::min(record.bounds[0], position.x);
            record.bounds[1] = std::min(record.bounds[1], position.y);
            record.bounds[2] = std::max(record.bounds[2], position.x);
            record.bounds[3] = std::max(record.bounds[3], position.y);
        }
        if (commandIndex + 1 < list.CmdBuffer.Size) {
            const auto& after = list.CmdBuffer[commandIndex + 1];
            if (after.ElemCount == 6U && after.GetTexID() != command.GetTexID()) {
                record.followingIconColor =
                    list.VtxBuffer[after.VtxOffset + list.IdxBuffer[after.IdxOffset]].col;
            }
        }
        for (unsigned int index = before.IdxOffset; index < before.IdxOffset + before.ElemCount;
             ++index) {
            record.precedingColors.push_back(
                list.VtxBuffer[before.VtxOffset + list.IdxBuffer[index]].col);
        }
        records.push_back(std::move(record));
    }
    return records;
}

// Borrow the native draw buffer until this window starts drawing its next frame.
inline auto WindowDrawListVertices(const char* windowName)
    -> std::optional<std::span<const ImDrawVert>> {
    const auto* window = ImGui::FindWindowByName(windowName);
    if (window == nullptr)
        return std::nullopt;
    const auto& vertices = window->DrawList->VtxBuffer;
    return std::span<const ImDrawVert>(vertices.Data, static_cast<std::size_t>(vertices.Size));
}

inline auto WindowDrawListColors(const char* windowName) -> std::vector<std::uint32_t> {
    std::vector<std::uint32_t> colors;
    const auto vertices = WindowDrawListVertices(windowName);
    if (!vertices)
        return colors;
    for (const auto& vertex : *vertices)
        colors.push_back(vertex.col);
    return colors;
}

inline auto HasOpenPopup() -> bool {
    return !GImGui->OpenPopupStack.empty();
}

inline auto OpenPopupWindowName() -> std::optional<std::string> {
    if (GImGui->OpenPopupStack.empty() || GImGui->OpenPopupStack.back().Window == nullptr)
        return std::nullopt;
    return GImGui->OpenPopupStack.back().Window->Name;
}

inline auto OpenPopupRect() -> std::optional<Rect> {
    if (GImGui->OpenPopupStack.empty() || GImGui->OpenPopupStack.back().Window == nullptr)
        return std::nullopt;
    const auto* window = GImGui->OpenPopupStack.back().Window;
    return Rect{{window->Pos.x, window->Pos.y},
                {window->Pos.x + window->Size.x, window->Pos.y + window->Size.y}};
}

inline auto FindWindowIconRect(const char* windowName, UvRect uv,
                               std::optional<Rect> bounds = std::nullopt) -> std::optional<Rect> {
    const auto* window = ImGui::FindWindowByName(windowName);
    if (window == nullptr)
        return std::nullopt;
    const auto& vertices = window->DrawList->VtxBuffer;
    for (int index = 0; index + 3 < vertices.Size; ++index) {
        const auto& first = vertices[index];
        const auto& last = vertices[index + 2];
        if (first.uv.x != uv.u0 || first.uv.y != uv.v0 || last.uv.x != uv.u1 || last.uv.y != uv.v1)
            continue;
        const Rect icon{{first.pos.x, first.pos.y}, {last.pos.x, last.pos.y}};
        if (!bounds || (icon.min.x >= bounds->min.x && icon.min.y >= bounds->min.y &&
                        icon.max.x <= bounds->max.x && icon.max.y <= bounds->max.y))
            return icon;
    }
    return std::nullopt;
}

inline auto FindWindowGlyphRect(const char* windowName, char character, float fontSize)
    -> std::optional<Rect> {
    auto* logicalFont = ImGui::GetIO().Fonts->Fonts[0];
    auto* font = logicalFont->GetFontBaked(
        ImGui::GetIO().Fonts->RendererHasTextures ? fontSize : logicalFont->LegacySize);
    const auto* glyph = font->FindGlyph(static_cast<ImWchar>(character));
    return FindWindowIconRect(windowName, {glyph->U0, glyph->V0, glyph->U1, glyph->V1});
}

inline auto InputBackgroundColors() -> std::array<std::uint32_t, 3> {
    return {ImGui::GetColorU32(ImGuiCol_FrameBg), ImGui::GetColorU32(ImGuiCol_FrameBgHovered),
            ImGui::GetColorU32(ImGuiCol_FrameBgActive)};
}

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

[[nodiscard]] inline auto ForegroundDrawListVertexCount() -> std::size_t {
    return static_cast<std::size_t>(
        ImGui::GetForegroundDrawList(ImGui::GetMainViewport())->VtxBuffer.Size);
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

inline void SetFrameDelta(float seconds) {
    ImGui::GetIO().DeltaTime = seconds;
}

inline void QueueMouseButton(ImGuiMouseButton button, bool down) {
    ImGui::GetIO().AddMouseButtonEvent(button, down);
}

inline void QueuePrimaryMouseButton(bool down) {
    QueueMouseButton(ImGuiMouseButton_Left, down);
}

inline void QueueFocus(bool focused) {
    ImGui::GetIO().AddFocusEvent(focused);
}

inline void EnableKeyboardNavigation() {
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
}

inline void QueueMouseWheel(float vertical) {
    ImGui::GetIO().AddMouseWheelEvent(0, vertical);
}

inline void QueueKey(ImGuiKey key, bool down) {
    ImGui::GetIO().AddKeyEvent(key, down);
}

inline void QueueText(std::string_view text) {
    const std::string terminated{text};
    ImGui::GetIO().AddInputCharactersUTF8(terminated.c_str());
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
