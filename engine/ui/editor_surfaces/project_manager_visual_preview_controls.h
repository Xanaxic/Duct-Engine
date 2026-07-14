#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/project_manager_responsive.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_model.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_runtime.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_style.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace duct::editor {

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
    const dgui::DguiContext* dgui = nullptr;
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

struct ProjectManagerVisualTagDesc {
    std::string_view label{};
    ProjectManagerVisualTagTone tone = ProjectManagerVisualTagTone::Neutral;
};

struct ProjectManagerVisualProjectRowDesc {
    const char* stableId = nullptr;
    std::string_view name{};
    std::string_view path{};
    std::string_view meta{};
    std::string_view status{};
    ProjectManagerVisualTagTone statusTone = ProjectManagerVisualTagTone::Neutral;
    std::span<const ProjectManagerVisualTagDesc> tags{};
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    ui::ProjectManagerResponsiveClass responsiveClass = ui::ProjectManagerResponsiveClass::Wide;
    float thumbnailSize = 0.0F;
    bool favorite = false;
    bool missingPath = false;
    bool selected = false;
    bool showLowPriorityMeta = true;
};

struct ProjectManagerVisualProjectRowResult {
    bool clicked = false;
};

struct ProjectManagerVisualTemplateCardDesc {
    const char* stableId = nullptr;
    std::string_view name{};
    std::string_view descriptionLine1{};
    std::string_view descriptionLine2{};
    std::span<const ProjectManagerVisualTagDesc> tags{};
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    float previewHeight = 0.0F;
    bool selected = false;
};

struct ProjectManagerVisualTemplateCardResult {
    bool clicked = false;
};

struct ProjectManagerVisualModalHeaderDesc {
    const char* closeStableId = nullptr;
    std::string_view title{};
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    dgui::DguiVec2 headerMax{};
    dgui::DguiVec2 titlePos{};
    float headerLineY = 0.0F;
    bool fillBody = true;
};

struct ProjectManagerVisualModalHeaderResult {
    bool closeClicked = false;
};

struct ProjectManagerVisualNavigationTabDesc {
    const char* stableId = nullptr;
    std::string_view label{};
    float width = 0.0F;
    int index = 0;
};

struct ProjectManagerVisualNavigationDesc {
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    std::span<const ProjectManagerVisualNavigationTabDesc> tabs{};
    float outerMargin = 0.0F;
    int activeTab = 0;
};

struct ProjectManagerVisualNavigationResult {
    int activeTab = 0;
    bool settingsClicked = false;
};

struct ProjectManagerVisualToolbarActionDesc {
    const char* stableId = nullptr;
    std::string_view label{};
    ui_theme::EditorIconRole iconRole = ui_theme::EditorIconRole::DuctLogo;
    float width = 0.0F;
    ProjectManagerVisualButtonIconTone iconTone = ProjectManagerVisualButtonIconTone::Inherit;
};

struct ProjectManagerVisualProjectToolbarDesc {
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    std::span<const ProjectManagerVisualToolbarActionDesc> actions{};
    ui::ProjectManagerResponsiveClass responsiveClass = ui::ProjectManagerResponsiveClass::Wide;
    float outerMargin = 0.0F;
    char* searchBuffer = nullptr;
    std::size_t searchBufferSize = 0;
    int sortPreset = 0;
};

struct ProjectManagerVisualProjectToolbarResult {
    bool firstActionClicked = false;
    bool importProjectClicked = false;
    bool scanFolderClicked = false;
    int sortPreset = 0;
};

struct ProjectManagerVisualTemplateToolbarDesc {
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    ui::ProjectManagerResponsiveClass responsiveClass = ui::ProjectManagerResponsiveClass::Wide;
    char* searchBuffer = nullptr;
    std::size_t searchBufferSize = 0;
    int filter = 0;
};

struct ProjectManagerVisualTemplateToolbarResult {
    int filter = 0;
};

