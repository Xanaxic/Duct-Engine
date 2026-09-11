#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/project_manager_responsive.h"
#include "engine/ui/editor_surfaces/project_manager_surface_model.h"
#include "engine/ui/editor_surfaces/project_manager_surface_runtime.h"
#include "engine/ui/editor_surfaces/project_manager_surface_style.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace duct::editor::project_manager {

enum class ButtonContentLayout : std::uint8_t {
    Centered,
    ActionColumns,
};

enum class ButtonIconTone : std::uint8_t {
    Inherit,
    Accent,
};

struct CanvasContext {
    const dgui::Context* dgui = nullptr;
    dgui::Canvas& canvas;
    SurfaceColors colors{};
    SurfaceFonts fonts{};
    ui_runtime::LayoutScale uiScale;
};

struct ActionButtonDesc {
    const char* stableId = nullptr;
    std::string_view label{};
    ui_theme::EditorIconRole iconRole = ui_theme::EditorIconRole::DuctLogo;
    dgui::Vec2 min{};
    dgui::Vec2 max{};
    editor_widgets::ActionSemantics semantics{};
    ButtonContentLayout contentLayout = ButtonContentLayout::Centered;
    ButtonIconTone iconTone = ButtonIconTone::Inherit;
    bool drawIcon = true;
    bool enabled = true;
};

struct TextActionDesc {
    const char* stableId = nullptr;
    std::string_view label{};
    dgui::Vec2 min{};
    dgui::Vec2 max{};
    editor_widgets::ActionSemantics semantics{};
    bool enabled = true;
};

struct FilterActionDesc {
    const char* stableId = nullptr;
    std::string_view label{};
    bool selected = false;
    dgui::Vec2 min{};
    dgui::Vec2 max{};
    editor_widgets::ActionSemantics semantics{.role = editor_widgets::ActionRole::Utility};
};

struct TagDesc {
    std::string_view label{};
    TagTone tone = TagTone::Neutral;
};

struct ProjectRowDesc {
    const char* stableId = nullptr;
    std::string_view name{};
    std::string_view path{};
    std::string_view meta{};
    std::string_view status{};
    TagTone statusTone = TagTone::Neutral;
    std::span<const TagDesc> tags{};
    dgui::Vec2 min{};
    dgui::Vec2 max{};
    ResponsiveClass responsiveClass = ResponsiveClass::Wide;
    float thumbnailSize = 0.0F;
    bool favorite = false;
    bool missingPath = false;
    bool selected = false;
    bool showLowPriorityMeta = true;
};

struct ProjectRowResult {
    bool clicked = false;
};

struct TemplateCardDesc {
    const char* stableId = nullptr;
    std::string_view name{};
    std::string_view descriptionLine1{};
    std::string_view descriptionLine2{};
    std::span<const TagDesc> tags{};
    dgui::Vec2 min{};
    dgui::Vec2 max{};
    float previewHeight = 0.0F;
    bool selected = false;
};

struct TemplateCardResult {
    bool clicked = false;
};

struct NavigationTabDesc {
    const char* stableId = nullptr;
    std::string_view label{};
    float width = 0.0F;
    int index = 0;
};

struct NavigationDesc {
    dgui::Vec2 min{};
    dgui::Vec2 max{};
    std::span<const NavigationTabDesc> tabs{};
    float outerMargin = 0.0F;
    int activeTab = 0;
};

struct NavigationResult {
    int activeTab = 0;
    bool settingsClicked = false;
};

struct ToolbarActionDesc {
    const char* stableId = nullptr;
    std::string_view label{};
    ui_theme::EditorIconRole iconRole = ui_theme::EditorIconRole::DuctLogo;
    float width = 0.0F;
    editor_widgets::ActionSemantics semantics{.role = editor_widgets::ActionRole::Utility};
    ButtonIconTone iconTone = ButtonIconTone::Inherit;
    bool enabled = true;
};

