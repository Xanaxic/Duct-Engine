#include "editor_ui_preview_workspace.h"

#include "editor_ui_preview_asset_browser.h"
#include "editor_ui_preview_divider.h"
#include "editor_ui_preview_layout.h"
#include "editor_ui_preview_session.h"
#include "editor_ui_preview_typography.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

[[nodiscard]] auto Srgb(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                        std::uint8_t alpha = 255) noexcept -> ImU32 {
    return dgui::PackColor(
        ui_theme::MakeLinearColorFromSrgb8(red, green, blue, static_cast<float>(alpha) / 255.0F));
}

[[nodiscard]] auto WithAlpha(ImU32 color, std::uint8_t alpha) noexcept -> ImU32 {
    return (color & 0x00FFFFFFU) | (static_cast<ImU32>(alpha) << 24U);
}

struct WorkspacePalette {
    ImU32 chrome = 0;
    ImU32 canvas = 0;
    ImU32 browser = 0;
    ImU32 panel = 0;
    ImU32 contextToolbar = 0;
    ImU32 toolbar = 0;
    ImU32 raised = 0;
    ImU32 raisedHover = 0;
    ImU32 control = 0;
    ImU32 controlHover = 0;
    ImU32 inset = 0;
    ImU32 thumbnail = 0;
    ImU32 popup = 0;
    ImU32 border = 0;
    ImU32 borderStrong = 0;
    ImU32 divider = 0;
    ImU32 text = 0;
    ImU32 textSecondary = 0;
    ImU32 textMuted = 0;
    ImU32 textOnAccent = 0;
    ImU32 accent = 0;
    ImU32 accentHigh = 0;
    ImU32 accentBorder = 0;
    ImU32 surfaceActive = 0;
    ImU32 surfaceSelected = 0;
    ImU32 shadow = 0;
    ImU32 success = 0;
    ImU32 warning = 0;
    ImU32 error = 0;
};

[[nodiscard]] auto ResolveWorkspacePalette(const dgui::DguiFrame& frame)
    -> Result<WorkspacePalette> {
    const auto* ui = frame.Context().Ui();
    if (ui == nullptr || ui->theme == nullptr) {
        return Result<WorkspacePalette>::Err(ErrorCode::InvalidData,
                                             "Editor workspace preview requires theme tokens",
                                             ErrorSubsystem::Editor);
    }

    WorkspacePalette palette{};
    auto assign = [&](ImU32& target, ui_theme::UiColorRole role) -> Result<void> {
        auto color = ui_theme::TryColor(*ui->theme, role);
        if (color.IsErr()) {
            return Result<void>::Err(std::move(color).TakeError());
        }
        target = dgui::PackColor(color.Unwrap());
        return Result<void>::Ok();
    };
    std::array colorResults = {
        assign(palette.chrome, ui_theme::UiColorRole::SurfaceChrome),
        assign(palette.canvas, ui_theme::UiColorRole::SurfaceCanvas),
        assign(palette.browser, ui_theme::UiColorRole::SurfacePreview),
        assign(palette.panel, ui_theme::UiColorRole::SurfacePanel),
        assign(palette.contextToolbar, ui_theme::UiColorRole::SurfaceMetadata),
        assign(palette.toolbar, ui_theme::UiColorRole::SurfaceToolbar),
        assign(palette.raised, ui_theme::UiColorRole::SurfaceRaised),
        assign(palette.raisedHover, ui_theme::UiColorRole::SurfaceRaisedHover),
        assign(palette.control, ui_theme::UiColorRole::SurfaceControl),
        assign(palette.controlHover, ui_theme::UiColorRole::SurfaceControlHover),
        assign(palette.inset, ui_theme::UiColorRole::SurfaceInset),
        assign(palette.thumbnail, ui_theme::UiColorRole::SurfaceThumbnail),
        assign(palette.popup, ui_theme::UiColorRole::SurfacePopup),
        assign(palette.border, ui_theme::UiColorRole::Border),
        assign(palette.borderStrong, ui_theme::UiColorRole::BorderStrong),
        assign(palette.divider, ui_theme::UiColorRole::Divider),
        assign(palette.text, ui_theme::UiColorRole::TextPrimary),
        assign(palette.textSecondary, ui_theme::UiColorRole::TextSecondary),
        assign(palette.textMuted, ui_theme::UiColorRole::TextDisabled),
        assign(palette.textOnAccent, ui_theme::UiColorRole::TextOnAccent),
        assign(palette.accent, ui_theme::UiColorRole::Accent),
        assign(palette.accentHigh, ui_theme::UiColorRole::AccentHovered),
        assign(palette.accentBorder, ui_theme::UiColorRole::AccentActive),
        assign(palette.surfaceActive, ui_theme::UiColorRole::SurfaceActive),
        assign(palette.surfaceSelected, ui_theme::UiColorRole::SurfaceSelected),
        assign(palette.shadow, ui_theme::UiColorRole::NavigationShadow),
        assign(palette.success, ui_theme::UiColorRole::Success),
        assign(palette.warning, ui_theme::UiColorRole::Warning),
        assign(palette.error, ui_theme::UiColorRole::Error),
    };
    for (auto& result : colorResults) {
        if (result.IsErr()) {
            return Result<WorkspacePalette>::Err(std::move(result).TakeError());
        }
    }

    return Result<WorkspacePalette>::Ok(palette);
}

// Scene tool indices.  The context deck and toolbar branch on these, so they are
// named rather than written as bare literals: inserting a tool shifts every index
// after it, and silent renumbering is how a branch ends up driving the wrong tool.
enum class SceneTool : std::size_t {
    Select = 0,
    Move = 1,
    Rotate = 2,
    Scale = 3,
    Transform = 4,
    Pivot = 5,
    Create = 6,
};
constexpr std::size_t kSceneToolCount = kEditorUiPreviewSceneToolCount;

[[nodiscard]] constexpr auto Is(std::size_t tool, SceneTool which) noexcept -> bool {
    return tool == static_cast<std::size_t>(which);
}

enum class InspectorSection : std::size_t {
    Transform = 0,
    StaticMesh = 1,
    Materials = 2,
    Lighting = 3,
    Rendering = 4,
    Tags = 5,
    Count,
};
constexpr std::size_t kInspectorSectionCount = static_cast<std::size_t>(InspectorSection::Count);
static_assert(kInspectorSectionCount == kEditorUiPreviewInspectorSectionCount);

void ReplaceConsoleInput(ImGuiInputTextCallbackData& data, std::string_view value) {
    data.DeleteChars(0, data.BufTextLen);
    data.InsertChars(0, value.data(), value.data() + value.size());
}

int ConsoleInputCallback(ImGuiInputTextCallbackData* data) {
    if (data == nullptr || data->UserData == nullptr) {
        return 0;
    }
    auto& state = *static_cast<EditorUiPreviewWorkspaceState*>(data->UserData);
    if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
        constexpr std::array<std::string_view, 6> kCommands{
            "stat fps", "reload_shader duct_surface",   "help", "clear",
            "rhi.info", "asset.find PR_Duct_Module_01",
        };
        const std::string_view input{data->Buf, static_cast<std::size_t>(data->BufTextLen)};
        for (const auto command : kCommands) {
            if (input.empty() || command.starts_with(input)) {
                ReplaceConsoleInput(*data, command);
                break;
            }
        }
    } else if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory &&
               !state.consoleHistory.empty()) {
        if (data->EventKey == ImGuiKey_UpArrow) {
            if (state.consoleHistoryCursor < 0) {
                state.consoleHistoryCursor = static_cast<int>(state.consoleHistory.size()) - 1;
            } else if (state.consoleHistoryCursor > 0) {
                --state.consoleHistoryCursor;
            }
        } else if (data->EventKey == ImGuiKey_DownArrow) {
            if (state.consoleHistoryCursor >= 0 &&
                state.consoleHistoryCursor + 1 < static_cast<int>(state.consoleHistory.size())) {
                ++state.consoleHistoryCursor;
            } else {
                state.consoleHistoryCursor = -1;
            }
        }
        if (state.consoleHistoryCursor >= 0) {
            ReplaceConsoleInput(
                *data, state.consoleHistory[static_cast<std::size_t>(state.consoleHistoryCursor)]);
        } else {
            ReplaceConsoleInput(*data, "");
        }
    }
    return 0;
}

[[nodiscard]] auto ConsoleCommandResult(std::string_view command, std::string_view context)
    -> std::string {
    if (command == "stat fps") {
        return "FPS: 117.3";
    }
    if (command == "reload_shader duct_surface") {
        return "Shader compiled successfully in 183 ms";
    }
    if (command == "rhi.info") {
        return "Vulkan 1.3 · D3D12 compatible · 144 Hz presentation";
    }
    if (command == "asset.find PR_Duct_Module_01") {
        return "Located Content/Environment/TestChamber/PR_Duct_Module_01";
    }
    if (command == "help") {
        return "Commands: stat fps, reload_shader, rhi.info, asset.find, clear";
    }
    return std::string(context) + ": unknown command '" + std::string(command) + "' · type help";
}

void ExecuteConsoleCommand(EditorUiPreviewWorkspaceState& state) {
    std::string command = state.consoleCommand.data();
    const std::size_t first = command.find_first_not_of(" \t");
    if (first == std::string::npos) {
        state.consoleCommand.fill('\0');
        return;
    }
    const std::size_t last = command.find_last_not_of(" \t");
    command = command.substr(first, last - first + 1);
    if (state.consoleHistory.empty() || state.consoleHistory.back() != command) {
        state.consoleHistory.push_back(command);
    }
    state.consoleHistoryCursor = -1;
    if (command == "clear") {
        state.consoleTranscript.clear();
    } else {
        constexpr std::array<std::string_view, 3> kContexts{"Editor", "Game", "Script"};
        const std::string_view context =
            kContexts[std::min(state.consoleContext, kContexts.size() - 1)];
        state.consoleTranscript.push_back(EditorUiPreviewConsoleTranscriptEntry{
            std::string(context),
            command,
            ConsoleCommandResult(command, context),
        });
    }
    state.consoleCommand.fill('\0');
}

struct Interaction {
    bool hovered = false;
    bool pressed = false;
    bool clicked = false;
};

class PreviewDrawList {
  public:
    PreviewDrawList(ImDrawList& drawList, EditorUiPreviewCoordinateSpace coordinateSpace) noexcept
        : drawList_(drawList), coordinateSpace_(coordinateSpace) {}

    [[nodiscard]] auto ToOutput(ImVec2 point) const noexcept -> ImVec2 {
        const auto output =
            coordinateSpace_.ToOutput(EditorUiPreviewPoint{.x = point.x, .y = point.y});
        return {output.x, output.y};
    }

    [[nodiscard]] auto ToOutput(EditorUiPreviewPoint point) const noexcept -> EditorUiPreviewPoint {
        return coordinateSpace_.ToOutput(point);
    }

    [[nodiscard]] auto ToOutput(const EditorUiPreviewRect& rect) const noexcept
        -> EditorUiPreviewRect {
        return coordinateSpace_.ToOutput(rect);
    }

    [[nodiscard]] auto ToOutput(float value) const noexcept -> float {
        return coordinateSpace_.ToOutput(value);
    }

    void AddLine(const ImVec2& p1, const ImVec2& p2, ImU32 color, float thickness = 1.0F) {
        drawList_.AddLine(ToOutput(p1), ToOutput(p2), color, ToOutput(thickness));
    }

    void AddRect(const ImVec2& min, const ImVec2& max, ImU32 color, float rounding = 0.0F,
                 ImDrawFlags flags = 0, float thickness = 1.0F) {
        drawList_.AddRect(ToOutput(min), ToOutput(max), color, ToOutput(rounding),
                          ToOutput(thickness), flags);
    }

    void AddRectFilled(const ImVec2& min, const ImVec2& max, ImU32 color, float rounding = 0.0F,
                       ImDrawFlags flags = 0) {
        drawList_.AddRectFilled(ToOutput(min), ToOutput(max), color, ToOutput(rounding), flags);
    }

    void AddRectFilledMultiColor(const ImVec2& min, const ImVec2& max, ImU32 upperLeft,
                                 ImU32 upperRight, ImU32 lowerRight, ImU32 lowerLeft) {
        drawList_.AddRectFilledMultiColor(ToOutput(min), ToOutput(max), upperLeft, upperRight,
                                          lowerRight, lowerLeft);
    }

    void AddRecessedDivider(preview_detail::DividerOrientation orientation, float position,
                            float start, float end, ImU32 baseColor) {
        if (orientation == preview_detail::DividerOrientation::Vertical) {
            const ImVec2 outputStart = ToOutput(ImVec2{position, start});
            const ImVec2 outputEnd = ToOutput(ImVec2{position, end});
            for (const auto& band : preview_detail::BuildRecessedDivider(
                     orientation, outputStart.x, outputStart.y, outputEnd.y, baseColor)) {
                drawList_.AddRectFilled({band.minX, band.minY}, {band.maxX, band.maxY}, band.color);
            }
        } else {
            const ImVec2 outputStart = ToOutput(ImVec2{start, position});
            const ImVec2 outputEnd = ToOutput(ImVec2{end, position});
            for (const auto& band : preview_detail::BuildRecessedDivider(
                     orientation, outputStart.y, outputStart.x, outputEnd.x, baseColor)) {
                drawList_.AddRectFilled({band.minX, band.minY}, {band.maxX, band.maxY}, band.color);
            }
        }
    }

    void AddCircle(const ImVec2& center, float radius, ImU32 color, int segments = 0,
                   float thickness = 1.0F) {
        drawList_.AddCircle(ToOutput(center), ToOutput(radius), color, segments,
                            ToOutput(thickness));
    }

    void AddCircleFilled(const ImVec2& center, float radius, ImU32 color, int segments = 0) {
        drawList_.AddCircleFilled(ToOutput(center), ToOutput(radius), color, segments);
    }

    void AddEllipseFilled(const ImVec2& center, const ImVec2& radius, ImU32 color,
                          float rotation = 0.0F, int segments = 0) {
        drawList_.AddEllipseFilled(ToOutput(center), ToOutput(radius), color, rotation, segments);
    }

    void AddBezierCubic(const ImVec2& p1, const ImVec2& p2, const ImVec2& p3, const ImVec2& p4,
                        ImU32 color, float thickness, int segments = 0) {
        drawList_.AddBezierCubic(ToOutput(p1), ToOutput(p2), ToOutput(p3), ToOutput(p4), color,
                                 ToOutput(thickness), segments);
    }

    void AddConvexPolyFilled(const ImVec2* points, int pointCount, ImU32 color) {
        std::vector<ImVec2> outputPoints;
        outputPoints.reserve(static_cast<std::size_t>(std::max(0, pointCount)));
        for (int index = 0; index < pointCount; ++index) {
            outputPoints.push_back(ToOutput(points[index]));
        }
        drawList_.AddConvexPolyFilled(outputPoints.data(), pointCount, color);
    }

    void AddText(ImFont* font, float fontSize, const ImVec2& position, ImU32 color,
                 const char* textBegin, const char* textEnd = nullptr, float wrapWidth = 0.0F,
                 const ImVec4* clipRect = nullptr) {
        ImVec4 outputClip{};
        const ImVec4* outputClipPointer = nullptr;
        if (clipRect != nullptr) {
            const ImVec2 min = ToOutput(ImVec2{clipRect->x, clipRect->y});
            const ImVec2 max = ToOutput(ImVec2{clipRect->z, clipRect->w});
            outputClip = {min.x, min.y, max.x, max.y};
            outputClipPointer = &outputClip;
        }
        ImVec2 outputPosition = ToOutput(position);
        const ImVec2 framebufferScale = ImGui::GetIO().DisplayFramebufferScale;
        if (std::isfinite(framebufferScale.x) && framebufferScale.x > 0.0F) {
            outputPosition.x =
                std::round(outputPosition.x * framebufferScale.x) / framebufferScale.x;
        }
        if (std::isfinite(framebufferScale.y) && framebufferScale.y > 0.0F) {
            outputPosition.y =
                std::round(outputPosition.y * framebufferScale.y) / framebufferScale.y;
        }
        drawList_.AddText(font, ToOutput(fontSize), outputPosition, color, textBegin, textEnd,
                          ToOutput(wrapWidth), outputClipPointer);
    }

    void PushClipRect(const ImVec2& min, const ImVec2& max, bool intersectWithCurrent = false) {
        drawList_.PushClipRect(ToOutput(min), ToOutput(max), intersectWithCurrent);
    }

    void PopClipRect() { drawList_.PopClipRect(); }

  private:
    ImDrawList& drawList_;
    EditorUiPreviewCoordinateSpace coordinateSpace_;
};

struct DrawContext {
    EditorUiPreviewCoordinateSpace coordinateSpace;
    PreviewDrawList drawList;
    dgui::DguiCanvas& canvas;
    dgui::DguiCanvas& foregroundCanvas;
    const dgui::DguiContext& dguiContext;
    const EditorUiPreviewTypography& typography;
    const WorkspacePalette& palette;
    EditorUiPreviewWorkspaceState& state;
    EditorUiPreviewWorkspacePage page = EditorUiPreviewWorkspacePage::Scene;
};

[[nodiscard]] auto Min(const EditorUiPreviewRect& rect) noexcept -> ImVec2 {
    return {rect.x, rect.y};
}

[[nodiscard]] auto Max(const EditorUiPreviewRect& rect) noexcept -> ImVec2 {
    return {rect.x + rect.width, rect.y + rect.height};
}

[[nodiscard]] auto Inset(const EditorUiPreviewRect& rect, float amount) noexcept
    -> EditorUiPreviewRect {
    return {rect.x + amount, rect.y + amount, std::max(0.0F, rect.width - amount * 2.0F),
            std::max(0.0F, rect.height - amount * 2.0F)};
}

// Text sizes must come from this set only.  The ImGui backend runs the legacy static
// font atlas (it deliberately does not advertise ImGuiBackendFlags_RendererHasTextures,
// see imgui_font_atlas.cpp) and uploads the atlas once at init, so an unbaked size
// rasterises glyphs that never reach the GPU — missing or blurry text.  Every value
// here has a matching baked entry in imgui_font_assets.cpp.
constexpr float kFontPanelTitle = 12.0F;
constexpr float kFontBody = 11.0F;
constexpr float kFontAnnotation = 10.0F;

[[nodiscard]] auto Measure(const DrawContext& context, std::string_view text, float fontSize)
    -> ImVec2 {
    ImFont* font = context.typography.FontForLogicalSize(fontSize);
    IM_ASSERT(font != nullptr);
    const float outputScale = context.drawList.ToOutput(1.0F);
    const ImVec2 outputSize = font->CalcTextSizeA(fontSize * outputScale, 10000.0F, 0.0F,
                                                  text.data(), text.data() + text.size());
    return {outputSize.x / outputScale, outputSize.y / outputScale};
}

[[nodiscard]] auto Measure(const DrawContext& context, ImFont& font, std::string_view text,
                           float fontSize) -> ImVec2 {
    const float outputScale = context.drawList.ToOutput(1.0F);
    const ImVec2 outputSize = font.CalcTextSizeA(fontSize * outputScale, 10000.0F, 0.0F,
                                                 text.data(), text.data() + text.size());
    return {outputSize.x / outputScale, outputSize.y / outputScale};
}

void Text(DrawContext& context, PreviewDrawList& drawList, ImVec2 position, std::string_view text,
          ImU32 color, float fontSize = kFontBody) {
    ImFont* font = context.typography.FontForLogicalSize(fontSize);
    IM_ASSERT(font != nullptr);
    drawList.AddText(font, fontSize, position, color, text.data(), text.data() + text.size());
}

void Text(DrawContext& context, ImVec2 position, std::string_view text, ImU32 color,
          float fontSize = kFontBody) {
    Text(context, context.drawList, position, text, color, fontSize);
}

void Text(DrawContext& context, ImFont& font, ImVec2 position, std::string_view text, ImU32 color,
          float fontSize) {
    context.drawList.AddText(&font, fontSize, position, color, text.data(),
                             text.data() + text.size());
}

[[nodiscard]] auto DrawCanvasText(DrawContext& context, dgui::DguiCanvas& canvas,
                                  EditorUiPreviewPoint position, std::string_view text, ImU32 color,
                                  float fontSize) -> Result<void> {
    const auto* font = context.typography.BindingForLogicalSize(fontSize);
    if (font == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor workspace preview requested an unavailable font size",
                                 ErrorSubsystem::Editor);
    }
    EditorUiPreviewPoint outputPosition = context.coordinateSpace.ToOutput(position);
    const float framebufferScale = canvas.FramebufferScale();
    outputPosition.x = std::round(outputPosition.x * framebufferScale) / framebufferScale;
    outputPosition.y = std::round(outputPosition.y * framebufferScale) / framebufferScale;
    return canvas.AddText(*font, context.coordinateSpace.ToOutput(fontSize),
                          {.x = outputPosition.x, .y = outputPosition.y}, color, text);
}

[[nodiscard]] auto MeasureCanvasText(DrawContext& context, dgui::DguiCanvas& canvas,
                                     std::string_view text, float fontSize)
    -> Result<dgui::DguiVec2> {
    const auto* font = context.typography.BindingForLogicalSize(fontSize);
    if (font == nullptr) {
        return Result<dgui::DguiVec2>::Err(
            ErrorCode::InvalidData, "Editor workspace preview requested an unavailable font size",
            ErrorSubsystem::Editor);
    }
    auto outputSize = canvas.MeasureText(*font, context.coordinateSpace.ToOutput(fontSize), text);
    if (outputSize.IsErr()) {
        return outputSize;
    }
    const float outputScale = context.coordinateSpace.ToOutput(1.0F);
    return Result<dgui::DguiVec2>::Ok(
        {.x = outputSize.Unwrap().x / outputScale, .y = outputSize.Unwrap().y / outputScale});
}

void TextCentered(DrawContext& context, const EditorUiPreviewRect& rect, std::string_view text,
                  ImU32 color, float fontSize = kFontBody) {
    const ImVec2 size = Measure(context, text, fontSize);
    Text(context, {rect.x + (rect.width - size.x) * 0.5F, rect.y + (rect.height - size.y) * 0.5F},
         text, color, fontSize);
}

void TextVerticalCenter(DrawContext& context, const EditorUiPreviewRect& rect,
                        std::string_view text, ImU32 color, float leftInset = 0.0F,
                        float fontSize = kFontBody) {
    const ImVec2 size = Measure(context, text, fontSize);
    Text(context, {rect.x + leftInset, rect.y + (rect.height - size.y) * 0.5F}, text, color,
         fontSize);
}

void Fill(PreviewDrawList& drawList, const EditorUiPreviewRect& rect, ImU32 color,
          float rounding = 0.0F) {
    drawList.AddRectFilled(Min(rect), Max(rect), color, rounding);
}

void Stroke(PreviewDrawList& drawList, const EditorUiPreviewRect& rect, ImU32 color,
            float rounding = 0.0F, float thickness = 1.0F) {
    drawList.AddRect(Min(rect), Max(rect), color, rounding, 0, thickness);
}

void HorizontalLine(PreviewDrawList& drawList, float x0, float x1, float y, ImU32 color,
                    float thickness = 1.0F) {
    drawList.AddLine({x0, std::floor(y)}, {x1, std::floor(y)}, color, thickness);
}

void VerticalLine(PreviewDrawList& drawList, float x, float y0, float y1, ImU32 color,
                  float thickness = 1.0F) {
    drawList.AddLine({std::floor(x), y0}, {std::floor(x), y1}, color, thickness);
}

void HorizontalRecessedDivider(PreviewDrawList& drawList, float x0, float x1, float y,
                               ImU32 baseColor) {
    drawList.AddRecessedDivider(preview_detail::DividerOrientation::Horizontal, y, x0, x1,
                                baseColor);
}

void VerticalRecessedDivider(PreviewDrawList& drawList, float x, float y0, float y1,
                             ImU32 baseColor) {
    drawList.AddRecessedDivider(preview_detail::DividerOrientation::Vertical, x, y0, y1, baseColor);
}

constexpr float kWorkspacePanelRounding = 3.0F;

void DrawPanelHeaderSurface(DrawContext& context, const EditorUiPreviewRect& rect) {
    Fill(context.drawList, rect, context.palette.toolbar, kWorkspacePanelRounding);
    // Headers must read as a separate strip, not blend into the panel body below.
    HorizontalLine(context.drawList, rect.x, rect.x + rect.width, rect.y + rect.height - 1.0F,
                   WithAlpha(context.palette.shadow, 160));
}

void DrawContextToolbarSurface(DrawContext& context, const EditorUiPreviewRect& rect) {
    Fill(context.drawList, rect, context.palette.contextToolbar);
}

void DrawFlatSurface(DrawContext& context, const EditorUiPreviewRect& rect, ImU32 fill,
                     float rounding = 1.5F, bool border = true) {
    Fill(context.drawList, rect, fill, rounding);
    if (border) {
        Stroke(context.drawList, rect, WithAlpha(context.palette.border, 84), rounding);
    }
}

void DrawInsetSurface(DrawContext& context, const EditorUiPreviewRect& rect,
                      float rounding = 2.0F) {
    Fill(context.drawList, rect, context.palette.inset, rounding);
    Stroke(context.drawList, rect, WithAlpha(context.palette.border, 96), rounding);
}

[[nodiscard]] auto Hit(DrawContext& context, const char* id, const EditorUiPreviewRect& rect)
    -> Interaction {
    const auto output = context.coordinateSpace.ToOutput(rect);
    ImGui::SetCursorScreenPos(Min(output));
    const bool clicked = ImGui::InvisibleButton(id, {output.width, output.height});
    return {
        .hovered = ImGui::IsItemHovered(),
        .pressed = ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left),
        .clicked = clicked,
    };
}

[[nodiscard]] auto Icon(DrawContext& context, ui_theme::EditorIconRole role,
                        const EditorUiPreviewRect& rect, ImU32 tint = 0xFFFFFFFFU) -> Result<void> {
    const auto* ui = context.dguiContext.Ui();
    if (ui == nullptr || ui->icons == nullptr || !ui->icons->IsInitialized()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor workspace preview requires the icon registry",
                                 ErrorSubsystem::Editor);
    }
    auto icon = ui->icons->Icon(role);
    if (icon.IsErr()) {
        return Result<void>::Err(std::move(icon).TakeError());
    }
    const auto desc = icon.Unwrap();
    const auto output = context.coordinateSpace.ToOutput(rect);
    return context.canvas.AddImage(
        desc.texture, {.x = output.x, .y = output.y},
        {.x = output.x + output.width, .y = output.y + output.height},
        {.u0 = desc.uv.u0, .v0 = desc.uv.v0, .u1 = desc.uv.u1, .v1 = desc.uv.v1}, tint);
}

void DrawButtonBackground(DrawContext& context, const EditorUiPreviewRect& rect,
                          const Interaction& interaction, bool active = false,
                          bool drawRestingBorder = false) {
    if (interaction.pressed) {
        DrawInsetSurface(context, rect);
        if (active) {
            HorizontalLine(context.drawList, rect.x + 3.0F, rect.x + rect.width - 3.0F,
                           rect.y + rect.height - 2.0F, context.palette.accent, 2.0F);
        }
    } else if (active) {
        Fill(context.drawList, rect, context.palette.surfaceSelected, 1.5F);
        HorizontalLine(context.drawList, rect.x + 3.0F, rect.x + rect.width - 3.0F,
                       rect.y + rect.height - 2.0F, context.palette.accent, 2.0F);
    } else if (interaction.hovered) {
        Fill(context.drawList, rect, context.palette.raisedHover, 1.5F);
    } else if (drawRestingBorder) {
        DrawFlatSurface(context, rect, context.palette.raised);
    }
}

[[nodiscard]] auto DrawModeTab(DrawContext& context, const char* id,
                               const EditorUiPreviewRect& rect, std::string_view label,
                               ui_theme::EditorIconRole iconRole, bool active) -> Result<bool> {
    const Interaction interaction = Hit(context, id, rect);
    if (active) {
        Fill(context.drawList, rect, context.palette.surfaceSelected, 1.5F);
    } else if (interaction.hovered) {
        Fill(context.drawList, rect, context.palette.raisedHover, 1.5F);
    }
    const ImVec2 textSize = Measure(context, label, kFontBody);
    const float contentWidth = 15.0F + 6.0F + textSize.x;
    const float startX = rect.x + (rect.width - contentWidth) * 0.5F;
    auto iconResult =
        Icon(context, iconRole, {startX, rect.y + (rect.height - 15.0F) * 0.5F, 15.0F, 15.0F},
             active ? context.palette.text : 0xFFFFFFFFU);
    if (iconResult.IsErr()) {
        return Result<bool>::Err(std::move(iconResult).TakeError());
    }
    Text(context, {startX + 21.0F, rect.y + (rect.height - textSize.y) * 0.5F}, label,
         active ? context.palette.text : context.palette.textSecondary, kFontBody);
    return Result<bool>::Ok(interaction.clicked);
}

[[nodiscard]] auto DrawIconButton(DrawContext& context, const char* id,
                                  const EditorUiPreviewRect& rect,
                                  ui_theme::EditorIconRole iconRole, bool active = false,
                                  float iconSize = 18.0F, ImU32 restingTint = 0xFFFFFFFFU)
    -> Result<bool> {
    const Interaction interaction = Hit(context, id, rect);
    DrawButtonBackground(context, rect, interaction, active);
    const ImU32 tint = interaction.hovered ? context.palette.text : restingTint;
    auto iconResult = Icon(context, iconRole,
                           {rect.x + (rect.width - iconSize) * 0.5F,
                            rect.y + (rect.height - iconSize) * 0.5F, iconSize, iconSize},
                           tint);
    if (iconResult.IsErr()) {
        return Result<bool>::Err(std::move(iconResult).TakeError());
    }
    return Result<bool>::Ok(interaction.clicked);
}

[[nodiscard]] auto DrawTextButton(DrawContext& context, const char* id,
                                  const EditorUiPreviewRect& rect, std::string_view label,
                                  bool active = false) -> bool {
    const Interaction interaction = Hit(context, id, rect);
    DrawButtonBackground(context, rect, interaction, active);
    TextCentered(context, {rect.x, rect.y, rect.width, rect.height}, label,
                 active ? context.palette.text : context.palette.textSecondary, kFontBody);
    return interaction.clicked;
}

void DrawToolbarDivider(DrawContext& context, float x, const EditorUiPreviewRect& toolbar) {
    VerticalRecessedDivider(context.drawList, x, toolbar.y + 5.0F,
                            toolbar.y + toolbar.height - 5.0F, context.palette.toolbar);
}

[[nodiscard]] auto DrawContextToolbar(DrawContext& context, const EditorUiPreviewRect& toolbar)
    -> Result<void> {
    DrawContextToolbarSurface(context, toolbar);

    struct Availability {
        bool space;
        bool pivot;
        bool grid;
        bool angle;
        bool vertex;
        bool surface;
        bool lock;
    };
    // One row per kSceneTools entry, same order.
    constexpr std::array<Availability, kSceneToolCount> kAvailability{
        Availability{false, false, false, false, false, false, true}, // Select
        Availability{true, true, true, false, true, true, true},      // Move
        Availability{true, true, false, true, false, false, true},    // Rotate
        Availability{true, true, false, false, false, false, true},   // Scale
        // Transform drives all three gizmos, so it takes the union of their controls.
        Availability{true, true, true, true, true, true, true},    // Transform
        Availability{true, false, true, true, true, true, true},   // Pivot
        Availability{false, false, true, false, true, true, true}, // Create
    };
    const Availability availability =
        kAvailability[std::min(context.state.selectedTool, kAvailability.size() - 1)];

    float x = toolbar.x + 4.0F;
    const float y = toolbar.y + 1.5F;

    // Controls the active tool does not use are omitted rather than greyed in place, so
    // the bar's width tracks the tool.  A divider is only committed once a following
    // group actually draws, otherwise hiding a whole group would leave a dangling line.
    bool dividerPending = false;
    auto separate = [&]() { dividerPending = true; };
    auto flushDivider = [&]() {
        if (dividerPending) {
            DrawToolbarDivider(context, x, toolbar);
            x += 8.0F;
            dividerPending = false;
        }
    };

    const EditorUiPreviewRect objectTab{x, y, 82.0F, 28.0F};
    auto objectResult =
        DrawModeTab(context, "context-mode-object", objectTab, "OBJECT",
                    ui_theme::EditorIconRole::EditorObject, context.state.mode == 0);
    if (objectResult.IsErr()) {
        return Result<void>::Err(std::move(objectResult).TakeError());
    }
    if (objectResult.Unwrap()) {
        context.state.mode = 0;
    }
    x += 88.0F;
    separate();

    if (availability.space) {
        flushDivider();
        DrawInsetSurface(context, {x, y + 3.0F, 91.0F, 22.0F});
        if (DrawTextButton(context, "space-world", {x + 1.0F, y + 4.0F, 43.0F, 20.0F}, "World",
                           !context.state.spaceLocal)) {
            context.state.spaceLocal = false;
        }
        if (DrawTextButton(context, "space-local", {x + 45.0F, y + 4.0F, 45.0F, 20.0F}, "Local",
                           context.state.spaceLocal)) {
            context.state.spaceLocal = true;
        }
        x += 97.0F;
    }

    if (availability.pivot) {
        flushDivider();
        DrawInsetSurface(context, {x, y + 3.0F, 97.0F, 22.0F});
        const EditorUiPreviewRect pivotButton{x + 1.0F, y + 4.0F, 47.0F, 20.0F};
        const Interaction pivotInteraction = Hit(context, "pivot-mode", pivotButton);
        if (pivotInteraction.clicked) {
            context.state.pivotCenter = false;
        }
        DrawButtonBackground(context, pivotButton, pivotInteraction, !context.state.pivotCenter);
        auto pivotIcon =
            Icon(context, ui_theme::EditorIconRole::EditorPivot,
                 {pivotButton.x + 5.0F, pivotButton.y + 3.0F, 14.0F, 14.0F}, context.palette.text);
        if (pivotIcon.IsErr()) {
            return pivotIcon;
        }
        TextVerticalCenter(context, pivotButton, "Pivot", context.palette.text, 22.0F, kFontBody);
        if (DrawTextButton(context, "pivot-center", {x + 49.0F, y + 4.0F, 47.0F, 20.0F}, "Center",
                           context.state.pivotCenter)) {
            context.state.pivotCenter = true;
        }
        x += 105.0F;
    }

    if (availability.space || availability.pivot) {
        separate();
    }

    auto drawToggleIcon = [&](const char* id, ui_theme::EditorIconRole role, bool& value,
                              ImU32 restingTint = 0U) -> Result<void> {
        const EditorUiPreviewRect rect{x, y + 2.0F, 27.0F, 25.0F};
        const Interaction interaction = Hit(context, id, rect);
        if (interaction.clicked) {
            value = !value;
        }
        // Several snap toggles can be on at once, so "on" is carried by the pressed
        // background from DrawButtonBackground rather than by tinting each icon accent.
        DrawButtonBackground(context, rect, interaction, value);
        const ImU32 resolvedRestingTint =
            restingTint == 0U ? context.palette.textSecondary : restingTint;
        return Icon(context, role, {rect.x + 4.5F, rect.y + 3.5F, 18.0F, 18.0F},
                    value ? context.palette.text : resolvedRestingTint);
    };

    if (availability.grid) {
        flushDivider();
        auto gridResult = drawToggleIcon("grid-snap", ui_theme::EditorIconRole::EditorGridSnap,
                                         context.state.gridSnap);
        if (gridResult.IsErr()) {
            return gridResult;
        }
        x += 29.0F;
        const EditorUiPreviewRect gridValue{x, y + 3.0F, 62.0F, 23.0F};
        DrawInsetSurface(context, gridValue);
        constexpr std::array<std::string_view, 4> kGridSizes{"8 cm", "16 cm", "32 cm", "64 cm"};
        if (Hit(context, "grid-size", gridValue).clicked) {
            context.state.gridSize = (context.state.gridSize + 1) % kGridSizes.size();
        }
        TextVerticalCenter(context, gridValue, kGridSizes[context.state.gridSize],
                           context.palette.text, 9.0F, kFontBody);
        auto gridChevron =
            Icon(context, ui_theme::EditorIconRole::EditorChevronDown,
                 {gridValue.x + gridValue.width - 17.0F, gridValue.y + 5.0F, 12.0F, 12.0F},
                 context.palette.textSecondary);
        if (gridChevron.IsErr()) {
            return gridChevron;
        }
        x += 66.0F;
    }

    if (availability.angle) {
        flushDivider();
        auto angleResult = drawToggleIcon("angle-snap", ui_theme::EditorIconRole::EditorAngleSnap,
                                          context.state.angleSnap);
        if (angleResult.IsErr()) {
            return angleResult;
        }
        x += 29.0F;
        const EditorUiPreviewRect angleValue{x, y + 3.0F, 49.0F, 23.0F};
        DrawInsetSurface(context, angleValue);
        constexpr std::array<std::string_view, 7> kAngleSteps{"1°",  "5°",  "10°", "15°",
                                                              "30°", "45°", "90°"};
        if (Hit(context, "angle-step", angleValue).clicked) {
            context.state.angleStep = (context.state.angleStep + 1) % kAngleSteps.size();
        }
        TextVerticalCenter(context, angleValue, kAngleSteps[context.state.angleStep],
                           context.palette.text, 8.0F, kFontBody);
        x += 52.0F;
    }

    if (availability.vertex) {
        flushDivider();
        auto vertexResult = drawToggleIcon("vertex-snap", ui_theme::EditorIconRole::EditorVertex,
                                           context.state.vertexSnap);
        if (vertexResult.IsErr()) {
            return vertexResult;
        }
        x += 30.0F;
    }

    if (availability.surface) {
        flushDivider();
        auto surfaceResult = drawToggleIcon(
            "surface-snap", ui_theme::EditorIconRole::EditorSurfaceSnap, context.state.surfaceSnap);
        if (surfaceResult.IsErr()) {
            return surfaceResult;
        }
        x += 30.0F;
    }

    if (availability.grid || availability.angle || availability.vertex || availability.surface) {
        separate();
    }

    if (availability.lock) {
        flushDivider();
        auto lockResult =
            drawToggleIcon("lock-selection",
                           context.state.lockSelection ? ui_theme::EditorIconRole::EditorLock
                                                       : ui_theme::EditorIconRole::EditorUnlock,
                           context.state.lockSelection, WithAlpha(context.palette.textMuted, 96));
        if (lockResult.IsErr()) {
            return lockResult;
        }
        x += 30.0F;
    }

    const std::string status =
        std::string("OBJECT · ") + (context.state.spaceLocal ? "LOCAL" : "WORLD");
    const ImVec2 statusSize = Measure(context, status, kFontBody);
    Text(context,
         {toolbar.x + toolbar.width - statusSize.x - 10.0F,
          toolbar.y + (toolbar.height - statusSize.y) * 0.5F},
         status, context.palette.textMuted, kFontAnnotation);
    return Result<void>::Ok();
}

