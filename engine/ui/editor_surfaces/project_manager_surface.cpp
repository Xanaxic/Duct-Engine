#include "engine/ui/editor_surfaces/project_manager_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_virtual_list.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_surfaces/project_manager_responsive.h"
#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_feedback.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_project_widgets.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <algorithm>
#include <limits>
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

[[nodiscard]] auto DrawProjectList(const dgui::DguiContext& context,
                                   const ProjectManagerSurfaceViewModel& model,
                                   ProjectManagerSurfaceResult& result) -> Result<void> {
    if (model.rows.empty()) {
        auto empty = editor_widgets::DuctEmptyState(
            context, editor_widgets::DuctEmptyStateDesc{
                         .id = dgui::DguiId{.value = "pm.empty_projects"},
                         .title = "No recent projects",
                         .detail = "Use New Project, Import, or Open to get started."});
        if (empty.IsErr())
            return Result<void>::Err(empty.GetError(), std::string(empty.GetMessage()));
        return Result<void>::Ok();
    }

    if (model.filteredRowIndices.empty()) {
        return dgui::TextDisabled(context, "No projects match your search.");
    }
    if (model.filteredRowIndices.size() >
        static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManagerSurface filtered project count exceeds DGUI limit");
    }

    const auto drawRow = [&](const ProjectManagerRowView& row) -> Result<void> {
        auto drawn = editor_widgets::DuctProjectRow(
            context, editor_widgets::DuctProjectRowDesc{
                         .id = dgui::DguiId{.value = row.stableId},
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
                .rowDoubleClicked = drawn.Unwrap().doublePressed},
            result);
        if (actions.IsErr())
            return actions;
        return Result<void>::Ok();
    };

    dgui::DguiVirtualList list;
    auto begun = list.Begin(dgui::DguiVirtualListDesc{
        .itemCount = static_cast<int>(model.filteredRowIndices.size()),
        .itemHeight = context.Style().metrics.rowHeight * 1.35F,
    });
    if (begun.IsErr()) {
        return Result<void>::Err(begun.GetError(), std::string(begun.GetMessage()));
    }

    while (true) {
        auto stepped = list.Step();
        if (stepped.IsErr()) {
            (void)list.End();
            return Result<void>::Err(stepped.GetError(), std::string(stepped.GetMessage()));
        }
        const dgui::DguiVirtualListStep step = stepped.Unwrap();
        if (!step.visible) {
            break;
        }
        for (int visibleIndex = step.range.start; visibleIndex < step.range.end; ++visibleIndex) {
            const auto rowIndex = model.filteredRowIndices[static_cast<std::size_t>(visibleIndex)];
            auto drawn = drawRow(model.rows[rowIndex]);
            if (drawn.IsErr()) {
                (void)list.End();
                return drawn;
            }
        }
    }

    auto ended = list.End();
    if (ended.IsErr()) {
        return Result<void>::Err(ended.GetError(), std::string(ended.GetMessage()));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawActionColumn(const dgui::DguiContext& context,
                                    const ProjectManagerSurfaceViewModel& model,
                                    ProjectManagerSurfaceResult& result) -> Result<void> {
    const auto emit = [&](const char* id, const char* label,
                          editor_widgets::DuctButtonVariant variant, bool disabled,
                          bool& clicked) -> Result<void> {
        auto button = editor_widgets::DuctTextButton(
            context, editor_widgets::DuctButtonDesc{
                         .id = dgui::DguiId{.value = id},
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
    if (auto r = emit("pm.action.new", "New Project", editor_widgets::DuctButtonVariant::Primary,
                      false, newClicked);
        r.IsErr())
        return r;
    if (auto r = emit("pm.action.import", "Import", editor_widgets::DuctButtonVariant::Secondary,
                      false, importClicked);
        r.IsErr())
        return r;
    if (auto r = emit("pm.action.scan", "Scan", editor_widgets::DuctButtonVariant::Secondary, false,
                      scanClicked);
        r.IsErr())
        return r;
    if (auto r = emit("pm.action.open_path", "Open Path",
                      editor_widgets::DuctButtonVariant::Secondary, false, openPathClicked);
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
    if (auto r = emit("pm.action.edit", "Edit", editor_widgets::DuctButtonVariant::Primary,
                      !canOpen, editClicked);
        r.IsErr())
        return r;
    if (auto r = emit("pm.action.reveal", "Reveal", editor_widgets::DuctButtonVariant::Secondary,
                      !hasSelection, revealClicked);
        r.IsErr())
        return r;
    if (auto r = emit("pm.action.refresh", "Refresh", editor_widgets::DuctButtonVariant::Secondary,
                      !hasSelection, refreshClicked);
        r.IsErr())
        return r;
    if (auto r =
            emit("pm.action.favorite", selected != nullptr && selected->favorite ? "Unpin" : "Pin",
                 editor_widgets::DuctButtonVariant::Secondary, !hasSelection, favoriteClicked);
        r.IsErr())
        return r;
    if (auto r = emit("pm.action.remove", "Remove", editor_widgets::DuctButtonVariant::Danger,
                      !hasSelection, removeClicked);
        r.IsErr())
        return r;
    if (model.indexRepairAvailable) {
        auto reset = emit("pm.action.reset_index", "Reset Index",
                          editor_widgets::DuctButtonVariant::Danger, false, resetClicked);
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
    const char* id = nullptr;
    const char* label = nullptr;
    char* buffer = nullptr;
    std::size_t bufferSize = 0;
    const char* placeholder = nullptr;
    float width = 0.0F;
};

[[nodiscard]] auto DrawDialogTextField(const dgui::DguiContext& context,
                                       const DialogTextFieldDesc& desc) -> Result<void> {
    auto label = dgui::TextLabel(context, SafeText(desc.label));
    if (label.IsErr()) {
        return Result<void>::Err(label.GetError(), std::string(label.GetMessage()));
    }
    auto input = dgui::SearchBox(context, dgui::DguiSearchBoxDesc{
                                              .id = dgui::DguiId{.value = SafeText(desc.id)},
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
    const char* stableId = nullptr;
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
            .stableId = "duct.project_manager.dialog.new_project",
            .title = "New Project",
            .detail = "Choose a project name and parent folder.",
            .primaryLabel = "Create Project",
            .firstField = DialogTextFieldDesc{.id = "pm.dialog.new.name",
                                              .label = "Project name",
                                              .buffer = dialog.projectNameBuffer,
                                              .bufferSize = dialog.projectNameBufferSize,
                                              .placeholder = "Project name",
                                              .width = width},
            .secondField = DialogTextFieldDesc{.id = "pm.dialog.new.parent_folder",
                                               .label = "Parent folder",
                                               .buffer = dialog.parentFolderBuffer,
                                               .bufferSize = dialog.parentFolderBufferSize,
                                               .placeholder = "Parent folder",
                                               .width = width},
            .hasSecondField = true,
        });
    case ProjectManagerDialogKind::ImportProject:
        return Result<DialogContentDesc>::Ok(DialogContentDesc{
            .stableId = "duct.project_manager.dialog.import_project",
            .title = "Import Project",
            .detail = "Select an existing Duct project to add to recent projects.",
            .primaryLabel = "Import Project",
            .firstField = DialogTextFieldDesc{.id = "pm.dialog.import.file",
                                              .label = "Project file",
                                              .buffer = dialog.importProjectPathBuffer,
                                              .bufferSize = dialog.importProjectPathBufferSize,
                                              .placeholder = "Project file",
                                              .width = width},
        });
    case ProjectManagerDialogKind::ScanFolder:
        return Result<DialogContentDesc>::Ok(DialogContentDesc{
            .stableId = "duct.project_manager.dialog.scan_folder",
            .title = "Scan Folder",
            .detail = "Find Duct projects under a folder.",
            .primaryLabel = "Scan Folder",
            .firstField = DialogTextFieldDesc{.id = "pm.dialog.scan.folder",
                                              .label = "Folder",
                                              .buffer = dialog.scanFolderPathBuffer,
                                              .bufferSize = dialog.scanFolderPathBufferSize,
                                              .placeholder = "Folder",
                                              .width = width},
        });
    case ProjectManagerDialogKind::OpenProjectPath:
        return Result<DialogContentDesc>::Ok(DialogContentDesc{
            .stableId = "duct.project_manager.dialog.open_project_path",
            .title = "Open Project",
            .detail = "Open a project by path.",
            .primaryLabel = "Open Project",
            .firstField = DialogTextFieldDesc{.id = "pm.dialog.open.file",
                                              .label = "Project file",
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

[[nodiscard]] auto DrawDialogButton(const dgui::DguiContext& context, const char* id,
                                    const char* label, editor_widgets::DuctButtonVariant variant)
    -> Result<bool> {
    auto button = editor_widgets::DuctTextButton(context, editor_widgets::DuctButtonDesc{
                                                              .id = dgui::DguiId{.value = id},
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

    auto opened = dgui::OpenPopup(context, SafeText(desc.stableId));
    if (opened.IsErr()) {
        return Result<void>::Err(opened.GetError(), std::string(opened.GetMessage()));
    }
    auto modalResult = dgui::DguiPopupScope::BeginModal(
        context, dgui::DguiPopupDesc{.stableId = SafeText(desc.stableId),
                                     .title = SafeText(desc.title),
                                     .initialSize = dgui::DguiVec2{dialogWidth, 300.0F},
                                     .noCollapse = true,
                                     .autoResize = true,
                                     .closeOnEscape = true,
                                     .activateDefaultActionOnEnter = true});
    if (modalResult.IsErr()) {
        return Result<void>::Err(modalResult.GetError(), std::string(modalResult.GetMessage()));
    }
    auto modal = std::move(modalResult).Unwrap();
    if (!modal.IsVisible()) {
        return Result<void>::Ok();
    }
    const dgui::DguiPopupInteraction interaction = modal.Interaction();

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
    if (dialog.errorMessage != nullptr && dialog.errorMessage[0] != '\0') {
        auto error = editor_widgets::DuctFeedbackBanner(
            context, editor_widgets::DuctFeedbackBannerDesc{
                         .id = dgui::DguiId{.value = "pm.dialog.operation_error"},
                         .kind = editor_widgets::DuctFeedbackKind::Error,
                         .message = dialog.errorMessage,
                         .width = dialogWidth,
                     });
        if (error.IsErr()) {
            return Result<void>::Err(error.GetError(), std::string(error.GetMessage()));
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
    auto browse = DrawDialogButton(context, "pm.dialog.browse", "Browse",
                                   editor_widgets::DuctButtonVariant::Secondary);
    if (browse.IsErr()) {
        return Result<void>::Err(browse.GetError(), std::string(browse.GetMessage()));
    }
    browseClicked = browse.Unwrap();

    bool confirmClicked = false;
    auto confirm = DrawDialogButton(context, "pm.dialog.confirm", SafeText(desc.primaryLabel),
                                    editor_widgets::DuctButtonVariant::Primary);
    if (confirm.IsErr()) {
        return Result<void>::Err(confirm.GetError(), std::string(confirm.GetMessage()));
    }
    confirmClicked = confirm.Unwrap() || interaction.enterPressed;
    auto focus = dgui::SetItemDefaultFocus(context);
    if (focus.IsErr()) {
        return Result<void>::Err(focus.GetError(), std::string(focus.GetMessage()));
    }

    bool cancelClicked = false;
    auto cancel = DrawDialogButton(context, "pm.dialog.cancel", "Cancel",
                                   editor_widgets::DuctButtonVariant::Secondary);
    if (cancel.IsErr()) {
        return Result<void>::Err(cancel.GetError(), std::string(cancel.GetMessage()));
    }
    cancelClicked = cancel.Unwrap() || interaction.escapePressed;

    detail::AppendModalActions(dialog.kind,
                               detail::ProjectManagerModalInput{
                                   .browseClicked = browseClicked,
                                   .confirmClicked = confirmClicked,
                                   .cancelClicked = cancelClicked,
                               },
                               result);
    auto ended = modal.End();
    if (ended.IsErr()) {
        return Result<void>::Err(ended.GetError(), std::string(ended.GetMessage()));
    }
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
        editor_widgets::DuctPanelHeaderDesc{.id = dgui::DguiId{.value = "pm.header"},
                                            .title = SafeText(model.title),
                                            .subtitle = SafeText(model.subtitle),
                                            .hasLeadingIcon = true,
                                            .leadingIconRole = ui_theme::EditorIconRole::DuctLogo,
                                            .width = contentWidth});
    if (header.IsErr())
        return Result<ProjectManagerSurfaceResult>::Err(header.GetError(),
                                                        std::string(header.GetMessage()));
    for (std::size_t bannerIndex = 0; bannerIndex < model.banners.size(); ++bannerIndex) {
        const auto& banner = model.banners[bannerIndex];
        const std::string bannerId = "pm.banner." + std::to_string(bannerIndex);
        auto drawn = editor_widgets::DuctFeedbackBanner(
            context, editor_widgets::DuctFeedbackBannerDesc{.id = dgui::DguiId{.value = bannerId},
                                                            .kind = ToFeedbackKind(banner.kind),
                                                            .message = SafeText(banner.message),
                                                            .width = contentWidth});
        if (drawn.IsErr())
            return Result<ProjectManagerSurfaceResult>::Err(drawn.GetError(),
                                                            std::string(drawn.GetMessage()));
    }
    auto search =
        dgui::SearchBox(context, dgui::DguiSearchBoxDesc{.id = dgui::DguiId{.value = "pm.search"},
                                                         .label = "Search projects",
                                                         .buffer = model.searchBuffer,
                                                         .bufferSize = model.searchBufferSize,
                                                         .placeholder = "Search projects",
                                                         .width = contentWidth});
    if (search.IsErr())
        return Result<ProjectManagerSurfaceResult>::Err(search.GetError(),
                                                        std::string(search.GetMessage()));
    detail::AppendSearchChangedAction(search.Unwrap().interaction.edited, model.searchBuffer,
                                      model.searchBufferSize, result);
    if (auto separator = dgui::Separator(context); separator.IsErr())
        return Result<ProjectManagerSurfaceResult>::Err(separator.GetError(),
                                                        std::string(separator.GetMessage()));
    if (auto rows = DrawProjectList(context, model, result); rows.IsErr())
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