struct ProjectManagerVisualStatusBarDesc {
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    ui::ProjectManagerResponsiveClass responsiveClass = ui::ProjectManagerResponsiveClass::Wide;
    float outerMargin = 0.0F;
    int activeTab = 0;
    std::string_view engineText{};
    std::string_view projectCountText{};
    std::string_view lastScanText{};
    std::string_view updateActionLabel{};
    std::string_view templateCountText{};
};

struct ProjectManagerVisualStatusBarResult {
    bool updateClicked = false;
};

struct ProjectManagerVisualProjectDetailDesc {
    std::string_view name{};
    std::string_view path{};
    std::string_view engineVersion{};
    std::string_view created{};
    std::string_view lastEdited{};
    std::string_view projectType{};
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    dgui::DguiVec2 drawerMaskMin{};
    dgui::DguiVec2 drawerMaskMax{};
    bool drawer = false;
};

struct ProjectManagerVisualProjectDetailResult {
    bool closeDrawer = false;
    bool openProjectClicked = false;
    bool openProjectFolderClicked = false;
    bool duplicateProjectClicked = false;
    bool saveTemplateClicked = false;
    bool renameProjectClicked = false;
    bool removeProjectClicked = false;
};

struct ProjectManagerVisualTemplateDetailDesc {
    std::string_view name{};
    std::string_view category{};
    std::string_view descriptionLine1{};
    std::string_view descriptionLine2{};
    std::string_view engineVersion{};
    std::span<const std::string_view> includes{};
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    dgui::DguiVec2 drawerMaskMin{};
    dgui::DguiVec2 drawerMaskMax{};
    bool hasTemplate = false;
    bool customTemplate = false;
    bool drawer = false;
};

struct ProjectManagerVisualTemplateDetailResult {
    bool closeDrawer = false;
    bool createProjectClicked = false;
    bool openTemplateFolderClicked = false;
    bool deleteTemplateClicked = false;
};

struct ProjectManagerVisualPathFieldResult {
    bool browseClicked = false;
};

[[nodiscard]] auto ProjectManagerVisualBadgeWidth(const ProjectManagerVisualCanvasContext& context,
                                                  std::string_view label) noexcept -> float;

void DrawProjectManagerVisualPanelFrame(const ProjectManagerVisualCanvasContext& context,
                                        dgui::DguiVec2 min, dgui::DguiVec2 max,
                                        bool border = true) noexcept;

void DrawProjectManagerVisualCenteredMessage(const ProjectManagerVisualCanvasContext& context,
                                             std::string_view label, dgui::DguiVec2 min,
                                             dgui::DguiVec2 max) noexcept;

void DrawProjectManagerVisualBadge(const ProjectManagerVisualCanvasContext& context,
                                   std::string_view label, ProjectManagerVisualTagTone tone,
                                   dgui::DguiVec2 min) noexcept;

[[nodiscard]] auto DrawProjectManagerVisualButton(const ProjectManagerVisualCanvasContext& context,
                                                  const ProjectManagerVisualButtonDesc& desc)
    -> Result<bool>;

[[nodiscard]] auto
DrawProjectManagerVisualTextButton(const ProjectManagerVisualCanvasContext& context,
                                   const ProjectManagerVisualTextButtonDesc& desc) -> Result<bool>;

[[nodiscard]] auto
DrawProjectManagerVisualFilterButton(const ProjectManagerVisualCanvasContext& context,
                                     const ProjectManagerVisualFilterButtonDesc& desc)
    -> Result<bool>;

[[nodiscard]] auto
DrawProjectManagerVisualProjectRow(const ProjectManagerVisualCanvasContext& context,
                                   const ProjectManagerVisualProjectRowDesc& desc)
    -> Result<ProjectManagerVisualProjectRowResult>;

[[nodiscard]] auto
DrawProjectManagerVisualTemplateCard(const ProjectManagerVisualCanvasContext& context,
                                     const ProjectManagerVisualTemplateCardDesc& desc)
    -> Result<ProjectManagerVisualTemplateCardResult>;

[[nodiscard]] auto
DrawProjectManagerVisualModalHeader(const ProjectManagerVisualCanvasContext& context,
                                    const ProjectManagerVisualModalHeaderDesc& desc)
    -> Result<ProjectManagerVisualModalHeaderResult>;