struct SceneToolDescriptor {
    ui_theme::EditorIconRole role;
    std::string_view label;
    std::string_view shortcut;
    std::string_view hint;
    bool separatorBefore = false;
};

constexpr std::array kSceneTools{
    SceneToolDescriptor{ui_theme::EditorIconRole::EditorSelect, "Select", "Q",
                        "Click or drag to select"},
    SceneToolDescriptor{ui_theme::EditorIconRole::EditorMove, "Move", "W", "Drag an axis or plane"},
    SceneToolDescriptor{ui_theme::EditorIconRole::EditorRotate, "Rotate", "E",
                        "Drag a rotation ring"},
    SceneToolDescriptor{ui_theme::EditorIconRole::EditorScale, "Scale", "R",
                        "Drag an axis or center handle"},
    // Combined gizmo: move, rotate and scale handles on one widget.
    SceneToolDescriptor{ui_theme::EditorIconRole::EditorTransform, "Transform", "T",
                        "Move, rotate and scale on one gizmo"},
    SceneToolDescriptor{ui_theme::EditorIconRole::EditorPivot, "Pivot", "Insert",
                        "Edit the object pivot"},
    SceneToolDescriptor{ui_theme::EditorIconRole::EditorCreateGeometry, "Create", "Shift+A",
                        "Choose an object and place it", true},
};
static_assert(kSceneTools.size() == kSceneToolCount,
              "kSceneToolCount must match kSceneTools; the per-tool state arrays in "
              "EditorUiPreviewWorkspaceState are sized from it and would go out of bounds.");

constexpr std::array<std::string_view, kSceneToolCount> kSceneToolHitIds{
    "scene-tool-select",    "scene-tool-move",  "scene-tool-rotate", "scene-tool-scale",
    "scene-tool-transform", "scene-tool-pivot", "scene-tool-create",
};

constexpr std::array<dgui::DguiKey, 6> kSceneToolShortcutKeys{
    dgui::DguiKey::Q, dgui::DguiKey::W, dgui::DguiKey::E,
    dgui::DguiKey::R, dgui::DguiKey::T, dgui::DguiKey::Insert,
};

struct PageToolDescriptor {
    ui_theme::EditorIconRole role;
    std::string_view label;
    bool separatorBefore = false;
};

constexpr std::array kMaterialTools{
    PageToolDescriptor{ui_theme::EditorIconRole::EditorSelect, "Select"},
    PageToolDescriptor{ui_theme::EditorIconRole::EditorSpline, "Connect"},
    PageToolDescriptor{ui_theme::EditorIconRole::EditorMaterialTool, "Parameter"},
    PageToolDescriptor{ui_theme::EditorIconRole::EditorShading, "Texture"},
    PageToolDescriptor{ui_theme::EditorIconRole::EditorGeometry, "Math", true},
    PageToolDescriptor{ui_theme::EditorIconRole::EditorObject, "Comment"},
};

constexpr std::array kAnimationTools{
    PageToolDescriptor{ui_theme::EditorIconRole::EditorSelect, "Select"},
    PageToolDescriptor{ui_theme::EditorIconRole::EditorMove, "Move"},
    PageToolDescriptor{ui_theme::EditorIconRole::EditorRotate, "Rotate"},
    PageToolDescriptor{ui_theme::EditorIconRole::EditorScale, "Scale"},
    PageToolDescriptor{ui_theme::EditorIconRole::EditorAnimation, "Key", true},
    PageToolDescriptor{ui_theme::EditorIconRole::EditorSpline, "Curve"},
};

constexpr std::array kProfilerTools{
    PageToolDescriptor{ui_theme::EditorIconRole::EditorView, "Frame"},
    PageToolDescriptor{ui_theme::EditorIconRole::EditorProfiler, "CPU"},
    PageToolDescriptor{ui_theme::EditorIconRole::EditorShading, "GPU"},
    PageToolDescriptor{ui_theme::EditorIconRole::EditorMesh, "Draw Calls"},
    PageToolDescriptor{ui_theme::EditorIconRole::EditorMaterialTool, "Memory", true},
    PageToolDescriptor{ui_theme::EditorIconRole::EditorConsole, "Events"},
};

[[nodiscard]] auto DrawToolRail(DrawContext& context, const EditorUiPreviewRect& rail)
    -> Result<void> {
    const auto toCanvasRect = [&](const EditorUiPreviewRect& rect) {
        const EditorUiPreviewRect output = context.coordinateSpace.ToOutput(rect);
        return dgui::DguiRect{
            .min = {.x = output.x, .y = output.y},
            .max = {.x = output.x + output.width, .y = output.y + output.height},
        };
    };
    const auto fillCanvas = [&](const EditorUiPreviewRect& rect, dgui::DguiColor color,
                                float rounding = 0.0F) -> Result<void> {
        const auto output = toCanvasRect(rect);
        return context.canvas.AddRectFilled(output.min, output.max, color,
                                            context.coordinateSpace.ToOutput(rounding));
    };
    const auto strokeCanvas = [&](const EditorUiPreviewRect& rect, dgui::DguiColor color,
                                  float rounding, float thickness) -> Result<void> {
        const auto output = toCanvasRect(rect);
        return context.canvas.AddRect(output.min, output.max, color,
                                      context.coordinateSpace.ToOutput(rounding),
                                      context.coordinateSpace.ToOutput(thickness));
    };
    const auto hitTarget = [&](std::string_view id, const EditorUiPreviewRect& rect) {
        return context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .id = dgui::DguiId{.value = id},
            .rect = toCanvasRect(rect),
        });
    };
    const auto drawDivider = [&](float y) -> Result<void> {
        const auto outputStart =
            context.coordinateSpace.ToOutput(EditorUiPreviewPoint{.x = rail.x + 5.0F, .y = y});
        const auto outputEnd = context.coordinateSpace.ToOutput(
            EditorUiPreviewPoint{.x = rail.x + rail.width - 6.0F, .y = y});
        for (const auto& band : preview_detail::BuildRecessedDivider(
                 preview_detail::DividerOrientation::Horizontal, outputStart.y, outputStart.x,
                 outputEnd.x, context.palette.toolbar)) {
            auto bandResult = context.canvas.AddRectFilled(
                {.x = band.minX, .y = band.minY}, {.x = band.maxX, .y = band.maxY}, band.color);
            if (bandResult.IsErr()) {
                return bandResult;
            }
        }
        return Result<void>::Ok();
    };

    auto inputStateResult = dgui::QueryInputState(context.dguiContext);
    if (inputStateResult.IsErr()) {
        return Result<void>::Err(std::move(inputStateResult).TakeError());
    }
    const dgui::DguiInputState inputState = inputStateResult.Unwrap();
    if (!inputState.textInputActive) {
        bool shortcutHandled = false;
        for (std::size_t index = 0; index < kSceneToolShortcutKeys.size(); ++index) {
            auto keyResult =
                dgui::KeyPressed(context.dguiContext, kSceneToolShortcutKeys[index], false);
            if (keyResult.IsErr()) {
                return Result<void>::Err(std::move(keyResult).TakeError());
            }
            if (keyResult.Unwrap().pressed) {
                context.state.selectedTool = index;
                shortcutHandled = true;
                break;
            }
        }
        if (!shortcutHandled && inputState.shiftDown) {
            auto createKey = dgui::KeyPressed(context.dguiContext, dgui::DguiKey::A, false);
            if (createKey.IsErr()) {
                return Result<void>::Err(std::move(createKey).TakeError());
            }
            if (createKey.Unwrap().pressed) {
                context.state.selectedTool = static_cast<std::size_t>(SceneTool::Create);
            }
        }
    }

    auto railFill = fillCanvas(rail, context.palette.toolbar, kWorkspacePanelRounding);
    if (railFill.IsErr()) {
        return railFill;
    }

    std::optional<std::size_t> hoveredTool;
    float hoveredToolY = rail.y;
    float y = rail.y + 4.0F;
    for (std::size_t index = 0; index < kSceneTools.size(); ++index) {
        if (kSceneTools[index].separatorBefore) {
            auto divider = drawDivider(y + 2.0F);
            if (divider.IsErr()) {
                return divider;
            }
            y += 7.0F;
        }
        const EditorUiPreviewRect button{rail.x + 2.0F, y, 29.0F, 29.0F};
        auto interactionResult = hitTarget(kSceneToolHitIds[index], button);
        if (interactionResult.IsErr()) {
            return Result<void>::Err(std::move(interactionResult).TakeError());
        }
        const dgui::DguiHitTargetResult interaction = interactionResult.Unwrap();
        if (interaction.hovered) {
            hoveredTool = index;
            hoveredToolY = button.y;
        }
        if (interaction.pressed) {
            context.state.selectedTool = index;
        }
        const bool selected = context.state.selectedTool == index;
        if (selected) {
            auto selectedFill = fillCanvas(button, context.palette.surfaceSelected, 1.0F);
            if (selectedFill.IsErr()) {
                return selectedFill;
            }
            auto accentFill =
                fillCanvas({button.x, button.y, 2.0F, button.height}, context.palette.accent);
            if (accentFill.IsErr()) {
                return accentFill;
            }
        } else if (interaction.hovered) {
            auto hoverFill = fillCanvas(button, context.palette.raisedHover, 1.0F);
            if (hoverFill.IsErr()) {
                return hoverFill;
            }
        }
        auto iconResult =
            Icon(context, kSceneTools[index].role, {button.x + 5.5F, button.y + 5.5F, 18.0F, 18.0F},
                 selected ? context.palette.text
                          : (interaction.hovered ? context.palette.text
                                                 : context.palette.textSecondary));
        if (iconResult.IsErr()) {
            return iconResult;
        }
        y += 31.0F;
    }

    if (hoveredTool.has_value()) {
        const auto& tool = kSceneTools[*hoveredTool];
        const EditorUiPreviewRect tooltip{rail.x + rail.width + 7.0F, hoveredToolY, 174.0F, 43.0F};
        const auto outputTooltip = context.coordinateSpace.ToOutput(tooltip);
        auto tooltipFill = context.foregroundCanvas.AddRectFilled(
            {.x = outputTooltip.x, .y = outputTooltip.y},
            {.x = outputTooltip.x + outputTooltip.width,
             .y = outputTooltip.y + outputTooltip.height},
            WithAlpha(context.palette.popup, 248), context.coordinateSpace.ToOutput(2.0F));
        if (tooltipFill.IsErr()) {
            return tooltipFill;
        }
        auto tooltipBorder = context.foregroundCanvas.AddRect(
            {.x = outputTooltip.x, .y = outputTooltip.y},
            {.x = outputTooltip.x + outputTooltip.width,
             .y = outputTooltip.y + outputTooltip.height},
            WithAlpha(context.palette.borderStrong, 210), context.coordinateSpace.ToOutput(2.0F),
            context.coordinateSpace.ToOutput(1.0F));
        if (tooltipBorder.IsErr()) {
            return tooltipBorder;
        }
        auto toolLabel =
            DrawCanvasText(context, context.foregroundCanvas, {tooltip.x + 9.0F, tooltip.y + 6.0F},
                           tool.label, context.palette.text, kFontBody);
        if (toolLabel.IsErr()) {
            return toolLabel;
        }
        auto shortcutSizeResult =
            MeasureCanvasText(context, context.foregroundCanvas, tool.shortcut, kFontBody);
        if (shortcutSizeResult.IsErr()) {
            return Result<void>::Err(std::move(shortcutSizeResult).TakeError());
        }
        const dgui::DguiVec2 shortcutSize = shortcutSizeResult.Unwrap();
        auto shortcut =
            DrawCanvasText(context, context.foregroundCanvas,
                           {tooltip.x + tooltip.width - shortcutSize.x - 9.0F, tooltip.y + 7.0F},
                           tool.shortcut, context.palette.accentHigh, kFontBody);
        if (shortcut.IsErr()) {
            return shortcut;
        }
        auto hint =
            DrawCanvasText(context, context.foregroundCanvas, {tooltip.x + 9.0F, tooltip.y + 23.0F},
                           tool.hint, context.palette.textMuted, kFontAnnotation);
        if (hint.IsErr()) {
            return hint;
        }
    }

    const EditorUiPreviewRect panelButton{rail.x + 2.0F, rail.y + rail.height - 33.0F, 29.0F,
                                          29.0F};
    const auto contextDeckIcon = context.state.contextDeckOpen
                                     ? ui_theme::EditorIconRole::EditorContextDeck
                                     : ui_theme::EditorIconRole::EditorContextDeckCollapsed;
    auto panelInteractionResult = hitTarget("toggle-context-deck", panelButton);
    if (panelInteractionResult.IsErr()) {
        return Result<void>::Err(std::move(panelInteractionResult).TakeError());
    }
    const dgui::DguiHitTargetResult panelInteraction = panelInteractionResult.Unwrap();
    if (panelInteraction.active) {
        auto pressedFill = fillCanvas(panelButton, context.palette.inset, 2.0F);
        if (pressedFill.IsErr()) {
            return pressedFill;
        }
        auto pressedStroke =
            strokeCanvas(panelButton, WithAlpha(context.palette.border, 96), 2.0F, 1.0F);
        if (pressedStroke.IsErr()) {
            return pressedStroke;
        }
    } else if (panelInteraction.hovered) {
        auto hoverFill = fillCanvas(panelButton, context.palette.raisedHover, 1.5F);
        if (hoverFill.IsErr()) {
            return hoverFill;
        }
    }
    auto panelIcon =
        Icon(context, contextDeckIcon, {panelButton.x + 5.0F, panelButton.y + 5.0F, 19.0F, 19.0F},
             panelInteraction.hovered ? context.palette.text : context.palette.textSecondary);
    if (panelIcon.IsErr()) {
        return panelIcon;
    }
    if (panelInteraction.pressed) {
        context.state.contextDeckOpen = !context.state.contextDeckOpen;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawPageToolRail(DrawContext& context, const EditorUiPreviewRect& rail,
                                    std::span<const PageToolDescriptor> tools,
                                    std::size_t& selectedTool, const char* stableId)
    -> Result<void> {
    Fill(context.drawList, rail, context.palette.toolbar, kWorkspacePanelRounding);

    ImGui::PushID(stableId);
    float y = rail.y + 4.0F;
    for (std::size_t index = 0; index < tools.size(); ++index) {
        if (tools[index].separatorBefore) {
            HorizontalRecessedDivider(context.drawList, rail.x + 5.0F, rail.x + rail.width - 6.0F,
                                      y + 2.0F, context.palette.toolbar);
            y += 7.0F;
        }
        const EditorUiPreviewRect button{rail.x + 2.0F, y, 29.0F, 29.0F};
        ImGui::PushID(static_cast<int>(index));
        const Interaction interaction = Hit(context, "tool", button);
        ImGui::PopID();
        if (interaction.clicked) {
            selectedTool = index;
        }
        const bool selected = selectedTool == index;
        if (selected) {
            Fill(context.drawList, button, context.palette.surfaceSelected, 1.0F);
            Fill(context.drawList, {button.x, button.y, 2.0F, button.height},
                 context.palette.accent);
        } else if (interaction.hovered) {
            Fill(context.drawList, button, context.palette.raisedHover, 1.0F);
        }
        auto iconResult =
            Icon(context, tools[index].role, {button.x + 5.5F, button.y + 5.5F, 18.0F, 18.0F},
                 selected ? context.palette.text
                          : (interaction.hovered ? context.palette.text
                                                 : context.palette.textSecondary));
        if (iconResult.IsErr()) {
            ImGui::PopID();
            return iconResult;
        }
        y += 31.0F;
    }
    ImGui::PopID();
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawPageModeToolbar(DrawContext& context, const EditorUiPreviewRect& toolbar,
                                       std::string_view pageLabel,
                                       ui_theme::EditorIconRole pageIcon,
                                       std::span<const std::string_view> modes,
                                       std::size_t& activeMode, std::string_view status)
    -> Result<void> {
    DrawContextToolbarSurface(context, toolbar);
    auto icon = Icon(context, pageIcon, {toolbar.x + 8.0F, toolbar.y + 6.0F, 18.0F, 18.0F});
    if (icon.IsErr()) {
        return icon;
    }
    TextVerticalCenter(context, {toolbar.x + 31.0F, toolbar.y, 116.0F, toolbar.height}, pageLabel,
                       context.palette.text, 0.0F, kFontBody);
    DrawToolbarDivider(context, toolbar.x + 142.0F, toolbar);

    float x = toolbar.x + 151.0F;
    for (std::size_t index = 0; index < modes.size(); ++index) {
        const float width = std::max(70.0F, Measure(context, modes[index], kFontBody).x + 24.0F);
        ImGui::PushID(static_cast<int>(index));
        if (DrawTextButton(context, "page-mode", {x, toolbar.y + 4.0F, width, 22.0F}, modes[index],
                           activeMode == index)) {
            activeMode = index;
        }
        ImGui::PopID();
        x += width + 4.0F;
    }

    const ImVec2 statusSize = Measure(context, status, kFontBody);
    Text(context,
         {toolbar.x + toolbar.width - statusSize.x - 10.0F,
          toolbar.y + (toolbar.height - statusSize.y) * 0.5F},
         status, context.palette.textMuted, kFontAnnotation);
    return Result<void>::Ok();
}

void DrawSectionHeader(DrawContext& context, float x, float y, float width,
                       std::string_view label) {
    const EditorUiPreviewRect header{x, y, width, 25.0F};
    Fill(context.drawList, header, context.palette.raised);
    // Section markers repeat several times per deck, so they are structure, not emphasis.
    Fill(context.drawList, {x + 7.0F, y + 6.0F, 2.0F, 13.0F},
         WithAlpha(context.palette.borderStrong, 190), 1.0F);
    context.drawList.AddLine({x + 14.0F, y + 10.0F}, {x + 17.0F, y + 13.0F},
                             context.palette.textMuted, 1.0F);
    context.drawList.AddLine({x + 17.0F, y + 13.0F}, {x + 20.0F, y + 10.0F},
                             context.palette.textMuted, 1.0F);
    TextVerticalCenter(context, {x, y, width, 25.0F}, label, context.palette.textSecondary, 29.0F,
                       kFontPanelTitle);
}

void DrawDeckSectionHeader(DrawContext& context, float x, float y, float width,
                           std::string_view label, bool expanded) {
    constexpr float kHeight = 22.0F;
    const EditorUiPreviewRect header{x, y, width, kHeight};
    const float chevronX = header.x + 12.0F;
    const float chevronY = header.y + header.height * 0.5F;
    if (expanded) {
        context.drawList.AddLine({chevronX - 3.0F, chevronY - 2.0F}, {chevronX, chevronY + 1.0F},
                                 context.palette.textMuted, 1.0F);
        context.drawList.AddLine({chevronX, chevronY + 1.0F}, {chevronX + 3.0F, chevronY - 2.0F},
                                 context.palette.textMuted, 1.0F);
    } else {
        context.drawList.AddLine({chevronX - 1.0F, chevronY - 3.0F}, {chevronX + 2.0F, chevronY},
                                 context.palette.textMuted, 1.0F);
        context.drawList.AddLine({chevronX + 2.0F, chevronY}, {chevronX - 1.0F, chevronY + 3.0F},
                                 context.palette.textMuted, 1.0F);
    }

    ImFont* sectionFont = context.typography.deckSectionTitle;
    IM_ASSERT(sectionFont != nullptr);
    const ImVec2 labelSize = Measure(context, *sectionFont, label, kFontPanelTitle);
    Text(context, *sectionFont, {header.x + 22.0F, header.y + (header.height - labelSize.y) * 0.5F},
         label, context.palette.textSecondary, kFontPanelTitle);
}

void DrawSwitch(DrawContext& context, const EditorUiPreviewRect& rect, bool enabled) {
    const EditorUiPreviewRect box{rect.x + rect.width - 14.0F,
                                  rect.y + (rect.height - 14.0F) * 0.5F, 14.0F, 14.0F};
    Fill(context.drawList, box, context.palette.inset, 1.0F);
    Stroke(context.drawList, box, WithAlpha(context.palette.border, 96), 1.0F);
    if (enabled) {
        context.drawList.AddLine({box.x + 3.0F, box.y + 7.0F}, {box.x + 6.0F, box.y + 10.0F},
                                 context.palette.accent, 1.5F);
        context.drawList.AddLine({box.x + 6.0F, box.y + 10.0F}, {box.x + 11.0F, box.y + 4.0F},
                                 context.palette.accentHigh, 1.5F);
    }
}

void DrawDeckInsetControlSurface(DrawContext& context, const EditorUiPreviewRect& rect,
                                 float rounding = 2.0F) {
    Fill(context.drawList, rect, context.palette.inset, rounding);
    Stroke(context.drawList, rect, WithAlpha(context.palette.border, 96), rounding);
}

void DrawDeckField(DrawContext& context, const EditorUiPreviewRect& rect, std::string_view value) {
    DrawDeckInsetControlSurface(context, rect);
    TextVerticalCenter(context, rect, value, context.palette.text, 7.0F, kFontBody);
}

[[nodiscard]] auto DrawDeckSegmentButton(DrawContext& context, const char* id,
                                         const EditorUiPreviewRect& rect, std::string_view label,
                                         bool active) -> bool {
    const Interaction interaction = Hit(context, id, rect);
    if (active && !interaction.pressed) {
        Fill(context.drawList, rect, context.palette.accent, 1.0F);
    } else if (active && interaction.pressed) {
        Fill(context.drawList, rect, context.palette.accentBorder, 1.0F);
    } else if (interaction.hovered) {
        Fill(context.drawList, rect, context.palette.controlHover, 1.0F);
    }
    TextCentered(context, rect, label,
                 active ? context.palette.textOnAccent : context.palette.textSecondary, kFontBody);
    return interaction.clicked;
}

void DrawField(DrawContext& context, const EditorUiPreviewRect& rect, std::string_view value) {
    DrawDeckInsetControlSurface(context, rect);
    TextVerticalCenter(context, rect, value, context.palette.text, 7.0F, kFontBody);
}

[[nodiscard]] auto DrawDropDownField(DrawContext& context, const EditorUiPreviewRect& rect,
                                     std::string_view value) -> Result<void> {
    DrawField(context, rect, value);
    return Icon(context, ui_theme::EditorIconRole::EditorChevronDown,
                {rect.x + rect.width - 18.0F, rect.y + (rect.height - 12.0F) * 0.5F, 12.0F, 12.0F},
                context.palette.textSecondary);
}

// Shared deck row geometry.  Every row in the context deck uses the same left inset,
// control column and pitch, so a label row, a dropdown row and the X/Y/Z field row all
// line up on the same edges.
constexpr float kDeckInset = 9.0F;
constexpr float kDeckControlX = 88.0F; // offset from deck.x where value controls start
constexpr float kDeckRowHeight = 25.0F;
constexpr float kDeckControlHeight = 22.0F;

void DrawDeckRowLabel(DrawContext& context, float x, float y, std::string_view label) {
    TextVerticalCenter(context, {x, y, 74.0F, 25.0F}, label, context.palette.textMuted, 8.0F,
                       kFontBody);
}

void DrawSceneDeckRowLabel(DrawContext& context, const EditorUiPreviewRect& deck, float y,
                           std::string_view label) {
    TextVerticalCenter(context, {deck.x + 10.0F, y, 76.0F, 25.0F}, label, context.palette.textMuted,
                       0.0F, kFontBody);
}

void DrawSceneDeckToggleRow(DrawContext& context, const EditorUiPreviewRect& deck, float y,
                            const char* id, std::string_view label, bool& value) {
    DrawSceneDeckRowLabel(context, deck, y, label);
    const EditorUiPreviewRect toggle{deck.x + deck.width - 39.0F, y + 5.0F, 30.0F, 16.0F};
    const Interaction interaction = Hit(context, id, toggle);
    if (interaction.clicked) {
        value = !value;
    }
    DrawSwitch(context, toggle, value);
}

[[nodiscard]] auto DrawSceneDeckCycleRow(DrawContext& context, const EditorUiPreviewRect& deck,
                                         float y, const char* id, std::string_view label,
                                         std::span<const std::string_view> values,
                                         std::size_t& selected) -> Result<void> {
    DrawSceneDeckRowLabel(context, deck, y, label);
    const EditorUiPreviewRect field{deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F};
    const Interaction interaction = Hit(context, id, field);
    if (interaction.clicked && !values.empty()) {
        selected = (selected + 1) % values.size();
    }
    DrawDeckField(context, field, values[std::min(selected, values.size() - 1)]);
    return Icon(context, ui_theme::EditorIconRole::EditorChevronDown,
                {field.x + field.width - 17.0F, field.y + 5.0F, 12.0F, 12.0F},
                context.palette.textSecondary);
}

void DrawSceneDeckAxisFields(DrawContext& context, const EditorUiPreviewRect& deck, float y,
                             std::array<std::string_view, 3> values) {
    constexpr std::array<std::string_view, 3> kAxes{"X", "Y", "Z"};
    // Axis tint marks which component a field edits; kept muted so the three fields do
    // not outshout the section header. Full-strength RGB here read as three accents.
    const std::array colors{Srgb(186, 96, 96), Srgb(104, 160, 108), Srgb(98, 130, 186)};
    // Fit three fields between the deck's insets so they end flush with the rows above,
    // instead of running past the right edge on a 226px deck.
    constexpr float kGap = 5.0F;
    const float available = deck.width - kDeckInset * 2.0F;
    const float fieldWidth = (available - kGap * 2.0F) / 3.0F;
    float x = deck.x + kDeckInset;
    for (std::size_t index = 0; index < kAxes.size(); ++index) {
        const EditorUiPreviewRect field{x, y + 2.0F, fieldWidth, kDeckControlHeight};
        DrawDeckInsetControlSurface(context, field);
        TextVerticalCenter(context, field, kAxes[index], colors[index], 6.0F, kFontAnnotation);
        TextVerticalCenter(context, field, values[index], context.palette.text, 17.0F, kFontBody);
        x += fieldWidth + kGap;
    }
}

[[nodiscard]] auto DrawContextDeck(DrawContext& context, const EditorUiPreviewRect& deck,
                                   float headerHeight) -> Result<void> {
    Fill(context.drawList, deck, context.palette.panel, kWorkspacePanelRounding);

    const SceneToolDescriptor& activeTool =
        kSceneTools[std::min(context.state.selectedTool, kSceneTools.size() - 1)];
    const EditorUiPreviewRect header{deck.x, deck.y, deck.width, headerHeight};
    DrawPanelHeaderSurface(context, header);
    const Interaction headerInteraction = Hit(context, "collapse-context-deck", header);
    if (headerInteraction.clicked) {
        context.state.contextDeckOpen = false;
    }
    TextVerticalCenter(context, header, activeTool.label, context.palette.text, 10.0F,
                       kFontPanelTitle);
    const ImVec2 shortcutSize = Measure(context, activeTool.shortcut, kFontAnnotation);
    Text(context,
         {deck.x + deck.width - shortcutSize.x - 28.0F,
          deck.y + (headerHeight - shortcutSize.y) * 0.5F},
         activeTool.shortcut, context.palette.textMuted, kFontAnnotation);
    const ImU32 collapseColor =
        headerInteraction.hovered ? context.palette.textSecondary : context.palette.textMuted;
    const ImVec2 collapseCenter{deck.x + deck.width - 13.0F, deck.y + 13.0F};
    context.drawList.AddLine({collapseCenter.x + 2.0F, collapseCenter.y - 4.0F},
                             {collapseCenter.x - 2.0F, collapseCenter.y}, collapseColor, 1.0F);
    context.drawList.AddLine({collapseCenter.x - 2.0F, collapseCenter.y},
                             {collapseCenter.x + 2.0F, collapseCenter.y + 4.0F}, collapseColor,
                             1.0F);

    float y = deck.y + headerHeight;

    const std::size_t tool = std::min(context.state.selectedTool, kSceneTools.size() - 1);
    const float contentTop = y;
    if (ImGui::IsMouseHoveringRect({deck.x, contentTop},
                                   {deck.x + deck.width, deck.y + deck.height})) {
        context.state.deckScroll[tool] = std::clamp(
            context.state.deckScroll[tool] - ImGui::GetIO().MouseWheel * 28.0F, 0.0F, 420.0F);
    }
    y -= context.state.deckScroll[tool];
    context.drawList.PushClipRect({deck.x, contentTop}, {deck.x + deck.width, deck.y + deck.height},
                                  true);
    ImGui::PushID(static_cast<int>(tool));

    auto beginSection = [&](std::size_t section, std::string_view label) {
        y += 3.0F;
        ImGui::PushID(static_cast<int>(section));
        const Interaction interaction =
            Hit(context, "section-toggle", {deck.x, y, deck.width, 22.0F});
        ImGui::PopID();
        if (interaction.clicked) {
            context.state.toolSections[tool][section] = !context.state.toolSections[tool][section];
        }
        DrawDeckSectionHeader(context, deck.x, y, deck.width, label,
                              context.state.toolSections[tool][section]);
        y += 22.0F;
        return context.state.toolSections[tool][section];
    };
    auto cycle = [&](const char* id, std::string_view label,
                     std::span<const std::string_view> values,
                     std::size_t& selected) -> Result<void> {
        auto result = DrawSceneDeckCycleRow(context, deck, y, id, label, values, selected);
        y += 25.0F;
        return result;
    };
    auto toggle = [&](const char* id, std::string_view label, bool& value) {
        DrawSceneDeckToggleRow(context, deck, y, id, label, value);
        y += 25.0F;
    };
    auto help = [&](std::initializer_list<std::string_view> lines) {
        const float height = 7.0F + static_cast<float>(lines.size()) * 15.0F;
        float lineY = y + 6.0F;
        for (const auto line : lines) {
            Text(context, {deck.x + 12.0F, lineY}, line, context.palette.textMuted,
                 kFontAnnotation);
            lineY += 15.0F;
        }
        y += height;
    };
    constexpr std::array<std::string_view, 2> kInputModes{"Delta", "Absolute"};
    constexpr std::array<std::string_view, 4> kConstraints{"X", "Y", "Z", "Free"};

    if (Is(tool, SceneTool::Select)) {
        if (beginSection(0, "TOOL OPTIONS")) {
            constexpr std::array<std::string_view, 3> kScopes{"Object", "Prefab Root", "Parent"};
            auto result =
                cycle("selection-scope", "Selection Scope", kScopes, context.state.selectionScope);
            if (result.IsErr()) {
                ImGui::PopID();
                context.drawList.PopClipRect();
                return result;
            }
            DrawSceneDeckRowLabel(context, deck, y, "Marquee Mode");
            const EditorUiPreviewRect marqueeGroup{deck.x + 88.0F, y + 2.0F, deck.width - 98.0F,
                                                   22.0F};
            DrawDeckInsetControlSurface(context, marqueeGroup);
            if (DrawDeckSegmentButton(context, "marquee-intersect",
                                      {marqueeGroup.x, marqueeGroup.y, 66.0F, marqueeGroup.height},
                                      "Intersect", !context.state.marqueeContain)) {
                context.state.marqueeContain = false;
            }
            if (DrawDeckSegmentButton(context, "marquee-contain",
                                      {marqueeGroup.x + 67.0F, marqueeGroup.y,
                                       marqueeGroup.width - 67.0F, marqueeGroup.height},
                                      "Contain", context.state.marqueeContain)) {
                context.state.marqueeContain = true;
            }
            y += 25.0F;
            toggle("select-through", "Select Through", context.state.selectThrough);
            toggle("ignore-locked", "Ignore Locked", context.state.ignoreLocked);
            constexpr std::array<std::string_view, 6> kFilters{"Geometry", "Prefab", "Light",
                                                               "Camera",   "Volume", "Empty"};
            for (std::size_t i = 0; i < kFilters.size(); ++i) {
                DrawSceneDeckRowLabel(context, deck, y, kFilters[i]);
                const EditorUiPreviewRect filterToggle{deck.x + deck.width - 39.0F, y + 5.0F, 30.0F,
                                                       16.0F};
                ImGui::PushID(static_cast<int>(i));
                const Interaction filterHit = Hit(context, "selection-filter", filterToggle);
                ImGui::PopID();
                if (filterHit.clicked) {
                    context.state.selectionFilters[i] = !context.state.selectionFilters[i];
                }
                DrawSwitch(context, filterToggle, context.state.selectionFilters[i]);
                y += 25.0F;
            }
        }
        if (beginSection(3, "HELP")) {
            help(
                {"LMB select", "Shift add · Alt remove", "Drag empty space for marquee selection"});
        }
    } else if (tool >= static_cast<std::size_t>(SceneTool::Move) &&
               tool <= static_cast<std::size_t>(SceneTool::Pivot)) {
        if (beginSection(0, "TOOL OPTIONS")) {
            if (Is(tool, SceneTool::Move) || Is(tool, SceneTool::Transform) ||
                (Is(tool, SceneTool::Scale) && !context.state.scaleUniform)) {
                auto result =
                    cycle("constraint", "Constraint", kConstraints, context.state.constraint);
                if (result.IsErr()) {
                    ImGui::PopID();
                    context.drawList.PopClipRect();
                    return result;
                }
            } else if (Is(tool, SceneTool::Scale)) {
                DrawSceneDeckRowLabel(context, deck, y, "Constraint");
                const EditorUiPreviewRect disabledField{deck.x + 88.0F, y + 2.0F,
                                                        deck.width - 98.0F, 22.0F};
                Fill(context.drawList, disabledField, context.palette.control, 1.0F);
                HorizontalLine(
                    context.drawList, disabledField.x, disabledField.x + disabledField.width,
                    disabledField.y + disabledField.height - 1.0F, context.palette.border);
                TextVerticalCenter(context, disabledField, "Free",
                                   WithAlpha(context.palette.textMuted, 90), 7.0F, kFontBody);
                context.state.constraint = 3;
                y += 25.0F;
            }
            if (Is(tool, SceneTool::Move) || Is(tool, SceneTool::Transform)) {
                toggle("surface-align", "Surface Align", context.state.surfaceAlign);
                toggle("alt-drag-duplicate", "Alt Drag Duplicate", context.state.duplicateOnDrag);
            } else if (Is(tool, SceneTool::Scale)) {
                toggle("scale-uniform", "Uniform Scale", context.state.scaleUniform);
            } else if (Is(tool, SceneTool::Pivot)) {
                toggle("preserve-transform", "Preserve Transform", context.state.preserveTransform);
                // One action per row: these labels do not fit two-up at body size, and a
                // fixed width would clip or collide as soon as the text step changes.
                constexpr std::array<std::string_view, 4> kPivotActions{
                    "Center to Bounds", "Center to Selection", "Align to Object", "Reset Pivot"};
                for (std::size_t i = 0; i < kPivotActions.size(); ++i) {
                    ImGui::PushID(static_cast<int>(i));
                    [[maybe_unused]] const bool clicked =
                        DrawTextButton(context, "pivot-action",
                                       {deck.x + 9.0F, y + static_cast<float>(i) * 25.0F,
                                        deck.width - 18.0F, 22.0F},
                                       kPivotActions[i]);
                    ImGui::PopID();
                }
                y += static_cast<float>(kPivotActions.size()) * 25.0F + 4.0F;
            }
        }
        if (beginSection(1, "PRECISE INPUT")) {
            if (!Is(tool, SceneTool::Pivot)) {
                constexpr std::array<std::string_view, 2> kScaleInputs{"Factor", "Percent"};
                auto result = cycle("input-mode", "Input Mode",
                                    Is(tool, SceneTool::Scale)
                                        ? std::span<const std::string_view>(kScaleInputs)
                                        : std::span<const std::string_view>(kInputModes),
                                    context.state.inputMode);
                if (result.IsErr()) {
                    ImGui::PopID();
                    context.drawList.PopClipRect();
                    return result;
                }
            }
            const bool percent = Is(tool, SceneTool::Scale) && context.state.inputMode == 1;
            const std::string_view base =
                Is(tool, SceneTool::Scale) ? (percent ? "100%" : "1.00") : "0.00";
            DrawSceneDeckAxisFields(context, deck, y, {base, base, base});
            y += 27.0F;
            if (Is(tool, SceneTool::Scale)) {
                toggle("link-axes", "Link Axes", context.state.linkAxes);
            }
            y += 4.0F;
        }
        if (beginSection(2, "SNAPPING")) {
            if (Is(tool, SceneTool::Rotate)) {
                toggle("angle-snap", "Angle Snap", context.state.angleSnap);
                constexpr std::array<std::string_view, 7> kSteps{"1°",  "5°",  "10°", "15°",
                                                                 "30°", "45°", "90°"};
                auto result = cycle("angle-step", "Increment", kSteps, context.state.angleStep);
                if (result.IsErr()) {
                    ImGui::PopID();
                    context.drawList.PopClipRect();
                    return result;
                }
            } else if (Is(tool, SceneTool::Scale)) {
                toggle("scale-snap", "Scale Snap", context.state.animationSnap);
                DrawSceneDeckRowLabel(context, deck, y, "Increment");
                DrawField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F}, "10%");
                y += 25.0F;
            } else {
                toggle("grid-snap", "Grid", context.state.gridSnap);
                if (Is(tool, SceneTool::Pivot) || Is(tool, SceneTool::Transform)) {
                    toggle("angle-snap", "Angle", context.state.angleSnap);
                }
                toggle("vertex-snap", "Vertex", context.state.vertexSnap);
                toggle("surface-snap", "Surface", context.state.surfaceSnap);
                if (Is(tool, SceneTool::Move) || Is(tool, SceneTool::Transform)) {
                    toggle("preserve-offset", "Preserve Offset", context.state.preserveOffset);
                }
            }
        }
        if (beginSection(3, "HELP")) {
            if (Is(tool, SceneTool::Move)) {
                help({"LMB drag gizmo", "Shift precision", "Alt drag duplicate"});
            } else if (Is(tool, SceneTool::Rotate)) {
                help({"LMB drag ring", "Shift precision", "Ctrl snap temporarily"});
            } else if (Is(tool, SceneTool::Scale)) {
                help({"Drag center for uniform scale", "Drag axis for non-uniform scale",
                      "Shift precision"});
            } else if (Is(tool, SceneTool::Transform)) {
                help({"Drag arrow to move, ring to rotate", "Drag box handle to scale",
                      "Shift precision"});
            } else {
                help({"Drag pivot gizmo", "Hold V for vertex snap",
                      "Reset restores original pivot"});
            }
        }
    } else {
        if (beginSection(0, "TOOL OPTIONS")) {
            constexpr std::array<std::string_view, 5> kCategories{"Primitive", "Scene", "Light",
                                                                  "Utility", "Asset"};
            for (std::size_t i = 0; i < kCategories.size(); ++i) {
                const EditorUiPreviewRect categoryButton{
                    deck.x + 9.0F + static_cast<float>(i % 3) * 68.0F,
                    y + 2.0F + static_cast<float>(i / 3) * 25.0F, 65.0F, 22.0F};
                ImGui::PushID(static_cast<int>(i));
                if (DrawTextButton(context, "create-category", categoryButton, kCategories[i],
                                   context.state.createCategory == i)) {
                    context.state.createCategory = i;
                    context.state.createType = 0;
                }
                ImGui::PopID();
            }
            y += 55.0F;
            constexpr std::array<std::array<std::string_view, 4>, 5> kTypes{{
                {"Box", "Plane", "Sphere", "Cylinder"},
                {"Empty", "Camera", "", ""},
                {"Directional", "Point", "Spot", "Area"},
                {"Volume", "Spline", "", ""},
                {"Mesh", "Prefab", "", ""},
            }};
            constexpr std::array<std::array<ui_theme::EditorIconRole, 4>, 5> kTypeIcons{{
                {ui_theme::EditorIconRole::EditorCreateBox,
                 ui_theme::EditorIconRole::EditorCreatePlane,
                 ui_theme::EditorIconRole::EditorCreateSphere,
                 ui_theme::EditorIconRole::EditorCreateCylinder},
                {ui_theme::EditorIconRole::EditorEntity, ui_theme::EditorIconRole::EditorCamera,
                 ui_theme::EditorIconRole::EditorObject, ui_theme::EditorIconRole::EditorObject},
                {ui_theme::EditorIconRole::EditorLight, ui_theme::EditorIconRole::EditorLight,
                 ui_theme::EditorIconRole::EditorLight, ui_theme::EditorIconRole::EditorLight},
                {ui_theme::EditorIconRole::EditorVolume, ui_theme::EditorIconRole::EditorSpline,
                 ui_theme::EditorIconRole::EditorObject, ui_theme::EditorIconRole::EditorObject},
                {ui_theme::EditorIconRole::EditorMesh, ui_theme::EditorIconRole::EditorPrefab,
                 ui_theme::EditorIconRole::EditorObject, ui_theme::EditorIconRole::EditorObject},
            }};
            for (std::size_t i = 0; i < 4; ++i) {
                const auto label = kTypes[context.state.createCategory][i];
                if (label.empty()) {
                    continue;
                }
                const EditorUiPreviewRect typeButton{
                    deck.x + 9.0F + static_cast<float>(i % 2) * 104.0F,
                    y + static_cast<float>(i / 2) * 37.0F, 100.0F, 34.0F};
                ImGui::PushID(static_cast<int>(i));
                const Interaction typeInteraction = Hit(context, "create-type", typeButton);
                if (typeInteraction.clicked) {
                    context.state.createType = i;
                }
                ImGui::PopID();
                const bool selected = context.state.createType == i;
                DrawButtonBackground(context, typeButton, typeInteraction, selected, true);
                const auto typeIconRole = kTypeIcons[context.state.createCategory][i];
                const ImU32 typeIconTint =
                    typeIconRole == ui_theme::EditorIconRole::EditorEntity
                        ? 0xFFFFFFFFU
                        : (selected ? context.palette.text : context.palette.textSecondary);
                auto typeIcon =
                    Icon(context, typeIconRole,
                         {typeButton.x + 7.0F, typeButton.y + 7.0F, 20.0F, 20.0F}, typeIconTint);
                if (typeIcon.IsErr()) {
                    ImGui::PopID();
                    context.drawList.PopClipRect();
                    return typeIcon;
                }
                TextVerticalCenter(context, typeButton, label,
                                   selected ? context.palette.text : context.palette.textSecondary,
                                   33.0F, kFontBody);
            }
            y += 78.0F;
            constexpr std::array<std::string_view, 2> kPlacement{"Click", "Drag"};
            auto result =
                cycle("placement", "Placement", kPlacement, context.state.createPlacement);
            if (result.IsErr()) {
                ImGui::PopID();
                context.drawList.PopClipRect();
                return result;
            }
            constexpr std::array<std::string_view, 3> kOrigins{"Center", "Base", "Corner"};
            result = cycle("origin", "Origin", kOrigins, context.state.createOrigin);
            if (result.IsErr()) {
                ImGui::PopID();
                context.drawList.PopClipRect();
                return result;
            }
            constexpr std::array<std::string_view, 3> kParents{"Scene Root", "Selected Object",
                                                               "Selected Folder"};
            result = cycle("parent", "Parent", kParents, context.state.createParent);
            if (result.IsErr()) {
                ImGui::PopID();
                context.drawList.PopClipRect();
                return result;
            }
            toggle("create-align", "Align to Surface", context.state.surfaceAlign);
            toggle("create-auto-select", "Auto Select Created", context.state.autoSelectCreated);
        }
        if (beginSection(1, "PRECISE INPUT")) {
            const std::size_t category = context.state.createCategory;
            const std::size_t type = context.state.createType;
            if (category == 0 && type == 0) {
                DrawSceneDeckAxisFields(context, deck, y, {"100", "100", "100"});
                y += 27.0F;
                DrawSceneDeckRowLabel(context, deck, y, "Material");
                DrawField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F},
                          "Default Material  ...");
                y += 25.0F;
            } else if (category == 0 && type == 1) {
                DrawSceneDeckRowLabel(context, deck, y, "Width");
                DrawField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F}, "100");
                y += 25.0F;
                DrawSceneDeckRowLabel(context, deck, y, "Length");
                DrawField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F}, "100");
                y += 25.0F;
            } else if (category == 0 && type == 2) {
                DrawSceneDeckRowLabel(context, deck, y, "Radius");
                DrawField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F}, "50");
                y += 25.0F;
            } else if (category == 0 && type == 3) {
                constexpr std::array<std::pair<std::string_view, std::string_view>, 3> kCylinder{
                    std::pair{"Radius", "50"}, std::pair{"Height", "100"},
                    std::pair{"Sides", "16"}};
                for (const auto& [label, value] : kCylinder) {
                    DrawSceneDeckRowLabel(context, deck, y, label);
                    DrawField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F},
                              value);
                    y += 25.0F;
                }
            } else if (category == 1 || category == 2) {
                DrawSceneDeckRowLabel(context, deck, y, "Name");
                DrawField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F},
                          category == 1 ? (type == 0 ? "Empty" : "Camera") : "New Light");
                y += 25.0F;
            } else if (category == 3 && type == 0) {
                constexpr std::array<std::string_view, 3> kVolumeShapes{"Box", "Sphere", "Capsule"};
                auto result =
                    cycle("volume-shape", "Shape", kVolumeShapes, context.state.volumeShape);
                if (result.IsErr()) {
                    ImGui::PopID();
                    context.drawList.PopClipRect();
                    return result;
                }
                DrawSceneDeckAxisFields(context, deck, y, {"100", "100", "100"});
                y += 27.0F;
            } else if (category == 3) {
                DrawSceneDeckRowLabel(context, deck, y, "Spline Mode");
                DrawField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F}, "Open");
                y += 25.0F;
                DrawSceneDeckRowLabel(context, deck, y, "Tangent Mode");
                DrawField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F}, "Auto");
                y += 25.0F;
            } else {
                DrawSceneDeckRowLabel(context, deck, y, type == 0 ? "Mesh Asset" : "Prefab Asset");
                DrawField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F},
                          type == 0 ? "Select Mesh  ..." : "Select Prefab  ...");
                y += 25.0F;
                Text(context, {deck.x + 9.0F, y + 4.0F},
                     "Click, drag from Assets, clear, or locate", context.palette.textMuted,
                     kFontAnnotation);
                y += 25.0F;
            }
        }
        if (beginSection(2, "SNAPPING")) {
            toggle("create-grid", "Grid", context.state.gridSnap);
            toggle("create-vertex", "Vertex", context.state.vertexSnap);
            toggle("create-surface", "Surface", context.state.surfaceSnap);
        }
        if (beginSection(3, "HELP")) {
            help({"Choose an object type", "LMB place", "Esc cancel"});
        }
    }

    ImGui::PopID();
    context.drawList.PopClipRect();
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawPageDeckIdentity(DrawContext& context, const EditorUiPreviewRect& deck,
                                        std::string_view header, ui_theme::EditorIconRole iconRole,
                                        std::string_view toolLabel, std::string_view hint, float& y)
    -> Result<void> {
    Fill(context.drawList, deck, context.palette.panel, kWorkspacePanelRounding);

    constexpr float kHeaderHeight = 27.0F;
    DrawPanelHeaderSurface(context, {deck.x, deck.y, deck.width, kHeaderHeight});
    TextVerticalCenter(context, {deck.x, deck.y, deck.width, kHeaderHeight}, header,
                       context.palette.textSecondary, 10.0F, kFontPanelTitle);
    auto collapse =
        Icon(context, ui_theme::EditorIconRole::EditorChevronRight,
             {deck.x + deck.width - 20.0F, deck.y + 7.0F, 13.0F, 13.0F}, context.palette.textMuted);
    if (collapse.IsErr()) {
        return collapse;
    }

    y = deck.y + kHeaderHeight;
    const EditorUiPreviewRect identity{deck.x, y, deck.width, 56.0F};
    DrawFlatSurface(context, identity, context.palette.raised, 0.0F, false);
    const EditorUiPreviewRect identityIcon{deck.x + 10.0F, y + 9.0F, 38.0F, 38.0F};
    DrawInsetSurface(context, identityIcon);
    auto icon =
        Icon(context, iconRole, {identityIcon.x + 5.0F, identityIcon.y + 5.0F, 28.0F, 28.0F});
    if (icon.IsErr()) {
        return icon;
    }
    Text(context, {deck.x + 58.0F, y + 11.0F}, toolLabel, context.palette.text, kFontPanelTitle);
    Text(context, {deck.x + 58.0F, y + 31.0F}, hint, context.palette.textMuted, kFontAnnotation);
    y += 56.0F;
    return Result<void>::Ok();
}

