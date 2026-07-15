#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/project_manager_responsive.h"
#include "engine/ui/editor_surfaces/project_manager_surface_model.h"
#include "engine/ui/editor_surfaces/project_manager_surface_runtime.h"
#include "engine/ui/editor_surfaces/project_manager_surface_style.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace duct::editor {

enum class ProjectManagerButtonTone : std::uint8_t {
    Primary,
    Secondary,
    Danger,
};

enum class ProjectManagerButtonContentLayout : std::uint8_t {
    Centered,
    ActionColumns,
};

enum class ProjectManagerButtonIconTone : std::uint8_t {
    Inherit,
    Accent,
};

struct ProjectManagerCanvasContext {
    const dgui::DguiContext* dgui = nullptr;
    dgui::DguiCanvas& canvas;
    const ui_runtime::UiIconRegistry& icons;
    ProjectManagerSurfaceColors colors{};
    ProjectManagerSurfaceFonts fonts{};
};

struct ProjectManagerButtonDesc {
    const char* stableId = nullptr;
    std::string_view label{};
    ui_theme::EditorIconRole iconRole = ui_theme::EditorIconRole::DuctLogo;
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    ProjectManagerButtonTone tone = ProjectManagerButtonTone::Secondary;
    ProjectManagerButtonContentLayout contentLayout = ProjectManagerButtonContentLayout::Centered;
    ProjectManagerButtonIconTone iconTone = ProjectManagerButtonIconTone::Inherit;
    bool drawIcon = true;
    bool enabled = true;
};

struct ProjectManagerTextButtonDesc {
    const char* stableId = nullptr;
    std::string_view label{};
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    ProjectManagerButtonTone tone = ProjectManagerButtonTone::Secondary;
    bool enabled = true;
};

struct ProjectManagerFilterButtonDesc {
    const char* stableId = nullptr;
    std::string_view label{};
    bool selected = false;
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
};

struct ProjectManagerTagDesc {
    std::string_view label{};
    ProjectManagerTagTone tone = ProjectManagerTagTone::Neutral;
};

struct ProjectManagerProjectRowDesc {
    const char* stableId = nullptr;
    std::string_view name{};
    std::string_view path{};
    std::string_view meta{};
    std::string_view status{};
    ProjectManagerTagTone statusTone = ProjectManagerTagTone::Neutral;
    std::span<const ProjectManagerTagDesc> tags{};
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    ui::ProjectManagerResponsiveClass responsiveClass = ui::ProjectManagerResponsiveClass::Wide;
    float thumbnailSize = 0.0F;
    bool favorite = false;
    bool missingPath = false;
    bool selected = false;
    bool showLowPriorityMeta = true;
};

struct ProjectManagerProjectRowResult {
    bool clicked = false;
};

struct ProjectManagerTemplateCardDesc {
    const char* stableId = nullptr;
    std::string_view name{};
    std::string_view descriptionLine1{};
    std::string_view descriptionLine2{};
    std::span<const ProjectManagerTagDesc> tags{};
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    float previewHeight = 0.0F;
    bool selected = false;
};

struct ProjectManagerTemplateCardResult {
    bool clicked = false;
};

struct ProjectManagerModalHeaderDesc {
    const char* closeStableId = nullptr;
    std::string_view title{};
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    dgui::DguiVec2 headerMax{};
    dgui::DguiVec2 titlePos{};
    float headerLineY = 0.0F;
    bool fillBody = true;
};

struct ProjectManagerModalHeaderResult {
    bool closeClicked = false;
};

struct ProjectManagerNavigationTabDesc {
    const char* stableId = nullptr;
    std::string_view label{};
    float width = 0.0F;
    int index = 0;
};

struct ProjectManagerNavigationDesc {
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    std::span<const ProjectManagerNavigationTabDesc> tabs{};
    float outerMargin = 0.0F;
    int activeTab = 0;
};

struct ProjectManagerNavigationResult {
    int activeTab = 0;
    bool settingsClicked = false;
};

struct ProjectManagerToolbarActionDesc {
    const char* stableId = nullptr;
    std::string_view label{};
    ui_theme::EditorIconRole iconRole = ui_theme::EditorIconRole::DuctLogo;
    float width = 0.0F;
    ProjectManagerButtonIconTone iconTone = ProjectManagerButtonIconTone::Inherit;
    bool enabled = true;
};