void DrawProjectManagerVisualModalFooter(const ProjectManagerVisualCanvasContext& context,
                                         dgui::DguiVec2 footerMin, dgui::DguiVec2 max) noexcept;

[[nodiscard]] auto
DrawProjectManagerVisualNavigation(const ProjectManagerVisualCanvasContext& context,
                                   const ProjectManagerVisualNavigationDesc& desc)
    -> Result<ProjectManagerVisualNavigationResult>;

[[nodiscard]] auto
DrawProjectManagerVisualProjectToolbar(const ProjectManagerVisualCanvasContext& context,
                                       const ProjectManagerVisualProjectToolbarDesc& desc)
    -> Result<ProjectManagerVisualProjectToolbarResult>;

[[nodiscard]] auto
DrawProjectManagerVisualTemplateToolbar(const ProjectManagerVisualCanvasContext& context,
                                        const ProjectManagerVisualTemplateToolbarDesc& desc)
    -> Result<ProjectManagerVisualTemplateToolbarResult>;

[[nodiscard]] auto
DrawProjectManagerVisualStatusBar(const ProjectManagerVisualCanvasContext& context,
                                  const ProjectManagerVisualStatusBarDesc& desc)
    -> Result<ProjectManagerVisualStatusBarResult>;

[[nodiscard]] auto
DrawProjectManagerVisualProjectDetail(const ProjectManagerVisualCanvasContext& context,
                                      const ProjectManagerVisualProjectDetailDesc& desc)
    -> Result<ProjectManagerVisualProjectDetailResult>;

[[nodiscard]] auto
DrawProjectManagerVisualTemplateDetail(const ProjectManagerVisualCanvasContext& context,
                                       const ProjectManagerVisualTemplateDetailDesc& desc)
    -> Result<ProjectManagerVisualTemplateDetailResult>;

[[nodiscard]] auto DrawProjectManagerVisualSearchField(
    const ProjectManagerVisualCanvasContext& context, const char* stableId, const char* hint,
    char* buffer, std::size_t bufferSize, dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void>;

[[nodiscard]] auto DrawProjectManagerVisualSelect(const ProjectManagerVisualCanvasContext& context,
                                                  const char* stableId,
                                                  std::span<const char* const> items,
                                                  int& selectedIndex, dgui::DguiVec2 min,
                                                  dgui::DguiVec2 max) -> Result<void>;

[[nodiscard]] auto
DrawProjectManagerVisualPathField(const ProjectManagerVisualCanvasContext& context,
                                  const char* stableId, char* buffer, std::size_t bufferSize,
                                  dgui::DguiVec2 min, dgui::DguiVec2 max)
    -> Result<ProjectManagerVisualPathFieldResult>;

[[nodiscard]] auto
DrawProjectManagerVisualTextField(const ProjectManagerVisualCanvasContext& context,
                                  const char* stableId, char* buffer, std::size_t bufferSize,
                                  dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void>;

[[nodiscard]] auto
DrawProjectManagerVisualMultilineField(const ProjectManagerVisualCanvasContext& context,
                                       const char* stableId, char* buffer, std::size_t bufferSize,
                                       dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void>;

[[nodiscard]] auto DrawProjectManagerVisualCheckboxRow(
    const ProjectManagerVisualCanvasContext& context, const char* stableId, std::string_view label,
    bool& value, bool required, dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void>;

[[nodiscard]] auto DrawProjectManagerVisualToggle(const ProjectManagerVisualCanvasContext& context,
                                                  const char* stableId, bool& value,
                                                  dgui::DguiVec2 min, dgui::DguiVec2 max)
    -> Result<void>;

void DrawProjectManagerVisualSectionHeader(const ProjectManagerVisualCanvasContext& context,
                                           std::string_view label, dgui::DguiVec2 min,
                                           float width) noexcept;

void DrawProjectManagerVisualRowLabel(const ProjectManagerVisualCanvasContext& context,
                                      std::string_view label, dgui::DguiVec2 min,
                                      dgui::DguiVec2 max, float controlLeft) noexcept;

} // namespace duct::editor
