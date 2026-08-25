#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <span>
#include <string_view>

namespace duct::editor {

enum class EditorStatusBarTextTone : std::uint8_t {
    Secondary,
    Muted,
    Subdued,
    Standard,
    Strong,
};

enum class EditorStatusBarReadinessTone : std::uint8_t {
    Ready,
    Warning,
    Error,
};

struct EditorStatusBarSegmentModel {
    std::string_view stableId{};
    std::string_view label{};
    EditorStatusBarTextTone tone = EditorStatusBarTextTone::Muted;
};

struct EditorStatusBarModel {
    std::span<const EditorStatusBarSegmentModel> leftSegments{};
    std::span<const EditorStatusBarSegmentModel> rightSegments{};
    std::string_view readinessLabel{};
    EditorStatusBarReadinessTone readinessTone = EditorStatusBarReadinessTone::Ready;
};

struct EditorStatusBarLayout {
    dgui::DguiRect rect{};
    float topBorderY = 0.0F;
};

struct EditorStatusBarFonts {
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct EditorStatusBarStyle {
    dgui::DguiColor chrome = 0;
    dgui::DguiColor borderStrong = 0;
    dgui::DguiColor textSecondary = 0;
    dgui::DguiColor textMuted = 0;
    dgui::DguiColor textSubdued = 0;
    dgui::DguiColor textStandard = 0;
    dgui::DguiColor textStrong = 0;
    dgui::DguiColor success = 0;
    dgui::DguiColor warning = 0;
    dgui::DguiColor error = 0;
};

struct EditorStatusBarDesc {
    EditorStatusBarLayout layout{};
    EditorStatusBarModel model{};
    EditorStatusBarFonts fonts{};
    EditorStatusBarStyle style{};
    ui_runtime::UiLayoutScale uiScale;
};

[[nodiscard]] auto ValidateEditorStatusBarModel(const EditorStatusBarModel& model) -> Result<void>;
[[nodiscard]] auto DrawEditorStatusBar(dgui::DguiCanvas& canvas, const EditorStatusBarDesc& desc)
    -> Result<void>;

} // namespace duct::editor