struct ProjectManagerProjectToolbarDesc {
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    std::span<const ProjectManagerToolbarActionDesc> actions{};
    ui::ProjectManagerResponsiveClass responsiveClass = ui::ProjectManagerResponsiveClass::Wide;
    float outerMargin = 0.0F;
    char* searchBuffer = nullptr;
    std::size_t searchBufferSize = 0;
    int sortPreset = 0;
    std::span<const char* const> sortItems{};
};

struct ProjectManagerProjectToolbarResult {
    bool firstActionClicked = false;
    bool importProjectClicked = false;
    bool scanFolderClicked = false;
    int sortPreset = 0;
};

struct ProjectManagerTemplateToolbarDesc {
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    ui::ProjectManagerResponsiveClass responsiveClass = ui::ProjectManagerResponsiveClass::Wide;
    char* searchBuffer = nullptr;
    std::size_t searchBufferSize = 0;
    int filter = 0;
};

struct ProjectManagerTemplateToolbarResult {
    int filter = 0;
};

struct ProjectManagerStatusBarDesc {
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
    bool updateActionEnabled = true;
};

struct ProjectManagerStatusBarResult {
    bool updateClicked = false;
};

struct ProjectManagerProjectDetailDesc {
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
    bool openProjectEnabled = true;
    bool openProjectFolderEnabled = true;
    bool duplicateProjectEnabled = true;
    bool saveTemplateEnabled = true;
    bool renameProjectEnabled = true;
    bool removeProjectEnabled = true;
};

struct ProjectManagerProjectDetailResult {
    bool closeDrawer = false;
    bool openProjectClicked = false;
    bool openProjectFolderClicked = false;
    bool duplicateProjectClicked = false;
    bool saveTemplateClicked = false;
    bool renameProjectClicked = false;
    bool removeProjectClicked = false;
};

struct ProjectManagerTemplateDetailDesc {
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
    bool createProjectEnabled = true;
    bool openTemplateFolderEnabled = true;
    bool deleteTemplateEnabled = true;
};

struct ProjectManagerTemplateDetailResult {
    bool closeDrawer = false;
    bool createProjectClicked = false;
    bool openTemplateFolderClicked = false;
    bool deleteTemplateClicked = false;
};

struct ProjectManagerPathFieldResult {
    bool browseClicked = false;
};

[[nodiscard]] auto ProjectManagerBadgeWidth(const ProjectManagerCanvasContext& context,
                                            std::string_view label) noexcept -> float;

void DrawProjectManagerPanelFrame(const ProjectManagerCanvasContext& context, dgui::DguiVec2 min,
                                  dgui::DguiVec2 max, bool border = true) noexcept;

void DrawProjectManagerCenteredMessage(const ProjectManagerCanvasContext& context,
                                       std::string_view label, dgui::DguiVec2 min,
                                       dgui::DguiVec2 max) noexcept;

void DrawProjectManagerBadge(const ProjectManagerCanvasContext& context, std::string_view label,
                             ProjectManagerTagTone tone, dgui::DguiVec2 min) noexcept;

[[nodiscard]] auto DrawProjectManagerButton(const ProjectManagerCanvasContext& context,
                                            const ProjectManagerButtonDesc& desc) -> Result<bool>;

[[nodiscard]] auto DrawProjectManagerTextButton(const ProjectManagerCanvasContext& context,
                                                const ProjectManagerTextButtonDesc& desc)
    -> Result<bool>;

[[nodiscard]] auto DrawProjectManagerFilterButton(const ProjectManagerCanvasContext& context,
                                                  const ProjectManagerFilterButtonDesc& desc)
    -> Result<bool>;

[[nodiscard]] auto DrawProjectManagerProjectRow(const ProjectManagerCanvasContext& context,
                                                const ProjectManagerProjectRowDesc& desc)
    -> Result<ProjectManagerProjectRowResult>;

[[nodiscard]] auto DrawProjectManagerTemplateCard(const ProjectManagerCanvasContext& context,
                                                  const ProjectManagerTemplateCardDesc& desc)
    -> Result<ProjectManagerTemplateCardResult>;

