#include "labs/ui_lab/windows/widget_inspector_persist.h"

#include "engine/core/config/config_parse.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/log/log.h"
#include "engine/ui/imgui_theme/imgui_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>

namespace duct::ui_lab {

namespace {

constexpr log::Category kLogCategory{"UiLabWidgetInspector"};
constexpr int kDraftVersion = 1;

namespace it = duct::imgui_theme;
namespace ew = duct::editor_widgets;

// TOML section names.
constexpr std::string_view kSectionColors = "colors";
constexpr std::string_view kSectionSpacing = "spacing";
constexpr std::string_view kSectionScalars = "scalars";
constexpr std::string_view kSectionCardStyle = "card_style";

// Stable key for each color role. Order matches EditorColorRole; index i maps to
// role i. Kept as a table (not derived) so renaming an enum can't silently
// remap persisted keys.
constexpr std::array<std::string_view, it::kEditorColorRoleCount> kColorKeys{{
    "window_bg",     "panel_bg",       "panel_bg_alt",   "popup_bg",
    "header",        "header_hovered", "header_active",  "tab",
    "tab_hovered",   "tab_active",     "border",         "border_strong",
    "text_primary",  "text_secondary", "text_disabled",  "accent",
    "accent_hovered", "accent_active", "warning",        "warning_hovered",
    "warning_active", "error",         "error_hovered",  "error_active",
    "success",       "success_hovered", "success_active", "viewport_bg",
    "grid_minor",    "grid_major",     "gizmo_x",        "gizmo_y",
    "gizmo_z",       "selection_outline", "info",        "info_hovered",
    "info_active",
}};

constexpr std::array<std::string_view, it::kEditorSpacingRoleCount> kSpacingKeys{{
    "panel_padding", "item_spacing", "toolbar_padding", "inspector_row_height", "dock_tab_padding",
}};

// C++ enum-member spelling for the export block, indexed like kColorKeys.
constexpr std::array<std::string_view, it::kEditorColorRoleCount> kColorEnum{{
    "WindowBg",     "PanelBg",        "PanelBgAlt",     "PopupBg",
    "Header",       "HeaderHovered",  "HeaderActive",   "Tab",
    "TabHovered",   "TabActive",      "Border",         "BorderStrong",
    "TextPrimary",  "TextSecondary",  "TextDisabled",   "Accent",
    "AccentHovered", "AccentActive",  "Warning",        "WarningHovered",
    "WarningActive", "Error",         "ErrorHovered",   "ErrorActive",
    "Success",      "SuccessHovered", "SuccessActive",  "ViewportBg",
    "GridMinor",    "GridMajor",      "GizmoX",         "GizmoY",
    "GizmoZ",       "SelectionOutline", "Info",         "InfoHovered",
    "InfoActive",
}};

constexpr std::array<std::string_view, it::kEditorSpacingRoleCount> kSpacingEnum{{
    "PanelPadding", "ItemSpacing", "ToolbarPadding", "InspectorRowHeight", "DockTabPadding",
}};

// Card-style keys, paired with their live float via member pointer so save/load
// and export share one table.
struct CardStyleField {
    std::string_view key;
    float ew::DuctProjectCardStyle::* member;
};
constexpr std::array<CardStyleField, 5> kCardStyleFields{{
    {"thumbnail_inset", &ew::DuctProjectCardStyle::thumbnailInset},
    {"row_gap_ratio", &ew::DuctProjectCardStyle::rowGapRatio},
    {"min_height_rows", &ew::DuctProjectCardStyle::minHeightRows},
    {"accent_width_scale", &ew::DuctProjectCardStyle::accentWidthScale},
    {"star_inner_ratio", &ew::DuctProjectCardStyle::starInnerRatio},
}};

[[nodiscard]] auto FormatFloat(float value) -> std::string {
    std::ostringstream out;
    out.precision(std::numeric_limits<float>::max_digits10);
    out << value;
    return out.str();
}

[[nodiscard]] auto FormatFloat4(const math::float4& v) -> std::string {
    std::ostringstream out;
    out.precision(std::numeric_limits<float>::max_digits10);
    out << '[' << v.x << ", " << v.y << ", " << v.z << ", " << v.w << ']';
    return out.str();
}

[[nodiscard]] auto ColorRoleIndex(const std::string_view key) -> std::size_t {
    for (std::size_t i = 0; i < kColorKeys.size(); ++i) {
        if (kColorKeys[i] == key) {
            return i;
        }
    }
    return kColorKeys.size();
}

[[nodiscard]] auto SpacingRoleIndex(const std::string_view key) -> std::size_t {
    for (std::size_t i = 0; i < kSpacingKeys.size(); ++i) {
        if (kSpacingKeys[i] == key) {
            return i;
        }
    }
    return kSpacingKeys.size();
}

// Linear -> sRGB per channel (inverse of imgui_theme's Srgb8ToLinear EOTF).
[[nodiscard]] auto LinearChannelToSrgb(float c) -> float {
    c = std::clamp(c, 0.0F, 1.0F);
    if (c <= 0.0031308F) {
        return c * 12.92F;
    }
    return 1.055F * std::pow(c, 1.0F / 2.4F) - 0.055F;
}

[[nodiscard]] auto SrgbChannelToLinear(float c) -> float {
    c = std::clamp(c, 0.0F, 1.0F);
    if (c <= 0.04045F) {
        return c / 12.92F;
    }
    return std::pow((c + 0.055F) / 1.055F, 2.4F);
}

[[nodiscard]] auto ToSrgb8(float linear) -> int {
    const float srgb = LinearChannelToSrgb(linear);
    return std::clamp(static_cast<int>(std::lround(srgb * 255.0F)), 0, 255);
}

[[nodiscard]] auto ColorsApproxEqual(const math::float4& a, const math::float4& b) -> bool {
    constexpr float kEps = 1e-6F;
    return std::fabs(a.x - b.x) < kEps && std::fabs(a.y - b.y) < kEps &&
           std::fabs(a.z - b.z) < kEps && std::fabs(a.w - b.w) < kEps;
}

[[nodiscard]] auto FloatApproxEqual(float a, float b) -> bool {
    return std::fabs(a - b) < 1e-6F;
}

} // namespace

auto LinearToSrgb(const math::float4& linear) -> math::float4 {
    return math::float4{LinearChannelToSrgb(linear.x), LinearChannelToSrgb(linear.y),
                        LinearChannelToSrgb(linear.z), linear.w};
}

auto SrgbToLinear(const math::float4& srgb) -> math::float4 {
    return math::float4{SrgbChannelToLinear(srgb.x), SrgbChannelToLinear(srgb.y),
                        SrgbChannelToLinear(srgb.z), srgb.w};
}

auto SeedWidgetInspectorDraft(UiLabWidgetInspectorState& inspector) -> Result<void> {
    auto source = it::MakeThemeSource(it::EditorThemeId::DuctIndustrialGraphite);
    if (source.IsErr()) {
        return Result<void>::Err(source.GetError(), "SeedWidgetInspectorDraft: " +
                                                        std::string(source.GetMessage()));
    }
    inspector.draftSource = source.Unwrap();
    inspector.cardStyle = ew::DuctProjectCardStyle{};
    return Result<void>::Ok();
}

auto WidgetInspectorDiffersFromSource(const UiLabWidgetInspectorState& inspector) -> bool {
    auto source = it::MakeThemeSource(it::EditorThemeId::DuctIndustrialGraphite);
    if (source.IsErr()) {
        return true; // Can't compare — treat as dirty rather than lie "matches".
    }
    const it::EditorThemeSourceTokens& src = source.Unwrap();
    for (std::size_t i = 0; i < it::kEditorColorRoleCount; ++i) {
        if (!ColorsApproxEqual(inspector.draftSource.colors[i], src.colors[i])) {
            return true;
        }
    }
    for (std::size_t i = 0; i < it::kEditorSpacingRoleCount; ++i) {
        if (!FloatApproxEqual(inspector.draftSource.spacing[i], src.spacing[i])) {
            return true;
        }
    }
    if (!FloatApproxEqual(inspector.draftSource.rounding, src.rounding) ||
        !FloatApproxEqual(inspector.draftSource.borderSize, src.borderSize)) {
        return true;
    }
    const ew::DuctProjectCardStyle defaults{};
    for (const CardStyleField& f : kCardStyleFields) {
        if (!FloatApproxEqual(inspector.cardStyle.*f.member, defaults.*f.member)) {
            return true;
        }
    }
    return false;
}

auto WidgetInspectorDraftPath() -> std::filesystem::path {
    return std::filesystem::path{"ui_lab_widget_draft.toml"};
}

auto SerializeWidgetInspectorDraft(const UiLabWidgetInspectorState& inspector) -> std::string {
    const it::EditorThemeSourceTokens& d = inspector.draftSource;
    std::ostringstream out;
    out << "version = " << kDraftVersion << "\n\n";

    out << '[' << kSectionColors << "]\n";
    out << "# linear-space RGBA, [r, g, b, a]\n";
    for (std::size_t i = 0; i < it::kEditorColorRoleCount; ++i) {
        out << kColorKeys[i] << " = " << FormatFloat4(d.colors[i]) << "\n";
    }
    out << "\n[" << kSectionSpacing << "]\n";
    for (std::size_t i = 0; i < it::kEditorSpacingRoleCount; ++i) {
        out << kSpacingKeys[i] << " = " << FormatFloat(d.spacing[i]) << "\n";
    }
    out << "\n[" << kSectionScalars << "]\n";
    out << "rounding = " << FormatFloat(d.rounding) << "\n";
    out << "border_size = " << FormatFloat(d.borderSize) << "\n";

    out << "\n[" << kSectionCardStyle << "]\n";
    for (const CardStyleField& f : kCardStyleFields) {
        out << f.key << " = " << FormatFloat(inspector.cardStyle.*f.member) << "\n";
    }
    return out.str();
}

auto DeserializeWidgetInspectorDraft(UiLabWidgetInspectorState& inspector, std::string_view text)
    -> Result<void> {
    std::string currentSection;
    std::istringstream stream{std::string(text)};
    std::string line;
    std::size_t lineNumber = 0;

    while (std::getline(stream, line)) {
        ++lineNumber;
        const auto trimmed = config::parse::Trim(config::parse::StripComment(line));
        if (trimmed.empty()) {
            continue;
        }
        if (trimmed.front() == '[') {
            if (trimmed.back() != ']' || trimmed.size() <= 2) {
                return Result<void>::Err(ErrorCode::FileCorrupted,
                                         "widget draft: invalid section header at line " +
                                             std::to_string(lineNumber));
            }
            currentSection =
                std::string(config::parse::Trim(trimmed.substr(1, trimmed.size() - 2)));
            continue;
        }
        const auto eqPos = trimmed.find('=');
        if (eqPos == std::string_view::npos) {
            return Result<void>::Err(ErrorCode::FileCorrupted,
                                     "widget draft: expected key=value at line " +
                                         std::to_string(lineNumber));
        }
        const auto key = config::parse::Trim(trimmed.substr(0, eqPos));
        const auto value = config::parse::Trim(trimmed.substr(eqPos + 1));
        if (key.empty() || value.empty()) {
            continue;
        }

        if (currentSection == kSectionColors) {
            const std::size_t index = ColorRoleIndex(key);
            if (index >= it::kEditorColorRoleCount) {
                continue; // Unknown color key — forward-compatible.
            }
            auto parsed = config::parse::ParseFloat4(value);
            if (parsed.IsOk()) {
                inspector.draftSource.colors[index] = parsed.Unwrap();
            }
        } else if (currentSection == kSectionSpacing) {
            const std::size_t index = SpacingRoleIndex(key);
            if (index >= it::kEditorSpacingRoleCount) {
                continue;
            }
            auto parsed = config::parse::ParseFloat(value);
            if (parsed.IsOk()) {
                inspector.draftSource.spacing[index] = std::max(0.0F, parsed.Unwrap());
            }
        } else if (currentSection == kSectionScalars) {
            auto parsed = config::parse::ParseFloat(value);
            if (parsed.IsErr()) {
                continue;
            }
            const float v = std::max(0.0F, parsed.Unwrap());
            if (key == "rounding") {
                inspector.draftSource.rounding = v;
            } else if (key == "border_size") {
                inspector.draftSource.borderSize = v;
            }
        } else if (currentSection == kSectionCardStyle) {
            for (const CardStyleField& f : kCardStyleFields) {
                if (f.key == key) {
                    auto parsed = config::parse::ParseFloat(value);
                    if (parsed.IsOk()) {
                        inspector.cardStyle.*f.member = std::max(0.0F, parsed.Unwrap());
                    }
                    break;
                }
            }
        }
        // Unknown sections ignored (forward-compatible).
    }
    return Result<void>::Ok();
}

auto LoadWidgetInspectorDraft(UiLabWidgetInspectorState& inspector,
                              const std::filesystem::path& path) -> Result<void> {
    if (!std::filesystem::exists(path)) {
        DUCT_LOG_INFO(kLogCategory, "widget draft not found — using seeded defaults (%s)",
                      path.generic_string().c_str());
        return Result<void>::Ok();
    }
    std::ifstream file(path);
    if (!file.is_open()) {
        return Result<void>::Err(ErrorCode::FileNotFound,
                                 "widget draft: cannot open " + path.generic_string());
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    auto parsed = DeserializeWidgetInspectorDraft(inspector, buffer.str());
    if (parsed.IsErr()) {
        return parsed;
    }
    DUCT_LOG_INFO(kLogCategory, "widget draft loaded from %s", path.generic_string().c_str());
    return Result<void>::Ok();
}

auto SaveWidgetInspectorDraft(const UiLabWidgetInspectorState& inspector,
                              const std::filesystem::path& path) -> Result<void> {
    const std::string content = SerializeWidgetInspectorDraft(inspector);
    auto write = io::WriteTextFileAtomic(path, content, "SaveWidgetInspectorDraft");
    if (write.IsErr()) {
        return Result<void>::Err(write.GetError(),
                                 "widget draft: " + std::string(write.GetMessage()));
    }
    DUCT_LOG_INFO(kLogCategory, "widget draft saved to %s", path.generic_string().c_str());
    return Result<void>::Ok();
}

auto BuildWidgetInspectorSourceExport(const UiLabWidgetInspectorState& inspector) -> std::string {
    auto source = it::MakeThemeSource(it::EditorThemeId::DuctIndustrialGraphite);
    const bool haveSource = source.IsOk();
    const it::EditorThemeSourceTokens src =
        haveSource ? source.Unwrap() : it::EditorThemeSourceTokens{};
    const it::EditorThemeSourceTokens& d = inspector.draftSource;

    std::ostringstream out;
    out << "// ---- Paste into MakeDuctIndustrialGraphiteSource() ----\n";
    out << "// Colors are sRGB8; values marked CHANGED differ from current source.\n";
    for (std::size_t i = 0; i < it::kEditorColorRoleCount; ++i) {
        const int r = ToSrgb8(d.colors[i].x);
        const int g = ToSrgb8(d.colors[i].y);
        const int b = ToSrgb8(d.colors[i].z);
        char buf[96];
        std::snprintf(buf, sizeof(buf), "0x%02X, 0x%02X, 0x%02X, %sF", r, g, b,
                      FormatFloat(d.colors[i].w).c_str());
        out << "    colorSrgb8(R::" << kColorEnum[i] << ", " << buf << ");";
        if (haveSource && !ColorsApproxEqual(d.colors[i], src.colors[i])) {
            out << "  // CHANGED";
        }
        out << "\n";
    }

    out << "\n// ---- Spacing (px at 1x) ----\n";
    for (std::size_t i = 0; i < it::kEditorSpacingRoleCount; ++i) {
        out << "    t.spacing[static_cast<std::size_t>(S::" << kSpacingEnum[i]
            << ")] = " << FormatFloat(d.spacing[i]) << "F;";
        if (haveSource && !FloatApproxEqual(d.spacing[i], src.spacing[i])) {
            out << "  // CHANGED";
        }
        out << "\n";
    }
    out << "    t.rounding = " << FormatFloat(d.rounding) << "F;";
    if (haveSource && !FloatApproxEqual(d.rounding, src.rounding)) {
        out << "  // CHANGED";
    }
    out << "\n    t.borderSize = " << FormatFloat(d.borderSize) << "F;";
    if (haveSource && !FloatApproxEqual(d.borderSize, src.borderSize)) {
        out << "  // CHANGED";
    }
    out << "\n";

    out << "\n// ---- Paste as DuctProjectCardStyle defaults (duct_project_card.h) ----\n";
    const ew::DuctProjectCardStyle defaults{};
    for (const CardStyleField& f : kCardStyleFields) {
        const float v = inspector.cardStyle.*f.member;
        out << "    float " << f.key << " = " << FormatFloat(v) << "F;";
        if (!FloatApproxEqual(v, defaults.*f.member)) {
            out << "  // CHANGED";
        }
        out << "\n";
    }
    return out.str();
}

} // namespace duct::ui_lab