void DrawDeckToggleRow(DrawContext& context, const EditorUiPreviewRect& deck, float y,
                       std::string_view label, const char* stableId, bool& value) {
    DrawDeckRowLabel(context, deck.x, y, label);
    const EditorUiPreviewRect toggle{deck.x + deck.width - 39.0F, y + 5.0F, 30.0F, 16.0F};
    const Interaction interaction = Hit(context, stableId, toggle);
    if (interaction.clicked) {
        value = !value;
    }
    DrawSwitch(context, toggle, value);
}

[[nodiscard]] auto DrawMaterialDeck(DrawContext& context, const EditorUiPreviewRect& deck)
    -> Result<void> {
    const PageToolDescriptor& tool =
        kMaterialTools[std::min(context.state.materialTool, kMaterialTools.size() - 1)];
    float y = 0.0F;
    auto identity = DrawPageDeckIdentity(context, deck, "MATERIAL DECK", tool.role, tool.label,
                                         "Node graph authoring context", y);
    if (identity.IsErr()) {
        return identity;
    }

    DrawSectionHeader(context, deck.x, y, deck.width, "NODE PALETTE");
    y += 28.0F;
    const EditorUiPreviewRect search{deck.x + 9.0F, y, deck.width - 18.0F, 23.0F};
    DrawInsetSurface(context, search);
    auto searchIcon =
        Icon(context, ui_theme::EditorIconRole::EditorSearch,
             {search.x + 5.0F, search.y + 4.0F, 14.0F, 14.0F}, context.palette.textMuted);
    if (searchIcon.IsErr()) {
        return searchIcon;
    }
    TextVerticalCenter(context, search, "Search nodes...", context.palette.textMuted, 24.0F,
                       kFontBody);
    y += 29.0F;
    constexpr std::array<std::pair<std::string_view, std::string_view>, 4> kCategories{
        std::pair{"Inputs", "12"}, std::pair{"Textures", "8"}, std::pair{"Math", "24"},
        std::pair{"Utility", "11"}};
    for (const auto& [label, count] : kCategories) {
        const EditorUiPreviewRect row{deck.x + 9.0F, y, deck.width - 18.0F, 23.0F};
        HorizontalLine(context.drawList, row.x, row.x + row.width, row.y + row.height - 1.0F,
                       WithAlpha(context.palette.divider, 64));
        auto chevron = Icon(context, ui_theme::EditorIconRole::EditorChevronRight,
                            {row.x + 2.0F, row.y + 6.0F, 11.0F, 11.0F}, context.palette.textMuted);
        if (chevron.IsErr()) {
            return chevron;
        }
        TextVerticalCenter(context, row, label, context.palette.textSecondary, 19.0F, kFontBody);
        TextVerticalCenter(context, row, count, context.palette.textMuted, row.width - 18.0F,
                           kFontBody);
        y += 23.0F;
    }
    y += 7.0F;

    DrawSectionHeader(context, deck.x, y, deck.width, "GRAPH SETTINGS");
    y += 25.0F;
    DrawDeckRowLabel(context, deck.x, y, "Domain");
    auto domain = DrawDropDownField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F},
                                    "Surface");
    if (domain.IsErr()) {
        return domain;
    }
    y += 25.0F;
    DrawDeckRowLabel(context, deck.x, y, "Blend");
    auto blend =
        DrawDropDownField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F}, "Opaque");
    if (blend.IsErr()) {
        return blend;
    }
    y += 25.0F;
    DrawDeckToggleRow(context, deck, y, "Live Preview", "material-live-preview",
                      context.state.materialLivePreview);
    y += 25.0F;
    DrawDeckToggleRow(context, deck, y, "Two Sided", "material-two-sided",
                      context.state.materialTwoSided);
    y += 34.0F;

    const EditorUiPreviewRect hint{deck.x + 9.0F, y, deck.width - 18.0F, 47.0F};
    DrawInsetSurface(context, hint);
    Text(context, {hint.x + 8.0F, hint.y + 8.0F}, "Drag from a pin to create a typed link.",
         context.palette.textMuted, kFontAnnotation);
    Text(context, {hint.x + 8.0F, hint.y + 25.0F}, "Compile errors stay attached to the node.",
         context.palette.textMuted, kFontAnnotation);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawAnimationDeck(DrawContext& context, const EditorUiPreviewRect& deck)
    -> Result<void> {
    const PageToolDescriptor& tool =
        kAnimationTools[std::min(context.state.animationTool, kAnimationTools.size() - 1)];
    float y = 0.0F;
    auto identity = DrawPageDeckIdentity(context, deck, "ANIMATION DECK", tool.role, tool.label,
                                         "Clip and rig editing context", y);
    if (identity.IsErr()) {
        return identity;
    }

    DrawSectionHeader(context, deck.x, y, deck.width, "ACTIVE CLIP");
    y += 25.0F;
    DrawDeckRowLabel(context, deck.x, y, "Clip");
    auto clip = DrawDropDownField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F},
                                  "AN_Foundry_Idle");
    if (clip.IsErr()) {
        return clip;
    }
    y += 25.0F;
    DrawDeckRowLabel(context, deck.x, y, "Rig");
    auto rig = DrawDropDownField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F},
                                 "SK_Worker");
    if (rig.IsErr()) {
        return rig;
    }
    y += 25.0F;
    DrawDeckRowLabel(context, deck.x, y, "Range");
    DrawField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F}, "0 — 120");
    y += 25.0F;
    DrawDeckRowLabel(context, deck.x, y, "Current");
    const std::string currentFrame = std::to_string(context.state.animationFrame);
    DrawField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F}, currentFrame);
    y += 32.0F;

    DrawSectionHeader(context, deck.x, y, deck.width, "KEYING");
    y += 25.0F;
    DrawDeckToggleRow(context, deck, y, "Auto Key", "animation-auto-key",
                      context.state.animationAutoKey);
    y += 25.0F;
    DrawDeckToggleRow(context, deck, y, "Frame Snap", "animation-frame-snap",
                      context.state.animationSnap);
    y += 25.0F;
    DrawDeckRowLabel(context, deck.x, y, "Interpolation");
    auto interpolation = DrawDropDownField(
        context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F}, "Auto Bezier");
    if (interpolation.IsErr()) {
        return interpolation;
    }
    y += 34.0F;

    const EditorUiPreviewRect hint{deck.x + 9.0F, y, deck.width - 18.0F, 47.0F};
    DrawInsetSurface(context, hint);
    Text(context, {hint.x + 8.0F, hint.y + 8.0F}, "Space plays · K inserts a key.",
         context.palette.textMuted, kFontAnnotation);
    Text(context, {hint.x + 8.0F, hint.y + 25.0F}, "Edits are scoped to AN_Foundry_Idle.",
         context.palette.textMuted, kFontAnnotation);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawProfilerDeck(DrawContext& context, const EditorUiPreviewRect& deck)
    -> Result<void> {
    const PageToolDescriptor& tool =
        kProfilerTools[std::min(context.state.profilerTool, kProfilerTools.size() - 1)];
    float y = 0.0F;
    auto identity =
        DrawPageDeckIdentity(context, deck, "CAPTURE DECK", tool.role, tool.label,
                             context.state.profilerCapturing ? "Recording live frame data"
                                                             : "Inspecting captured frame data",
                             y);
    if (identity.IsErr()) {
        return identity;
    }

    DrawSectionHeader(context, deck.x, y, deck.width, "SESSION");
    y += 30.0F;
    if (DrawTextButton(context, "profiler-capture", {deck.x + 9.0F, y, deck.width - 18.0F, 28.0F},
                       context.state.profilerCapturing ? "STOP CAPTURE" : "START CAPTURE",
                       context.state.profilerCapturing)) {
        context.state.profilerCapturing = !context.state.profilerCapturing;
    }
    y += 35.0F;
    DrawDeckRowLabel(context, deck.x, y, "Target");
    auto target =
        DrawDropDownField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F}, "Editor");
    if (target.IsErr()) {
        return target;
    }
    y += 25.0F;
    DrawDeckRowLabel(context, deck.x, y, "Window");
    auto window = DrawDropDownField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F},
                                    "Latest 5 sec");
    if (window.IsErr()) {
        return window;
    }
    y += 25.0F;
    DrawDeckRowLabel(context, deck.x, y, "Frame");
    const std::string frame = std::to_string(context.state.profilerFrame);
    DrawField(context, {deck.x + 88.0F, y + 2.0F, deck.width - 98.0F, 22.0F}, frame);
    y += 32.0F;

    DrawSectionHeader(context, deck.x, y, deck.width, "FILTERS");
    y += 28.0F;
    const EditorUiPreviewRect search{deck.x + 9.0F, y, deck.width - 18.0F, 23.0F};
    DrawInsetSurface(context, search);
    auto searchIcon =
        Icon(context, ui_theme::EditorIconRole::EditorSearch,
             {search.x + 5.0F, search.y + 4.0F, 14.0F, 14.0F}, context.palette.textMuted);
    if (searchIcon.IsErr()) {
        return searchIcon;
    }
    TextVerticalCenter(context, search, "Filter markers...", context.palette.textMuted, 24.0F,
                       kFontBody);
    y += 31.0F;
    constexpr std::array<std::string_view, 4> kBudgets{"Frame · 6.94 ms", "Game · 2.31 ms",
                                                       "Render · 3.18 ms", "GPU · 5.82 ms"};
    for (const std::string_view budget : kBudgets) {
        DrawDeckRowLabel(context, deck.x, y, budget);
        y += 25.0F;
    }
    return Result<void>::Ok();
}

// Quad order matches the layout cell order: top-left, top-right, bottom-left,
// bottom-right.  Index 0 doubles as the single-viewport label.
constexpr std::array<std::string_view, 4> kViewportCellLabels{"Perspective", "Top", "Front",
                                                              "Side"};

// Viewport overlays float directly on the rendered image: no plate, no border, no
// raised edge.  Readability on a bright frame comes from a 1px offset shadow, not
// from a background, so these never read as another chrome layer.
void OverlayText(DrawContext& context, ImVec2 position, std::string_view text, ImU32 color,
                 float fontSize = kFontBody) {
    Text(context, {position.x + 1.0F, position.y + 1.0F}, text,
         WithAlpha(context.palette.shadow, 190), fontSize);
    Text(context, position, text, color, fontSize);
}

[[nodiscard]] auto OverlayIcon(DrawContext& context, ui_theme::EditorIconRole role,
                               const EditorUiPreviewRect& rect, ImU32 tint = 0xFFFFFFFFU)
    -> Result<void> {
    auto shadow = Icon(context, role, {rect.x + 1.0F, rect.y + 1.0F, rect.width, rect.height},
                       WithAlpha(context.palette.shadow, 170));
    if (shadow.IsErr()) {
        return shadow;
    }
    return Icon(context, role, rect, tint);
}

[[nodiscard]] auto Intersects(const EditorUiPreviewRect& a, const EditorUiPreviewRect& b) noexcept
    -> bool {
    return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height &&
           b.y < a.y + a.height;
}

// Left-top overlay: what this cell is looking at.  Replaces the old chrome bar's
// Perspective/Lit/Show/Camera controls and the near-opaque plate that used to sit
// just below them saying the same thing.
//
// `reserved` is the global transport's rect.  In quad mode the transport straddles the
// vertical divider, so the right column's label row would start underneath it; the row
// is pushed clear instead of being special-cased per cell index.
[[nodiscard]] auto DrawViewportViewControls(DrawContext& context, const EditorUiPreviewRect& cell,
                                            std::string_view viewLabel, bool interactive,
                                            const EditorUiPreviewRect& reserved) -> Result<void> {
    struct ViewControl {
        std::string_view label;
        ui_theme::EditorIconRole icon;
        float width;
    };
    const std::array kViewControls{
        ViewControl{viewLabel, ui_theme::EditorIconRole::EditorView, 76.0F},
        ViewControl{"Lit", ui_theme::EditorIconRole::EditorShading, 40.0F},
        ViewControl{"Show", ui_theme::EditorIconRole::EditorVisibility, 46.0F},
        ViewControl{"Camera", ui_theme::EditorIconRole::EditorCamera, 56.0F},
    };
    const std::size_t count = interactive ? kViewControls.size() : 2U;
    float x = cell.x + 9.0F;
    float y = cell.y + 8.0F;

    // Total row extent, used to detect the transport overlap before drawing anything.
    float rowWidth = 0.0F;
    for (std::size_t index = 0; index < count; ++index) {
        rowWidth += kViewControls[index].width;
    }
    if (Intersects({x, y, rowWidth, 18.0F}, reserved)) {
        y = reserved.y + reserved.height + 6.0F;
    }

    for (std::size_t index = 0; index < count; ++index) {
        const EditorUiPreviewRect button{x, y, kViewControls[index].width, 18.0F};
        bool hovered = false;
        if (interactive) {
            ImGui::PushID(static_cast<int>(index));
            hovered = Hit(context, "viewport-menu", button).hovered;
            ImGui::PopID();
        }
        auto iconResult = OverlayIcon(
            context, kViewControls[index].icon, {button.x, button.y + 3.0F, 12.0F, 12.0F},
            hovered ? context.palette.text : context.palette.textSecondary);
        if (iconResult.IsErr()) {
            return iconResult;
        }
        const ImVec2 size = Measure(context, kViewControls[index].label, kFontBody);
        OverlayText(context, {button.x + 16.0F, button.y + (button.height - size.y) * 0.5F},
                    kViewControls[index].label,
                    hovered ? context.palette.text : context.palette.textSecondary);
        x += button.width;
    }
    return Result<void>::Ok();
}

// Bottom-left tool state + bottom-right frame stats for the active cell.
void DrawViewportHud(DrawContext& context, const EditorUiPreviewRect& cell) {
    const float hudY = cell.y + cell.height - 21.0F;
    OverlayText(context, {cell.x + 10.0F, hudY}, "SELECT", context.palette.accentHigh);
    OverlayText(context, {cell.x + 52.0F, hudY}, "OBJECT · WORLD  /  Grid 16 cm  Angle 15°",
                context.palette.textSecondary);

    constexpr std::array<std::string_view, 3> kStats{"144 FPS", "2.84 M tris", "1,126 draws"};
    float statsY = cell.y + cell.height - 55.0F;
    for (const std::string_view stat : kStats) {
        const ImVec2 size = Measure(context, stat, kFontBody);
        OverlayText(context, {cell.x + cell.width - size.x - 10.0F, statsY}, stat,
                    context.palette.textMuted);
        statsY += 15.0F;
    }
}

// Right-top overlay: viewport layout toggle + right panel toggle.  Global, so in
// quad mode it is drawn once over the whole viewport region rather than per cell.
[[nodiscard]] auto DrawViewportLayoutControls(DrawContext& context,
                                              const EditorUiPreviewRect& viewport) -> Result<void> {
    const bool quad = context.state.viewportQuad;
    const EditorUiPreviewRect layoutButton{viewport.x + viewport.width - 96.0F, viewport.y + 8.0F,
                                           56.0F, 18.0F};
    const Interaction layoutInteraction = Hit(context, "single-view", layoutButton);
    if (layoutInteraction.clicked) {
        context.state.viewportQuad = !quad;
    }
    auto layoutIcon = OverlayIcon(context, ui_theme::EditorIconRole::EditorViewportLayout,
                                  {layoutButton.x, layoutButton.y + 3.0F, 12.0F, 12.0F},
                                  layoutInteraction.hovered ? context.palette.text
                                                            : context.palette.textSecondary);
    if (layoutIcon.IsErr()) {
        return layoutIcon;
    }
    const std::string_view layoutLabel = quad ? "Quad" : "Single";
    const ImVec2 labelSize = Measure(context, layoutLabel, kFontBody);
    OverlayText(context, {layoutButton.x + 16.0F, layoutButton.y + (18.0F - labelSize.y) * 0.5F},
                layoutLabel,
                layoutInteraction.hovered ? context.palette.text : context.palette.textSecondary);

    const EditorUiPreviewRect panelButton{viewport.x + viewport.width - 30.0F, viewport.y + 8.0F,
                                          18.0F, 18.0F};
    const Interaction panelInteraction = Hit(context, "viewport-right-panel", panelButton);
    return OverlayIcon(context, ui_theme::EditorIconRole::EditorPanel,
                       {panelButton.x, panelButton.y + 2.0F, 14.0F, 14.0F},
                       panelInteraction.hovered ? context.palette.text
                                                : context.palette.textSecondary);
}

// Bounds of the transport group, so cell overlays can avoid drawing underneath it.
[[nodiscard]] auto ViewportTransportRect(const EditorUiPreviewRect& viewport) noexcept
    -> EditorUiPreviewRect {
    return {viewport.x + viewport.width * 0.5F - 33.0F, viewport.y + 6.0F, 67.0F, 21.0F};
}

// Transport is editor-global state, not a property of any one viewport cell, so it
// stays a single group centred over the whole viewport region.
[[nodiscard]] auto DrawViewportTransport(DrawContext& context, const EditorUiPreviewRect& viewport)
    -> Result<void> {
    const EditorUiPreviewRect group = ViewportTransportRect(viewport);
    const std::array transportRoles{ui_theme::EditorIconRole::EditorPlay,
                                    ui_theme::EditorIconRole::EditorPause,
                                    ui_theme::EditorIconRole::EditorStop};
    const std::array transportTints{context.palette.success, context.palette.warning,
                                    context.palette.error};
    for (std::size_t index = 0; index < transportRoles.size(); ++index) {
        const EditorUiPreviewRect button{group.x + static_cast<float>(index) * 23.0F, group.y,
                                         21.0F, 21.0F};
        ImGui::PushID(static_cast<int>(index));
        const Interaction interaction = Hit(context, "transport", button);
        ImGui::PopID();
        if (interaction.clicked) {
            if (index == 0) {
                context.state.transport = EditorUiPreviewTransportState::Playing;
            } else if (index == 1 &&
                       context.state.transport != EditorUiPreviewTransportState::Stopped) {
                context.state.transport = EditorUiPreviewTransportState::Paused;
            } else if (index == 2) {
                context.state.transport = EditorUiPreviewTransportState::Stopped;
            }
        }
        const bool active =
            (index == 0 && context.state.transport == EditorUiPreviewTransportState::Playing) ||
            (index == 1 && context.state.transport == EditorUiPreviewTransportState::Paused);
        const bool disabledPause =
            index == 1 && context.state.transport == EditorUiPreviewTransportState::Stopped;
        ImU32 tint = transportTints[index];
        if (disabledPause) {
            tint = context.palette.textMuted;
        } else if (!active && !interaction.hovered) {
            tint = WithAlpha(tint, 205);
        }
        auto iconResult = OverlayIcon(context, transportRoles[index],
                                      {button.x + 3.0F, button.y + 3.0F, 15.0F, 15.0F}, tint);
        if (iconResult.IsErr()) {
            return iconResult;
        }
    }
    return Result<void>::Ok();
}

// Defined further down with the work tray drawer it measures.
[[nodiscard]] auto WorkTrayDrawerTop(const DrawContext& context,
                                     const EditorUiPreviewLayout& layout) -> float;

[[nodiscard]] auto DrawViewport(DrawContext& context, const EditorUiPreviewLayout& layout,
                                float occludedBottom) -> Result<void> {
    Fill(context.drawList, layout.viewport, context.palette.canvas, kWorkspacePanelRounding);

    const std::size_t cellCount = context.state.viewportQuad ? layout.viewportCells.size() : 1U;
    const ImU32 cellBorder = WithAlpha(context.palette.borderStrong, 110);
    const std::size_t activeCell = std::min(context.state.activeViewportCell, cellCount - 1U);
    const EditorUiPreviewRect transportRect = ViewportTransportRect(layout.viewport);

    for (std::size_t index = 0; index < cellCount; ++index) {
        const EditorUiPreviewRect cell =
            context.state.viewportQuad ? layout.viewportCells[index] : layout.viewport;
        const bool active = index == activeCell;

        // Clicking anywhere in a cell makes it the active one.  Registered before the
        // overlay controls so those keep priority on their own rects.
        //
        // The hit rect stops at `occludedBottom`: the work tray drawer is painted over
        // the lower part of the viewport, and a full-cell invisible button would be
        // submitted first and swallow every click meant for the drawer's contents.
        if (context.state.viewportQuad) {
            const float hitBottom = std::min(cell.y + cell.height, occludedBottom);
            if (hitBottom > cell.y) {
                ImGui::PushID(static_cast<int>(index));
                if (Hit(context, "viewport-cell", {cell.x, cell.y, cell.width, hitBottom - cell.y})
                        .clicked) {
                    context.state.activeViewportCell = index;
                }
                ImGui::PopID();
            }
        }

        Stroke(context.drawList, cell,
               active && context.state.viewportQuad ? context.palette.accent : cellBorder,
               context.state.viewportQuad ? 0.0F : kWorkspacePanelRounding);

        auto viewControls = DrawViewportViewControls(context, cell, kViewportCellLabels[index],
                                                     active, transportRect);
        if (viewControls.IsErr()) {
            return viewControls;
        }
        if (active) {
            DrawViewportHud(context, cell);
        }
    }

    auto transport = DrawViewportTransport(context, layout.viewport);
    if (transport.IsErr()) {
        return transport;
    }
    return DrawViewportLayoutControls(context, layout.viewport);
}