struct ProjectToolbarDesc {
    dgui::Vec2 min{};
    dgui::Vec2 max{};
    std::span<const ToolbarActionDesc> actions{};
    ResponsiveClass responsiveClass = ResponsiveClass::Wide;
    float outerMargin = 0.0F;
    char* searchBuffer = nullptr;
    std::size_t searchBufferSize = 0;
    int sortPreset = 0;
    std::span<const char* const> sortItems{};
};

struct ProjectToolbarResult {
    bool firstActionClicked = false;
    bool importProjectClicked = false;
    bool scanFolderClicked = false;
    int sortPreset = 0;
};

struct TemplateToolbarDesc {
    dgui::Vec2 min{};
    dgui::Vec2 max{};
    ResponsiveClass responsiveClass = ResponsiveClass::Wide;
    char* searchBuffer = nullptr;
    std::size_t searchBufferSize = 0;
    int filter = 0;
};

struct TemplateToolbarResult {
    int filter = 0;
};

struct StatusBarDesc {
    dgui::Vec2 min{};
    dgui::Vec2 max{};
    ResponsiveClass responsiveClass = ResponsiveClass::Wide;
    float outerMargin = 0.0F;
    int activeTab = 0;
    std::string_view engineText{};
    std::string_view projectCountText{};
    std::string_view lastScanText{};
    std::string_view updateActionLabel{};
    std::string_view templateCountText{};
    bool updateActionEnabled = true;
};

struct StatusBarResult {
    bool updateClicked = false;
};

struct ProjectDetailDesc {
    std::string_view name{};
    std::string_view path{};
    std::string_view engineVersion{};
    std::string_view created{};
    std::string_view lastEdited{};
    std::string_view projectType{};
    dgui::Vec2 min{};
    dgui::Vec2 max{};
    dgui::Vec2 drawerMaskMin{};
    dgui::Vec2 drawerMaskMax{};
    bool drawer = false;
    bool openProjectEnabled = true;
    bool openProjectFolderEnabled = true;
    bool duplicateProjectEnabled = true;
    bool saveTemplateEnabled = true;
    bool renameProjectEnabled = true;
    bool removeProjectEnabled = true;
};

struct ProjectDetailResult {
    bool closeDrawer = false;
    bool openProjectClicked = false;
    bool openProjectFolderClicked = false;
    bool duplicateProjectClicked = false;
    bool saveTemplateClicked = false;
    bool renameProjectClicked = false;
    bool removeProjectClicked = false;
};

struct TemplateDetailDesc {
    std::string_view name{};
    std::string_view category{};
    std::string_view descriptionLine1{};
    std::string_view descriptionLine2{};
    std::string_view engineVersion{};
    std::span<const std::string_view> includes{};
    dgui::Vec2 min{};
    dgui::Vec2 max{};
    dgui::Vec2 drawerMaskMin{};
    dgui::Vec2 drawerMaskMax{};
    bool hasTemplate = false;
    bool customTemplate = false;
    bool drawer = false;
    bool createProjectEnabled = true;
    bool openTemplateFolderEnabled = true;
    bool deleteTemplateEnabled = true;
};

struct TemplateDetailResult {
    bool closeDrawer = false;
    bool createProjectClicked = false;
    bool openTemplateFolderClicked = false;
    bool deleteTemplateClicked = false;
};

struct PathFieldResult {
    bool browseClicked = false;
};

[[nodiscard]] auto BadgeWidth(const CanvasContext& context, std::string_view label) noexcept
    -> float;

[[nodiscard]] auto DrawPanelFrame(const CanvasContext& context, dgui::Vec2 min, dgui::Vec2 max,
                                  bool border = true) -> Result<void>;

[[nodiscard]] auto DrawCenteredMessage(const CanvasContext& context, std::string_view label,
                                       dgui::Vec2 min, dgui::Vec2 max) -> Result<void>;

