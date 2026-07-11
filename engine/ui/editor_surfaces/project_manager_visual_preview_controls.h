#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_runtime.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_style.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace duct::editor {

enum class ProjectManagerVisualTagTone : std::uint8_t {
    Neutral,
    Info,
    Success,
    Warning,
    Error,
};

enum class ProjectManagerVisualButtonTone : std::uint8_t {
    Primary,
    Secondary,
    Danger,
};

enum class ProjectManagerVisualButtonContentLayout : std::uint8_t {
    Centered,
    ActionColumns,
};

enum class ProjectManagerVisualButtonIconTone : std::uint8_t {
    Inherit,
    Accent,
};

struct ProjectManagerVisualCanvasContext {
    dgui::DguiCanvas& canvas;
    const ui_runtime::UiIconRegistry& icons;
    ProjectManagerVisualPreviewColors colors{};
    ProjectManagerVisualPreviewFonts fonts{};
};

struct ProjectManagerVisualButtonDesc {
    const char* stableId = nullptr;
    std::string_view label{};
    ui_theme::EditorIconRole iconRole = ui_theme::EditorIconRole::DuctLogo;
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    ProjectManagerVisualButtonTone tone = ProjectManagerVisualButtonTone::Secondary;
    ProjectManagerVisualButtonContentLayout contentLayout =
        ProjectManagerVisualButtonContentLayout::Centered;
    ProjectManagerVisualButtonIconTone iconTone = ProjectManagerVisualButtonIconTone::Inherit;
    bool drawIcon = true;
};

struct ProjectManagerVisualTextButtonDesc {
    const char* stableId = nullptr;
    std::string_view label{};
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    ProjectManagerVisualButtonTone tone = ProjectManagerVisualButtonTone::Secondary;
    bool enabled = true;
};

struct ProjectManagerVisualFilterButtonDesc {
    const char* stableId = nullptr;
    std::string_view label{};
    bool selected = false;
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
};

[[nodiscard]] auto ProjectManagerVisualBadgeWidth(
    const ProjectManagerVisualCanvasContext& context, std::string_view label) noexcept -> float;

void DrawProjectManagerVisualBadge(const ProjectManagerVisualCanvasContext& context,
                                   std::string_view label, ProjectManagerVisualTagTone tone,
                                   dgui::DguiVec2 min) noexcept;

[[nodiscard]] auto DrawProjectManagerVisualButton(
    const ProjectManagerVisualCanvasContext& context, const ProjectManagerVisualButtonDesc& desc)
    -> Result<bool>;

[[nodiscard]] auto DrawProjectManagerVisualTextButton(
    const ProjectManagerVisualCanvasContext& context,
    const ProjectManagerVisualTextButtonDesc& desc) -> Result<bool>;

[[nodiscard]] auto DrawProjectManagerVisualFilterButton(
    const ProjectManagerVisualCanvasContext& context,
    const ProjectManagerVisualFilterButtonDesc& desc) -> Result<bool>;

[[nodiscard]] auto DrawProjectManagerVisualSearchField(
    const ProjectManagerVisualCanvasContext& context, const char* stableId, const char* hint,
    char* buffer, std::size_t bufferSize, dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void>;

[[nodiscard]] auto DrawProjectManagerVisualSelect(
    const ProjectManagerVisualCanvasContext& context, const char* stableId,
    std::span<const char* const> items, int& selectedIndex, dgui::DguiVec2 min,
    dgui::DguiVec2 max) -> Result<void>;

[[nodiscard]] auto DrawProjectManagerVisualPathField(
    const ProjectManagerVisualCanvasContext& context, const char* stableId, char* buffer,
    std::size_t bufferSize, dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void>;

[[nodiscard]] auto DrawProjectManagerVisualTextField(
    const ProjectManagerVisualCanvasContext& context, const char* stableId, char* buffer,
    std::size_t bufferSize, dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void>;

[[nodiscard]] auto DrawProjectManagerVisualMultilineField(
    const ProjectManagerVisualCanvasContext& context, const char* stableId, char* buffer,
    std::size_t bufferSize, dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void>;

[[nodiscard]] auto DrawProjectManagerVisualCheckboxRow(
    const ProjectManagerVisualCanvasContext& context, const char* stableId, std::string_view label,
    bool& value, bool required, dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void>;

[[nodiscard]] auto DrawProjectManagerVisualToggle(
    const ProjectManagerVisualCanvasContext& context, const char* stableId, bool& value,
    dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void>;

void DrawProjectManagerVisualSectionHeader(const ProjectManagerVisualCanvasContext& context,
                                           std::string_view label, dgui::DguiVec2 min,
                                           float width) noexcept;

void DrawProjectManagerVisualRowLabel(const ProjectManagerVisualCanvasContext& context,
                                      std::string_view label, dgui::DguiVec2 min,
                                      dgui::DguiVec2 max, float controlLeft) noexcept;

} // namespace duct::editor