void DrawMaterialNode(DrawContext& context, const EditorUiPreviewRect& rect, std::string_view title,
                      std::string_view subtitle, bool selected) {
    DrawFlatSurface(context, rect, context.palette.panel, 2.0F);
    if (selected) {
        Stroke(context.drawList, rect, context.palette.accent, 2.0F, 1.0F);
    }
    const EditorUiPreviewRect header{rect.x, rect.y, rect.width, 25.0F};
    Fill(context.drawList, header,
         selected ? context.palette.surfaceSelected : context.palette.raised, 2.0F);
    HorizontalLine(context.drawList, rect.x + 3.0F, rect.x + rect.width - 3.0F, rect.y + 24.0F,
                   context.palette.shadow);
    TextVerticalCenter(context, header, title,
                       selected ? context.palette.text : context.palette.textSecondary, 9.0F,
                       kFontBody);
    Text(context, {rect.x + 9.0F, rect.y + 36.0F}, subtitle, context.palette.textMuted,
         kFontAnnotation);
}

[[nodiscard]] auto DrawMaterialWorkspaceCanvas(DrawContext& context,
                                               const EditorUiPreviewLayout& layout)
    -> Result<void> {
    Fill(context.drawList, layout.viewport, context.palette.canvas, kWorkspacePanelRounding);
    DrawPanelHeaderSurface(context, layout.viewportToolbar);
    TextVerticalCenter(context, layout.viewportToolbar, "M_PaintedSteel_Worn", context.palette.text,
                       10.0F, kFontBody);
    TextVerticalCenter(context,
                       {layout.viewportToolbar.x + 174.0F, layout.viewportToolbar.y, 98.0F,
                        layout.viewportToolbar.height},
                       context.state.materialView == 0 ? "Graph  ·  100%" : "Preview  ·  Lit",
                       context.palette.textSecondary, 0.0F, kFontBody);
    constexpr std::string_view kCompile = "COMPILED · 0 ERRORS";
    const ImVec2 compileSize = Measure(context, kCompile, kFontBody);
    Text(context,
         {layout.viewportToolbar.x + layout.viewportToolbar.width - compileSize.x - 10.0F,
          layout.viewportToolbar.y + (layout.viewportToolbar.height - compileSize.y) * 0.5F},
         kCompile, context.palette.success, kFontBody);

    const EditorUiPreviewRect canvas{
        layout.viewport.x,
        layout.viewport.y + layout.viewportToolbar.height,
        layout.viewport.width,
        layout.viewport.height - layout.viewportToolbar.height,
    };
    Fill(context.drawList, canvas, Srgb(7, 10, 11));
    for (float x = canvas.x; x < canvas.x + canvas.width; x += 32.0F) {
        const bool major = static_cast<int>((x - canvas.x) / 32.0F) % 4 == 0;
        VerticalLine(context.drawList, x, canvas.y, canvas.y + canvas.height,
                     major ? WithAlpha(context.palette.borderStrong, 82)
                           : WithAlpha(context.palette.divider, 45));
    }
    for (float y = canvas.y; y < canvas.y + canvas.height; y += 32.0F) {
        const bool major = static_cast<int>((y - canvas.y) / 32.0F) % 4 == 0;
        HorizontalLine(context.drawList, canvas.x, canvas.x + canvas.width, y,
                       major ? WithAlpha(context.palette.borderStrong, 82)
                             : WithAlpha(context.palette.divider, 45));
    }

    if (context.state.materialView == 1) {
        const ImVec2 center{canvas.x + canvas.width * 0.5F, canvas.y + canvas.height * 0.48F};
        context.drawList.AddEllipseFilled({center.x, center.y + 172.0F}, {154.0F, 28.0F},
                                          Srgb(1, 2, 2, 225));
        context.drawList.AddCircleFilled(center, 146.0F, Srgb(31, 37, 39));
        context.drawList.AddCircleFilled({center.x - 23.0F, center.y - 26.0F}, 117.0F,
                                         Srgb(53, 62, 65));
        context.drawList.AddCircleFilled({center.x - 47.0F, center.y - 53.0F}, 72.0F,
                                         Srgb(77, 89, 92));
        context.drawList.AddCircleFilled({center.x - 66.0F, center.y - 71.0F}, 27.0F,
                                         Srgb(151, 163, 165, 145));
        context.drawList.AddCircle(center, 146.0F, context.palette.accentBorder, 0, 1.0F);
        Text(context, {canvas.x + 12.0F, canvas.y + 12.0F},
             context.state.materialLivePreview ? "LIVE MATERIAL PREVIEW" : "PREVIEW PAUSED",
             context.state.materialLivePreview ? context.palette.success : context.palette.warning,
             kFontBody);
        return Result<void>::Ok();
    }

    const std::array nodes{
        EditorUiPreviewRect{canvas.x + 76.0F, canvas.y + 104.0F, 156.0F, 86.0F},
        EditorUiPreviewRect{canvas.x + canvas.width * 0.42F, canvas.y + 167.0F, 122.0F, 72.0F},
        EditorUiPreviewRect{canvas.x + canvas.width - 252.0F, canvas.y + 112.0F, 178.0F, 150.0F},
    };
    constexpr std::array<std::string_view, 3> kNodeNames{"Painted Steel Texture", "Multiply",
                                                         "Material Output"};
    constexpr std::array<std::string_view, 3> kNodeSubtitles{"RGBA · sRGB", "A × B",
                                                             "Standard PBR"};
    for (std::size_t index = 0; index < nodes.size(); ++index) {
        ImGui::PushID(static_cast<int>(index));
        const Interaction interaction = Hit(context, "material-node", nodes[index]);
        ImGui::PopID();
        if (interaction.clicked) {
            context.state.materialNode = index;
        }
    }

    const ImVec2 textureOut{nodes[0].x + nodes[0].width, nodes[0].y + 55.0F};
    const ImVec2 multiplyIn{nodes[1].x, nodes[1].y + 42.0F};
    const ImVec2 multiplyOut{nodes[1].x + nodes[1].width, nodes[1].y + 42.0F};
    const ImVec2 outputIn{nodes[2].x, nodes[2].y + 55.0F};
    context.drawList.AddBezierCubic(textureOut, {textureOut.x + 70.0F, textureOut.y},
                                    {multiplyIn.x - 70.0F, multiplyIn.y}, multiplyIn,
                                    Srgb(222, 104, 31), 2.0F);
    context.drawList.AddBezierCubic(multiplyOut, {multiplyOut.x + 66.0F, multiplyOut.y},
                                    {outputIn.x - 66.0F, outputIn.y}, outputIn, Srgb(222, 104, 31),
                                    2.0F);

    for (std::size_t index = 0; index < nodes.size(); ++index) {
        DrawMaterialNode(context, nodes[index], kNodeNames[index], kNodeSubtitles[index],
                         context.state.materialNode == index);
    }
    context.drawList.AddCircleFilled(textureOut, 4.0F, Srgb(231, 117, 39));
    context.drawList.AddCircleFilled(multiplyIn, 4.0F, Srgb(231, 117, 39));
    context.drawList.AddCircleFilled(multiplyOut, 4.0F, Srgb(231, 117, 39));
    context.drawList.AddCircleFilled(outputIn, 4.0F, Srgb(231, 117, 39));
    Text(context, {nodes[2].x + 12.0F, nodes[2].y + 38.0F}, "Base Color",
         context.palette.textSecondary, kFontBody);
    Text(context, {nodes[2].x + 12.0F, nodes[2].y + 58.0F}, "Roughness   0.42",
         context.palette.textMuted, kFontAnnotation);
    Text(context, {nodes[2].x + 12.0F, nodes[2].y + 78.0F}, "Metallic      0.78",
         context.palette.textMuted, kFontAnnotation);
    Text(context, {canvas.x + 10.0F, canvas.y + canvas.height - 21.0F},
         "3 nodes · 2 links · 7 instructions", context.palette.textMuted, kFontAnnotation);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawMaterialRightSide(DrawContext& context, const EditorUiPreviewLayout& layout)
    -> Result<void> {
    const EditorUiPreviewRect& parameters = layout.scenePanel;
    Fill(context.drawList, parameters, context.palette.panel, kWorkspacePanelRounding);
    DrawPanelHeaderSurface(context, {parameters.x, parameters.y, parameters.width, 27.0F});
    TextVerticalCenter(context, {parameters.x, parameters.y, parameters.width, 27.0F},
                       "MATERIAL PARAMETERS", context.palette.textSecondary, 10.0F,
                       kFontPanelTitle);
    float y = parameters.y + 34.0F;
    constexpr std::array<std::pair<std::string_view, std::string_view>, 5> kParameters{
        std::pair{"Base Color", "Texture"}, std::pair{"Roughness", "0.42"},
        std::pair{"Metallic", "0.78"},      std::pair{"Normal", "Enabled"},
        std::pair{"UV Scale", "1.00"},
    };
    for (const auto& [label, value] : kParameters) {
        const EditorUiPreviewRect row{parameters.x + 8.0F, y, parameters.width - 16.0F, 28.0F};
        HorizontalLine(context.drawList, row.x, row.x + row.width, row.y + row.height - 1.0F,
                       WithAlpha(context.palette.divider, 64));
        TextVerticalCenter(context, row, label, context.palette.textSecondary, 0.0F, kFontBody);
        const ImVec2 valueSize = Measure(context, value, kFontBody);
        Text(context, {row.x + row.width - valueSize.x, row.y + (row.height - valueSize.y) * 0.5F},
             value, context.palette.text, kFontBody);
        y += 28.0F;
    }

    const EditorUiPreviewRect& inspector = layout.contextInspector;
    Fill(context.drawList, inspector, context.palette.panel, kWorkspacePanelRounding);
    DrawPanelHeaderSurface(context, {inspector.x, inspector.y, inspector.width, 27.0F});
    TextVerticalCenter(context, {inspector.x, inspector.y, inspector.width, 27.0F},
                       "NODE INSPECTOR", context.palette.textSecondary, 10.0F, kFontPanelTitle);

    constexpr std::array<std::string_view, 3> kNodeNames{"Painted Steel Texture", "Multiply",
                                                         "Material Output"};
    const std::size_t nodeIndex = std::min(context.state.materialNode, kNodeNames.size() - 1);
    y = inspector.y + 35.0F;
    const EditorUiPreviewRect identity{inspector.x + 8.0F, y, inspector.width - 16.0F, 48.0F};
    DrawFlatSurface(context, identity, context.palette.raised);
    auto nodeIcon = Icon(context, ui_theme::EditorIconRole::EditorMaterialTool,
                         {identity.x + 9.0F, identity.y + 11.0F, 26.0F, 26.0F});
    if (nodeIcon.IsErr()) {
        return nodeIcon;
    }
    Text(context, {identity.x + 44.0F, identity.y + 9.0F}, kNodeNames[nodeIndex],
         context.palette.text, kFontBody);
    Text(context, {identity.x + 44.0F, identity.y + 27.0F}, "Graph Node · Compiled",
         context.palette.success, kFontBody);
    y += 57.0F;
    DrawSectionHeader(context, inspector.x, y, inspector.width, "PROPERTIES");
    y += 28.0F;
    DrawDeckRowLabel(context, inspector.x, y, "Type");
    auto type =
        DrawDropDownField(context, {inspector.x + 84.0F, y + 2.0F, inspector.width - 94.0F, 23.0F},
                          nodeIndex == 2 ? "Material" : (nodeIndex == 1 ? "Float3" : "Texture2D"));
    if (type.IsErr()) {
        return type;
    }
    y += 29.0F;
    DrawDeckRowLabel(context, inspector.x, y, "Preview");
    DrawField(context, {inspector.x + 84.0F, y + 2.0F, inspector.width - 94.0F, 23.0F},
              nodeIndex == 2 ? "Surface" : "Enabled");
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawAnimationWorkspaceCanvas(DrawContext& context,
                                                const EditorUiPreviewLayout& layout)
    -> Result<void> {
    Fill(context.drawList, layout.viewport, context.palette.canvas, kWorkspacePanelRounding);
    DrawPanelHeaderSurface(context, layout.viewportToolbar);
    TextVerticalCenter(context, layout.viewportToolbar, "AN_Foundry_Idle", context.palette.text,
                       10.0F, kFontBody);
    TextVerticalCenter(context,
                       {layout.viewportToolbar.x + 142.0F, layout.viewportToolbar.y, 88.0F,
                        layout.viewportToolbar.height},
                       "30 fps · 0—120", context.palette.textSecondary, 0.0F, kFontBody);

    const float centerX = layout.viewportToolbar.x + layout.viewportToolbar.width * 0.5F;
    const std::array roles{ui_theme::EditorIconRole::EditorPlay,
                           ui_theme::EditorIconRole::EditorPause,
                           ui_theme::EditorIconRole::EditorStop};
    const std::array tints{context.palette.success, context.palette.warning, context.palette.error};
    for (std::size_t index = 0; index < roles.size(); ++index) {
        const EditorUiPreviewRect button{centerX - 39.0F + static_cast<float>(index) * 27.0F,
                                         layout.viewportToolbar.y + 1.5F, 25.0F, 25.0F};
        ImGui::PushID(static_cast<int>(index));
        const Interaction interaction = Hit(context, "animation-transport", button);
        ImGui::PopID();
        if (interaction.clicked) {
            if (index == 0) {
                context.state.transport = EditorUiPreviewTransportState::Playing;
            } else if (index == 1 &&
                       context.state.transport != EditorUiPreviewTransportState::Stopped) {
                context.state.transport = EditorUiPreviewTransportState::Paused;
            } else if (index == 2) {
                context.state.transport = EditorUiPreviewTransportState::Stopped;
            }
        }
        const bool active =
            (index == 0 && context.state.transport == EditorUiPreviewTransportState::Playing) ||
            (index == 1 && context.state.transport == EditorUiPreviewTransportState::Paused);
        DrawButtonBackground(context, button, interaction, active);
        const bool disabled =
            index == 1 && context.state.transport == EditorUiPreviewTransportState::Stopped;
        auto icon = Icon(context, roles[index], {button.x + 5.0F, button.y + 5.0F, 15.0F, 15.0F},
                         disabled ? context.palette.textMuted : tints[index]);
        if (icon.IsErr()) {
            return icon;
        }
    }

    const EditorUiPreviewRect content{
        layout.viewport.x,
        layout.viewport.y + layout.viewportToolbar.height,
        layout.viewport.width,
        layout.viewport.height - layout.viewportToolbar.height,
    };
    const float previewHeight = std::max(250.0F, content.height * 0.48F);
    const EditorUiPreviewRect preview{content.x, content.y, content.width, previewHeight};
    Fill(context.drawList, preview, Srgb(7, 10, 11));
    const float horizon = preview.y + preview.height * 0.72F;
    for (float x = preview.x; x < preview.x + preview.width; x += 48.0F) {
        context.drawList.AddLine(
            {x, preview.y + preview.height},
            {preview.x + preview.width * 0.5F + (x - (preview.x + preview.width * 0.5F)) * 0.18F,
             horizon},
            WithAlpha(context.palette.borderStrong, 65));
    }
    for (float y = horizon; y < preview.y + preview.height; y += 28.0F) {
        HorizontalLine(context.drawList, preview.x, preview.x + preview.width, y,
                       WithAlpha(context.palette.borderStrong, 65));
    }
    const ImVec2 root{preview.x + preview.width * 0.5F, preview.y + preview.height * 0.72F};
    const ImVec2 pelvis{root.x, root.y - 58.0F};
    const ImVec2 chest{root.x, root.y - 126.0F};
    const ImVec2 head{root.x, root.y - 174.0F};
    const std::array bonePairs{
        std::pair{root, pelvis},
        std::pair{pelvis, chest},
        std::pair{chest, head},
        std::pair{chest, ImVec2{chest.x - 72.0F, chest.y + 28.0F}},
        std::pair{chest, ImVec2{chest.x + 72.0F, chest.y + 28.0F}},
        std::pair{pelvis, ImVec2{pelvis.x - 46.0F, root.y + 8.0F}},
        std::pair{pelvis, ImVec2{pelvis.x + 46.0F, root.y + 8.0F}},
    };
    for (const auto& [from, to] : bonePairs) {
        context.drawList.AddLine(from, to, Srgb(132, 153, 154), 5.0F);
        context.drawList.AddLine(from, to, Srgb(78, 93, 95), 2.0F);
        context.drawList.AddCircleFilled(from, 5.0F, context.palette.accentHigh);
        context.drawList.AddCircleFilled(to, 5.0F, context.palette.accentHigh);
    }
    Text(context, {preview.x + 10.0F, preview.y + 10.0F}, "RIG PREVIEW · SK_Worker",
         context.palette.textMuted, kFontAnnotation);

    const EditorUiPreviewRect timeline{content.x, content.y + previewHeight + 3.0F, content.width,
                                       content.height - previewHeight - 3.0F};
    Fill(context.drawList, timeline, context.palette.inset);
    HorizontalLine(context.drawList, timeline.x, timeline.x + timeline.width, timeline.y,
                   context.palette.borderStrong);
    constexpr float kTrackHeaderWidth = 126.0F;
    constexpr float kRulerHeight = 24.0F;
    Fill(context.drawList, {timeline.x, timeline.y, kTrackHeaderWidth, timeline.height},
         context.palette.chrome);
    VerticalLine(context.drawList, timeline.x + kTrackHeaderWidth, timeline.y,
                 timeline.y + timeline.height, context.palette.borderStrong);
    TextVerticalCenter(context, {timeline.x, timeline.y, kTrackHeaderWidth, kRulerHeight},
                       context.state.animationView == 0 ? "DOPE SHEET" : "CURVE EDITOR",
                       context.palette.textSecondary, 8.0F, kFontBody);

    const float rulerX = timeline.x + kTrackHeaderWidth;
    const float rulerWidth = timeline.width - kTrackHeaderWidth;
    for (std::size_t frame = 0; frame <= 120; frame += 10) {
        const float x = rulerX + rulerWidth * (static_cast<float>(frame) / 120.0F);
        VerticalLine(context.drawList, x, timeline.y, timeline.y + timeline.height,
                     frame % 30 == 0 ? WithAlpha(context.palette.borderStrong, 105)
                                     : WithAlpha(context.palette.divider, 62));
        if (frame % 30 == 0) {
            Text(context, {x + 3.0F, timeline.y + 7.0F}, std::to_string(frame),
                 context.palette.textMuted, kFontAnnotation);
        }
    }

    constexpr std::array<std::string_view, 5> kTracks{"Root Motion", "Pelvis", "Spine", "Arm_R",
                                                      "Tank_Handle"};
    constexpr std::array<std::array<std::size_t, 5>, 5> kKeys{
        std::array<std::size_t, 5>{0, 30, 60, 90, 120},
        std::array<std::size_t, 5>{0, 24, 48, 72, 120},
        std::array<std::size_t, 5>{0, 36, 60, 84, 120},
        std::array<std::size_t, 5>{0, 18, 48, 78, 120},
        std::array<std::size_t, 5>{0, 42, 48, 66, 120},
    };
    constexpr float kRowHeight = 25.0F;
    for (std::size_t track = 0; track < kTracks.size(); ++track) {
        const float rowY = timeline.y + kRulerHeight + static_cast<float>(track) * kRowHeight;
        const EditorUiPreviewRect row{timeline.x, rowY, timeline.width, kRowHeight};
        if (context.state.animationTrack == track) {
            Fill(context.drawList, row, WithAlpha(context.palette.surfaceSelected, 180));
        }
        HorizontalLine(context.drawList, timeline.x, timeline.x + timeline.width,
                       rowY + kRowHeight - 1.0F, WithAlpha(context.palette.divider, 85));
        TextVerticalCenter(context, {timeline.x, rowY, kTrackHeaderWidth, kRowHeight},
                           kTracks[track], context.palette.textSecondary, 8.0F, kFontBody);

        if (context.state.animationView == 1) {
            const float baseY = rowY + kRowHeight * 0.5F;
            context.drawList.AddBezierCubic(
                {rulerX, baseY + 5.0F}, {rulerX + rulerWidth * 0.28F, baseY - 11.0F},
                {rulerX + rulerWidth * 0.72F, baseY + 11.0F}, {rulerX + rulerWidth, baseY - 5.0F},
                track % 3 == 0 ? Srgb(226, 91, 91)
                               : (track % 3 == 1 ? Srgb(103, 201, 110) : Srgb(91, 145, 225)),
                1.5F);
            continue;
        }

        for (const std::size_t frame : kKeys[track]) {
            const float x = rulerX + rulerWidth * (static_cast<float>(frame) / 120.0F);
            const EditorUiPreviewRect hitRect{x - 6.0F, rowY + 6.0F, 12.0F, 12.0F};
            ImGui::PushID(static_cast<int>(track * 1000 + frame));
            const Interaction interaction = Hit(context, "animation-key", hitRect);
            ImGui::PopID();
            if (interaction.clicked) {
                context.state.animationTrack = track;
                context.state.animationFrame = frame;
            }
            const ImU32 color =
                context.state.animationFrame == frame && context.state.animationTrack == track
                    ? context.palette.accentHigh
                    : (interaction.hovered ? context.palette.text : context.palette.textSecondary);
            const std::array<ImVec2, 4> diamond{
                ImVec2{x, rowY + 7.0F}, ImVec2{x + 5.0F, rowY + 12.0F}, ImVec2{x, rowY + 17.0F},
                ImVec2{x - 5.0F, rowY + 12.0F}};
            context.drawList.AddConvexPolyFilled(diamond.data(), 4, color);
        }
    }
    const float playheadX =
        rulerX + rulerWidth * (static_cast<float>(context.state.animationFrame) / 120.0F);
    VerticalLine(context.drawList, playheadX, timeline.y, timeline.y + timeline.height,
                 context.palette.accent, 1.5F);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawAnimationRightSide(DrawContext& context, const EditorUiPreviewLayout& layout)
    -> Result<void> {
    const EditorUiPreviewRect& tracks = layout.scenePanel;
    Fill(context.drawList, tracks, context.palette.panel, kWorkspacePanelRounding);
    DrawPanelHeaderSurface(context, {tracks.x, tracks.y, tracks.width, 27.0F});
    TextVerticalCenter(context, {tracks.x, tracks.y, tracks.width, 27.0F}, "RIG TRACKS",
                       context.palette.textSecondary, 10.0F, kFontPanelTitle);
    constexpr std::array<std::string_view, 5> kTracks{"Root Motion", "Pelvis", "Spine", "Arm_R",
                                                      "Tank_Handle"};
    float y = tracks.y + 34.0F;
    for (std::size_t index = 0; index < kTracks.size(); ++index) {
        const EditorUiPreviewRect row{tracks.x, y, tracks.width, 26.0F};
        ImGui::PushID(static_cast<int>(index));
        const Interaction interaction = Hit(context, "rig-track", row);
        ImGui::PopID();
        if (interaction.clicked) {
            context.state.animationTrack = index;
        }
        const bool active = context.state.animationTrack == index;
        if (active) {
            Fill(context.drawList, row, context.palette.surfaceSelected);
            Fill(context.drawList, {row.x, row.y, 2.0F, row.height}, context.palette.accent);
        } else if (interaction.hovered) {
            Fill(context.drawList, row, context.palette.raised);
        }
        auto icon = Icon(context, ui_theme::EditorIconRole::EditorAnimation,
                         {row.x + 10.0F, row.y + 5.0F, 16.0F, 16.0F},
                         active ? context.palette.text : 0xFFFFFFFFU);
        if (icon.IsErr()) {
            return icon;
        }
        TextVerticalCenter(context, row, kTracks[index],
                           active ? context.palette.text : context.palette.textSecondary, 34.0F,
                           kFontBody);
        y += 26.0F;
    }

    const EditorUiPreviewRect& inspector = layout.contextInspector;
    Fill(context.drawList, inspector, context.palette.panel, kWorkspacePanelRounding);
    DrawPanelHeaderSurface(context, {inspector.x, inspector.y, inspector.width, 27.0F});
    TextVerticalCenter(context, {inspector.x, inspector.y, inspector.width, 27.0F}, "KEY INSPECTOR",
                       context.palette.textSecondary, 10.0F, kFontPanelTitle);
    const std::size_t trackIndex = std::min(context.state.animationTrack, kTracks.size() - 1);
    y = inspector.y + 36.0F;
    Text(context, {inspector.x + 10.0F, y}, kTracks[trackIndex], context.palette.text, kFontBody);
    Text(context, {inspector.x + 10.0F, y + 18.0F}, "Transform Track", context.palette.textMuted,
         kFontAnnotation);
    y += 48.0F;
    DrawSectionHeader(context, inspector.x, y, inspector.width, "KEYFRAME");
    y += 28.0F;
    DrawDeckRowLabel(context, inspector.x, y, "Frame");
    DrawField(context, {inspector.x + 84.0F, y + 2.0F, inspector.width - 94.0F, 23.0F},
              std::to_string(context.state.animationFrame));
    y += 29.0F;
    DrawDeckRowLabel(context, inspector.x, y, "Time");
    const float seconds = static_cast<float>(context.state.animationFrame) / 30.0F;
    const std::string time = std::to_string(seconds).substr(0, 4) + " s";
    DrawField(context, {inspector.x + 84.0F, y + 2.0F, inspector.width - 94.0F, 23.0F}, time);
    y += 29.0F;
    DrawDeckRowLabel(context, inspector.x, y, "Interpolation");
    auto interpolation = DrawDropDownField(
        context, {inspector.x + 84.0F, y + 2.0F, inspector.width - 94.0F, 23.0F}, "Auto Bezier");
    if (interpolation.IsErr()) {
        return interpolation;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawProfilerWorkspaceCanvas(DrawContext& context,
                                               const EditorUiPreviewLayout& layout)
    -> Result<void> {
    Fill(context.drawList, layout.viewport, context.palette.canvas, kWorkspacePanelRounding);
    DrawPanelHeaderSurface(context, layout.viewportToolbar);
    TextVerticalCenter(context, layout.viewportToolbar, "FRAME CAPTURE · Editor",
                       context.palette.text, 10.0F, kFontBody);
    TextVerticalCenter(context,
                       {layout.viewportToolbar.x + 174.0F, layout.viewportToolbar.y, 112.0F,
                        layout.viewportToolbar.height},
                       context.state.profilerCapturing ? "LIVE · 144 Hz" : "CAPTURED · 5 sec",
                       context.state.profilerCapturing ? context.palette.success
                                                       : context.palette.textSecondary,
                       0.0F, kFontBody);
    constexpr std::string_view kBudget = "FRAME BUDGET · 6.94 / 16.67 ms";
    const ImVec2 budgetSize = Measure(context, kBudget, kFontBody);
    Text(context,
         {layout.viewportToolbar.x + layout.viewportToolbar.width - budgetSize.x - 10.0F,
          layout.viewportToolbar.y + (layout.viewportToolbar.height - budgetSize.y) * 0.5F},
         kBudget, context.palette.textMuted, kFontAnnotation);

    const EditorUiPreviewRect content{
        layout.viewport.x,
        layout.viewport.y + layout.viewportToolbar.height,
        layout.viewport.width,
        layout.viewport.height - layout.viewportToolbar.height,
    };
    Fill(context.drawList, content, Srgb(7, 9, 10));
    const EditorUiPreviewRect graph{content.x + 10.0F, content.y + 14.0F, content.width - 20.0F,
                                    238.0F};
    DrawInsetSurface(context, graph);
    constexpr std::array<std::string_view, 3> kDomains{"CPU FRAME TIME", "GPU FRAME TIME",
                                                       "MEMORY PRESSURE"};
    const std::size_t domain = std::min(context.state.profilerDomain, kDomains.size() - 1);
    Text(context, {graph.x + 10.0F, graph.y + 8.0F}, kDomains[domain],
         context.palette.textSecondary, kFontBody);

    constexpr std::size_t kFirstFrame = 1190;
    constexpr std::size_t kFrameCount = 48;
    const float plotTop = graph.y + 34.0F;
    const float plotBottom = graph.y + graph.height - 28.0F;
    const float plotHeight = plotBottom - plotTop;
    const float frameWidth = (graph.width - 20.0F) / static_cast<float>(kFrameCount);
    for (int line = 0; line <= 4; ++line) {
        const float y = plotBottom - plotHeight * (static_cast<float>(line) / 4.0F);
        HorizontalLine(context.drawList, graph.x + 10.0F, graph.x + graph.width - 10.0F, y,
                       WithAlpha(context.palette.borderStrong, line == 2 ? 92 : 52));
    }
    const float budgetY = plotBottom - plotHeight * 0.72F;
    HorizontalLine(context.drawList, graph.x + 10.0F, graph.x + graph.width - 10.0F, budgetY,
                   WithAlpha(context.palette.warning, 130));
    Text(context, {graph.x + graph.width - 75.0F, budgetY - 12.0F},
         domain == 2 ? "3.5 GB" : "16.67 ms", context.palette.warning, kFontBody);

    for (std::size_t sample = 0; sample < kFrameCount; ++sample) {
        const std::size_t frame = kFirstFrame + sample;
        const float wave = 0.38F + 0.18F * std::sin(static_cast<float>(sample) * 0.47F) +
                           0.09F * std::sin(static_cast<float>(sample) * 1.31F);
        const float domainLift = domain == 1 ? 0.08F : (domain == 2 ? 0.2F : 0.0F);
        const float normalized = std::clamp(wave + domainLift, 0.08F, 0.93F);
        const float x = graph.x + 10.0F + static_cast<float>(sample) * frameWidth;
        const EditorUiPreviewRect hitRect{x, plotTop, std::max(3.0F, frameWidth - 1.0F),
                                          plotHeight};
        ImGui::PushID(static_cast<int>(frame));
        const Interaction interaction = Hit(context, "profiler-frame", hitRect);
        ImGui::PopID();
        if (interaction.clicked) {
            context.state.profilerFrame = frame;
        }
        const bool selected = context.state.profilerFrame == frame;
        const ImU32 barColor =
            selected ? context.palette.accentHigh
                     : (domain == 0 ? Srgb(189, 115, 58)
                                    : (domain == 1 ? Srgb(88, 156, 112) : Srgb(76, 124, 166)));
        Fill(context.drawList,
             {x, plotBottom - plotHeight * normalized, std::max(2.0F, frameWidth - 1.5F),
              plotHeight * normalized},
             interaction.hovered ? context.palette.textSecondary : barColor, 1.0F);
        if (selected) {
            VerticalLine(context.drawList, x + frameWidth * 0.5F, plotTop, plotBottom,
                         WithAlpha(context.palette.accent, 160));
        }
    }
    Text(context, {graph.x + 10.0F, graph.y + graph.height - 18.0F}, "1190",
         context.palette.textMuted, kFontAnnotation);
    Text(context, {graph.x + graph.width - 31.0F, graph.y + graph.height - 18.0F}, "1237",
         context.palette.textMuted, kFontAnnotation);

    const EditorUiPreviewRect lanes{content.x + 10.0F, graph.y + graph.height + 10.0F,
                                    content.width - 20.0F,
                                    content.y + content.height - (graph.y + graph.height) - 20.0F};
    DrawInsetSurface(context, lanes);
    constexpr float kLaneLabelWidth = 116.0F;
    constexpr std::array<std::string_view, 5> kLaneNames{"Main Thread", "Render Thread",
                                                         "Job Workers", "RHI Submit", "GPU"};
    const std::array laneColors{Srgb(181, 104, 52), Srgb(75, 132, 170), Srgb(92, 141, 102),
                                Srgb(145, 105, 164), Srgb(191, 155, 71)};
    const float laneHeight = std::min(31.0F, (lanes.height - 28.0F) / kLaneNames.size());
    Text(context, {lanes.x + 8.0F, lanes.y + 8.0F}, "FRAME LANES", context.palette.textSecondary,
         kFontBody);
    for (std::size_t lane = 0; lane < kLaneNames.size(); ++lane) {
        const float y = lanes.y + 26.0F + static_cast<float>(lane) * laneHeight;
        TextVerticalCenter(context, {lanes.x, y, kLaneLabelWidth, laneHeight}, kLaneNames[lane],
                           context.palette.textMuted, 8.0F, kFontBody);
        HorizontalLine(context.drawList, lanes.x, lanes.x + lanes.width, y + laneHeight - 1.0F,
                       WithAlpha(context.palette.divider, 78));
        const float laneX = lanes.x + kLaneLabelWidth;
        const float available = lanes.width - kLaneLabelWidth - 10.0F;
        constexpr std::array<float, 4> kStarts{0.03F, 0.26F, 0.51F, 0.77F};
        constexpr std::array<float, 4> kWidths{0.18F, 0.19F, 0.21F, 0.16F};
        for (std::size_t block = 0; block < kStarts.size(); ++block) {
            Fill(context.drawList,
                 {laneX + available * kStarts[block], y + 5.0F,
                  available * kWidths[(block + lane) % kWidths.size()], laneHeight - 10.0F},
                 WithAlpha(laneColors[lane], 190), 2.0F);
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawProfilerRightSide(DrawContext& context, const EditorUiPreviewLayout& layout)
    -> Result<void> {
    const EditorUiPreviewRect& hotspots = layout.scenePanel;
    Fill(context.drawList, hotspots, context.palette.panel, kWorkspacePanelRounding);
    DrawPanelHeaderSurface(context, {hotspots.x, hotspots.y, hotspots.width, 27.0F});
    TextVerticalCenter(context, {hotspots.x, hotspots.y, hotspots.width, 27.0F}, "HOTSPOTS",
                       context.palette.textSecondary, 10.0F, kFontPanelTitle);
    constexpr std::array<std::string_view, 5> kCpu{"EditorFrame", "RenderScene", "BuildVisibility",
                                                   "UiCompose", "JobSystem::Wait"};
    constexpr std::array<std::string_view, 5> kGpu{"ForwardPass", "PostProcess", "UiComposite",
                                                   "ShadowAtlas", "Present"};
    constexpr std::array<std::string_view, 5> kMemory{"Render Residency", "Texture Pool",
                                                      "Transient Heap", "Mesh Cache", "UI Atlas"};
    std::span<const std::string_view> labels = kCpu;
    if (context.state.profilerDomain == 1) {
        labels = kGpu;
    } else if (context.state.profilerDomain == 2) {
        labels = kMemory;
    }
    float y = hotspots.y + 34.0F;
    for (std::size_t index = 0; index < labels.size(); ++index) {
        const EditorUiPreviewRect row{hotspots.x + 8.0F, y, hotspots.width - 16.0F, 28.0F};
        HorizontalLine(context.drawList, row.x, row.x + row.width, row.y + row.height - 1.0F,
                       WithAlpha(context.palette.divider, 64));
        TextVerticalCenter(context, row, labels[index],
                           index == 0 ? context.palette.text : context.palette.textSecondary, 0.0F,
                           kFontBody);
        const std::string value =
            context.state.profilerDomain == 2
                ? std::to_string(812 - static_cast<int>(index) * 117) + " MB"
                : std::to_string(231 - static_cast<int>(index) * 31).substr(0, 3) + " us";
        const ImVec2 size = Measure(context, value, kFontBody);
        Text(context, {row.x + row.width - size.x, row.y + (row.height - size.y) * 0.5F}, value,
             index == 0 ? context.palette.accentHigh : context.palette.textMuted, kFontAnnotation);
        y += 28.0F;
    }

    const EditorUiPreviewRect& inspector = layout.contextInspector;
    Fill(context.drawList, inspector, context.palette.panel, kWorkspacePanelRounding);
    DrawPanelHeaderSurface(context, {inspector.x, inspector.y, inspector.width, 27.0F});
    TextVerticalCenter(context, {inspector.x, inspector.y, inspector.width, 27.0F},
                       "FRAME INSPECTOR", context.palette.textSecondary, 10.0F, kFontPanelTitle);
    y = inspector.y + 36.0F;
    Text(context, {inspector.x + 10.0F, y}, "Frame " + std::to_string(context.state.profilerFrame),
         context.palette.text, kFontPanelTitle);
    Text(context, {inspector.x + 10.0F, y + 20.0F}, "Captured · Editor", context.palette.textMuted,
         kFontAnnotation);
    y += 52.0F;
    DrawSectionHeader(context, inspector.x, y, inspector.width, "FRAME TOTALS");
    y += 28.0F;
    constexpr std::array<std::pair<std::string_view, std::string_view>, 5> kTotals{
        std::pair{"Frame", "6.94 ms"}, std::pair{"Game", "2.31 ms"}, std::pair{"Render", "3.18 ms"},
        std::pair{"GPU", "5.82 ms"}, std::pair{"Memory", "3.18 GB"}};
    for (const auto& [label, value] : kTotals) {
        DrawDeckRowLabel(context, inspector.x, y, label);
        DrawField(context, {inspector.x + 84.0F, y + 2.0F, inspector.width - 94.0F, 23.0F}, value);
        y += 29.0F;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawSceneTabs(DrawContext& context, const EditorUiPreviewRect& panel)
    -> Result<void> {
    const EditorUiPreviewRect header{panel.x, panel.y, panel.width, 27.0F};
    DrawPanelHeaderSurface(context, header);
    constexpr std::array<std::string_view, 3> kTabs{"Scene", "Layers", "Sets"};
    float x = panel.x;
    for (std::size_t index = 0; index < kTabs.size(); ++index) {
        const EditorUiPreviewRect tab{x, panel.y, 62.0F, 27.0F};
        ImGui::PushID(static_cast<int>(index));
        const Interaction interaction = Hit(context, "scene-tab", tab);
        ImGui::PopID();
        if (interaction.clicked) {
            context.state.sceneTab = index;
        }
        const bool active = context.state.sceneTab == index;
        if (active) {
            Fill(context.drawList, tab, context.palette.surfaceSelected, 2.0F);
        } else if (interaction.hovered) {
            Fill(context.drawList, tab, context.palette.raisedHover, 2.0F);
        }
        TextCentered(context, tab, kTabs[index],
                     active ? context.palette.text : context.palette.textSecondary,
                     kFontAnnotation);
        x += 64.0F;
    }
    auto more = Icon(context, ui_theme::EditorIconRole::EditorMore,
                     {panel.x + panel.width - 22.0F, panel.y + 7.0F, 13.0F, 13.0F},
                     context.palette.textMuted);
    if (more.IsErr()) {
        return more;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawSceneTree(DrawContext& context, const EditorUiPreviewRect& panel)
    -> Result<void> {
    const EditorUiPreviewRect search{panel.x + 7.0F, panel.y + 32.0F, panel.width - 36.0F, 22.0F};
    DrawInsetSurface(context, search);
    auto searchIcon =
        Icon(context, ui_theme::EditorIconRole::EditorSearch,
             {search.x + 5.0F, search.y + 4.0F, 14.0F, 14.0F}, context.palette.textMuted);
    if (searchIcon.IsErr()) {
        return searchIcon;
    }
    constexpr std::array<std::string_view, 3> kSearchHints{"Filter scene...", "Filter layers...",
                                                           "Filter sets..."};
    const std::size_t activeTab = std::min(context.state.sceneTab, kSearchHints.size() - 1);
    TextVerticalCenter(context, search, kSearchHints[activeTab], context.palette.textMuted, 24.0F,
                       kFontBody);
    auto visibilityIcon = Icon(context, ui_theme::EditorIconRole::EditorVisibility,
                               {panel.x + panel.width - 24.0F, panel.y + 36.0F, 15.0F, 15.0F},
                               context.palette.textMuted);
    if (visibilityIcon.IsErr()) {
        return visibilityIcon;
    }

    struct TreeRow {
        std::string_view label;
        int depth;
        bool folder;
        bool selected;
        ui_theme::EditorIconRole icon;
    };
    constexpr std::array kSceneRows{
        TreeRow{"Foundry Blockout", 0, true, false, ui_theme::EditorIconRole::EditorSceneRoot},
        TreeRow{"Architecture", 1, true, false, ui_theme::EditorIconRole::EditorCollection},
        TreeRow{"Main Hall", 2, false, false, ui_theme::EditorIconRole::EditorObject},
        TreeRow{"Loading Platform", 2, false, false, ui_theme::EditorIconRole::EditorGeometry},
        TreeRow{"Catwalk_A", 2, false, false, ui_theme::EditorIconRole::EditorGeometry},
        TreeRow{"Props", 1, true, false, ui_theme::EditorIconRole::EditorCollection},
        TreeRow{"Cooling Tank 02", 2, false, true, ui_theme::EditorIconRole::EditorPrefab},
        TreeRow{"Crate Stack A", 2, false, false, ui_theme::EditorIconRole::EditorPrefab},
        TreeRow{"Lighting", 1, true, false, ui_theme::EditorIconRole::EditorCollection},
        TreeRow{"Sun_Key", 2, false, false, ui_theme::EditorIconRole::EditorLight},
        TreeRow{"Area_Warm_01", 2, false, false, ui_theme::EditorIconRole::EditorLight},
        TreeRow{"Gameplay", 1, true, false, ui_theme::EditorIconRole::EditorCollection},
    };
    // Layers are visibility/lock buckets for level partitioning: every object belongs
    // to exactly one, and a layer carries no transform.  Names are partition names.
    constexpr std::array kLayerRows{
        TreeRow{"Default · 9", 0, false, false, ui_theme::EditorIconRole::EditorLayer},
        TreeRow{"Architecture · 18", 0, false, true, ui_theme::EditorIconRole::EditorLayer},
        TreeRow{"Props · 27", 0, false, false, ui_theme::EditorIconRole::EditorLayer},
        TreeRow{"Lighting · 5", 0, false, false, ui_theme::EditorIconRole::EditorLayer},
        TreeRow{"Gameplay · 12", 0, false, false, ui_theme::EditorIconRole::EditorLayer},
        TreeRow{"Blockout Notes · 4", 0, false, false, ui_theme::EditorIconRole::EditorLayer},
    };
    // Sets are named selections: store a selection now, restore it later.  No transform,
    // and an object may belong to several.  Names must read as saved selections, not as
    // hierarchy groups — "Tank Assembly" would read as a group and blur the distinction.
    constexpr std::array kSetRows{
        TreeRow{"Last Selection · 8", 0, false, true, ui_theme::EditorIconRole::EditorSelectionSet},
        TreeRow{"Review Queue · 3", 0, false, false, ui_theme::EditorIconRole::EditorSelectionSet},
        TreeRow{"Trim Pass · 12", 0, false, false, ui_theme::EditorIconRole::EditorSelectionSet},
        TreeRow{"Lightmap Recook · 6", 0, false, false,
                ui_theme::EditorIconRole::EditorSelectionSet},
    };
    std::span<const TreeRow> rows = kSceneRows;
    if (activeTab == 1) {
        rows = kLayerRows;
    } else if (activeTab == 2) {
        rows = kSetRows;
    }
    auto& rowVisibility = context.state.sceneTreeVisible[activeTab];
    auto& rowLocks = context.state.sceneTreeLocked[activeTab];

    const auto sceneRowVisible = [&](std::size_t rowIndex) {
        if (activeTab != 0 || rows[rowIndex].depth == 0) {
            return true;
        }
        int requiredParentDepth = rows[rowIndex].depth - 1;
        for (std::size_t ancestor = rowIndex; ancestor-- > 0 && requiredParentDepth >= 0;) {
            if (rows[ancestor].depth != requiredParentDepth) {
                continue;
            }
            if (!context.state.sceneTreeExpanded[ancestor]) {
                return false;
            }
            --requiredParentDepth;
        }
        return requiredParentDepth < 0;
    };

    float y = panel.y + 59.0F;
    for (std::size_t index = 0; index < rows.size(); ++index) {
        if (!sceneRowVisible(index)) {
            continue;
        }
        const EditorUiPreviewRect row{panel.x, y, panel.width, 23.0F};
        const EditorUiPreviewRect rowContent{row.x, row.y, row.width - 48.0F, row.height};
        const EditorUiPreviewRect eyeRect{row.x + row.width - 40.0F, row.y + 5.0F, 13.0F, 13.0F};
        const EditorUiPreviewRect lockRect{row.x + row.width - 21.0F, row.y + 5.0F, 13.0F, 13.0F};
        ImGui::PushID(static_cast<int>(index));
        const Interaction interaction = Hit(context, "scene-tree-row", rowContent);
        const Interaction eyeInteraction = Hit(context, "scene-tree-visibility", eyeRect);
        const Interaction lockInteraction = Hit(context, "scene-tree-lock", lockRect);
        ImGui::PopID();
        if (eyeInteraction.clicked) {
            rowVisibility[index] = !rowVisibility[index];
        }
        if (lockInteraction.clicked) {
            rowLocks[index] = !rowLocks[index];
        }
        const float indent = 8.0F + static_cast<float>(rows[index].depth) * 14.0F;
        const EditorUiPreviewRect chevronRect{row.x + indent, row.y + 6.0F, 11.0F, 11.0F};
        if (activeTab == 0 && rows[index].folder) {
            const auto outputChevron = context.drawList.ToOutput(chevronRect);
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            const bool chevronClicked = interaction.clicked && mouse.x >= outputChevron.x &&
                                        mouse.x < outputChevron.x + outputChevron.width &&
                                        mouse.y >= outputChevron.y &&
                                        mouse.y < outputChevron.y + outputChevron.height;
            const bool rowDoubleClicked =
                interaction.hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
            if (chevronClicked || rowDoubleClicked) {
                context.state.sceneTreeExpanded[index] = !context.state.sceneTreeExpanded[index];
            }
        }
        if (rows[index].selected) {
            Fill(context.drawList, row, context.palette.surfaceSelected);
            Fill(context.drawList, {row.x, row.y, 2.0F, row.height}, context.palette.accent);
        } else if (interaction.hovered) {
            // Tree rows are content, not raised controls. Match the inspector section's
            // restrained layering: a small flat tone shift is enough for hover feedback.
            Fill(context.drawList, row, context.palette.raisedHover);
        }
        if (rows[index].folder) {
            const bool expanded = activeTab != 0 || context.state.sceneTreeExpanded[index];
            auto chevron = Icon(context,
                                expanded ? ui_theme::EditorIconRole::EditorChevronDown
                                         : ui_theme::EditorIconRole::EditorChevronRight,
                                chevronRect, context.palette.textMuted);
            if (chevron.IsErr()) {
                return chevron;
            }
        }
        auto rowIcon =
            Icon(context, rows[index].icon, {row.x + indent + 15.0F, row.y + 4.0F, 15.0F, 15.0F},
                 rows[index].selected ? context.palette.text : context.palette.textSecondary);
        if (rowIcon.IsErr()) {
            return rowIcon;
        }
        TextVerticalCenter(context, row, rows[index].label,
                           rows[index].selected ? context.palette.text
                                                : context.palette.textSecondary,
                           indent + 35.0F, kFontBody);
        const bool visible = rowVisibility[index];
        auto eye = Icon(
            context,
            visible ? ui_theme::EditorIconRole::EditorVisibility
                    : ui_theme::EditorIconRole::EditorVisibilityOff,
            eyeRect,
            visible ? (eyeInteraction.hovered ? context.palette.text : context.palette.textMuted)
                    : (eyeInteraction.hovered ? context.palette.textSecondary
                                              : WithAlpha(context.palette.textMuted, 88)));
        if (eye.IsErr()) {
            return eye;
        }
        const bool locked = rowLocks[index];
        auto lock = Icon(
            context,
            locked ? ui_theme::EditorIconRole::EditorLock : ui_theme::EditorIconRole::EditorUnlock,
            lockRect,
            locked
                ? (lockInteraction.hovered ? context.palette.text : context.palette.textSecondary)
                : (lockInteraction.hovered ? context.palette.textSecondary
                                           : WithAlpha(context.palette.textMuted, 72)));
        if (lock.IsErr()) {
            return lock;
        }
        y += 23.0F;
    }
    return Result<void>::Ok();
}

void DrawInspectorInsetSurface(DrawContext& context, const EditorUiPreviewRect& rect,
                               float rounding = 2.0F) {
    Fill(context.drawList, rect, context.palette.inset, rounding);
    Stroke(context.drawList, rect, WithAlpha(context.palette.border, 96), rounding);
}

void DrawInspectorField(DrawContext& context, const EditorUiPreviewRect& rect,
                        std::string_view value) {
    DrawInspectorInsetSurface(context, rect);
    TextVerticalCenter(context, rect, value, context.palette.text, 7.0F, kFontBody);
}

constexpr float kInspectorSectionHeaderHeight = 27.0F;
constexpr float kInspectorLabelColumnWidth = 112.0F;
constexpr std::array<float, kInspectorSectionCount> kInspectorSectionBodyHeights{
    83.0F, 82.0F, 82.0F, 119.0F, 96.0F, 52.0F};

void DrawInspectorSectionBody(DrawContext& context, const EditorUiPreviewRect& rect) {
    Fill(context.drawList, rect, context.palette.panel);

    const float dividerX = rect.x + kInspectorLabelColumnWidth;
    VerticalRecessedDivider(context.drawList, dividerX, rect.y, rect.y + rect.height,
                            context.palette.panel);
}

void DrawInspectorSectionHeader(DrawContext& context, const char* id, float x, float y, float width,
                                std::string_view label, bool& expanded,
                                const EditorUiPreviewRect& interactionClip) {
    const EditorUiPreviewRect header{x, y, width, kInspectorSectionHeaderHeight};
    const EditorUiPreviewRect surface{x + 3.0F, y + 1.5F, width - 6.0F, 24.0F};
    const float hitLeft = std::max(header.x, interactionClip.x);
    const float hitTop = std::max(header.y, interactionClip.y);
    const float hitRight =
        std::min(header.x + header.width, interactionClip.x + interactionClip.width);
    const float hitBottom =
        std::min(header.y + header.height, interactionClip.y + interactionClip.height);
    Interaction interaction{};
    if (hitRight > hitLeft && hitBottom > hitTop) {
        interaction = Hit(context, id, {hitLeft, hitTop, hitRight - hitLeft, hitBottom - hitTop});
    }
    if (interaction.clicked) {
        expanded = !expanded;
    }
    const ImU32 transparentBlack = Srgb(0, 0, 0, 0);
    const ImU32 softShadow = Srgb(0, 0, 0, 44);
    context.drawList.AddRectFilledMultiColor(
        {surface.x, surface.y - 3.0F}, {surface.x + surface.width, surface.y}, transparentBlack,
        transparentBlack, softShadow, softShadow);
    context.drawList.AddRectFilledMultiColor(
        {surface.x, surface.y + surface.height},
        {surface.x + surface.width, surface.y + surface.height + 3.0F}, softShadow, softShadow,
        transparentBlack, transparentBlack);
    context.drawList.AddRectFilledMultiColor(
        {header.x, surface.y}, {surface.x, surface.y + surface.height}, transparentBlack,
        softShadow, softShadow, transparentBlack);
    context.drawList.AddRectFilledMultiColor({surface.x + surface.width, surface.y},
                                             {header.x + header.width, surface.y + surface.height},
                                             softShadow, transparentBlack, transparentBlack,
                                             softShadow);
    context.drawList.AddRectFilledMultiColor({header.x, surface.y - 3.0F}, {surface.x, surface.y},
                                             transparentBlack, transparentBlack, softShadow,
                                             transparentBlack);
    context.drawList.AddRectFilledMultiColor({surface.x + surface.width, surface.y - 3.0F},
                                             {header.x + header.width, surface.y}, transparentBlack,
                                             transparentBlack, transparentBlack, softShadow);
    context.drawList.AddRectFilledMultiColor(
        {header.x, surface.y + surface.height}, {surface.x, surface.y + surface.height + 3.0F},
        transparentBlack, softShadow, transparentBlack, transparentBlack);
    context.drawList.AddRectFilledMultiColor(
        {surface.x + surface.width, surface.y + surface.height},
        {header.x + header.width, surface.y + surface.height + 3.0F}, softShadow, transparentBlack,
        transparentBlack, transparentBlack);
    const ImU32 surfaceTone =
        interaction.pressed
            ? context.palette.toolbar
            : (interaction.hovered ? context.palette.raised : context.palette.surfaceActive);
    Fill(context.drawList, surface, surfaceTone);
    const ImU32 transparentBorder = WithAlpha(context.palette.border, 0);
    const ImU32 innerGlow = WithAlpha(context.palette.border, 96);
    const float surfaceRight = surface.x + surface.width;
    const float surfaceBottom = surface.y + surface.height;
    context.drawList.AddRectFilledMultiColor({surface.x + 1.0F, surface.y},
                                             {surfaceRight - 1.0F, surface.y + 1.0F}, innerGlow,
                                             innerGlow, transparentBorder, transparentBorder);
    context.drawList.AddRectFilledMultiColor(
        {surface.x + 1.0F, surfaceBottom - 1.0F}, {surfaceRight - 1.0F, surfaceBottom},
        transparentBorder, transparentBorder, innerGlow, innerGlow);
    context.drawList.AddRectFilledMultiColor({surface.x, surface.y + 1.0F},
                                             {surface.x + 1.0F, surfaceBottom - 1.0F}, innerGlow,
                                             transparentBorder, transparentBorder, innerGlow);
    context.drawList.AddRectFilledMultiColor(
        {surfaceRight - 1.0F, surface.y + 1.0F}, {surfaceRight, surfaceBottom - 1.0F},
        transparentBorder, innerGlow, innerGlow, transparentBorder);
    context.drawList.AddRectFilledMultiColor({surface.x, surface.y},
                                             {surface.x + 1.0F, surface.y + 1.0F}, innerGlow,
                                             innerGlow, transparentBorder, innerGlow);
    context.drawList.AddRectFilledMultiColor({surfaceRight - 1.0F, surface.y},
                                             {surfaceRight, surface.y + 1.0F}, innerGlow, innerGlow,
                                             innerGlow, transparentBorder);
    context.drawList.AddRectFilledMultiColor({surface.x, surfaceBottom - 1.0F},
                                             {surface.x + 1.0F, surfaceBottom}, innerGlow,
                                             transparentBorder, innerGlow, innerGlow);
    context.drawList.AddRectFilledMultiColor({surfaceRight - 1.0F, surfaceBottom - 1.0F},
                                             {surfaceRight, surfaceBottom}, transparentBorder,
                                             innerGlow, innerGlow, innerGlow);
    if (expanded) {
        Fill(context.drawList,
             {x + 8.0F, y + (kInspectorSectionHeaderHeight - 10.0F) * 0.5F, 1.0F, 10.0F},
             WithAlpha(context.palette.accent, 210));
    }
    const float chevronY = y + kInspectorSectionHeaderHeight * 0.5F;
    if (!expanded) {
        context.drawList.AddLine({x + 15.0F, chevronY - 3.0F}, {x + 18.0F, chevronY},
                                 context.palette.textMuted, 1.0F);
        context.drawList.AddLine({x + 18.0F, chevronY}, {x + 15.0F, chevronY + 3.0F},
                                 context.palette.textMuted, 1.0F);
    } else {
        context.drawList.AddLine({x + 14.0F, chevronY - 2.0F}, {x + 17.0F, chevronY + 1.0F},
                                 context.palette.textMuted, 1.0F);
        context.drawList.AddLine({x + 17.0F, chevronY + 1.0F}, {x + 20.0F, chevronY - 2.0F},
                                 context.palette.textMuted, 1.0F);
    }
    TextVerticalCenter(context, header, label, context.palette.textSecondary, 29.0F,
                       kFontPanelTitle);
}

void DrawInspectorAxisRow(DrawContext& context, float x, float y, float width,
                          std::string_view label, const std::array<std::string_view, 3>& values) {
    TextVerticalCenter(context, {x, y, kInspectorLabelColumnWidth, 27.0F}, label,
                       context.palette.textMuted, 12.0F, kFontBody);
    const std::array kAxisColors{Srgb(186, 96, 96), Srgb(104, 160, 108), Srgb(98, 130, 186)};
    const float startX = x + kInspectorLabelColumnWidth + 8.0F;
    const float fieldWidth = (width - kInspectorLabelColumnWidth - 22.0F) / 3.0F;
    for (std::size_t index = 0; index < values.size(); ++index) {
        const EditorUiPreviewRect field{startX + static_cast<float>(index) * (fieldWidth + 3.0F),
                                        y + 2.0F, fieldWidth, 23.0F};
        DrawInspectorInsetSurface(context, field);
        Fill(context.drawList, {field.x + 4.0F, field.y + 4.0F, 2.0F, field.height - 8.0F},
             kAxisColors[index], 1.0F);
        TextVerticalCenter(context, field, values[index], context.palette.text, 10.0F, kFontBody);
    }
}

void DrawInspectorDropdownField(DrawContext& context, const EditorUiPreviewRect& rect,
                                std::string_view value) {
    DrawInspectorField(context, rect, value);
    const float chevronX = rect.x + rect.width - 10.0F;
    const float chevronY = rect.y + rect.height * 0.5F;
    context.drawList.AddLine({chevronX - 3.0F, chevronY - 1.0F}, {chevronX, chevronY + 2.0F},
                             context.palette.textMuted, 1.0F);
    context.drawList.AddLine({chevronX, chevronY + 2.0F}, {chevronX + 3.0F, chevronY - 1.0F},
                             context.palette.textMuted, 1.0F);
}

void DrawInspectorCheckbox(DrawContext& context, const EditorUiPreviewRect& rect, bool checked,
                           bool indeterminate = false) {
    DrawInspectorInsetSurface(context, rect, 2.0F);
    if (checked) {
        context.drawList.AddLine({rect.x + 4.0F, rect.y + 8.0F}, {rect.x + 7.0F, rect.y + 11.0F},
                                 context.palette.accentHigh, 1.5F);
        context.drawList.AddLine({rect.x + 7.0F, rect.y + 11.0F}, {rect.x + 12.0F, rect.y + 5.0F},
                                 context.palette.accentHigh, 1.5F);
    } else if (indeterminate) {
        Fill(context.drawList, {rect.x + 6.0F, rect.y + 6.0F, 4.0F, 4.0F},
             context.palette.textMuted);
    }
}

void DrawInspectorUtilityButton(DrawContext& context, const EditorUiPreviewRect& rect,
                                std::string_view glyph) {
    DrawInspectorInsetSurface(context, rect, 2.0F);
    TextCentered(context, rect, glyph, context.palette.textSecondary, kFontBody);
}

[[nodiscard]] auto DrawInspectorTransformLock(DrawContext& context, float x, float y)
    -> Result<void> {
    const EditorUiPreviewRect button{x + kInspectorLabelColumnWidth - 25.0F, y + 4.0F, 19.0F,
                                     19.0F};
    DrawInspectorInsetSurface(context, button, 2.0F);
    return Icon(context, ui_theme::EditorIconRole::EditorLock,
                {button.x + 3.0F, button.y + 3.0F, 13.0F, 13.0F}, context.palette.textMuted);
}

void DrawInspectorMeshThumbnail(DrawContext& context, const EditorUiPreviewRect& rect) {
    DrawInspectorInsetSurface(context, rect);
    const EditorUiPreviewRect mesh{rect.x + rect.width * 0.38F, rect.y + 8.0F, rect.width * 0.24F,
                                   rect.height - 16.0F};
    context.drawList.AddRectFilledMultiColor(Min(mesh), Max(mesh), Srgb(101, 112, 113),
                                             Srgb(48, 55, 56), Srgb(25, 29, 30), Srgb(62, 70, 71));
    Stroke(context.drawList, mesh, context.palette.borderStrong);
    VerticalLine(context.drawList, mesh.x + mesh.width * 0.35F, mesh.y + 3.0F,
                 mesh.y + mesh.height - 3.0F, WithAlpha(context.palette.textSecondary, 100));
    HorizontalLine(context.drawList, rect.x + 1.0F, rect.x + rect.width - 1.0F,
                   rect.y + rect.height - 2.0F, context.palette.accent, 2.0F);
}

void DrawInspectorMaterialThumbnail(DrawContext& context, const EditorUiPreviewRect& rect) {
    DrawInspectorInsetSurface(context, rect);
    const ImVec2 center{rect.x + rect.width * 0.5F, rect.y + rect.height * 0.5F - 1.0F};
    const float radius = std::min(rect.width, rect.height) * 0.31F;
    context.drawList.AddCircleFilled(center, radius, Srgb(53, 51, 47), 32);
    context.drawList.AddCircleFilled({center.x - radius * 0.25F, center.y - radius * 0.28F},
                                     radius * 0.58F, Srgb(91, 87, 78), 24);
    context.drawList.AddCircleFilled({center.x - radius * 0.42F, center.y - radius * 0.46F},
                                     radius * 0.18F, Srgb(145, 140, 125), 16);
    context.drawList.AddCircle(center, radius, Srgb(118, 115, 105), 32, 1.0F);
    HorizontalLine(context.drawList, rect.x + 1.0F, rect.x + rect.width - 1.0F,
                   rect.y + rect.height - 2.0F, context.palette.accent, 2.0F);
}

[[nodiscard]] auto DrawInspector(DrawContext& context, const EditorUiPreviewRect& inspector)
    -> Result<void> {
    Fill(context.drawList, inspector, context.palette.panel, kWorkspacePanelRounding);
    const EditorUiPreviewRect header{inspector.x, inspector.y, inspector.width, 27.0F};
    DrawPanelHeaderSurface(context, header);
    TextVerticalCenter(context, {inspector.x, inspector.y, inspector.width, 27.0F},
                       "CONTEXT INSPECTOR", context.palette.textSecondary, 10.0F, kFontPanelTitle);
    auto more = Icon(context, ui_theme::EditorIconRole::EditorMore,
                     {inspector.x + inspector.width - 22.0F, inspector.y + 7.0F, 13.0F, 13.0F},
                     context.palette.textMuted);
    if (more.IsErr()) {
        return more;
    }

    float y = inspector.y + 27.0F;
    const EditorUiPreviewRect identity{inspector.x, y, inspector.width, 57.0F};
    Fill(context.drawList, identity, context.palette.panel);
    auto meshIcon =
        Icon(context, ui_theme::EditorIconRole::EditorMesh,
             {inspector.x + 11.0F, y + 16.0F, 18.0F, 18.0F}, context.palette.textSecondary);
    if (meshIcon.IsErr()) {
        return meshIcon;
    }
    Text(context, {inspector.x + 38.0F, y + 10.0F}, "PR_Duct_Module_01", context.palette.text,
         kFontBody);
    Text(context, {inspector.x + 38.0F, y + 31.0F}, "Static Mesh Actor", context.palette.textMuted,
         kFontBody);
    DrawInspectorDropdownField(
        context, {inspector.x + inspector.width - 91.0F, y + 10.0F, 61.0F, 23.0F}, "Static");
    auto lock = Icon(context, ui_theme::EditorIconRole::EditorLock,
                     {inspector.x + inspector.width - 23.0F, y + 15.0F, 14.0F, 14.0F},
                     context.palette.textMuted);
    if (lock.IsErr()) {
        return lock;
    }
    y += 57.0F;

    auto sectionExpanded = [&](InspectorSection section) -> bool& {
        return context.state.inspectorSections[static_cast<std::size_t>(section)];
    };
    const EditorUiPreviewRect sectionsViewport{inspector.x, y, inspector.width,
                                               std::max(0.0F, inspector.y + inspector.height - y)};
    float sectionContentHeight =
        kInspectorSectionHeaderHeight * static_cast<float>(kInspectorSectionCount);
    for (std::size_t index = 0; index < kInspectorSectionCount; ++index) {
        if (context.state.inspectorSections[index]) {
            sectionContentHeight += kInspectorSectionBodyHeights[index];
        }
    }
    float maxInspectorScroll = std::max(0.0F, sectionContentHeight - sectionsViewport.height);
    constexpr float kScrollbarGutterWidth = 11.0F;
    const bool scrollbarVisible = maxInspectorScroll > 0.0F;
    const float sectionWidth = inspector.width - (scrollbarVisible ? kScrollbarGutterWidth : 0.0F);
    const EditorUiPreviewRect sectionsContentViewport{sectionsViewport.x, sectionsViewport.y,
                                                      sectionWidth, sectionsViewport.height};
    context.state.inspectorScroll =
        std::clamp(context.state.inspectorScroll, 0.0F, maxInspectorScroll);
    const EditorUiPreviewRect outputViewport = context.drawList.ToOutput(sectionsViewport);
    if (maxInspectorScroll > 0.0F &&
        ImGui::IsMouseHoveringRect(Min(outputViewport), Max(outputViewport))) {
        context.state.inspectorScroll =
            std::clamp(context.state.inspectorScroll - ImGui::GetIO().MouseWheel * 34.0F, 0.0F,
                       maxInspectorScroll);
    }
    context.drawList.PushClipRect(Min(sectionsContentViewport), Max(sectionsContentViewport), true);
    y = sectionsViewport.y - context.state.inspectorScroll;

    bool& transformExpanded = sectionExpanded(InspectorSection::Transform);
    DrawInspectorSectionHeader(context, "inspector-transform", inspector.x, y, sectionWidth,
                               "TRANSFORM", transformExpanded, sectionsContentViewport);
    y += kInspectorSectionHeaderHeight;
    if (transformExpanded) {
        constexpr float kBodyHeight =
            kInspectorSectionBodyHeights[static_cast<std::size_t>(InspectorSection::Transform)];
        DrawInspectorSectionBody(context, {inspector.x, y, sectionWidth, kBodyHeight});
        DrawInspectorAxisRow(context, inspector.x, y, sectionWidth, "Location",
                             {"-1240.0", "320.0", "180.0"});
        auto locationLock = DrawInspectorTransformLock(context, inspector.x, y);
        if (locationLock.IsErr()) {
            return locationLock;
        }
        y += 27.0F;
        DrawInspectorAxisRow(context, inspector.x, y, sectionWidth, "Rotation",
                             {"0.0°", "90.0°", "0.0°"});
        auto rotationLock = DrawInspectorTransformLock(context, inspector.x, y);
        if (rotationLock.IsErr()) {
            return rotationLock;
        }
        y += 27.0F;
        DrawInspectorAxisRow(context, inspector.x, y, sectionWidth, "Scale",
                             {"1.00", "1.00", "1.00"});
        auto scaleLock = DrawInspectorTransformLock(context, inspector.x, y);
        if (scaleLock.IsErr()) {
            return scaleLock;
        }
        y += 29.0F;
    }

    bool& staticMeshExpanded = sectionExpanded(InspectorSection::StaticMesh);
    DrawInspectorSectionHeader(context, "inspector-static-mesh", inspector.x, y, sectionWidth,
                               "STATIC MESH", staticMeshExpanded, sectionsViewport);
    y += kInspectorSectionHeaderHeight;
    if (staticMeshExpanded) {
        constexpr float kBodyHeight =
            kInspectorSectionBodyHeights[static_cast<std::size_t>(InspectorSection::StaticMesh)];
        DrawInspectorSectionBody(context, {inspector.x, y, sectionWidth, kBodyHeight});
        TextVerticalCenter(context, {inspector.x, y, kInspectorLabelColumnWidth, kBodyHeight},
                           "Mesh", context.palette.textMuted, 12.0F, kFontBody);
        const float contentX = inspector.x + kInspectorLabelColumnWidth + 9.0F;
        const EditorUiPreviewRect thumbnail{contentX, y + 8.0F, 55.0F, 62.0F};
        DrawInspectorMeshThumbnail(context, thumbnail);
        const float fieldX = thumbnail.x + thumbnail.width + 8.0F;
        DrawInspectorDropdownField(
            context, {fieldX, y + 8.0F, inspector.x + sectionWidth - fieldX - 9.0F, 23.0F},
            "SM_Duct_Module_A");
        DrawInspectorUtilityButton(context, {fieldX, y + 39.0F, 23.0F, 23.0F}, "↻");
        DrawInspectorUtilityButton(context, {fieldX + 29.0F, y + 39.0F, 23.0F, 23.0F}, "▧");
        y += kBodyHeight;
    }

    bool& materialsExpanded = sectionExpanded(InspectorSection::Materials);
    DrawInspectorSectionHeader(context, "inspector-materials", inspector.x, y, sectionWidth,
                               "MATERIALS", materialsExpanded, sectionsViewport);
    y += kInspectorSectionHeaderHeight;
    if (materialsExpanded) {
        constexpr float kBodyHeight =
            kInspectorSectionBodyHeights[static_cast<std::size_t>(InspectorSection::Materials)];
        DrawInspectorSectionBody(context, {inspector.x, y, sectionWidth, kBodyHeight});
        TextVerticalCenter(context, {inspector.x, y, kInspectorLabelColumnWidth, kBodyHeight},
                           "Element 0", context.palette.textMuted, 12.0F, kFontBody);
        const float contentX = inspector.x + kInspectorLabelColumnWidth + 9.0F;
        const EditorUiPreviewRect thumbnail{contentX, y + 8.0F, 55.0F, 62.0F};
        DrawInspectorMaterialThumbnail(context, thumbnail);
        const float fieldX = thumbnail.x + thumbnail.width + 8.0F;
        DrawInspectorDropdownField(
            context, {fieldX, y + 8.0F, inspector.x + sectionWidth - fieldX - 9.0F, 23.0F},
            "M_Metal_Worn");
        DrawInspectorUtilityButton(context, {fieldX, y + 39.0F, 23.0F, 23.0F}, "↻");
        DrawInspectorUtilityButton(context, {fieldX + 29.0F, y + 39.0F, 23.0F, 23.0F}, "▧");
        DrawInspectorUtilityButton(context, {fieldX + 58.0F, y + 39.0F, 23.0F, 23.0F}, "↗");
        y += kBodyHeight;
    }

    const float contentX = inspector.x + kInspectorLabelColumnWidth + 9.0F;
    const float contentWidth = sectionWidth - kInspectorLabelColumnWidth - 18.0F;
    auto drawPropertyLabel = [&](float rowY, std::string_view label) {
        TextVerticalCenter(context, {inspector.x, rowY, kInspectorLabelColumnWidth, 23.0F}, label,
                           context.palette.textMuted, 12.0F, kFontBody);
    };

    bool& lightingExpanded = sectionExpanded(InspectorSection::Lighting);
    DrawInspectorSectionHeader(context, "inspector-lighting", inspector.x, y, sectionWidth,
                               "LIGHTING", lightingExpanded, sectionsViewport);
    y += kInspectorSectionHeaderHeight;
    if (lightingExpanded) {
        constexpr float kBodyHeight =
            kInspectorSectionBodyHeights[static_cast<std::size_t>(InspectorSection::Lighting)];
        DrawInspectorSectionBody(context, {inspector.x, y, sectionWidth, kBodyHeight});
        drawPropertyLabel(y, "Mobility");
        const float segmentWidth = contentWidth / 3.0F;
        constexpr std::array<std::string_view, 3> kMobility{"Static", "Stationary", "Movable"};
        for (std::size_t index = 0; index < kMobility.size(); ++index) {
            const EditorUiPreviewRect segment{contentX + static_cast<float>(index) * segmentWidth,
                                              y + 2.0F, segmentWidth, 21.0F};
            DrawInspectorInsetSurface(context, segment, 2.0F);
            if (index == 2) {
                Fill(context.drawList, segment, context.palette.accent);
                Stroke(context.drawList, segment, context.palette.accentHigh);
            }
            TextCentered(context, segment, kMobility[index],
                         index == 2 ? context.palette.text : context.palette.textSecondary,
                         kFontBody);
        }
        y += 23.0F;
        drawPropertyLabel(y, "Cast Shadows");
        DrawInspectorCheckbox(context, {contentX, y + 3.0F, 17.0F, 17.0F}, true);
        y += 23.0F;
        drawPropertyLabel(y, "Receive Shadows");
        DrawInspectorCheckbox(context, {contentX, y + 3.0F, 17.0F, 17.0F}, true);
        y += 23.0F;
        drawPropertyLabel(y, "Lightmap Resolution");
        DrawInspectorField(context, {contentX, y + 1.0F, contentWidth * 0.58F, 22.0F}, "256");
        y += 23.0F;
        drawPropertyLabel(y, "Emissive Boost");
        DrawInspectorField(context, {contentX, y + 1.0F, contentWidth * 0.58F, 22.0F}, "1.0");
        y += 27.0F;
    }

    bool& renderingExpanded = sectionExpanded(InspectorSection::Rendering);
    DrawInspectorSectionHeader(context, "inspector-rendering", inspector.x, y, sectionWidth,
                               "RENDERING", renderingExpanded, sectionsViewport);
    y += kInspectorSectionHeaderHeight;
    if (renderingExpanded) {
        constexpr float kBodyHeight =
            kInspectorSectionBodyHeights[static_cast<std::size_t>(InspectorSection::Rendering)];
        DrawInspectorSectionBody(context, {inspector.x, y, sectionWidth, kBodyHeight});
        drawPropertyLabel(y, "Visible");
        DrawInspectorCheckbox(context, {contentX, y + 3.0F, 17.0F, 17.0F}, true);
        y += 23.0F;
        drawPropertyLabel(y, "Hidden in Game");
        DrawInspectorCheckbox(context, {contentX, y + 3.0F, 17.0F, 17.0F}, false);
        y += 23.0F;
        drawPropertyLabel(y, "Custom Depth");
        DrawInspectorCheckbox(context, {contentX, y + 3.0F, 17.0F, 17.0F}, false, true);
        y += 23.0F;
        drawPropertyLabel(y, "Custom Depth Stencil");
        DrawInspectorField(context, {contentX, y + 1.0F, contentWidth * 0.58F, 22.0F}, "0");
        y += 27.0F;
    }

    bool& tagsExpanded = sectionExpanded(InspectorSection::Tags);
    DrawInspectorSectionHeader(context, "inspector-tags", inspector.x, y, sectionWidth, "TAGS",
                               tagsExpanded, sectionsViewport);
    y += kInspectorSectionHeaderHeight;
    if (tagsExpanded) {
        constexpr float kBodyHeight =
            kInspectorSectionBodyHeights[static_cast<std::size_t>(InspectorSection::Tags)];
        DrawInspectorSectionBody(context, {inspector.x, y, sectionWidth, kBodyHeight});
        drawPropertyLabel(y + 12.0F, "Tags");
        const EditorUiPreviewRect environment{contentX, y + 14.0F, 80.0F, 24.0F};
        const EditorUiPreviewRect industrial{environment.x + environment.width + 6.0F,
                                             environment.y, 70.0F, 24.0F};
        const EditorUiPreviewRect add{industrial.x + industrial.width + 6.0F, industrial.y, 24.0F,
                                      24.0F};
        DrawInspectorInsetSurface(context, environment);
        DrawInspectorInsetSurface(context, industrial);
        DrawInspectorInsetSurface(context, add);
        TextCentered(context, environment, "Environment", context.palette.textSecondary, kFontBody);
        TextCentered(context, industrial, "Industrial", context.palette.textSecondary, kFontBody);
        TextCentered(context, add, "+", context.palette.textSecondary, kFontBody);
        y += kBodyHeight;
    }
    context.drawList.PopClipRect();

    sectionContentHeight = y + context.state.inspectorScroll - sectionsViewport.y;
    maxInspectorScroll = std::max(0.0F, sectionContentHeight - sectionsViewport.height);
    context.state.inspectorScroll =
        std::clamp(context.state.inspectorScroll, 0.0F, maxInspectorScroll);
    if (maxInspectorScroll > 0.0F) {
        constexpr float kScrollbarWidth = 6.0F;
        const EditorUiPreviewRect track{inspector.x + inspector.width - kScrollbarWidth - 2.0F,
                                        sectionsViewport.y + 4.0F, kScrollbarWidth,
                                        std::max(0.0F, sectionsViewport.height - 8.0F)};
        const float thumbHeight =
            std::max(28.0F, track.height * sectionsViewport.height / sectionContentHeight);
        const float thumbTravel = std::max(0.0F, track.height - thumbHeight);
        const float thumbOffset =
            thumbTravel * (context.state.inspectorScroll / maxInspectorScroll);
        const EditorUiPreviewRect thumb{track.x, track.y + thumbOffset, track.width, thumbHeight};
        Fill(context.drawList, track, Srgb(12, 12, 12, 150), 3.0F);
        const Interaction thumbInteraction = Hit(context, "inspector-scroll-thumb", thumb);
        if (thumbInteraction.pressed && thumbTravel > 0.0F) {
            const float outputScale = context.drawList.ToOutput(1.0F);
            const float logicalMouseDelta =
                outputScale > 0.0F ? ImGui::GetIO().MouseDelta.y / outputScale : 0.0F;
            context.state.inspectorScroll =
                std::clamp(context.state.inspectorScroll +
                               logicalMouseDelta * maxInspectorScroll / thumbTravel,
                           0.0F, maxInspectorScroll);
        }
        Fill(context.drawList, thumb,
             thumbInteraction.hovered ? Srgb(92, 92, 92, 220) : Srgb(70, 70, 70, 200), 3.0F);
    } else {
        context.state.inspectorScroll = 0.0F;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawRightSide(DrawContext& context, const EditorUiPreviewLayout& layout)
    -> Result<void> {
    const EditorUiPreviewRect parent{
        layout.scenePanel.x,
        layout.scenePanel.y,
        layout.scenePanel.width,
        layout.contextInspector.y + layout.contextInspector.height - layout.scenePanel.y,
    };
    Fill(context.drawList, parent, context.palette.canvas, kWorkspacePanelRounding);

    Fill(context.drawList, layout.scenePanel, context.palette.browser, kWorkspacePanelRounding);
    auto tabs = DrawSceneTabs(context, layout.scenePanel);
    if (tabs.IsErr()) {
        return tabs;
    }
    auto tree = DrawSceneTree(context, layout.scenePanel);
    if (tree.IsErr()) {
        return tree;
    }

    auto inspector = DrawInspector(context, layout.contextInspector);
    if (inspector.IsErr()) {
        return inspector;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawMaterialWorkspace(DrawContext& context, const EditorUiPreviewLayout& layout)
    -> Result<void> {
    constexpr std::array<std::string_view, 2> kModes{"Graph", "Preview"};
    auto toolbar = DrawPageModeToolbar(context, layout.contextToolbar, "MATERIAL EDITOR",
                                       ui_theme::EditorIconRole::EditorMaterials, kModes,
                                       context.state.materialView, "SURFACE · STANDARD PBR");
    if (toolbar.IsErr()) {
        return toolbar;
    }
    auto rail = DrawPageToolRail(context, layout.toolRail, kMaterialTools,
                                 context.state.materialTool, "material-tools");
    if (rail.IsErr()) {
        return rail;
    }
    auto deck = DrawMaterialDeck(context, layout.contextDeck);
    if (deck.IsErr()) {
        return deck;
    }
    auto canvas = DrawMaterialWorkspaceCanvas(context, layout);
    if (canvas.IsErr()) {
        return canvas;
    }
    return DrawMaterialRightSide(context, layout);
}

[[nodiscard]] auto DrawAnimationWorkspace(DrawContext& context, const EditorUiPreviewLayout& layout)
    -> Result<void> {
    constexpr std::array<std::string_view, 2> kModes{"Dope Sheet", "Curves"};
    const std::string status =
        context.state.transport == EditorUiPreviewTransportState::Playing
            ? "PLAYING · 30 FPS"
            : (context.state.transport == EditorUiPreviewTransportState::Paused
                   ? "PAUSED · FRAME " + std::to_string(context.state.animationFrame)
                   : "STOPPED · FRAME " + std::to_string(context.state.animationFrame));
    auto toolbar = DrawPageModeToolbar(context, layout.contextToolbar, "ANIMATION",
                                       ui_theme::EditorIconRole::EditorAnimation, kModes,
                                       context.state.animationView, status);
    if (toolbar.IsErr()) {
        return toolbar;
    }
    auto rail = DrawPageToolRail(context, layout.toolRail, kAnimationTools,
                                 context.state.animationTool, "animation-tools");
    if (rail.IsErr()) {
        return rail;
    }
    auto deck = DrawAnimationDeck(context, layout.contextDeck);
    if (deck.IsErr()) {
        return deck;
    }
    auto canvas = DrawAnimationWorkspaceCanvas(context, layout);
    if (canvas.IsErr()) {
        return canvas;
    }
    return DrawAnimationRightSide(context, layout);
}

[[nodiscard]] auto DrawProfilerWorkspace(DrawContext& context, const EditorUiPreviewLayout& layout)
    -> Result<void> {
    constexpr std::array<std::string_view, 3> kModes{"CPU", "GPU", "Memory"};
    auto toolbar = DrawPageModeToolbar(
        context, layout.contextToolbar, "PROFILER", ui_theme::EditorIconRole::EditorProfiler,
        kModes, context.state.profilerDomain,
        context.state.profilerCapturing ? "CAPTURING · LIVE" : "CAPTURE PAUSED");
    if (toolbar.IsErr()) {
        return toolbar;
    }
    auto rail = DrawPageToolRail(context, layout.toolRail, kProfilerTools,
                                 context.state.profilerTool, "profiler-tools");
    if (rail.IsErr()) {
        return rail;
    }
    auto deck = DrawProfilerDeck(context, layout.contextDeck);
    if (deck.IsErr()) {
        return deck;
    }
    auto canvas = DrawProfilerWorkspaceCanvas(context, layout);
    if (canvas.IsErr()) {
        return canvas;
    }
    return DrawProfilerRightSide(context, layout);
}

struct WorkTrayTabDescriptor {
    std::string_view label;
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorConsole;
    float width = 0.0F;
};

constexpr std::array kWorkTrayTabs{
    WorkTrayTabDescriptor{"Asset Browser", ui_theme::EditorIconRole::EditorAssetBrowser, 112.0F},
    WorkTrayTabDescriptor{"Console", ui_theme::EditorIconRole::EditorConsole, 82.0F},
    WorkTrayTabDescriptor{"Output Log", ui_theme::EditorIconRole::EditorOutput, 102.0F},
};

[[nodiscard]] auto DrawDrawerTabs(DrawContext& context, const EditorUiPreviewRect& drawer)
    -> Result<void> {
    constexpr float kHeaderHeight = 29.0F;
    DrawPanelHeaderSurface(context, {drawer.x, drawer.y, drawer.width, kHeaderHeight});
    float x = drawer.x + 4.0F;
    ImGui::PushID("drawer-tabs");
    for (std::size_t index = 0; index < kWorkTrayTabs.size(); ++index) {
        const auto& tab = kWorkTrayTabs[index];
        const EditorUiPreviewRect tabRect{x, drawer.y + 1.0F, tab.width, kHeaderHeight - 1.0F};
        ImGui::PushID(static_cast<int>(index));
        const Interaction interaction = Hit(context, "drawer-tab", tabRect);
        ImGui::PopID();
        if (interaction.clicked) {
            context.state.trayTab = index;
        }
        const bool active = context.state.trayTab == index;
        if (active) {
            Fill(context.drawList, tabRect, context.palette.surfaceSelected, 1.5F);
        } else if (interaction.hovered) {
            Fill(context.drawList, tabRect, context.palette.raisedHover, 1.5F);
        }
        auto icon = Icon(
            context, tab.icon, {tabRect.x + 8.0F, tabRect.y + 6.0F, 14.0F, 14.0F},
            active ? context.palette.text
                   : (interaction.hovered ? context.palette.text : context.palette.textSecondary));
        if (icon.IsErr()) {
            ImGui::PopID();
            return icon;
        }
        TextVerticalCenter(context, {tabRect.x, tabRect.y, tabRect.width, tabRect.height},
                           tab.label, active ? context.palette.text : context.palette.textSecondary,
                           28.0F, kFontBody);
        if (index == 2) {
            const float countX =
                tabRect.x + 28.0F + Measure(context, tab.label, kFontBody).x + 6.0F;
            TextVerticalCenter(context, {countX, tabRect.y, 12.0F, tabRect.height}, "3",
                               context.palette.error, 0.0F, kFontBody);
        }
        x += tab.width + 2.0F;
    }

    const EditorUiPreviewRect closeButton{drawer.x + drawer.width - 29.0F, drawer.y + 2.0F, 26.0F,
                                          25.0F};
    const Interaction close = Hit(context, "close-drawer", closeButton);
    if (close.clicked) {
        context.state.trayOpen = false;
    }
    if (close.hovered) {
        DrawFlatSurface(context, closeButton, context.palette.raisedHover);
    }
    auto closeIcon = Icon(context, ui_theme::EditorIconRole::EditorChevronDown,
                          {closeButton.x + 7.0F, closeButton.y + 7.0F, 12.0F, 12.0F},
                          close.hovered ? context.palette.text : context.palette.textMuted);
    ImGui::PopID();
    return closeIcon;
}

enum class AssetPreviewKind : std::uint8_t {
    Mesh,
    Prefab,
    Material,
    Texture,
};

struct AssetCardDescriptor {
    std::string_view label;
    std::string_view type;
    std::string_view extension;
    std::string_view size;
    std::string_view modified;
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorMesh;
    AssetPreviewKind preview = AssetPreviewKind::Mesh;
};

constexpr std::array kPreviewAssets{
    AssetCardDescriptor{"SM_WallPanel_A01", "Static Mesh", ".mesh", "1.8 MB", "Today 10:42",
                        ui_theme::EditorIconRole::EditorMesh, AssetPreviewKind::Mesh},
    AssetCardDescriptor{"SM_WallPanel_A02", "Static Mesh", ".mesh", "1.7 MB", "Today 10:38",
                        ui_theme::EditorIconRole::EditorMesh, AssetPreviewKind::Mesh},
    AssetCardDescriptor{"SM_Floor_Plate_01", "Static Mesh", ".mesh", "2.1 MB", "Yesterday",
                        ui_theme::EditorIconRole::EditorMesh, AssetPreviewKind::Mesh},
    AssetCardDescriptor{"SM_Ceiling_Duct_01", "Static Mesh", ".mesh", "2.6 MB", "Yesterday",
                        ui_theme::EditorIconRole::EditorMesh, AssetPreviewKind::Mesh},
    AssetCardDescriptor{"SM_Column_01", "Static Mesh", ".mesh", "980 KB", "Jul 28",
                        ui_theme::EditorIconRole::EditorMesh, AssetPreviewKind::Mesh},
    AssetCardDescriptor{"SM_Pipe_Bundle_01", "Static Mesh", ".mesh", "3.4 MB", "Jul 28",
                        ui_theme::EditorIconRole::EditorMesh, AssetPreviewKind::Mesh},
    AssetCardDescriptor{"PR_Duct_Module_01", "Prefab", ".prefab", "84 KB", "Today 11:04",
                        ui_theme::EditorIconRole::EditorPrefab, AssetPreviewKind::Prefab},
    AssetCardDescriptor{"PR_Catwalk_01", "Prefab", ".prefab", "72 KB", "Today 09:26",
                        ui_theme::EditorIconRole::EditorPrefab, AssetPreviewKind::Prefab},
    AssetCardDescriptor{"M_Metal_Gunmetal", "Material", ".material", "32 KB", "Jul 27",
                        ui_theme::EditorIconRole::EditorMaterialTool, AssetPreviewKind::Material},
    AssetCardDescriptor{"M_Metal_Worn", "Material", ".material", "36 KB", "Jul 27",
                        ui_theme::EditorIconRole::EditorMaterialTool, AssetPreviewKind::Material},
    AssetCardDescriptor{"T_Dirt_Grunge", "Texture", ".texture", "4.0 MB", "Jul 26",
                        ui_theme::EditorIconRole::EditorShading, AssetPreviewKind::Texture},
    AssetCardDescriptor{"T_Emissive_Orange", "Texture", ".texture", "2.0 MB", "Jul 26",
                        ui_theme::EditorIconRole::EditorShading, AssetPreviewKind::Texture},
};

constexpr std::size_t kNoAssetFolder = std::numeric_limits<std::size_t>::max();

struct AssetFolderDescriptor {
    std::string_view label;
    std::size_t parent = kNoAssetFolder;
    std::size_t depth = 0;
    bool hasChildren = false;
};

constexpr std::array kAssetFolders{
    AssetFolderDescriptor{"Favorites", kNoAssetFolder, 0, false},
    AssetFolderDescriptor{"Content", kNoAssetFolder, 0, true},
    AssetFolderDescriptor{"Environment", 1, 1, true},
    AssetFolderDescriptor{"TestChamber", 2, 2, false},
    AssetFolderDescriptor{"Materials", 1, 1, false},
    AssetFolderDescriptor{"Meshes", 1, 1, false},
    AssetFolderDescriptor{"Textures", 1, 1, false},
    AssetFolderDescriptor{"Blueprints", 1, 1, false},
    AssetFolderDescriptor{"Props", 1, 1, false},
    AssetFolderDescriptor{"UI", 1, 1, false},
    AssetFolderDescriptor{"Recent", kNoAssetFolder, 0, false},
};

struct VisibleAssetSet {
    std::array<std::size_t, kPreviewAssets.size()> indices{};
    std::size_t count = 0;
};

[[nodiscard]] auto AssetMatchesFolder(std::size_t assetIndex, std::size_t folder) -> bool {
    const auto kind = kPreviewAssets[assetIndex].preview;
    switch (folder) {
    case 0:
        return assetIndex == 6 || assetIndex == 8 || assetIndex == 11;
    case 4:
        return kind == AssetPreviewKind::Material;
    case 5:
        return kind == AssetPreviewKind::Mesh;
    case 6:
        return kind == AssetPreviewKind::Texture;
    case 8:
        return kind == AssetPreviewKind::Prefab;
    case 9:
        return false;
    case 10:
        return assetIndex >= 6;
    default:
        return true;
    }
}

[[nodiscard]] auto AssetMatchesFilter(const AssetCardDescriptor& asset,
                                      EditorUiPreviewAssetFilter filter) -> bool {
    switch (filter) {
    case EditorUiPreviewAssetFilter::All:
        return true;
    case EditorUiPreviewAssetFilter::StaticMesh:
        return asset.preview == AssetPreviewKind::Mesh;
    case EditorUiPreviewAssetFilter::Prefab:
        return asset.preview == AssetPreviewKind::Prefab;
    case EditorUiPreviewAssetFilter::Material:
        return asset.preview == AssetPreviewKind::Material;
    case EditorUiPreviewAssetFilter::Texture:
        return asset.preview == AssetPreviewKind::Texture;
    }
    return false;
}

[[nodiscard]] auto ContainsCaseInsensitive(std::string_view value, std::string_view query) -> bool {
    if (query.empty()) {
        return true;
    }
    return std::search(value.begin(), value.end(), query.begin(), query.end(),
                       [](char left, char right) {
                           return std::tolower(static_cast<unsigned char>(left)) ==
                                  std::tolower(static_cast<unsigned char>(right));
                       }) != value.end();
}

[[nodiscard]] auto ResolveVisibleAssets(const EditorUiPreviewAssetBrowserState& state)
    -> VisibleAssetSet {
    VisibleAssetSet visible{};
    for (std::size_t index = 0; index < kPreviewAssets.size(); ++index) {
        const auto& asset = kPreviewAssets[index];
        if (!AssetMatchesFolder(index, state.folder) || !AssetMatchesFilter(asset, state.filter) ||
            (!ContainsCaseInsensitive(asset.label, state.search) &&
             !ContainsCaseInsensitive(asset.type, state.search))) {
            continue;
        }
        visible.indices[visible.count++] = index;
    }
    std::sort(visible.indices.begin(), visible.indices.begin() + visible.count,
              [&](std::size_t left, std::size_t right) {
                  const auto& a = kPreviewAssets[left];
                  const auto& b = kPreviewAssets[right];
                  if (state.sort == EditorUiPreviewAssetSort::Type && a.type != b.type) {
                      return a.type < b.type;
                  }
                  return a.label < b.label;
              });
    return visible;
}

[[nodiscard]] auto DrawAssetCommandButton(DrawContext& context, const char* id,
                                          const EditorUiPreviewRect& rect,
                                          ui_theme::EditorIconRole iconRole, std::string_view label,
                                          bool persistentSurface) -> Result<bool> {
    const Interaction interaction = Hit(context, id, rect);
    if (persistentSurface) {
        const ImU32 fill = interaction.pressed ? context.palette.surfaceSelected
                                               : (interaction.hovered ? context.palette.raisedHover
                                                                      : context.palette.raised);
        Fill(context.drawList, rect, fill, 2.0F);
    } else if (interaction.hovered || interaction.pressed) {
        Fill(context.drawList, rect,
             interaction.pressed ? context.palette.surfaceSelected : context.palette.raisedHover,
             1.5F);
    }
    const float iconSize = iconRole == ui_theme::EditorIconRole::EditorAssetAdd ? 17.0F : 15.0F;
    auto icon =
        Icon(context, iconRole,
             {rect.x + 7.0F, rect.y + (rect.height - iconSize) * 0.5F, iconSize, iconSize},
             iconRole == ui_theme::EditorIconRole::EditorAssetAdd
                 ? context.palette.accentHigh
                 : (interaction.hovered ? context.palette.text : context.palette.textSecondary));
    if (icon.IsErr()) {
        return Result<bool>::Err(std::move(icon).TakeError());
    }
    TextVerticalCenter(context, rect, label,
                       interaction.hovered ? context.palette.text : context.palette.textSecondary,
                       27.0F, kFontBody);
    return Result<bool>::Ok(interaction.clicked);
}

[[nodiscard]] auto DrawAssetNavigationButton(DrawContext& context, const char* id,
                                             const EditorUiPreviewRect& rect,
                                             ui_theme::EditorIconRole iconRole, bool enabled)
    -> Result<bool> {
    constexpr float kIconSize = 14.0F;
    const Interaction interaction = Hit(context, id, rect);
    if (enabled && (interaction.hovered || interaction.pressed)) {
        Fill(context.drawList, rect,
             interaction.pressed ? context.palette.surfaceSelected : context.palette.raisedHover,
             1.5F);
    }
    auto icon =
        Icon(context, iconRole,
             {rect.x + (rect.width - kIconSize) * 0.5F, rect.y + (rect.height - kIconSize) * 0.5F,
              kIconSize, kIconSize},
             enabled ? (interaction.hovered ? context.palette.text : context.palette.textSecondary)
                     : context.palette.textMuted);
    if (icon.IsErr()) {
        return Result<bool>::Err(std::move(icon).TakeError());
    }
    return Result<bool>::Ok(enabled && interaction.clicked);
}

[[nodiscard]] auto DrawAssetLabeledControl(DrawContext& context, const char* id,
                                           const EditorUiPreviewRect& rect, std::string_view label,
                                           bool active = false, bool dropDown = false)
    -> Result<bool> {
    const Interaction interaction = Hit(context, id, rect);
    const ImU32 fill =
        active ? context.palette.surfaceSelected
               : (interaction.hovered ? context.palette.raisedHover : context.palette.control);
    Fill(context.drawList, rect, fill, 2.0F);
    Stroke(context.drawList, rect, WithAlpha(context.palette.border, 72), 2.0F);
    if (active) {
        HorizontalLine(context.drawList, rect.x + 3.0F, rect.x + rect.width - 3.0F,
                       rect.y + rect.height - 2.0F, context.palette.accent, 2.0F);
    }
    const ImU32 textColor =
        active ? context.palette.text
               : (interaction.hovered ? context.palette.text : context.palette.textSecondary);
    if (dropDown) {
        TextVerticalCenter(context, rect, label, textColor, 7.0F, kFontBody);
        auto chevron = Icon(context, ui_theme::EditorIconRole::EditorChevronDown,
                            {rect.x + rect.width - 15.0F, rect.y + 7.0F, 10.0F, 10.0F},
                            interaction.hovered ? context.palette.text : context.palette.textMuted);
        if (chevron.IsErr()) {
            return Result<bool>::Err(std::move(chevron).TakeError());
        }
    } else {
        TextCentered(context, rect, label, textColor, kFontBody);
    }
    return Result<bool>::Ok(interaction.clicked);
}

[[nodiscard]] auto DrawAssetIconToggle(DrawContext& context, const char* id,
                                       const EditorUiPreviewRect& rect,
                                       ui_theme::EditorIconRole iconRole, bool active)
    -> Result<bool> {
    const Interaction interaction = Hit(context, id, rect);
    const ImU32 fill =
        active ? context.palette.surfaceSelected
               : (interaction.hovered ? context.palette.raisedHover : context.palette.control);
    if (active || interaction.hovered || interaction.pressed) {
        Fill(context.drawList, rect, fill, 2.0F);
    }
    if (active) {
        HorizontalLine(context.drawList, rect.x + 3.0F, rect.x + rect.width - 3.0F,
                       rect.y + rect.height - 2.0F, context.palette.accent, 2.0F);
    }
    auto icon = Icon(
        context, iconRole, {rect.x + 6.0F, rect.y + 6.0F, rect.width - 12.0F, rect.height - 12.0F},
        active ? context.palette.text
               : (interaction.hovered ? context.palette.text : context.palette.textSecondary));
    if (icon.IsErr()) {
        return Result<bool>::Err(std::move(icon).TakeError());
    }
    return Result<bool>::Ok(interaction.clicked);
}

void DrawAssetThumbnailSlider(DrawContext& context, const char* id, const EditorUiPreviewRect& rect,
                              std::size_t& value) {
    value = std::min<std::size_t>(value, 2);
    const Interaction interaction = Hit(context, id, rect);
    const float trackX0 = rect.x + 10.0F;
    const float trackX1 = rect.x + rect.width - 10.0F;
    const float trackY = rect.y + rect.height * 0.5F;
    const float fraction = static_cast<float>(value) / 2.0F;
    const float thumbX = trackX0 + (trackX1 - trackX0) * fraction;
    HorizontalLine(context.drawList, trackX0, trackX1, trackY,
                   WithAlpha(context.palette.borderStrong, 190), 2.0F);
    HorizontalLine(context.drawList, trackX0, thumbX, trackY, context.palette.accent, 2.0F);
    context.drawList.AddCircleFilled(
        {thumbX, trackY}, interaction.hovered ? 4.0F : 3.5F,
        interaction.pressed ? context.palette.accentHigh : context.palette.accent, 16);
    if (interaction.clicked || interaction.pressed) {
        const auto output = context.drawList.ToOutput(rect);
        const float outputTrackX0 = output.x + context.drawList.ToOutput(10.0F);
        const float outputTrackX1 = output.x + output.width - context.drawList.ToOutput(10.0F);
        const float mouseFraction = std::clamp((ImGui::GetIO().MousePos.x - outputTrackX0) /
                                                   std::max(1.0F, outputTrackX1 - outputTrackX0),
                                               0.0F, 1.0F);
        value = static_cast<std::size_t>(std::lround(mouseFraction * 2.0F));
    }
}

struct AssetToolbarControlLayout {
    bool compact = false;
    EditorUiPreviewRect search;
    EditorUiPreviewRect filter;
    EditorUiPreviewRect filterClear;
    EditorUiPreviewRect sort;
    EditorUiPreviewRect grid;
    EditorUiPreviewRect list;
    EditorUiPreviewRect size;
};

[[nodiscard]] auto BuildAssetToolbarControlLayout(const EditorUiPreviewRect& toolbar,
                                                  bool filterActive) -> AssetToolbarControlLayout {
    constexpr float kHeight = 24.0F;
    constexpr float kGap = 4.0F;
    const bool compact = toolbar.width < 850.0F;
    const float searchWidth = compact ? 100.0F : 150.0F;
    const float filterWidth = compact ? 30.0F : 100.0F;
    constexpr float kFilterClearWidth = 20.0F;
    const float sortWidth = compact ? 82.0F : 98.0F;
    const float viewWidth = compact ? 26.0F : 28.0F;
    const float sizeWidth = compact ? 58.0F : 74.0F;
    const float controlsWidth =
        searchWidth + filterWidth + sortWidth + viewWidth * 2.0F + sizeWidth + kGap * 5.0F;
    float x = std::max(toolbar.x + 6.0F, toolbar.x + toolbar.width - controlsWidth - 6.0F);
    const float y = toolbar.y + 3.0F;
    AssetToolbarControlLayout layout{};
    layout.compact = compact;
    layout.search = {x, y, searchWidth, kHeight};
    x += searchWidth + kGap;
    const bool showClear = filterActive && !compact;
    layout.filter = {x, y, showClear ? filterWidth - kFilterClearWidth : filterWidth, kHeight};
    layout.filterClear = {x + filterWidth - kFilterClearWidth, y,
                          showClear ? kFilterClearWidth : 0.0F, kHeight};
    x += filterWidth + kGap;
    layout.sort = {x, y, sortWidth, kHeight};
    x += sortWidth + kGap;
    layout.grid = {x, y, viewWidth, kHeight};
    x += viewWidth + kGap;
    layout.list = {x, y, viewWidth, kHeight};
    x += viewWidth + kGap;
    layout.size = {x, y, sizeWidth, kHeight};
    return layout;
}

void DrawAssetVerticalScrollbar(DrawContext& context, const char* id,
                                const EditorUiPreviewRect& gutter, float viewportHeight,
                                float contentHeight, float& scrollOffset) {
    Fill(context.drawList, gutter, context.palette.inset);
    VerticalLine(context.drawList, gutter.x, gutter.y, gutter.y + gutter.height,
                 WithAlpha(context.palette.divider, 150));
    const float maxScroll = std::max(0.0F, contentHeight - viewportHeight);
    if (maxScroll <= 0.0F) {
        scrollOffset = 0.0F;
        return;
    }
    scrollOffset = std::clamp(scrollOffset, 0.0F, maxScroll);
    const float thumbHeight =
        std::max(24.0F, gutter.height * viewportHeight / std::max(contentHeight, 1.0F));
    const float travel = std::max(0.0F, gutter.height - thumbHeight);
    const float thumbY = gutter.y + travel * (scrollOffset / maxScroll);
    const EditorUiPreviewRect thumb{gutter.x + 2.0F, thumbY, gutter.width - 4.0F, thumbHeight};
    ImGui::PushID(id);
    const Interaction interaction = Hit(context, "thumb", thumb);
    ImGui::PopID();
    if (interaction.pressed && travel > 0.0F) {
        const float outputScale = context.drawList.ToOutput(1.0F);
        const float logicalDelta =
            outputScale > 0.0F ? ImGui::GetIO().MouseDelta.y / outputScale : 0.0F;
        scrollOffset =
            std::clamp(scrollOffset + logicalDelta * maxScroll / travel, 0.0F, maxScroll);
    }
    Fill(context.drawList, thumb,
         interaction.hovered ? context.palette.borderStrong : context.palette.border, 3.0F);
}

[[nodiscard]] auto FolderIsVisible(const EditorUiPreviewAssetBrowserState& state,
                                   std::size_t folder) -> bool {
    std::size_t parent = kAssetFolders[folder].parent;
    while (parent != kNoAssetFolder) {
        if (!state.folderExpanded[parent]) {
            return false;
        }
        parent = kAssetFolders[parent].parent;
    }
    return true;
}

[[nodiscard]] auto DrawAssetBrowserToolbar(DrawContext& context, const EditorUiPreviewRect& toolbar)
    -> Result<void> {
    auto& state = context.state.assetBrowser;
    Fill(context.drawList, toolbar, context.palette.raised);
    constexpr float kButtonHeight = 24.0F;
    const float firstRowY = toolbar.y + 3.0F;
    float x = toolbar.x + 6.0F;
    const AssetToolbarControlLayout controls =
        BuildAssetToolbarControlLayout(toolbar, state.filter != EditorUiPreviewAssetFilter::All);

    auto add =
        controls.compact
            ? DrawAssetIconToggle(context, "asset-add", {x, firstRowY, 28.0F, kButtonHeight},
                                  ui_theme::EditorIconRole::EditorAssetAdd, state.addMenuOpen)
            : DrawAssetCommandButton(context, "asset-add", {x, firstRowY, 57.0F, kButtonHeight},
                                     ui_theme::EditorIconRole::EditorAssetAdd, "Add", true);
    if (add.IsErr()) {
        return Result<void>::Err(std::move(add).TakeError());
    }
    if (add.Unwrap()) {
        state.addMenuOpen = !state.addMenuOpen;
        state.filterMenuOpen = false;
        state.sortMenuOpen = false;
    }
    x += controls.compact ? 32.0F : 61.0F;
    auto import =
        controls.compact
            ? DrawAssetIconToggle(context, "asset-import", {x, firstRowY, 28.0F, kButtonHeight},
                                  ui_theme::EditorIconRole::EditorAssetImport, false)
            : DrawAssetCommandButton(context, "asset-import", {x, firstRowY, 68.0F, kButtonHeight},
                                     ui_theme::EditorIconRole::EditorAssetImport, "Import", false);
    if (import.IsErr()) {
        return Result<void>::Err(std::move(import).TakeError());
    }
    if (import.Unwrap()) {
        state.actionStatus = "Import dialog requested";
        state.addMenuOpen = false;
        state.filterMenuOpen = false;
        state.sortMenuOpen = false;
    }
    x += controls.compact ? 36.0F : 77.0F;
    VerticalRecessedDivider(context.drawList, x, firstRowY + 3.0F, firstRowY + kButtonHeight - 3.0F,
                            context.palette.raised);
    x += 8.0F;

    auto back = DrawAssetNavigationButton(
        context, "asset-back", {x, firstRowY, 24.0F, kButtonHeight},
        ui_theme::EditorIconRole::EditorHistoryBack, CanNavigateEditorUiPreviewAssetBack(state));
    if (back.IsErr()) {
        return Result<void>::Err(std::move(back).TakeError());
    }
    if (back.Unwrap()) {
        NavigateEditorUiPreviewAssetBack(state);
    }
    x += 26.0F;
    auto forward =
        DrawAssetNavigationButton(context, "asset-forward", {x, firstRowY, 24.0F, kButtonHeight},
                                  ui_theme::EditorIconRole::EditorHistoryForward,
                                  CanNavigateEditorUiPreviewAssetForward(state));
    if (forward.IsErr()) {
        return Result<void>::Err(std::move(forward).TakeError());
    }
    if (forward.Unwrap()) {
        NavigateEditorUiPreviewAssetForward(state);
    }
    x += 26.0F;
    const std::size_t parent = kAssetFolders[state.folder].parent;
    auto up = DrawAssetNavigationButton(context, "asset-up", {x, firstRowY, 24.0F, kButtonHeight},
                                        ui_theme::EditorIconRole::EditorFolderUp,
                                        parent != kNoAssetFolder);
    if (up.IsErr()) {
        return Result<void>::Err(std::move(up).TakeError());
    }
    if (up.Unwrap() && parent != kNoAssetFolder) {
        NavigateEditorUiPreviewAssetFolder(state, parent);
    }
    x += 32.0F;

    if (!controls.compact) {
        std::array<std::size_t, 4> breadcrumb{};
        std::size_t breadcrumbCount = 0;
        for (std::size_t folder = state.folder;
             folder != kNoAssetFolder && breadcrumbCount < breadcrumb.size();
             folder = kAssetFolders[folder].parent) {
            breadcrumb[breadcrumbCount++] = folder;
        }
        for (std::size_t reverse = breadcrumbCount; reverse > 0; --reverse) {
            const std::size_t folder = breadcrumb[reverse - 1];
            const auto label = kAssetFolders[folder].label;
            const ImVec2 labelSize = Measure(context, label, kFontBody);
            const EditorUiPreviewRect segment{x, firstRowY, labelSize.x + 8.0F, kButtonHeight};
            ImGui::PushID(static_cast<int>(folder));
            const Interaction breadcrumbInteraction = Hit(context, "asset-breadcrumb", segment);
            ImGui::PopID();
            if (breadcrumbInteraction.clicked) {
                NavigateEditorUiPreviewAssetFolder(state, folder);
            }
            TextVerticalCenter(context, segment, label,
                               folder == state.folder ? context.palette.text
                                                      : context.palette.textSecondary,
                               4.0F, kFontBody);
            x += segment.width;
            if (reverse > 1) {
                auto separator =
                    Icon(context, ui_theme::EditorIconRole::EditorBreadcrumbRight,
                         {x, firstRowY + 7.0F, 10.0F, 10.0F}, context.palette.textMuted);
                if (separator.IsErr()) {
                    return separator;
                }
                x += 12.0F;
            }
        }
    }

    const bool filterActive = state.filter != EditorUiPreviewAssetFilter::All;
    const EditorUiPreviewRect search = controls.search;
    DrawInsetSurface(context, search);
    const Interaction searchInteraction = Hit(context, "asset-search", search);
    if (searchInteraction.clicked) {
        state.searchFocused = true;
        state.addMenuOpen = false;
    }
    if (state.searchFocused) {
        const ImGuiIO& io = ImGui::GetIO();
        for (const ImWchar character : io.InputQueueCharacters) {
            if (character >= 32 && character < 127 && state.search.size() < 48) {
                state.search.push_back(static_cast<char>(character));
                state.contentScroll = 0.0F;
            }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Backspace, false) && !state.search.empty()) {
            state.search.pop_back();
            state.contentScroll = 0.0F;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
            ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
            state.searchFocused = false;
        }
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !searchInteraction.hovered &&
            !searchInteraction.clicked) {
            state.searchFocused = false;
        }
    }
    auto searchIcon =
        Icon(context, ui_theme::EditorIconRole::EditorSearch,
             {search.x + 6.0F, search.y + 6.0F, 12.0F, 12.0F}, context.palette.textMuted);
    if (searchIcon.IsErr()) {
        return searchIcon;
    }
    const std::string_view searchLabel = state.search.empty() ? std::string_view{"Search assets..."}
                                                              : std::string_view{state.search};
    TextVerticalCenter(context, search, searchLabel,
                       state.search.empty() ? context.palette.textMuted : context.palette.text,
                       24.0F, kFontBody);
    if (state.searchFocused) {
        HorizontalLine(context.drawList, search.x + 3.0F, search.x + search.width - 3.0F,
                       search.y + search.height - 2.0F, context.palette.accent, 1.0F);
        const float caretX =
            std::min(search.x + search.width - 7.0F,
                     search.x + 24.0F + Measure(context, state.search, kFontBody).x);
        VerticalLine(context.drawList, caretX, search.y + 5.0F, search.y + 19.0F,
                     context.palette.text);
    }
    constexpr std::array<std::string_view, 5> kFilterLabels{"Filter", "Mesh", "Prefab", "Material",
                                                            "Texture"};
    auto filter =
        controls.compact
            ? DrawAssetIconToggle(context, "asset-filter", controls.filter,
                                  ui_theme::EditorIconRole::EditorAssetFilter, filterActive)
            : DrawAssetLabeledControl(context, "asset-filter", controls.filter,
                                      kFilterLabels[static_cast<std::size_t>(state.filter)],
                                      filterActive, true);
    if (filter.IsErr()) {
        return Result<void>::Err(std::move(filter).TakeError());
    }
    if (filter.Unwrap()) {
        state.filterMenuOpen = !state.filterMenuOpen;
        state.sortMenuOpen = false;
        state.addMenuOpen = false;
    }
    if (filterActive && controls.filterClear.width > 0.0F) {
        auto clear =
            DrawAssetLabeledControl(context, "asset-filter-clear", controls.filterClear, "x", true);
        if (clear.IsErr()) {
            return Result<void>::Err(std::move(clear).TakeError());
        }
        if (clear.Unwrap()) {
            state.filter = EditorUiPreviewAssetFilter::All;
            state.filterMenuOpen = false;
            state.contentScroll = 0.0F;
        }
    }
    const std::string sortLabel =
        state.sort == EditorUiPreviewAssetSort::Name ? "Sort: Name" : "Sort: Type";
    auto sort =
        DrawAssetLabeledControl(context, "asset-sort", controls.sort, sortLabel, false, true);
    if (sort.IsErr()) {
        return Result<void>::Err(std::move(sort).TakeError());
    }
    if (sort.Unwrap()) {
        state.sortMenuOpen = !state.sortMenuOpen;
        state.filterMenuOpen = false;
        state.addMenuOpen = false;
    }
    auto grid = DrawAssetIconToggle(context, "asset-grid-view", controls.grid,
                                    ui_theme::EditorIconRole::EditorAssetTile,
                                    state.viewMode == EditorUiPreviewAssetViewMode::Grid);
    if (grid.IsErr()) {
        return Result<void>::Err(std::move(grid).TakeError());
    }
    if (grid.Unwrap()) {
        state.viewMode = EditorUiPreviewAssetViewMode::Grid;
        state.contentScroll = 0.0F;
    }
    auto list = DrawAssetIconToggle(context, "asset-list-view", controls.list,
                                    ui_theme::EditorIconRole::EditorAssetList,
                                    state.viewMode == EditorUiPreviewAssetViewMode::List);
    if (list.IsErr()) {
        return Result<void>::Err(std::move(list).TakeError());
    }
    if (list.Unwrap()) {
        state.viewMode = EditorUiPreviewAssetViewMode::List;
        state.contentScroll = 0.0F;
    }
    const std::size_t previousThumbnailSize = state.thumbnailSize;
    DrawAssetThumbnailSlider(context, "asset-thumbnail-size", controls.size, state.thumbnailSize);
    if (state.thumbnailSize != previousThumbnailSize) {
        state.contentScroll = 0.0F;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawAssetSourceTree(DrawContext& context, const EditorUiPreviewRect& tree)
    -> Result<void> {
    auto& state = context.state.assetBrowser;
    Fill(context.drawList, tree, context.palette.browser);
    const EditorUiPreviewRect header{tree.x, tree.y, tree.width, 25.0F};
    const Interaction headerInteraction = Hit(context, "asset-sources-toggle", header);
    if (headerInteraction.clicked) {
        state.sourcesOpen = !state.sourcesOpen;
        state.sourceScroll = 0.0F;
    }
    if (!state.sourcesOpen) {
        auto expand =
            Icon(context, ui_theme::EditorIconRole::EditorChevronRight,
                 {header.x + 8.0F, header.y + 7.0F, 11.0F, 11.0F}, context.palette.textSecondary);
        if (expand.IsErr()) {
            return expand;
        }
        return Result<void>::Ok();
    }
    Text(context, {tree.x + 9.0F, tree.y + 8.0F}, "SOURCES", context.palette.textMuted,
         kFontAnnotation);
    auto collapse = Icon(context, ui_theme::EditorIconRole::EditorChevronLeft,
                         {tree.x + tree.width - 19.0F, tree.y + 7.0F, 11.0F, 11.0F},
                         context.palette.textSecondary);
    if (collapse.IsErr()) {
        return collapse;
    }

    std::array<std::size_t, kAssetFolders.size()> visibleFolders{};
    std::size_t visibleCount = 0;
    for (std::size_t index = 0; index < kAssetFolders.size(); ++index) {
        if (FolderIsVisible(state, index)) {
            visibleFolders[visibleCount++] = index;
        }
    }
    constexpr float kRowHeight = 29.0F;
    constexpr float kScrollbarWidth = 11.0F;
    const EditorUiPreviewRect viewport{tree.x, tree.y + 25.0F, tree.width,
                                       std::max(0.0F, tree.height - 25.0F)};
    const float contentHeight = static_cast<float>(visibleCount) * kRowHeight;
    const bool scrollbarVisible = contentHeight > viewport.height;
    const float rowWidth = tree.width - 1.0F - (scrollbarVisible ? kScrollbarWidth : 0.0F);
    const float maxScroll = std::max(0.0F, contentHeight - viewport.height);
    state.sourceScroll = std::clamp(state.sourceScroll, 0.0F, maxScroll);
    const auto outputViewport = context.drawList.ToOutput(viewport);
    if (ImGui::IsMouseHoveringRect(Min(outputViewport), Max(outputViewport))) {
        state.sourceScroll =
            std::clamp(state.sourceScroll - ImGui::GetIO().MouseWheel * 28.0F, 0.0F, maxScroll);
    }

    context.drawList.PushClipRect(Min(viewport), Max(viewport), true);
    ImGui::PushID("asset-source-tree");
    const bool popupOpen = state.addMenuOpen || state.filterMenuOpen || state.sortMenuOpen;
    for (std::size_t visibleIndex = 0; visibleIndex < visibleCount; ++visibleIndex) {
        const std::size_t index = visibleFolders[visibleIndex];
        const auto& folder = kAssetFolders[index];
        const float rowY =
            viewport.y + static_cast<float>(visibleIndex) * kRowHeight - state.sourceScroll;
        const EditorUiPreviewRect row{tree.x + 3.0F, rowY, rowWidth - 6.0F, 28.0F};
        if (row.y + row.height < viewport.y || row.y > viewport.y + viewport.height) {
            continue;
        }
        ImGui::PushID(static_cast<int>(index));
        const Interaction interaction =
            popupOpen ? Interaction{} : Hit(context, "source-folder", row);
        ImGui::PopID();
        const bool selected = state.folder == index;
        if (selected) {
            Fill(context.drawList, row, context.palette.surfaceSelected, 1.5F);
            Fill(context.drawList, {row.x, row.y + 2.0F, 2.0F, row.height - 4.0F},
                 context.palette.accent, 1.0F);
        } else if (interaction.hovered) {
            Fill(context.drawList, row, context.palette.raisedHover, 1.5F);
        }
        const float indent = 7.0F + static_cast<float>(folder.depth) * 15.0F;
        bool chevronClicked = false;
        if (folder.hasChildren) {
            const EditorUiPreviewRect chevronRect{row.x + indent, row.y + 8.5F, 11.0F, 11.0F};
            ImGui::PushID(static_cast<int>(index));
            const Interaction chevronInteraction = Hit(context, "folder-chevron", chevronRect);
            ImGui::PopID();
            if (chevronInteraction.clicked) {
                state.folderExpanded[index] = !state.folderExpanded[index];
                chevronClicked = true;
            }
            auto chevron =
                Icon(context,
                     state.folderExpanded[index] ? ui_theme::EditorIconRole::EditorChevronDown
                                                 : ui_theme::EditorIconRole::EditorChevronRight,
                     chevronRect, context.palette.textMuted);
            if (chevron.IsErr()) {
                ImGui::PopID();
                context.drawList.PopClipRect();
                return chevron;
            }
        }
        if (interaction.clicked && !chevronClicked) {
            NavigateEditorUiPreviewAssetFolder(state, index);
        }
        auto folderIcon =
            Icon(context, ui_theme::EditorIconRole::EditorAssetFolder,
                 {row.x + indent + 16.0F, row.y + 2.0F, 24.0F, 24.0F}, Srgb(201, 164, 73));
        if (folderIcon.IsErr()) {
            ImGui::PopID();
            context.drawList.PopClipRect();
            return folderIcon;
        }
        TextVerticalCenter(context, row, folder.label,
                           selected ? context.palette.text : context.palette.textSecondary,
                           indent + 45.0F, kFontBody);
    }
    ImGui::PopID();
    context.drawList.PopClipRect();
    if (scrollbarVisible) {
        DrawAssetVerticalScrollbar(context, "asset-source-scroll",
                                   {tree.x + tree.width - kScrollbarWidth - 1.0F, viewport.y,
                                    kScrollbarWidth, viewport.height},
                                   viewport.height, contentHeight, state.sourceScroll);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawAssetPreview(DrawContext& context, const EditorUiPreviewRect& preview,
                                    const AssetCardDescriptor& asset) -> Result<void> {
    constexpr float kThumbnailRounding = 3.0F;
    Fill(context.drawList, preview, context.palette.thumbnail, kThumbnailRounding);
    const ImVec2 center{preview.x + preview.width * 0.5F, preview.y + preview.height * 0.5F};
    switch (asset.preview) {
    case AssetPreviewKind::Material:
        context.drawList.AddCircleFilled(center, 22.0F, Srgb(25, 25, 23), 32);
        context.drawList.AddCircleFilled({center.x - 3.0F, center.y - 4.0F}, 16.0F,
                                         Srgb(58, 58, 54), 32);
        context.drawList.AddCircleFilled({center.x - 7.0F, center.y - 8.0F}, 6.0F,
                                         Srgb(112, 112, 105), 24);
        return Result<void>::Ok();
    case AssetPreviewKind::Texture: {
        const ImU32 bright =
            asset.label == "T_Emissive_Orange" ? context.palette.accent : Srgb(66, 61, 53);
        // Keep texture content inside the same rounded silhouette as every other
        // thumbnail. The inset glow preserves the light-to-dark texture cue
        // without a square gradient quad covering the rounded background.
        Fill(context.drawList,
             {preview.x + preview.width * 0.42F, preview.y + 1.0F, preview.width * 0.58F - 1.0F,
              preview.height - 2.0F},
             WithAlpha(bright, 190), 2.0F);
        for (int line = 1; line < 4; ++line) {
            const float lineX = preview.x + preview.width * static_cast<float>(line) / 4.0F;
            VerticalLine(context.drawList, lineX, preview.y + 3.0F,
                         preview.y + preview.height - 3.0F,
                         WithAlpha(context.palette.borderStrong, 80));
        }
        return Result<void>::Ok();
    }
    case AssetPreviewKind::Mesh:
    case AssetPreviewKind::Prefab: {
        // Icon-only cards carry a muted per-type strip so mesh/prefab tiles are
        // distinguishable at a glance without another loud color.
        const ImU32 typeStrip = asset.preview == AssetPreviewKind::Mesh ? Srgb(91, 132, 172, 200)
                                                                        : Srgb(79, 163, 160, 200);
        Fill(context.drawList, {preview.x, preview.y + preview.height - 3.0F, preview.width, 3.0F},
             typeStrip);
        return Icon(context, asset.icon, {center.x - 16.0F, center.y - 18.0F, 32.0F, 32.0F},
                    0xFFFFFFFFU);
    }
    }
    return Result<void>::Err(ErrorCode::InvalidData, "Asset preview kind is invalid",
                             ErrorSubsystem::Editor);
}

[[nodiscard]] auto DrawAssetContent(DrawContext& context, const EditorUiPreviewRect& content,
                                    const VisibleAssetSet& visible) -> Result<void> {
    auto& state = context.state.assetBrowser;
    Fill(context.drawList, content, context.palette.canvas);
    const float headerHeight = state.viewMode == EditorUiPreviewAssetViewMode::List ? 50.0F : 25.0F;
    const EditorUiPreviewRect header{content.x, content.y, content.width, headerHeight};
    Fill(context.drawList, header, context.palette.browser);
    float countLabelOffset = 9.0F;
    if (!state.sourcesOpen) {
        const EditorUiPreviewRect expandButton{header.x + 4.0F, header.y + 3.0F, 19.0F, 19.0F};
        const Interaction expandInteraction = Hit(context, "asset-sources-expand", expandButton);
        if (expandInteraction.hovered) {
            Fill(context.drawList, expandButton, context.palette.raisedHover, 2.0F);
        }
        auto expand = Icon(context, ui_theme::EditorIconRole::EditorChevronRight,
                           {expandButton.x + 4.0F, expandButton.y + 4.0F, 11.0F, 11.0F},
                           context.palette.textSecondary);
        if (expand.IsErr()) {
            return expand;
        }
        if (expandInteraction.clicked) {
            state.sourcesOpen = true;
            state.sourceScroll = 0.0F;
        }
        VerticalLine(context.drawList, header.x + 28.0F, header.y + 4.0F,
                     header.y + header.height - 4.0F, WithAlpha(context.palette.divider, 128));
        countLabelOffset = 36.0F;
    }
    const std::string countLabel = std::string(kAssetFolders[state.folder].label) + " · " +
                                   std::to_string(visible.count) + " assets";
    TextVerticalCenter(context, header, countLabel, context.palette.textSecondary, countLabelOffset,
                       kFontBody);
    if (state.viewMode == EditorUiPreviewAssetViewMode::Grid) {
        const std::string rightLabel = state.sort == EditorUiPreviewAssetSort::Name
                                           ? "Sort: Name · Group: None"
                                           : "Sort: Type · Group: None";
        const ImVec2 size = Measure(context, rightLabel, kFontBody);
        TextVerticalCenter(context, header, rightLabel, context.palette.textMuted,
                           header.width - size.x - 9.0F, kFontBody);
    } else {
        const EditorUiPreviewRect columns{header.x, header.y + 25.0F, header.width, 25.0F};
        HorizontalLine(context.drawList, columns.x, columns.x + columns.width, columns.y,
                       WithAlpha(context.palette.divider, 96));
        TextVerticalCenter(context, {columns.x, columns.y, columns.width * 0.48F, columns.height},
                           "Name", context.palette.textMuted, 9.0F, kFontAnnotation);
        TextVerticalCenter(
            context,
            {columns.x + columns.width * 0.48F, columns.y, columns.width * 0.18F, columns.height},
            "Type", context.palette.textMuted, 0.0F, kFontAnnotation);
        TextVerticalCenter(
            context,
            {columns.x + columns.width * 0.66F, columns.y, columns.width * 0.12F, columns.height},
            "Size", context.palette.textMuted, 0.0F, kFontAnnotation);
        TextVerticalCenter(
            context,
            {columns.x + columns.width * 0.78F, columns.y, columns.width * 0.22F, columns.height},
            "Modified", context.palette.textMuted, 0.0F, kFontAnnotation);
    }

    const EditorUiPreviewRect viewport{
        content.x,
        content.y + headerHeight,
        content.width,
        std::max(0.0F, content.height - headerHeight),
    };
    const auto layout = ComputeEditorUiPreviewAssetContentLayout(
        viewport.width, viewport.height, visible.count, state.viewMode, state.thumbnailSize);
    state.contentScroll = std::clamp(state.contentScroll, 0.0F, layout.maxScroll);
    const auto outputViewport = context.drawList.ToOutput(viewport);
    if (ImGui::IsMouseHoveringRect(Min(outputViewport), Max(outputViewport))) {
        state.contentScroll = std::clamp(state.contentScroll - ImGui::GetIO().MouseWheel * 36.0F,
                                         0.0F, layout.maxScroll);
    }

    const EditorUiPreviewRect itemViewport{viewport.x, viewport.y, layout.contentWidth,
                                           viewport.height};
    context.drawList.PushClipRect(Min(itemViewport), Max(itemViewport), true);
    ImGui::PushID("asset-content");
    const bool popupOpen = state.addMenuOpen || state.filterMenuOpen || state.sortMenuOpen;
    if (state.viewMode == EditorUiPreviewAssetViewMode::Grid) {
        constexpr float kGap = 10.0F;
        constexpr float kCardRounding = 4.0F;
        for (std::size_t visibleIndex = 0; visibleIndex < visible.count; ++visibleIndex) {
            const std::size_t column = visibleIndex % layout.columns;
            const std::size_t row = visibleIndex / layout.columns;
            const EditorUiPreviewRect card{
                itemViewport.x + 10.0F + static_cast<float>(column) * (layout.itemWidth + kGap),
                itemViewport.y + 10.0F + static_cast<float>(row) * (layout.itemHeight + kGap) -
                    state.contentScroll,
                layout.itemWidth,
                layout.itemHeight,
            };
            if (card.y + card.height < itemViewport.y ||
                card.y > itemViewport.y + itemViewport.height) {
                continue;
            }
            const std::size_t assetIndex = visible.indices[visibleIndex];
            const auto& asset = kPreviewAssets[assetIndex];
            ImGui::PushID(static_cast<int>(assetIndex));
            const Interaction interaction =
                popupOpen ? Interaction{} : Hit(context, "asset-card", card);
            ImGui::PopID();
            if (interaction.clicked) {
                state.selectedAsset = assetIndex;
                state.actionStatus.clear();
            }
            const bool selected = state.selectedAsset == assetIndex;
            Fill(context.drawList, card,
                 selected
                     ? context.palette.surfaceSelected
                     : (interaction.hovered ? context.palette.raisedHover : context.palette.raised),
                 kCardRounding);
            if (selected) {
                Stroke(context.drawList, card, context.palette.accent, kCardRounding, 1.5F);
            }
            const float previewHeight = std::max(38.0F, card.height - 38.0F);
            auto preview = DrawAssetPreview(
                context, {card.x + 4.0F, card.y + 4.0F, card.width - 8.0F, previewHeight}, asset);
            if (preview.IsErr()) {
                ImGui::PopID();
                context.drawList.PopClipRect();
                return preview;
            }
            Text(context, {card.x + 5.0F, card.y + previewHeight + 7.0F}, asset.label,
                 selected ? context.palette.text : context.palette.textSecondary, kFontBody);
            Text(context, {card.x + 5.0F, card.y + previewHeight + 22.0F}, asset.type,
                 context.palette.textMuted, kFontAnnotation);
        }
    } else {
        for (std::size_t visibleIndex = 0; visibleIndex < visible.count; ++visibleIndex) {
            const EditorUiPreviewRect row{
                itemViewport.x,
                itemViewport.y + static_cast<float>(visibleIndex) * layout.itemHeight -
                    state.contentScroll,
                itemViewport.width,
                layout.itemHeight,
            };
            if (row.y + row.height < itemViewport.y ||
                row.y > itemViewport.y + itemViewport.height) {
                continue;
            }
            const std::size_t assetIndex = visible.indices[visibleIndex];
            const auto& asset = kPreviewAssets[assetIndex];
            ImGui::PushID(static_cast<int>(assetIndex));
            const Interaction interaction =
                popupOpen ? Interaction{} : Hit(context, "asset-row", row);
            ImGui::PopID();
            if (interaction.clicked) {
                state.selectedAsset = assetIndex;
                state.actionStatus.clear();
            }
            const bool selected = state.selectedAsset == assetIndex;
            if (selected) {
                Fill(context.drawList, row, context.palette.surfaceSelected);
                Fill(context.drawList, {row.x, row.y + 2.0F, 2.0F, row.height - 4.0F},
                     context.palette.accent);
            } else if (interaction.hovered) {
                Fill(context.drawList, row, context.palette.raisedHover);
            }
            auto icon = Icon(context, asset.icon, {row.x + 8.0F, row.y + 4.0F, 16.0F, 16.0F},
                             selected ? context.palette.text : 0xFFFFFFFFU);
            if (icon.IsErr()) {
                ImGui::PopID();
                context.drawList.PopClipRect();
                return icon;
            }
            TextVerticalCenter(context, {row.x, row.y, row.width * 0.48F, row.height}, asset.label,
                               selected ? context.palette.text : context.palette.textSecondary,
                               31.0F, kFontBody);
            TextVerticalCenter(context,
                               {row.x + row.width * 0.48F, row.y, row.width * 0.18F, row.height},
                               asset.type, context.palette.textSecondary, 0.0F, kFontBody);
            TextVerticalCenter(context,
                               {row.x + row.width * 0.66F, row.y, row.width * 0.12F, row.height},
                               asset.size, context.palette.textMuted, 0.0F, kFontBody);
            TextVerticalCenter(context,
                               {row.x + row.width * 0.78F, row.y, row.width * 0.22F, row.height},
                               asset.modified, context.palette.textMuted, 0.0F, kFontBody);
            HorizontalLine(context.drawList, row.x, row.x + row.width, row.y + row.height - 1.0F,
                           WithAlpha(context.palette.divider, 80));
        }
    }
    ImGui::PopID();
    context.drawList.PopClipRect();

    if (layout.scrollbarVisible) {
        const float scrollbarWidth = std::max(1.0F, viewport.width - layout.contentWidth - 1.0F);
        DrawAssetVerticalScrollbar(
            context, "asset-content-scroll",
            {viewport.x + layout.contentWidth, viewport.y, scrollbarWidth, viewport.height},
            viewport.height, layout.contentHeight, state.contentScroll);
    }
    return Result<void>::Ok();
}

void DrawAssetControlMenus(DrawContext& context, const EditorUiPreviewRect& drawer) {
    auto& state = context.state.assetBrowser;
    const EditorUiPreviewRect toolbar{drawer.x, drawer.y + 29.0F, drawer.width, 29.0F};
    const AssetToolbarControlLayout controls =
        BuildAssetToolbarControlLayout(toolbar, state.filter != EditorUiPreviewAssetFilter::All);
    constexpr float kItemHeight = 23.0F;
    if (state.filterMenuOpen) {
        constexpr std::array<std::string_view, 5> kLabels{"All assets", "Static Mesh", "Prefab",
                                                          "Material", "Texture"};
        const EditorUiPreviewRect menu{controls.filter.x, toolbar.y + toolbar.height + 2.0F, 120.0F,
                                       6.0F + kItemHeight * static_cast<float>(kLabels.size())};
        Fill(context.drawList, menu, context.palette.popup, 2.0F);
        Stroke(context.drawList, menu, context.palette.borderStrong, 2.0F);
        ImGui::PushID("asset-filter-menu");
        for (std::size_t index = 0; index < kLabels.size(); ++index) {
            const EditorUiPreviewRect item{menu.x + 3.0F,
                                           menu.y + 3.0F + static_cast<float>(index) * kItemHeight,
                                           menu.width - 6.0F, kItemHeight};
            ImGui::PushID(static_cast<int>(index));
            const Interaction interaction = Hit(context, "item", item);
            ImGui::PopID();
            const bool selected = static_cast<std::size_t>(state.filter) == index;
            if (selected || interaction.hovered) {
                Fill(context.drawList, item,
                     selected ? context.palette.surfaceSelected : context.palette.raisedHover,
                     1.0F);
            }
            TextVerticalCenter(context, item, kLabels[index],
                               selected ? context.palette.text : context.palette.textSecondary,
                               7.0F, kFontBody);
            if (interaction.clicked) {
                state.filter = static_cast<EditorUiPreviewAssetFilter>(index);
                state.filterMenuOpen = false;
                state.contentScroll = 0.0F;
            }
        }
        ImGui::PopID();
    }
    if (state.sortMenuOpen) {
        constexpr std::array<std::string_view, 2> kLabels{"Name", "Asset Type"};
        const EditorUiPreviewRect menu{controls.sort.x, toolbar.y + toolbar.height + 2.0F,
                                       controls.sort.width,
                                       6.0F + kItemHeight * static_cast<float>(kLabels.size())};
        Fill(context.drawList, menu, context.palette.popup, 2.0F);
        Stroke(context.drawList, menu, context.palette.borderStrong, 2.0F);
        ImGui::PushID("asset-sort-menu");
        for (std::size_t index = 0; index < kLabels.size(); ++index) {
            const EditorUiPreviewRect item{menu.x + 3.0F,
                                           menu.y + 3.0F + static_cast<float>(index) * kItemHeight,
                                           menu.width - 6.0F, kItemHeight};
            ImGui::PushID(static_cast<int>(index));
            const Interaction interaction = Hit(context, "item", item);
            ImGui::PopID();
            const bool selected = static_cast<std::size_t>(state.sort) == index;
            if (selected || interaction.hovered) {
                Fill(context.drawList, item,
                     selected ? context.palette.surfaceSelected : context.palette.raisedHover,
                     1.0F);
            }
            TextVerticalCenter(context, item, kLabels[index],
                               selected ? context.palette.text : context.palette.textSecondary,
                               7.0F, kFontBody);
            if (interaction.clicked) {
                state.sort = static_cast<EditorUiPreviewAssetSort>(index);
                state.sortMenuOpen = false;
            }
        }
        ImGui::PopID();
    }
}

void DrawAssetAddMenu(DrawContext& context, const EditorUiPreviewRect& drawer) {
    auto& state = context.state.assetBrowser;
    if (!state.addMenuOpen) {
        return;
    }
    const EditorUiPreviewRect menu{drawer.x + 6.0F, drawer.y + 60.0F, 154.0F, 82.0F};
    Fill(context.drawList, menu, context.palette.popup, 2.0F);
    Stroke(context.drawList, menu, context.palette.borderStrong, 2.0F);
    constexpr std::array<std::string_view, 3> kItems{"New Folder", "New Material", "New Prefab"};
    for (std::size_t index = 0; index < kItems.size(); ++index) {
        const EditorUiPreviewRect item{menu.x + 3.0F,
                                       menu.y + 3.0F + static_cast<float>(index) * 25.0F,
                                       menu.width - 6.0F, 24.0F};
        ImGui::PushID(static_cast<int>(index));
        const Interaction interaction = Hit(context, "asset-add-item", item);
        ImGui::PopID();
        if (interaction.hovered) {
            Fill(context.drawList, item, context.palette.raisedHover, 1.0F);
        }
        TextVerticalCenter(context, item, kItems[index], context.palette.textSecondary, 8.0F,
                           kFontBody);
        if (interaction.clicked) {
            state.actionStatus = std::string(kItems[index]) + " requested";
            state.addMenuOpen = false;
        }
    }
}

[[nodiscard]] auto DrawAssetBrowserDrawer(DrawContext& context, const EditorUiPreviewRect& drawer)
    -> Result<void> {
    constexpr float kHeaderHeight = 29.0F;
    constexpr float kToolbarHeight = 29.0F;
    const EditorUiPreviewRect toolbar{drawer.x, drawer.y + kHeaderHeight, drawer.width,
                                      kToolbarHeight};
    auto toolbarResult = DrawAssetBrowserToolbar(context, toolbar);
    if (toolbarResult.IsErr()) {
        return toolbarResult;
    }
    const EditorUiPreviewRect body{drawer.x, toolbar.y + toolbar.height, drawer.width,
                                   drawer.y + drawer.height - (toolbar.y + toolbar.height)};
    auto& browserState = context.state.assetBrowser;
    const float maximumTreeWidth = std::max(180.0F, std::min(360.0F, body.width - 260.0F));
    browserState.sourcesWidth = std::clamp(browserState.sourcesWidth, 180.0F, maximumTreeWidth);
    const float treeWidth = browserState.sourcesOpen ? browserState.sourcesWidth : 0.0F;
    if (browserState.sourcesOpen) {
        auto tree = DrawAssetSourceTree(context, {body.x, body.y, treeWidth, body.height});
        if (tree.IsErr()) {
            return tree;
        }
    }
    const VisibleAssetSet visible = ResolveVisibleAssets(context.state.assetBrowser);
    auto content = DrawAssetContent(
        context, {body.x + treeWidth, body.y, body.width - treeWidth, body.height}, visible);
    if (content.IsErr()) {
        return content;
    }
    if (browserState.sourcesOpen) {
        const float dividerX = body.x + treeWidth;
        const EditorUiPreviewRect splitter{dividerX - 3.0F, body.y, 6.0F, body.height};
        const Interaction splitterInteraction = Hit(context, "asset-sources-resize", splitter);
        if (splitterInteraction.hovered || splitterInteraction.pressed) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        }
        if (splitterInteraction.pressed) {
            const float outputScale = context.drawList.ToOutput(1.0F);
            const float logicalDelta =
                outputScale > 0.0F ? ImGui::GetIO().MouseDelta.x / outputScale : 0.0F;
            browserState.sourcesWidth =
                std::clamp(browserState.sourcesWidth + logicalDelta, 180.0F, maximumTreeWidth);
        }
        if (splitterInteraction.hovered || splitterInteraction.pressed) {
            VerticalLine(context.drawList, dividerX, body.y, body.y + body.height,
                         context.palette.accent, 2.0F);
        } else {
            VerticalLine(context.drawList, dividerX, body.y, body.y + body.height,
                         WithAlpha(context.palette.divider, 96));
        }
    }
    DrawAssetAddMenu(context, drawer);
    DrawAssetControlMenus(context, drawer);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawTrayToolbarAction(DrawContext& context, const char* id,
                                         const EditorUiPreviewRect& rect, std::string_view label,
                                         bool active = false, ImU32 semanticColor = 0) -> bool {
    const Interaction interaction = Hit(context, id, rect);
    const ImU32 markerColor = semanticColor != 0 ? semanticColor : context.palette.accent;
    if (active) {
        Fill(context.drawList, rect, context.palette.raised, 2.0F);
        HorizontalLine(context.drawList, rect.x + 5.0F, rect.x + rect.width - 5.0F,
                       rect.y + rect.height - 1.0F, markerColor, 2.0F);
    } else if (interaction.hovered) {
        Fill(context.drawList, rect, context.palette.raisedHover, 2.0F);
    }
    const ImU32 textColor = semanticColor != 0
                                ? semanticColor
                                : (active || interaction.hovered ? context.palette.text
                                                                 : context.palette.textSecondary);
    TextCentered(context, rect, label, textColor, kFontBody);
    return interaction.clicked;
}

[[nodiscard]] auto DrawNativeTextInput(DrawContext& context, const char* id,
                                       const EditorUiPreviewRect& rect, char* buffer,
                                       std::size_t bufferSize, const char* hint,
                                       ImGuiInputTextFlags flags = 0,
                                       ImGuiInputTextCallback callback = nullptr,
                                       void* userData = nullptr) -> bool {
    const EditorUiPreviewRect output = context.drawList.ToOutput(rect);
    ImFont* font = context.typography.FontForLogicalSize(kFontBody);
    IM_ASSERT(font != nullptr);
    const float outputScale = context.drawList.ToOutput(1.0F);
    const float fontSize = kFontBody * outputScale;
    const float verticalPadding = std::max(0.0F, std::floor((output.height - fontSize) * 0.5F));
    ImGui::SetCursorScreenPos(Min(output));
    ImGui::PushItemWidth(output.width);
    ImGui::PushFont(font, fontSize);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {4.0F * outputScale, verticalPadding});
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 1.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0F);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, context.palette.text);
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, context.palette.textMuted);
    const bool result =
        ImGui::InputTextWithHint(id, hint, buffer, bufferSize, flags, callback, userData);
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
    ImGui::PopItemWidth();
    return result;
}

[[nodiscard]] auto DrawSearchField(DrawContext& context, const char* id,
                                   const EditorUiPreviewRect& rect, char* buffer,
                                   std::size_t bufferSize, const char* hint) -> Result<void> {
    DrawInsetSurface(context, rect);
    auto icon = Icon(context, ui_theme::EditorIconRole::EditorSearch,
                     {rect.x + 6.0F, rect.y + 6.0F, 12.0F, 12.0F}, context.palette.textMuted);
    if (icon.IsErr()) {
        return icon;
    }
    (void)DrawNativeTextInput(
        context, id, {rect.x + 22.0F, rect.y + 1.0F, rect.width - 25.0F, rect.height - 2.0F},
        buffer, bufferSize, hint);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawConsoleDrawer(DrawContext& context, const EditorUiPreviewRect& drawer)
    -> Result<void> {
    constexpr float kHeaderHeight = 29.0F;
    constexpr float kToolbarHeight = 36.0F;
    constexpr float kInputBarHeight = 42.0F;
    constexpr std::array<std::string_view, 3> kContexts{"Editor", "Game", "Script"};
    auto& state = context.state;
    state.consoleContext = std::min(state.consoleContext, kContexts.size() - 1);

    const EditorUiPreviewRect toolbar{drawer.x, drawer.y + kHeaderHeight, drawer.width,
                                      kToolbarHeight};
    DrawPanelHeaderSurface(context, toolbar);
    float x = toolbar.x + 7.0F;
    const EditorUiPreviewRect contextButton{x, toolbar.y + 5.0F, 126.0F, 26.0F};
    const Interaction contextInteraction = Hit(context, "console-context", contextButton);
    DrawInsetSurface(context, contextButton);
    if (contextInteraction.hovered) {
        Fill(context.drawList, contextButton, WithAlpha(context.palette.raisedHover, 90), 2.0F);
    }
    if (contextInteraction.clicked) {
        state.consoleContext = (state.consoleContext + 1) % kContexts.size();
    }
    const std::string contextLabel = "Context: " + std::string(kContexts[state.consoleContext]);
    TextVerticalCenter(context, contextButton, contextLabel, context.palette.textSecondary, 8.0F,
                       kFontBody);
    auto contextChevron =
        Icon(context, ui_theme::EditorIconRole::EditorChevronDown,
             {contextButton.x + contextButton.width - 17.0F, contextButton.y + 7.0F, 11.0F, 11.0F},
             context.palette.textMuted);
    if (contextChevron.IsErr()) {
        return contextChevron;
    }
    x += contextButton.width + 7.0F;

    if (DrawTrayToolbarAction(context, "console-clear", {x, toolbar.y + 5.0F, 48.0F, 26.0F},
                              "Clear")) {
        state.consoleTranscript.clear();
    }
    x += 51.0F;
    if (DrawTrayToolbarAction(context, "console-pause", {x, toolbar.y + 5.0F, 52.0F, 26.0F},
                              "Pause", state.consolePaused)) {
        state.consolePaused = !state.consolePaused;
    }
    x += 55.0F;
    if (DrawTrayToolbarAction(context, "console-wrap", {x, toolbar.y + 5.0F, 48.0F, 26.0F}, "Wrap",
                              state.consoleWrap)) {
        state.consoleWrap = !state.consoleWrap;
    }
    x += 51.0F;
    if (DrawTrayToolbarAction(context, "console-history", {x, toolbar.y + 5.0F, 62.0F, 26.0F},
                              "History") &&
        !state.consoleHistory.empty()) {
        state.consoleHistoryCursor = state.consoleHistoryCursor <= 0
                                         ? static_cast<int>(state.consoleHistory.size()) - 1
                                         : state.consoleHistoryCursor - 1;
        const auto& command =
            state.consoleHistory[static_cast<std::size_t>(state.consoleHistoryCursor)];
        state.consoleCommand.fill('\0');
        const std::size_t count = std::min(command.size(), state.consoleCommand.size() - 1);
        std::copy_n(command.data(), count, state.consoleCommand.data());
    }

    const EditorUiPreviewRect search{toolbar.x + toolbar.width - 218.0F, toolbar.y + 6.0F, 208.0F,
                                     24.0F};
    auto searchResult =
        DrawSearchField(context, "##console-search", search, state.consoleSearch.data(),
                        state.consoleSearch.size(), "Search console...");
    if (searchResult.IsErr()) {
        return searchResult;
    }

    const EditorUiPreviewRect inputBar{drawer.x, drawer.y + drawer.height - kInputBarHeight,
                                       drawer.width, kInputBarHeight};
    const EditorUiPreviewRect transcript{
        drawer.x,
        toolbar.y + toolbar.height,
        drawer.width,
        inputBar.y - (toolbar.y + toolbar.height),
    };
    Fill(context.drawList, transcript, context.palette.canvas);
    Fill(context.drawList, inputBar, context.palette.panel);
    HorizontalLine(context.drawList, inputBar.x, inputBar.x + inputBar.width, inputBar.y,
                   WithAlpha(context.palette.divider, 150));

    std::vector<const EditorUiPreviewConsoleTranscriptEntry*> visibleEntries;
    const std::string_view query{state.consoleSearch.data()};
    for (const auto& entry : state.consoleTranscript) {
        if (ContainsCaseInsensitive(entry.command, query) ||
            ContainsCaseInsensitive(entry.response, query) ||
            ContainsCaseInsensitive(entry.context, query)) {
            visibleEntries.push_back(&entry);
        }
    }
    constexpr float kEntryHeight = 46.0F;
    const std::size_t capacity =
        static_cast<std::size_t>(std::max(1.0F, transcript.height / kEntryHeight));
    const std::size_t first =
        visibleEntries.size() > capacity ? visibleEntries.size() - capacity : 0;
    float rowY = transcript.y + 5.0F;
    for (std::size_t index = first; index < visibleEntries.size(); ++index) {
        const auto& entry = *visibleEntries[index];
        const EditorUiPreviewRect row{transcript.x + 4.0F, rowY, transcript.width - 8.0F,
                                      kEntryHeight - 2.0F};
        if ((index - first) % 2 == 1) {
            Fill(context.drawList, row, WithAlpha(context.palette.raised, 90));
        }
        Text(context, {row.x + 8.0F, row.y + 5.0F}, ">", context.palette.accent, kFontBody);
        Text(context, {row.x + 23.0F, row.y + 5.0F}, entry.command, context.palette.text,
             kFontBody);
        const ImVec2 contextSize = Measure(context, entry.context, kFontAnnotation);
        Text(context, {row.x + row.width - contextSize.x - 9.0F, row.y + 6.0F}, entry.context,
             context.palette.textMuted, kFontAnnotation);
        Text(context, {row.x + 23.0F, row.y + 25.0F}, entry.response, context.palette.textSecondary,
             kFontBody);
        rowY += kEntryHeight;
    }
    if (visibleEntries.empty()) {
        Text(context, {transcript.x + 14.0F, transcript.y + 14.0F},
             state.consolePaused ? "Console output paused"
                                 : "No matching commands · type help to list commands",
             context.palette.textMuted, kFontBody);
    }

    const EditorUiPreviewRect commandField{inputBar.x + 8.0F, inputBar.y + 8.0F,
                                           inputBar.width - 108.0F, 27.0F};
    DrawInsetSurface(context, commandField);
    TextVerticalCenter(context, commandField, ">", context.palette.accent, 8.0F, kFontBody);
    const ImGuiInputTextFlags commandFlags = ImGuiInputTextFlags_EnterReturnsTrue |
                                             ImGuiInputTextFlags_CallbackCompletion |
                                             ImGuiInputTextFlags_CallbackHistory;
    const bool submitted =
        DrawNativeTextInput(context, "##console-command",
                            {commandField.x + 20.0F, commandField.y + 1.0F,
                             commandField.width - 23.0F, commandField.height - 2.0F},
                            state.consoleCommand.data(), state.consoleCommand.size(),
                            "enter command...", commandFlags, ConsoleInputCallback, &state);
    const EditorUiPreviewRect execute{inputBar.x + inputBar.width - 92.0F, inputBar.y + 8.0F, 84.0F,
                                      27.0F};
    const Interaction executeInteraction = Hit(context, "console-execute", execute);
    DrawFlatSurface(
        context, execute,
        executeInteraction.hovered ? context.palette.raisedHover : context.palette.raised, 2.0F);
    TextCentered(context, execute, "Execute",
                 executeInteraction.hovered ? context.palette.text : context.palette.textSecondary,
                 kFontBody);
    if (submitted || executeInteraction.clicked) {
        ExecuteConsoleCommand(state);
    }
    return Result<void>::Ok();
}

enum class OutputLogSeverity : std::uint8_t {
    Error = 1,
    Warning = 2,
    Info = 3,
    Debug = 4,
};

struct OutputLogEntry {
    std::string_view time;
    OutputLogSeverity severity = OutputLogSeverity::Info;
    std::string_view channel;
    std::string_view message;
    std::string_view detail;
    bool locatesAsset = false;
};

[[nodiscard]] auto OutputSeverityLabel(OutputLogSeverity severity) -> std::string_view {
    switch (severity) {
    case OutputLogSeverity::Error:
        return "ERROR";
    case OutputLogSeverity::Warning:
        return "WARN";
    case OutputLogSeverity::Info:
        return "INFO";
    case OutputLogSeverity::Debug:
        return "DEBUG";
    }
    return "INFO";
}

[[nodiscard]] auto OutputSeverityColor(const DrawContext& context, OutputLogSeverity severity)
    -> ImU32 {
    switch (severity) {
    case OutputLogSeverity::Error:
        return context.palette.error;
    case OutputLogSeverity::Warning:
        return context.palette.warning;
    case OutputLogSeverity::Info:
        return context.palette.success;
    case OutputLogSeverity::Debug:
        return context.palette.textMuted;
    }
    return context.palette.textSecondary;
}

[[nodiscard]] auto DrawOutputLogDrawer(DrawContext& context, const EditorUiPreviewRect& drawer)
    -> Result<void> {
    constexpr float kHeaderHeight = 29.0F;
    constexpr float kToolbarHeight = 38.0F;
    constexpr float kColumnsHeight = 24.0F;
    constexpr float kStatusHeight = 29.0F;
    constexpr std::array<std::string_view, 7> kChannels{
        "All Channels", "Asset", "Renderer", "Physics", "Script", "Build", "Compiler"};
    constexpr std::array<std::string_view, 4> kSeverityButtons{"Error 3", "Warning 8", "Info",
                                                               "Debug"};
    constexpr std::array<float, 4> kSeverityWidths{67.0F, 82.0F, 48.0F, 54.0F};
    constexpr std::array kRows{
        OutputLogEntry{"22:41:03", OutputLogSeverity::Info, "Asset", "Imported PR_Duct_Module_01",
                       "", true},
        OutputLogEntry{"22:41:04", OutputLogSeverity::Warning, "Renderer",
                       "Missing fallback material", "Fallback: M_Default_Surface", false},
        OutputLogEntry{"22:41:06", OutputLogSeverity::Error, "Compiler",
                       "Shader compilation failed", "duct_surface.glsl:128 · expected ';'", false},
        OutputLogEntry{"22:41:08", OutputLogSeverity::Info, "Physics", "Jolt world initialized", "",
                       false},
        OutputLogEntry{"22:41:09", OutputLogSeverity::Debug, "Build",
                       "Incremental asset scan completed in 41 ms", "", false},
        OutputLogEntry{"22:41:11", OutputLogSeverity::Warning, "Script",
                       "Deprecated API used by FoundryDoor", "scripts/foundry_door.lua:74", false},
    };

    auto& state = context.state;
    state.outputChannel = std::min(state.outputChannel, kChannels.size() - 1);
    state.outputSeverity = std::min(state.outputSeverity, kSeverityButtons.size());
    const EditorUiPreviewRect toolbar{drawer.x, drawer.y + kHeaderHeight, drawer.width,
                                      kToolbarHeight};
    DrawPanelHeaderSurface(context, toolbar);
    float x = toolbar.x + 7.0F;
    const EditorUiPreviewRect channelButton{x, toolbar.y + 6.0F, 118.0F, 26.0F};
    const Interaction channelInteraction = Hit(context, "output-channel", channelButton);
    DrawInsetSurface(context, channelButton);
    if (channelInteraction.hovered) {
        Fill(context.drawList, channelButton, WithAlpha(context.palette.raisedHover, 90), 2.0F);
    }
    if (channelInteraction.clicked) {
        state.outputChannel = (state.outputChannel + 1) % kChannels.size();
    }
    TextVerticalCenter(context, channelButton, kChannels[state.outputChannel],
                       context.palette.textSecondary, 8.0F, kFontBody);
    auto channelChevron =
        Icon(context, ui_theme::EditorIconRole::EditorChevronDown,
             {channelButton.x + channelButton.width - 17.0F, channelButton.y + 7.0F, 11.0F, 11.0F},
             context.palette.textMuted);
    if (channelChevron.IsErr()) {
        return channelChevron;
    }
    x += channelButton.width + 7.0F;

    for (std::size_t index = 0; index < kSeverityButtons.size(); ++index) {
        const EditorUiPreviewRect button{x, toolbar.y + 6.0F, kSeverityWidths[index], 26.0F};
        const ImU32 semanticColor =
            index == 0
                ? context.palette.error
                : (index == 1 ? context.palette.warning
                              : (index == 2 ? context.palette.success : context.palette.textMuted));
        ImGui::PushID(static_cast<int>(index));
        if (DrawTrayToolbarAction(context, "output-severity", button, kSeverityButtons[index],
                                  state.outputSeverity == index + 1, semanticColor)) {
            state.outputSeverity = state.outputSeverity == index + 1 ? 0 : index + 1;
        }
        ImGui::PopID();
        x += button.width + 2.0F;
    }
    if (DrawTrayToolbarAction(context, "output-pause", {x, toolbar.y + 6.0F, 51.0F, 26.0F}, "Pause",
                              state.outputPaused)) {
        state.outputPaused = !state.outputPaused;
    }
    x += 54.0F;
    if (DrawTrayToolbarAction(context, "output-scroll", {x, toolbar.y + 6.0F, 83.0F, 26.0F},
                              "Auto-scroll", state.outputAutoScroll)) {
        state.outputAutoScroll = !state.outputAutoScroll;
    }
    x += 86.0F;
    if (DrawTrayToolbarAction(context, "output-clear", {x, toolbar.y + 6.0F, 47.0F, 26.0F},
                              "Clear")) {
        state.outputCleared = true;
        state.outputSourceOpened = false;
    }

    const EditorUiPreviewRect search{toolbar.x + toolbar.width - 218.0F, toolbar.y + 7.0F, 208.0F,
                                     24.0F};
    auto searchResult =
        DrawSearchField(context, "##output-search", search, state.outputSearch.data(),
                        state.outputSearch.size(), "Search logs...");
    if (searchResult.IsErr()) {
        return searchResult;
    }

    const EditorUiPreviewRect columns{drawer.x, toolbar.y + toolbar.height, drawer.width,
                                      kColumnsHeight};
    DrawPanelHeaderSurface(context, columns);
    constexpr float kTimeX = 10.0F;
    constexpr float kSeverityX = 92.0F;
    constexpr float kChannelX = 184.0F;
    constexpr float kMessageX = 292.0F;
    TextVerticalCenter(context, columns, "TIME", context.palette.textMuted, kTimeX,
                       kFontAnnotation);
    TextVerticalCenter(context, columns, "SEVERITY", context.palette.textMuted, kSeverityX,
                       kFontAnnotation);
    TextVerticalCenter(context, columns, "CHANNEL", context.palette.textMuted, kChannelX,
                       kFontAnnotation);
    TextVerticalCenter(context, columns, "MESSAGE", context.palette.textMuted, kMessageX,
                       kFontAnnotation);

    const EditorUiPreviewRect status{drawer.x, drawer.y + drawer.height - kStatusHeight,
                                     drawer.width, kStatusHeight};
    const EditorUiPreviewRect body{drawer.x, columns.y + columns.height, drawer.width,
                                   status.y - (columns.y + columns.height)};
    Fill(context.drawList, body, context.palette.canvas);
    const std::string_view query{state.outputSearch.data()};
    float y = body.y;
    std::size_t visibleIndex = 0;
    if (!state.outputCleared) {
        ImGui::PushID("output-log-rows");
        for (std::size_t index = 0; index < kRows.size(); ++index) {
            const auto& entry = kRows[index];
            const bool severityMatches =
                state.outputSeverity == 0 ||
                state.outputSeverity == static_cast<std::size_t>(entry.severity);
            const bool channelMatches =
                state.outputChannel == 0 || entry.channel == kChannels[state.outputChannel];
            const bool searchMatches =
                ContainsCaseInsensitive(entry.message, query) ||
                ContainsCaseInsensitive(entry.channel, query) ||
                ContainsCaseInsensitive(OutputSeverityLabel(entry.severity), query) ||
                ContainsCaseInsensitive(entry.detail, query);
            if (!severityMatches || !channelMatches || !searchMatches) {
                continue;
            }
            const bool expanded =
                entry.severity == OutputLogSeverity::Error && state.outputErrorExpanded;
            const float rowHeight = expanded ? 51.0F : 27.0F;
            const EditorUiPreviewRect row{body.x, y, body.width, rowHeight};
            const EditorUiPreviewRect rowHeader{row.x, row.y, row.width, 27.0F};
            ImGui::PushID(static_cast<int>(index));
            const Interaction interaction = Hit(context, "output-row", rowHeader);
            ImGui::PopID();
            if (interaction.clicked) {
                if (entry.severity == OutputLogSeverity::Error) {
                    state.outputErrorExpanded = !state.outputErrorExpanded;
                } else if (entry.locatesAsset) {
                    state.assetBrowser.folder = 3;
                    state.assetBrowser.selectedAsset = 6;
                    state.assetBrowser.search.clear();
                    state.trayTab = 0;
                }
            }
            if (interaction.hovered) {
                Fill(context.drawList, row, WithAlpha(context.palette.raisedHover, 110));
            } else if (visibleIndex % 2 == 1) {
                Fill(context.drawList, row, WithAlpha(context.palette.raised, 80));
            }
            const ImU32 severityColor = OutputSeverityColor(context, entry.severity);
            Fill(context.drawList, {row.x + 1.0F, row.y + 6.0F, 2.0F, 15.0F}, severityColor, 1.0F);
            TextVerticalCenter(context, {row.x, row.y, 82.0F, 27.0F}, entry.time,
                               context.palette.textMuted, kTimeX, kFontBody);
            TextVerticalCenter(context, {row.x, row.y, 174.0F, 27.0F},
                               OutputSeverityLabel(entry.severity), severityColor, kSeverityX,
                               kFontBody);
            TextVerticalCenter(context, {row.x, row.y, 282.0F, 27.0F}, entry.channel,
                               context.palette.textSecondary, kChannelX, kFontBody);
            TextVerticalCenter(context, {row.x, row.y, row.width, 27.0F}, entry.message,
                               entry.locatesAsset ? context.palette.text
                                                  : context.palette.textSecondary,
                               kMessageX, kFontBody);
            if (expanded) {
                const EditorUiPreviewRect sourceLink{row.x + kMessageX, row.y + 27.0F,
                                                     row.width - kMessageX - 8.0F, 24.0F};
                ImGui::PushID(static_cast<int>(index));
                const Interaction sourceInteraction =
                    Hit(context, "output-source-link", sourceLink);
                ImGui::PopID();
                auto detailChevron = Icon(context, ui_theme::EditorIconRole::EditorChevronDown,
                                          {sourceLink.x, sourceLink.y + 6.0F, 11.0F, 11.0F},
                                          context.palette.textMuted);
                if (detailChevron.IsErr()) {
                    return detailChevron;
                }
                const std::string sourceLabel =
                    std::string(entry.detail) +
                    (state.outputSourceOpened ? "  · opened" : "  · click to open");
                TextVerticalCenter(context, sourceLink, sourceLabel,
                                   sourceInteraction.hovered ? context.palette.text
                                                             : context.palette.accentHigh,
                                   17.0F, kFontBody);
                if (sourceInteraction.clicked) {
                    state.outputSourceOpened = true;
                }
            }
            y += rowHeight;
            ++visibleIndex;
        }
        ImGui::PopID();
    }
    if (visibleIndex == 0) {
        Text(context, {body.x + 14.0F, body.y + 14.0F},
             state.outputCleared ? "Output Log cleared" : "No logs match the current filters",
             context.palette.textMuted, kFontBody);
    }

    Fill(context.drawList, status, context.palette.panel);
    HorizontalLine(context.drawList, status.x, status.x + status.width, status.y,
                   WithAlpha(context.palette.divider, 145));
    const std::string summary = state.outputCleared ? "0 errors · 0 warnings · 0 messages"
                                                    : "3 errors · 8 warnings · 142 messages";
    TextVerticalCenter(context, status, summary, context.palette.textSecondary, 10.0F, kFontBody);
    const std::string scrollState =
        std::string("Auto-scroll: ") + (state.outputAutoScroll ? "On" : "Off");
    const ImVec2 scrollSize = Measure(context, scrollState, kFontBody);
    TextVerticalCenter(context, status, scrollState, context.palette.textSecondary,
                       status.width - scrollSize.x - 12.0F, kFontBody);
    return Result<void>::Ok();
}

// Top edge of the work tray drawer, or +inf when it is closed.  The drawer is painted
// over the lower part of the viewport, so viewport hit-tests must stop here or they
// steal the drawer's clicks.
[[nodiscard]] auto WorkTrayDrawerTop(const DrawContext& context,
                                     const EditorUiPreviewLayout& layout) -> float {
    if (!context.state.trayOpen) {
        return std::numeric_limits<float>::infinity();
    }
    const float drawerHeight = std::clamp(context.state.trayDrawerHeight, 220.0F,
                                          std::max(220.0F, layout.viewport.height - 96.0F));
    return layout.workTray.y + layout.workTray.height - drawerHeight;
}

[[nodiscard]] auto DrawWorkTrayDrawer(DrawContext& context, const EditorUiPreviewLayout& layout)
    -> Result<void> {
    if (!context.state.trayOpen) {
        return Result<void>::Ok();
    }

    const float drawerHeight = std::clamp(context.state.trayDrawerHeight, 220.0F,
                                          std::max(220.0F, layout.viewport.height - 96.0F));
    const EditorUiPreviewRect drawer{layout.viewport.x, WorkTrayDrawerTop(context, layout),
                                     layout.viewport.width, drawerHeight};
    const EditorUiPreviewRect resizeHandle{drawer.x, drawer.y - 3.0F, drawer.width, 7.0F};
    const Interaction resizeInteraction = Hit(context, "work-tray-resize", resizeHandle);
    if (resizeInteraction.hovered || resizeInteraction.pressed) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    }
    if (resizeInteraction.pressed) {
        const float outputScale = context.drawList.ToOutput(1.0F);
        const float logicalDelta =
            outputScale > 0.0F ? ImGui::GetIO().MouseDelta.y / outputScale : 0.0F;
        context.state.trayDrawerHeight =
            std::clamp(context.state.trayDrawerHeight - logicalDelta, 220.0F,
                       std::max(220.0F, layout.viewport.height - 96.0F));
    }
    Fill(context.drawList, drawer, context.palette.browser, kWorkspacePanelRounding);
    auto tabs = DrawDrawerTabs(context, drawer);
    if (tabs.IsErr()) {
        return tabs;
    }

    const std::size_t activeTab = std::min(context.state.trayTab, kWorkTrayTabs.size() - 1);
    auto content = activeTab == 0 ? DrawAssetBrowserDrawer(context, drawer)
                                  : (activeTab == 1 ? DrawConsoleDrawer(context, drawer)
                                                    : DrawOutputLogDrawer(context, drawer));
    if (content.IsErr()) {
        return content;
    }
    HorizontalLine(context.drawList, drawer.x + 2.0F, drawer.x + drawer.width - 2.0F, drawer.y,
                   resizeInteraction.hovered || resizeInteraction.pressed
                       ? context.palette.accent
                       : WithAlpha(context.palette.borderStrong, 165),
                   resizeInteraction.hovered || resizeInteraction.pressed ? 2.0F : 1.0F);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawWorkTray(DrawContext& context, const EditorUiPreviewLayout& layout)
    -> Result<void> {
    auto drawer = DrawWorkTrayDrawer(context, layout);
    if (drawer.IsErr()) {
        return drawer;
    }
    if (context.state.trayOpen) {
        const float drawerRight = layout.viewport.x + layout.viewport.width;
        const float trayRight = layout.workTray.x + layout.workTray.width;
        Fill(context.drawList,
             {layout.workTray.x, layout.workTray.y, layout.viewport.x - layout.workTray.x,
              layout.workTray.height},
             context.palette.panel);
        Fill(context.drawList,
             {drawerRight, layout.workTray.y, trayRight - drawerRight, layout.workTray.height},
             context.palette.panel);
        return Result<void>::Ok();
    }
    const EditorUiPreviewRect& tray = layout.workTray;
    DrawPanelHeaderSurface(context, tray);
    if (!context.state.trayOpen) {
        float x = layout.viewport.x + 6.0F;
        for (std::size_t index = 0; index < kWorkTrayTabs.size(); ++index) {
            const auto& descriptor = kWorkTrayTabs[index];
            const EditorUiPreviewRect tab{x, tray.y + 1.0F, descriptor.width, tray.height - 2.0F};
            ImGui::PushID(static_cast<int>(index));
            const Interaction interaction = Hit(context, "tray-tab", tab);
            ImGui::PopID();
            if (interaction.clicked) {
                context.state.trayTab = index;
                context.state.trayOpen = true;
            }
            const bool selected = context.state.trayTab == index;
            if (selected) {
                Fill(context.drawList, tab, context.palette.surfaceSelected, 1.5F);
                HorizontalLine(context.drawList, tab.x + 2.0F, tab.x + tab.width - 2.0F,
                               tab.y + tab.height - 1.0F, context.palette.accent, 2.0F);
            } else if (interaction.hovered) {
                Fill(context.drawList, tab, context.palette.raisedHover, 1.5F);
            }
            auto iconResult =
                Icon(context, descriptor.icon, {tab.x + 8.0F, tab.y + 6.0F, 14.0F, 14.0F},
                     selected ? context.palette.text
                              : (interaction.hovered ? context.palette.text : 0xFFFFFFFFU));
            if (iconResult.IsErr()) {
                return iconResult;
            }
            TextVerticalCenter(context, {tab.x, tab.y, tab.width, tab.height}, descriptor.label,
                               selected ? context.palette.text
                                        : (interaction.hovered ? context.palette.text
                                                               : context.palette.textSecondary),
                               28.0F, kFontBody);
            if (index == 2) {
                const float countX =
                    tab.x + 28.0F + Measure(context, descriptor.label, kFontBody).x + 6.0F;
                TextVerticalCenter(context, {countX, tab.y, 12.0F, tab.height}, "3",
                                   context.palette.error, 0.0F, kFontBody);
            }
            x += descriptor.width + 2.0F;
        }
    }
    constexpr std::string_view kTasks = "2 background tasks";
    const ImVec2 tasksSize = Measure(context, kTasks, kFontBody);
    const float tasksX = tray.x + tray.width - tasksSize.x - 18.0F;
    context.drawList.AddCircleFilled({tasksX - 8.0F, tray.y + tray.height * 0.5F}, 3.0F,
                                     context.palette.warning);
    Text(context, {tasksX, tray.y + (tray.height - tasksSize.y) * 0.5F}, kTasks,
         context.palette.textMuted, kFontAnnotation);
    return Result<void>::Ok();
}

void DrawStatusSegment(DrawContext& context, float& x, const EditorUiPreviewRect& status,
                       std::string_view label, ImU32 color, float fontSize = kFontAnnotation,
                       float horizontalPadding = 8.0F) {
    const ImVec2 size = Measure(context, label, fontSize);
    Text(context, {x + horizontalPadding, status.y + (status.height - size.y) * 0.5F}, label, color,
         fontSize);
    x += size.x + horizontalPadding * 2.0F;
    VerticalRecessedDivider(context.drawList, x, status.y + 4.0F, status.y + status.height - 4.0F,
                            context.palette.chrome);
}

void DrawStatusBar(DrawContext& context, const EditorUiPreviewRect& status) {
    Fill(context.drawList, status, context.palette.chrome);
    HorizontalLine(context.drawList, status.x, status.x + status.width, status.y,
                   WithAlpha(context.palette.borderStrong, 105));
    float x = status.x;
    std::string readyLabel = "Editor Ready";
    ImU32 readyColor = context.palette.success;
    switch (context.page) {
    case EditorUiPreviewWorkspacePage::Scene: {
        const SceneToolDescriptor& tool =
            kSceneTools[std::min(context.state.selectedTool, kSceneTools.size() - 1)];
        DrawStatusSegment(context, x, status, "1 Object Selected", context.palette.textSecondary);
        DrawStatusSegment(context, x, status, tool.label, context.palette.textMuted);
        DrawStatusSegment(context, x, status, "World  Grid 16 cm  Angle 15°",
                          context.palette.textMuted);
        if (context.state.transport == EditorUiPreviewTransportState::Playing) {
            readyLabel = "Simulation Running";
        } else if (context.state.transport == EditorUiPreviewTransportState::Paused) {
            readyLabel = "Simulation Paused";
            readyColor = context.palette.warning;
        }
        break;
    }
    case EditorUiPreviewWorkspacePage::Materials: {
        constexpr std::array<std::string_view, 3> kNodes{"Painted Steel Texture", "Multiply",
                                                         "Material Output"};
        const std::size_t node = std::min(context.state.materialNode, kNodes.size() - 1);
        DrawStatusSegment(context, x, status, "M_PaintedSteel_Worn", context.palette.textSecondary);
        DrawStatusSegment(context, x, status, kNodes[node], context.palette.textMuted);
        DrawStatusSegment(context, x, status, "Surface · Standard PBR · 0 Errors",
                          context.palette.textMuted);
        readyLabel = context.state.materialLivePreview ? "Shader Ready" : "Preview Paused";
        readyColor =
            context.state.materialLivePreview ? context.palette.success : context.palette.warning;
        break;
    }
    case EditorUiPreviewWorkspacePage::Animation: {
        constexpr std::array<std::string_view, 5> kTracks{"Root Motion", "Pelvis", "Spine", "Arm_R",
                                                          "Tank_Handle"};
        const std::size_t track = std::min(context.state.animationTrack, kTracks.size() - 1);
        const std::string frame =
            "Frame " + std::to_string(context.state.animationFrame) + " · 30 fps";
        DrawStatusSegment(context, x, status, "AN_Foundry_Idle", context.palette.textSecondary);
        DrawStatusSegment(context, x, status, kTracks[track], context.palette.textMuted);
        DrawStatusSegment(context, x, status, frame, context.palette.textMuted);
        readyLabel = context.state.transport == EditorUiPreviewTransportState::Playing
                         ? "Animation Playing"
                         : (context.state.transport == EditorUiPreviewTransportState::Paused
                                ? "Animation Paused"
                                : "Clip Ready");
        readyColor = context.state.transport == EditorUiPreviewTransportState::Paused
                         ? context.palette.warning
                         : context.palette.success;
        break;
    }
    case EditorUiPreviewWorkspacePage::Profiler: {
        constexpr std::array<std::string_view, 3> kDomains{"CPU", "GPU", "Memory"};
        const std::string frame = "Frame " + std::to_string(context.state.profilerFrame);
        DrawStatusSegment(context, x, status, frame, context.palette.textSecondary);
        DrawStatusSegment(context, x, status,
                          kDomains[std::min(context.state.profilerDomain, kDomains.size() - 1)],
                          context.palette.textMuted);
        DrawStatusSegment(context, x, status,
                          context.state.profilerCapturing ? "Live Capture"
                                                          : "Captured Range · 5 sec",
                          context.palette.textMuted);
        readyLabel = context.state.profilerCapturing ? "Recording" : "Capture Ready";
        readyColor =
            context.state.profilerCapturing ? context.palette.error : context.palette.success;
        break;
    }
    }

    constexpr std::array<std::string_view, 5> kRightSegments{"Vulkan 1.3", "Shaders Ready",
                                                             "Memory 3.18 GB", "144 FPS",
                                                             "Command Palette   Ctrl Shift P"};
    const std::array kRightColors{Srgb(130, 138, 140), Srgb(170, 177, 179), Srgb(170, 177, 179),
                                  Srgb(170, 177, 179), Srgb(190, 197, 199)};
    float rightX = status.x + status.width;
    for (std::size_t reverseIndex = kRightSegments.size(); reverseIndex > 0; --reverseIndex) {
        const std::size_t index = reverseIndex - 1;
        const ImVec2 size = Measure(context, kRightSegments[index], kFontBody);
        rightX -= size.x + 16.0F;
        VerticalRecessedDivider(context.drawList, rightX, status.y + 4.0F,
                                status.y + status.height - 4.0F, context.palette.chrome);
        Text(context, {rightX + 8.0F, status.y + (status.height - size.y) * 0.5F},
             kRightSegments[index], kRightColors[index], kFontBody);
    }
    const ImVec2 readySize = Measure(context, readyLabel, kFontBody);
    const float readyX = rightX - readySize.x - 26.0F;
    context.drawList.AddCircleFilled({readyX + 9.0F, status.y + status.height * 0.5F}, 3.0F,
                                     readyColor);
    Text(context, {readyX + 17.0F, status.y + (status.height - readySize.y) * 0.5F}, readyLabel,
         context.palette.textSecondary, kFontBody);
}

} // namespace

auto DrawEditorUiPreviewWorkspace(dgui::DguiFrame& dguiFrame, const EditorUiPreviewLayout& layout,
                                  EditorUiPreviewWorkspacePage page, float uiScale,
                                  EditorUiPreviewWorkspaceState& state) -> Result<void> {
    auto canvasResult = dgui::DguiCanvas::Create(dguiFrame);
    if (canvasResult.IsErr()) {
        return Result<void>::Err(std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto foregroundCanvasResult =
        dgui::DguiCanvas::Create(dguiFrame, dgui::DguiCanvasLayer::Foreground);
    if (foregroundCanvasResult.IsErr()) {
        return Result<void>::Err(std::move(foregroundCanvasResult).TakeError());
    }
    auto foregroundCanvas = std::move(foregroundCanvasResult).Unwrap();
    auto typographyResult = ResolveEditorUiPreviewTypography(dguiFrame.Context());
    if (typographyResult.IsErr()) {
        return Result<void>::Err(std::move(typographyResult).TakeError());
    }
    const auto typography = typographyResult.Unwrap();
    auto paletteResult = ResolveWorkspacePalette(dguiFrame);
    if (paletteResult.IsErr()) {
        return Result<void>::Err(std::move(paletteResult).TakeError());
    }
    const auto palette = paletteResult.Unwrap();
    auto coordinateSpace = EditorUiPreviewCoordinateSpace::Create(uiScale);
    if (coordinateSpace.IsErr()) {
        return Result<void>::Err(std::move(coordinateSpace).TakeError());
    }
    DrawContext context{
        .coordinateSpace = coordinateSpace.Unwrap(),
        .drawList = PreviewDrawList{*ImGui::GetWindowDrawList(), coordinateSpace.Unwrap()},
        .canvas = canvas,
        .foregroundCanvas = foregroundCanvas,
        .dguiContext = dguiFrame.Context(),
        .typography = typography,
        .palette = palette,
        .state = state,
        .page = page,
    };

    const bool contextDeckOpenForFrame = state.contextDeckOpen;
    EditorUiPreviewLayout activeLayout = layout;
    if (page == EditorUiPreviewWorkspacePage::Scene && !contextDeckOpenForFrame) {
        const float reclaimedWidth = activeLayout.viewport.x - activeLayout.contextDeck.x;
        activeLayout.contextDeck.width = 0.0F;
        activeLayout.viewport.x = activeLayout.contextDeck.x;
        activeLayout.viewport.width += reclaimedWidth;
        activeLayout.viewportToolbar.x = activeLayout.contextDeck.x;
        activeLayout.viewportToolbar.width += reclaimedWidth;
        activeLayout.workTray.x = activeLayout.viewport.x;
        activeLayout.workTray.width = activeLayout.viewport.width;
        // Cells are derived from the viewport, so they have to be rebuilt against the
        // reclaimed width rather than shifted — a shift would keep the old cell size.
        auto cellsResult = BuildEditorUiPreviewViewportCells(activeLayout.viewport);
        if (cellsResult.IsErr()) {
            return Result<void>::Err(std::move(cellsResult).TakeError());
        }
        activeLayout.viewportCells = cellsResult.Unwrap();
    }

    Fill(context.drawList, activeLayout.workspaceBackground, context.palette.canvas);
    auto drawActiveWorkspace = [&]() -> Result<void> {
        switch (page) {
        case EditorUiPreviewWorkspacePage::Scene: {
            auto contextToolbar = DrawContextToolbar(context, activeLayout.contextToolbar);
            if (contextToolbar.IsErr()) {
                return contextToolbar;
            }
            auto toolRail = DrawToolRail(context, activeLayout.toolRail);
            if (toolRail.IsErr()) {
                return toolRail;
            }
            if (contextDeckOpenForFrame) {
                auto contextDeck = DrawContextDeck(context, activeLayout.contextDeck,
                                                   activeLayout.viewportToolbar.height);
                if (contextDeck.IsErr()) {
                    return contextDeck;
                }
            }
            auto viewport =
                DrawViewport(context, activeLayout, WorkTrayDrawerTop(context, activeLayout));
            if (viewport.IsErr()) {
                return viewport;
            }
            return DrawRightSide(context, activeLayout);
        }
        case EditorUiPreviewWorkspacePage::Materials:
            return DrawMaterialWorkspace(context, activeLayout);
        case EditorUiPreviewWorkspacePage::Animation:
            return DrawAnimationWorkspace(context, activeLayout);
        case EditorUiPreviewWorkspacePage::Profiler:
            return DrawProfilerWorkspace(context, activeLayout);
        }
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor UI preview workspace page is invalid",
                                 ErrorSubsystem::Editor);
    };

    auto activeWorkspace = drawActiveWorkspace();
    if (activeWorkspace.IsErr()) {
        return activeWorkspace;
    }
    auto tray = DrawWorkTray(context, activeLayout);
    if (tray.IsErr()) {
        return tray;
    }

    const float workspaceTop = activeLayout.toolRail.y;
    const float workspaceBottom = activeLayout.toolRail.y + activeLayout.toolRail.height;
    VerticalRecessedDivider(context.drawList,
                            activeLayout.toolRail.x + activeLayout.toolRail.width + 1.0F,
                            workspaceTop, workspaceBottom, context.palette.canvas);
    if (activeLayout.contextDeck.width > 0.0F) {
        VerticalRecessedDivider(context.drawList,
                                activeLayout.contextDeck.x + activeLayout.contextDeck.width + 1.0F,
                                workspaceTop, workspaceBottom, context.palette.canvas);
    }
    VerticalRecessedDivider(context.drawList,
                            activeLayout.viewport.x + activeLayout.viewport.width + 1.0F,
                            workspaceTop, workspaceBottom, context.palette.canvas);
    HorizontalRecessedDivider(context.drawList, activeLayout.rightPanelSplitter.x,
                              activeLayout.rightPanelSplitter.x +
                                  activeLayout.rightPanelSplitter.width,
                              activeLayout.rightPanelSplitter.y + 1.0F, context.palette.canvas);

    DrawStatusBar(context, activeLayout.statusBar);
    return Result<void>::Ok();
}

} // namespace duct::editor
