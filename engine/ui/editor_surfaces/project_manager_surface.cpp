#include "engine/ui/editor_surfaces/project_manager_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_surfaces/project_manager_responsive.h"
#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_feedback.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_project_widgets.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace duct::editor::ui {

namespace {

[[nodiscard]] auto ToRowState(ProjectManagerRowState state) noexcept
    -> editor_widgets::DuctProjectRowState {
    switch (state) {
    case ProjectManagerRowState::Missing:
        return editor_widgets::DuctProjectRowState::Missing;
    case ProjectManagerRowState::Corrupt:
        return editor_widgets::DuctProjectRowState::Corrupt;
    case ProjectManagerRowState::Valid:
        break;
    }
    return editor_widgets::DuctProjectRowState::Valid;
}

[[nodiscard]] auto ToFeedbackKind(ProjectManagerBannerKind kind) noexcept
    -> editor_widgets::DuctFeedbackKind {
    switch (kind) {
    case ProjectManagerBannerKind::Warning:
        return editor_widgets::DuctFeedbackKind::Warning;
    case ProjectManagerBannerKind::Error:
        return editor_widgets::DuctFeedbackKind::Error;
    case ProjectManagerBannerKind::Info:
        break;
    }
    return editor_widgets::DuctFeedbackKind::Info;
}

[[nodiscard]] auto SafeText(const char* text) noexcept -> const char* {
    return text != nullptr ? text : "";
}

[[nodiscard]] auto ToLowerAscii(std::string_view value) -> std::string {
    std::string out{value};
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return out;
}

[[nodiscard]] auto MatchesSearch(const ProjectManagerRowView& row, std::string_view needleLower)
    -> bool {
    if (needleLower.empty())
        return true;
    return ToLowerAscii(SafeText(row.displayName)).find(needleLower) != std::string::npos ||
           ToLowerAscii(SafeText(row.path)).find(needleLower) != std::string::npos;
}

[[nodiscard]] auto DrawProjectList(const dgui::DguiContext& context,
                                   const ProjectManagerSurfaceViewModel& model,
                                   std::string_view searchNeedle,
                                   ProjectManagerSurfaceResult& result) -> Result<void> {
    if (model.rows.empty()) {
        auto empty = editor_widgets::DuctEmptyState(
            context, editor_widgets::DuctEmptyStateDesc{
                         .title = "No recent projects",
                         .detail = "Use New Project, Import, or Open to get started."});
        if (empty.IsErr())
            return Result<void>::Err(empty.GetError(), std::string(empty.GetMessage()));
        return Result<void>::Ok();
    }
    std::size_t matches = 0;
    for (const auto& row : model.rows) {
        if (!MatchesSearch(row, searchNeedle))
            continue;
        ++matches;
        auto drawn = editor_widgets::DuctProjectRow(
            context, editor_widgets::DuctProjectRowDesc{
                         .displayName = SafeText(row.displayName),
                         .path = SafeText(row.path),
                         .state = ToRowState(row.state),
                         .favorite = row.favorite,
                         .lastOpenedText = SafeText(row.lastOpenedText),
                         .selected = row.selected,
                         .favoriteActionId = editor_widgets::DuctWidgetActionId{1},
                     });
        if (drawn.IsErr())
            return Result<void>::Err(drawn.GetError(), std::string(drawn.GetMessage()));
        auto actions = detail::AppendProjectRowActions(
            row,
            detail::ProjectManagerRowInput{
                .rowClicked = drawn.Unwrap().clicked,
                .favoriteClicked = editor_widgets::IsValid(drawn.Unwrap().clickedActionId),
                .rowDoubleClicked = false},
            result);
        if (actions.IsErr())
            return actions;
    }
    if (matches == 0)
        return dgui::TextDisabled(context, "No projects match your search.");
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawActionColumn(const dgui::DguiContext& context,
                                    const ProjectManagerSurfaceViewModel& model,
                                    ProjectManagerSurfaceResult& result) -> Result<void> {
    const auto emit = [&](const char* label, editor_widgets::DuctButtonVariant variant,
                          bool disabled, bool& clicked) -> Result<void> {
        auto button = editor_widgets::DuctTextButton(
            context, editor_widgets::DuctButtonDesc{
                         .label = label,
                         .variant = variant,
                         .state = disabled ? editor_widgets::DuctButtonStateFlags::Disabled
                                           : editor_widgets::DuctButtonStateFlags::None,
                     });
        if (button.IsErr())
            return Result<void>::Err(button.GetError(), std::string(button.GetMessage()));
        clicked = !disabled && button.Unwrap().clicked;
        return Result<void>::Ok();
    };

    bool newClicked = false, importClicked = false, scanClicked = false, openPathClicked = false;
    bool editClicked = false, revealClicked = false, refreshClicked = false,
         favoriteClicked = false;
    bool removeClicked = false, resetClicked = false;
    if (auto r = emit("New Project", editor_widgets::DuctButtonVariant::Primary, false, newClicked);
        r.IsErr())
        return r;
    if (auto r = emit("Import", editor_widgets::DuctButtonVariant::Secondary, false, importClicked);
        r.IsErr())
        return r;
    if (auto r = emit("Scan", editor_widgets::DuctButtonVariant::Secondary, false, scanClicked);
        r.IsErr())
        return r;
    if (auto r =
            emit("Open Path", editor_widgets::DuctButtonVariant::Secondary, false, openPathClicked);
        r.IsErr())
        return r;

    const ProjectManagerRowView* selected = nullptr;
    for (const auto& row : model.rows)
        if (row.selected) {
            selected = &row;
            break;
        }
    const bool hasSelection = selected != nullptr;
    const bool canOpen = hasSelection && selected->state == ProjectManagerRowState::Valid;
    if (auto r = emit("Edit", editor_widgets::DuctButtonVariant::Primary, !canOpen, editClicked);
        r.IsErr())
        return r;
    if (auto r = emit("Reveal", editor_widgets::DuctButtonVariant::Secondary, !hasSelection,
                      revealClicked);
        r.IsErr())
        return r;
    if (auto r = emit("Refresh", editor_widgets::DuctButtonVariant::Secondary, !hasSelection,
                      refreshClicked);
        r.IsErr())
        return r;
    if (auto r = emit(selected != nullptr && selected->favorite ? "Unpin" : "Pin",
                      editor_widgets::DuctButtonVariant::Secondary, !hasSelection, favoriteClicked);
        r.IsErr())
        return r;
    if (auto r =
            emit("Remove", editor_widgets::DuctButtonVariant::Danger, !hasSelection, removeClicked);
        r.IsErr())
        return r;
    if (model.indexRepairAvailable) {
        auto reset =
            emit("Reset Index", editor_widgets::DuctButtonVariant::Danger, false, resetClicked);
        if (reset.IsErr())
            return reset;
    }

    return detail::AppendActionColumnActions(
        model,
        detail::ProjectManagerActionColumnInput{.newProjectClicked = newClicked,
                                                .importProjectClicked = importClicked,
                                                .scanFolderClicked = scanClicked,
                                                .openPathClicked = openPathClicked,
                                                .editSelectedClicked = editClicked,
                                                .revealSelectedClicked = revealClicked,
                                                .refreshSelectedClicked = refreshClicked,
                                                .toggleFavoriteClicked = favoriteClicked,
                                                .removeSelectedClicked = removeClicked,
                                                .resetIndexClicked = resetClicked},
        result);
}

struct DialogTextFieldDesc {
    const char* label = nullptr;
    char* buffer = nullptr;
    std::size_t bufferSize = 0;
    const char* placeholder = nullptr;
    float width = 0.0F;
};

[[nodiscard]] auto DrawDialogTextField(const dgui::DguiContext& context,
                                       const DialogTextFieldDesc& desc) -> Result<void> {
    auto label = dgui::TextUnformatted(context, SafeText(desc.label));
    if (label.IsErr()) {
        return Result<void>::Err(label.GetError(), std::string(label.GetMessage()));
    }
    auto input = dgui::SearchBox(context, dgui::DguiSearchBoxDesc{
                                              .label = SafeText(desc.label),
                                              .buffer = desc.buffer,
                                              .bufferSize = desc.bufferSize,
                                              .placeholder = SafeText(desc.placeholder),
                                              .width = desc.width,
                                          });
    if (input.IsErr()) {
        return Result<void>::Err(input.GetError(), std::string(input.GetMessage()));
    }
    return Result<void>::Ok();
}

struct DialogContentDesc {
    const char* title = nullptr;
    const char* detail = nullptr;
    const char* primaryLabel = nullptr;
    DialogTextFieldDesc firstField{};
    DialogTextFieldDesc secondField{};
    bool hasSecondField = false;
};

[[nodiscard]] auto DialogContentFor(ProjectManagerDialogView& dialog, float width)
    -> Result<DialogContentDesc> {
    switch (dialog.kind) {
    case ProjectManagerDialogKind::NewProject:
        return Result<DialogContentDesc>::Ok(DialogContentDesc{
            .title = "New Project",
            .detail = "Choose a project name and parent folder.",
            .primaryLabel = "Create Project",
            .firstField = DialogTextFieldDesc{.label = "Project name",
                                              .buffer = dialog.projectNameBuffer,
                                              .bufferSize = dialog.projectNameBufferSize,
                                              .placeholder = "Project name",
                                              .width = width},
            .secondField = DialogTextFieldDesc{.label = "Parent folder",
                                               .buffer = dialog.parentFolderBuffer,
                                               .bufferSize = dialog.parentFolderBufferSize,
                                               .placeholder = "Parent folder",
                                               .width = width},
            .hasSecondField = true,
        });
    case ProjectManagerDialogKind::ImportProject:
        return Result<DialogContentDesc>::Ok(DialogContentDesc{
            .title = "Import Project",
            .detail = "Select an existing Duct project to add to recent projects.",
            .primaryLabel = "Import Project",
            .firstField = DialogTextFieldDesc{.label = "Project file",
                                              .buffer = dialog.importProjectPathBuffer,
                                              .bufferSize = dialog.importProjectPathBufferSize,
                                              .placeholder = "Project file",
                                              .width = width},
        });
    case ProjectManagerDialogKind::ScanFolder:
        return Result<DialogContentDesc>::Ok(DialogContentDesc{
            .title = "Scan Folder",
            .detail = "Find Duct projects under a folder.",
            .primaryLabel = "Scan Folder",
            .firstField = DialogTextFieldDesc{.label = "Folder",
                                              .buffer = dialog.scanFolderPathBuffer,
                                              .bufferSize = dialog.scanFolderPathBufferSize,
                                              .placeholder = "Folder",
                                              .width = width},
        });
    case ProjectManagerDialogKind::OpenProjectPath:
        return Result<DialogContentDesc>::Ok(DialogContentDesc{
            .title = "Open Project",
            .detail = "Open a project by path.",
            .primaryLabel = "Open Project",
            .firstField = DialogTextFieldDesc{.label = "Project file",
                                              .buffer = dialog.openProjectPathBuffer,
                                              .bufferSize = dialog.openProjectPathBufferSize,
                                              .placeholder = "Project file",
                                              .width = width},
        });
    case ProjectManagerDialogKind::None:
        break;
    }
    return Result<DialogContentDesc>::Err(ErrorCode::InvalidData,
                                          "ProjectManagerSurface dialog kind is invalid");
}

[[nodiscard]] auto DrawDialogButton(const dgui::DguiContext& context, const char* label,
                                    editor_widgets::DuctButtonVariant variant) -> Result<bool> {
    auto button = editor_widgets::DuctTextButton(context, editor_widgets::DuctButtonDesc{
                                                              .label = label,
                                                              .variant = variant,
                                                          });
    if (button.IsErr()) {
        return Result<bool>::Err(button.GetError(), std::string(button.GetMessage()));
    }
    return Result<bool>::Ok(button.Unwrap().clicked);
}

[[nodiscard]] auto DrawProjectManagerDialog(const dgui::DguiContext& context,
                                            ProjectManagerDialogView& dialog, float width,
                                            ProjectManagerSurfaceResult& result) -> Result<void> {
    if (dialog.kind == ProjectManagerDialogKind::None) {
        return Result<void>::Ok();
    }

    const float dialogWidth = std::min(width, 560.0F);
    auto content = DialogContentFor(dialog, dialogWidth);
    if (content.IsErr()) {
        return Result<void>::Err(content.GetError(), std::string(content.GetMessage()));
    }
    const DialogContentDesc desc = content.Unwrap();

    auto heading = dgui::SeparatorText(context, SafeText(desc.title));
    if (heading.IsErr()) {
        return Result<void>::Err(heading.GetError(), std::string(heading.GetMessage()));
    }
    if (desc.detail != nullptr && desc.detail[0] != '\0') {
        auto detail = dgui::TextWrapped(context, desc.detail);
        if (detail.IsErr()) {
            return Result<void>::Err(detail.GetError(), std::string(detail.GetMessage()));
        }
    }
    auto first = DrawDialogTextField(context, desc.firstField);
    if (first.IsErr()) {
        return first;
    }
    if (desc.hasSecondField) {
        auto second = DrawDialogTextField(context, desc.secondField);
        if (second.IsErr()) {
            return second;
        }
    }

    bool browseClicked = false;
    auto browse = DrawDialogButton(context, "Browse", editor_widgets::DuctButtonVariant::Secondary);
    if (browse.IsErr()) {
        return Result<void>::Err(browse.GetError(), std::string(browse.GetMessage()));
    }
    browseClicked = browse.Unwrap();

    bool confirmClicked = false;
    auto confirm = DrawDialogButton(context, SafeText(desc.primaryLabel),
                                    editor_widgets::DuctButtonVariant::Primary);
    if (confirm.IsErr()) {
        return Result<void>::Err(confirm.GetError(), std::string(confirm.GetMessage()));
    }
    confirmClicked = confirm.Unwrap();

    bool cancelClicked = false;
    auto cancel = DrawDialogButton(context, "Cancel", editor_widgets::DuctButtonVariant::Secondary);
    if (cancel.IsErr()) {
        return Result<void>::Err(cancel.GetError(), std::string(cancel.GetMessage()));
    }
    cancelClicked = cancel.Unwrap();

    detail::AppendModalActions(dialog.kind,
                               detail::ProjectManagerModalInput{
                                   .browseClicked = browseClicked,
                                   .confirmClicked = confirmClicked,
                                   .cancelClicked = cancelClicked,
                               },
                               result);
    return Result<void>::Ok();
}

} // namespace

auto DrawProjectManagerSurface(const dgui::DguiContext& context,
                               ProjectManagerSurfaceViewModel& model)
    -> Result<ProjectManagerSurfaceResult> {
    auto validation = detail::ValidateProjectManagerSurfaceModel(model);
    if (validation.IsErr())
        return Result<ProjectManagerSurfaceResult>::Err(validation.GetError(),
                                                        std::string(validation.GetMessage()));
    auto content = dgui::ContentRegionAvailable(context);
    if (content.IsErr())
        return Result<ProjectManagerSurfaceResult>::Err(content.GetError(),
                                                        std::string(content.GetMessage()));
    const float contentWidth = std::max(1.0F, content.Unwrap().x);
    auto responsive = ResolveProjectManagerResponsiveLayout(contentWidth);
    if (responsive.IsErr())
        return Result<ProjectManagerSurfaceResult>::Err(responsive.GetError(),
                                                        std::string(responsive.GetMessage()));

    ProjectManagerSurfaceResult result;
    auto header = editor_widgets::DuctPanelHeader(
        context,
        editor_widgets::DuctPanelHeaderDesc{.title = SafeText(model.title),
                                            .subtitle = SafeText(model.subtitle),
                                            .hasLeadingIcon = true,
                                            .leadingIconRole = ui_theme::EditorIconRole::DuctLogo,
                                            .width = contentWidth});
    if (header.IsErr())
        return Result<ProjectManagerSurfaceResult>::Err(header.GetError(),
                                                        std::string(header.GetMessage()));
    for (const auto& banner : model.banners) {
        auto drawn = editor_widgets::DuctFeedbackBanner(
            context, editor_widgets::DuctFeedbackBannerDesc{.kind = ToFeedbackKind(banner.kind),
                                                            .message = SafeText(banner.message),
                                                            .width = contentWidth});
        if (drawn.IsErr())
            return Result<ProjectManagerSurfaceResult>::Err(drawn.GetError(),
                                                            std::string(drawn.GetMessage()));
    }
    auto search =
        dgui::SearchBox(context, dgui::DguiSearchBoxDesc{.label = "Search projects",
                                                         .buffer = model.searchBuffer,
                                                         .bufferSize = model.searchBufferSize,
                                                         .placeholder = "Search projects",
                                                         .width = contentWidth});
    if (search.IsErr())
        return Result<ProjectManagerSurfaceResult>::Err(search.GetError(),
                                                        std::string(search.GetMessage()));
    detail::AppendSearchChangedAction(search.Unwrap().changed, model.searchBuffer,
                                      model.searchBufferSize, result);
    if (auto separator = dgui::Separator(context); separator.IsErr())
        return Result<ProjectManagerSurfaceResult>::Err(separator.GetError(),
                                                        std::string(separator.GetMessage()));
    const std::string searchNeedle = ToLowerAscii(
        model.searchBuffer != nullptr ? model.searchBuffer : SafeText(model.searchText));
    if (auto rows = DrawProjectList(context, model, searchNeedle, result); rows.IsErr())
        return Result<ProjectManagerSurfaceResult>::Err(rows.GetError(),
                                                        std::string(rows.GetMessage()));
    if (auto actions = DrawActionColumn(context, model, result); actions.IsErr())
        return Result<ProjectManagerSurfaceResult>::Err(actions.GetError(),
                                                        std::string(actions.GetMessage()));

    if (auto dialog = DrawProjectManagerDialog(context, model.dialog, contentWidth, result);
        dialog.IsErr())
        return Result<ProjectManagerSurfaceResult>::Err(dialog.GetError(),
                                                        std::string(dialog.GetMessage()));
    return Result<ProjectManagerSurfaceResult>::Ok(std::move(result));
}

} // namespace duct::editor::ui
