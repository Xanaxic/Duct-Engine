#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <span>
#include <string_view>

namespace duct::editor {

enum class StatusBarTextTone : std::uint8_t {
    Secondary,
    Muted,
    Subdued,
    Standard,
    Strong,
};

enum class StatusBarReadinessTone : std::uint8_t {
    Ready,
    Warning,
    Error,
};

struct StatusBarSegmentModel {
    std::string_view stableId{};
    std::string_view label{};
    StatusBarTextTone tone = StatusBarTextTone::Muted;
};

struct StatusBarModel {
    std::span<const StatusBarSegmentModel> leftSegments{};
    std::span<const StatusBarSegmentModel> rightSegments{};
    std::string_view readinessLabel{};
    StatusBarReadinessTone readinessTone = StatusBarReadinessTone::Ready;
    std::string_view message{}; // Borrowed operation feedback; the product owns its lifetime.
};

struct StatusBarLayout {
    dgui::Rect rect{};
    float topBorderY = 0.0F;
};

struct StatusBarFonts {
    ui_theme::FontBinding body{};
    ui_theme::FontBinding annotation{};
};

struct StatusBarStyle {
    dgui::Color chrome = 0;
    dgui::Color borderStrong = 0;
    dgui::Color textSecondary = 0;
    dgui::Color textMuted = 0;
    dgui::Color textSubdued = 0;
    dgui::Color textStandard = 0;
    dgui::Color textStrong = 0;
    dgui::Color success = 0;
    dgui::Color warning = 0;
    dgui::Color error = 0;
};

struct StatusBarDesc {
    StatusBarLayout layout{};
    StatusBarModel model{};
    StatusBarFonts fonts{};
    StatusBarStyle style{};
    ui_runtime::LayoutScale uiScale;
};

[[nodiscard]] auto ValidateStatusBarModel(const StatusBarModel& model) -> Result<void>;
[[nodiscard]] auto DrawStatusBar(dgui::Canvas& canvas, const StatusBarDesc& desc) -> Result<void>;

} // namespace duct::editor
