#include "editor_ui_preview_status_bar.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

constexpr std::array kRightSegments{
    EditorStatusBarSegmentModel{"renderer", "Vulkan 1.3", EditorStatusBarTextTone::Subdued},
    EditorStatusBarSegmentModel{"shaders", "Shaders Ready", EditorStatusBarTextTone::Standard},
    EditorStatusBarSegmentModel{"memory", "Memory 3.18 GB", EditorStatusBarTextTone::Standard},
    EditorStatusBarSegmentModel{"frame-rate", "144 FPS", EditorStatusBarTextTone::Standard},
    EditorStatusBarSegmentModel{"command-palette", "Command Palette   Ctrl Shift P",
                                EditorStatusBarTextTone::Strong},
};

[[nodiscard]] auto ToOutputRect(const EditorUiPreviewRect& rect, float uiScale) noexcept
    -> dgui::DguiRect {
    return {.min = {.x = rect.x * uiScale, .y = rect.y * uiScale},
            .max = {.x = (rect.x + rect.width) * uiScale, .y = (rect.y + rect.height) * uiScale}};
}

} // namespace

auto DrawEditorUiPreviewStatusBar(dgui::DguiCanvas& canvas,
                                  const EditorUiPreviewWorkspaceState& state,
                                  EditorUiPreviewWorkspacePage page,
                                  std::string_view sceneToolLabel,
                                  const EditorUiPreviewStatusBarDesc& desc) -> Result<void> {
    if (!std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor preview Status Bar requires a positive UI scale",
                                 ErrorSubsystem::Editor);
    }

    std::array<EditorStatusBarSegmentModel, 3> left{};
    std::string dynamicPrimary;
    std::string dynamicTertiary;
    std::string_view readinessLabel = "Editor Ready";
    EditorStatusBarReadinessTone readinessTone = EditorStatusBarReadinessTone::Ready;
    switch (page) {
    case EditorUiPreviewWorkspacePage::Scene:
        if (sceneToolLabel.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Editor preview Scene Status Bar requires a tool label",
                                     ErrorSubsystem::Editor);
        }
        left = {
            EditorStatusBarSegmentModel{"selection", "1 Object Selected",
                                        EditorStatusBarTextTone::Secondary},
            EditorStatusBarSegmentModel{"tool", sceneToolLabel, EditorStatusBarTextTone::Muted},
            EditorStatusBarSegmentModel{"coordinates", "World  Grid 16 cm  Angle 15°",
                                        EditorStatusBarTextTone::Muted},
        };
        if (state.transport == EditorUiPreviewTransportState::Playing) {
            readinessLabel = "Simulation Running";
        } else if (state.transport == EditorUiPreviewTransportState::Paused) {
            readinessLabel = "Simulation Paused";
            readinessTone = EditorStatusBarReadinessTone::Warning;
        }
        break;
    case EditorUiPreviewWorkspacePage::Materials: {
        constexpr std::array<std::string_view, 3> kNodes{"Painted Steel Texture", "Multiply",
                                                         "Material Output"};
        left = {
            EditorStatusBarSegmentModel{"material", "M_PaintedSteel_Worn",
                                        EditorStatusBarTextTone::Secondary},
            EditorStatusBarSegmentModel{"node",
                                        kNodes[std::min(state.materialNode, kNodes.size() - 1U)],
                                        EditorStatusBarTextTone::Muted},
            EditorStatusBarSegmentModel{"compile", "Surface · Standard PBR · 0 Errors",
                                        EditorStatusBarTextTone::Muted},
        };
        readinessLabel = state.materialLivePreview ? "Shader Ready" : "Preview Paused";
        readinessTone = state.materialLivePreview ? EditorStatusBarReadinessTone::Ready
                                                  : EditorStatusBarReadinessTone::Warning;
        break;
    }
    case EditorUiPreviewWorkspacePage::Animation: {
        constexpr std::array<std::string_view, 5> kTracks{"Root Motion", "Pelvis", "Spine", "Arm_R",
                                                          "Tank_Handle"};
        dynamicTertiary = "Frame " + std::to_string(state.animationFrame) + " · 30 fps";
        left = {
            EditorStatusBarSegmentModel{"clip", "AN_Foundry_Idle",
                                        EditorStatusBarTextTone::Secondary},
            EditorStatusBarSegmentModel{
                "track", kTracks[std::min(state.animationTrack, kTracks.size() - 1U)],
                EditorStatusBarTextTone::Muted},
            EditorStatusBarSegmentModel{"frame", dynamicTertiary, EditorStatusBarTextTone::Muted},
        };
        if (state.transport == EditorUiPreviewTransportState::Playing) {
            readinessLabel = "Animation Playing";
        } else if (state.transport == EditorUiPreviewTransportState::Paused) {
            readinessLabel = "Animation Paused";
            readinessTone = EditorStatusBarReadinessTone::Warning;
        } else {
            readinessLabel = "Clip Ready";
        }
        break;
    }
    case EditorUiPreviewWorkspacePage::Profiler: {
        constexpr std::array<std::string_view, 3> kDomains{"CPU", "GPU", "Memory"};
        dynamicPrimary = "Frame " + std::to_string(state.profilerFrame);
        left = {
            EditorStatusBarSegmentModel{"frame", dynamicPrimary,
                                        EditorStatusBarTextTone::Secondary},
            EditorStatusBarSegmentModel{
                "domain", kDomains[std::min(state.profilerDomain, kDomains.size() - 1U)],
                EditorStatusBarTextTone::Muted},
            EditorStatusBarSegmentModel{
                "capture", state.profilerCapturing ? "Live Capture" : "Captured Range · 5 sec",
                EditorStatusBarTextTone::Muted},
        };
        readinessLabel = state.profilerCapturing ? "Recording" : "Capture Ready";
        readinessTone = state.profilerCapturing ? EditorStatusBarReadinessTone::Error
                                                : EditorStatusBarReadinessTone::Ready;
        break;
    }
    default:
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor preview Status Bar page is outside its domain",
                                 ErrorSubsystem::Editor);
    }

    const dgui::DguiRect outputRect = ToOutputRect(desc.logicalRect, desc.uiScale);
    return DrawEditorStatusBar(
        canvas, {.layout = {.rect = outputRect,
                            .topBorderY = std::floor(desc.logicalRect.y) * desc.uiScale},
                 .model = {.leftSegments = left,
                           .rightSegments = kRightSegments,
                           .readinessLabel = readinessLabel,
                           .readinessTone = readinessTone},
                 .fonts = desc.fonts,
                 .style = desc.style,
                 .uiScale = desc.uiScale});
}

} // namespace duct::editor