[[nodiscard]] auto DrawBadge(const CanvasContext& context, std::string_view label, TagTone tone,
                             dgui::Vec2 min) -> Result<void>;

[[nodiscard]] auto DrawActionButton(const CanvasContext& context, const ActionButtonDesc& desc)
    -> Result<bool>;

[[nodiscard]] auto DrawTextAction(const CanvasContext& context, const TextActionDesc& desc)
    -> Result<bool>;

[[nodiscard]] auto DrawFilterAction(const CanvasContext& context, const FilterActionDesc& desc)
    -> Result<bool>;

[[nodiscard]] auto DrawProjectRow(const CanvasContext& context, const ProjectRowDesc& desc)
    -> Result<ProjectRowResult>;

[[nodiscard]] auto DrawTemplateCard(const CanvasContext& context, const TemplateCardDesc& desc)
    -> Result<TemplateCardResult>;

[[nodiscard]] auto DrawNavigation(const CanvasContext& context, const NavigationDesc& desc)
    -> Result<NavigationResult>;

[[nodiscard]] auto DrawProjectToolbar(const CanvasContext& context, const ProjectToolbarDesc& desc)
    -> Result<ProjectToolbarResult>;

[[nodiscard]] auto DrawTemplateToolbar(const CanvasContext& context,
                                       const TemplateToolbarDesc& desc)
    -> Result<TemplateToolbarResult>;

[[nodiscard]] auto DrawStatusBar(const CanvasContext& context, const StatusBarDesc& desc)
    -> Result<StatusBarResult>;

[[nodiscard]] auto DrawProjectDetail(const CanvasContext& context, const ProjectDetailDesc& desc)
    -> Result<ProjectDetailResult>;

[[nodiscard]] auto DrawTemplateDetail(const CanvasContext& context, const TemplateDetailDesc& desc)
    -> Result<TemplateDetailResult>;

[[nodiscard]] auto DrawSearchField(const CanvasContext& context, const char* stableId,
                                   const char* hint, char* buffer, std::size_t bufferSize,
                                   dgui::Vec2 min, dgui::Vec2 max) -> Result<void>;

[[nodiscard]] auto DrawSelect(const CanvasContext& context, const char* stableId,
                              std::span<const char* const> items, int& selectedIndex,
                              dgui::Vec2 min, dgui::Vec2 max) -> Result<void>;

[[nodiscard]] auto DrawPathField(const CanvasContext& context, const char* stableId,
                                 std::string& value, dgui::Vec2 min, dgui::Vec2 max)
    -> Result<PathFieldResult>;

[[nodiscard]] auto DrawTextField(const CanvasContext& context, const char* stableId, char* buffer,
                                 std::size_t bufferSize, dgui::Vec2 min, dgui::Vec2 max)
    -> Result<void>;

[[nodiscard]] auto DrawMultilineField(const CanvasContext& context, const char* stableId,
                                      char* buffer, std::size_t bufferSize, dgui::Vec2 min,
                                      dgui::Vec2 max) -> Result<void>;

[[nodiscard]] auto DrawCheckboxRow(const CanvasContext& context, const char* stableId,
                                   std::string_view label, bool& value, bool required,
                                   dgui::Vec2 min, dgui::Vec2 max) -> Result<void>;

[[nodiscard]] auto DrawToggle(const CanvasContext& context, const char* stableId, bool& value,
                              dgui::Vec2 min, dgui::Vec2 max) -> Result<void>;

[[nodiscard]] auto DrawSectionHeader(const CanvasContext& context, std::string_view label,
                                     dgui::Vec2 min, float width) -> Result<void>;

[[nodiscard]] auto DrawRowLabel(const CanvasContext& context, std::string_view label,
                                dgui::Vec2 min, dgui::Vec2 max, float controlLeft) -> Result<void>;

} // namespace duct::editor::project_manager