[[nodiscard]] auto DrawProjectManagerModalHeader(const ProjectManagerCanvasContext& context,
                                                 const ProjectManagerModalHeaderDesc& desc)
    -> Result<ProjectManagerModalHeaderResult>;

void DrawProjectManagerModalFooter(const ProjectManagerCanvasContext& context,
                                   dgui::DguiVec2 footerMin, dgui::DguiVec2 max) noexcept;

[[nodiscard]] auto DrawProjectManagerNavigation(const ProjectManagerCanvasContext& context,
                                                const ProjectManagerNavigationDesc& desc)
    -> Result<ProjectManagerNavigationResult>;

[[nodiscard]] auto DrawProjectManagerProjectToolbar(const ProjectManagerCanvasContext& context,
                                                    const ProjectManagerProjectToolbarDesc& desc)
    -> Result<ProjectManagerProjectToolbarResult>;

[[nodiscard]] auto DrawProjectManagerTemplateToolbar(const ProjectManagerCanvasContext& context,
                                                     const ProjectManagerTemplateToolbarDesc& desc)
    -> Result<ProjectManagerTemplateToolbarResult>;

[[nodiscard]] auto DrawProjectManagerStatusBar(const ProjectManagerCanvasContext& context,
                                               const ProjectManagerStatusBarDesc& desc)
    -> Result<ProjectManagerStatusBarResult>;

[[nodiscard]] auto DrawProjectManagerProjectDetail(const ProjectManagerCanvasContext& context,
                                                   const ProjectManagerProjectDetailDesc& desc)
    -> Result<ProjectManagerProjectDetailResult>;

[[nodiscard]] auto DrawProjectManagerTemplateDetail(const ProjectManagerCanvasContext& context,
                                                    const ProjectManagerTemplateDetailDesc& desc)
    -> Result<ProjectManagerTemplateDetailResult>;

[[nodiscard]] auto DrawProjectManagerSearchField(const ProjectManagerCanvasContext& context,
                                                 const char* stableId, const char* hint,
                                                 char* buffer, std::size_t bufferSize,
                                                 dgui::DguiVec2 min, dgui::DguiVec2 max)
    -> Result<void>;

[[nodiscard]] auto DrawProjectManagerSelect(const ProjectManagerCanvasContext& context,
                                            const char* stableId,
                                            std::span<const char* const> items, int& selectedIndex,
                                            dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void>;

[[nodiscard]] auto DrawProjectManagerPathField(const ProjectManagerCanvasContext& context,
                                               const char* stableId, char* buffer,
                                               std::size_t bufferSize, dgui::DguiVec2 min,
                                               dgui::DguiVec2 max)
    -> Result<ProjectManagerPathFieldResult>;

[[nodiscard]] auto DrawProjectManagerTextField(const ProjectManagerCanvasContext& context,
                                               const char* stableId, char* buffer,
                                               std::size_t bufferSize, dgui::DguiVec2 min,
                                               dgui::DguiVec2 max) -> Result<void>;

[[nodiscard]] auto DrawProjectManagerMultilineField(const ProjectManagerCanvasContext& context,
                                                    const char* stableId, char* buffer,
                                                    std::size_t bufferSize, dgui::DguiVec2 min,
                                                    dgui::DguiVec2 max) -> Result<void>;

[[nodiscard]] auto DrawProjectManagerCheckboxRow(const ProjectManagerCanvasContext& context,
                                                 const char* stableId, std::string_view label,
                                                 bool& value, bool required, dgui::DguiVec2 min,
                                                 dgui::DguiVec2 max) -> Result<void>;

[[nodiscard]] auto DrawProjectManagerToggle(const ProjectManagerCanvasContext& context,
                                            const char* stableId, bool& value, dgui::DguiVec2 min,
                                            dgui::DguiVec2 max) -> Result<void>;

void DrawProjectManagerSectionHeader(const ProjectManagerCanvasContext& context,
                                     std::string_view label, dgui::DguiVec2 min,
                                     float width) noexcept;

void DrawProjectManagerRowLabel(const ProjectManagerCanvasContext& context, std::string_view label,
                                dgui::DguiVec2 min, dgui::DguiVec2 max, float controlLeft) noexcept;

} // namespace duct::editor
