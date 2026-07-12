#include "engine/ui/editor_surfaces/project_manager_surface.h"
#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"

#include <gtest/gtest.h>

#include <array>
#include <string_view>
#include <type_traits>

namespace {

using namespace duct::editor::ui;

[[nodiscard]] auto HasAction(const ProjectManagerSurfaceResult& result,
                             ProjectManagerActionKind kind, std::string_view stableId = {},
                             std::string_view text = {}) -> bool {
    for (const auto& action : result.actions) {
        if (action.kind == kind && action.stableId == stableId && action.text == text) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST(ProjectManagerSurface, PublicTextContractUsesBorrowedNulTerminatedPointers) {
    static_assert(std::is_same_v<decltype(ProjectManagerRowView{}.stableId), const char*>);
    static_assert(std::is_same_v<decltype(ProjectManagerRowView{}.displayName), const char*>);
    static_assert(std::is_same_v<decltype(ProjectManagerBannerView{}.message), const char*>);
    static_assert(
        std::is_same_v<decltype(ProjectManagerSurfaceViewModel{}.searchText), const char*>);
}

TEST(ProjectManagerSurface, ActionContractRecordsSearchText) {
    char search[] = "Duct Demo";
    ProjectManagerSurfaceResult result;
    detail::AppendSearchChangedAction(true, search, sizeof(search), result);

    ASSERT_EQ(result.actions.size(), 1U);
    EXPECT_TRUE(HasAction(result, ProjectManagerActionKind::SearchChanged, {}, "Duct Demo"));
}

TEST(ProjectManagerSurface, ValidSelectedRowProducesTypedActions) {
    const std::array<ProjectManagerRowView, 1> rows{{
        ProjectManagerRowView{
            .stableId = "project-a", .state = ProjectManagerRowState::Valid, .selected = true},
    }};
    const ProjectManagerSurfaceViewModel model{
        .rows = std::span<const ProjectManagerRowView>{rows},
    };
    ProjectManagerSurfaceResult result;

    ASSERT_TRUE(detail::AppendActionColumnActions(
                    model,
                    detail::ProjectManagerActionColumnInput{.editSelectedClicked = true,
                                                            .revealSelectedClicked = true,
                                                            .refreshSelectedClicked = true,
                                                            .toggleFavoriteClicked = true,
                                                            .removeSelectedClicked = true},
                    result)
                    .IsOk());
    EXPECT_TRUE(HasAction(result, ProjectManagerActionKind::EditSelected, "project-a"));
    EXPECT_TRUE(HasAction(result, ProjectManagerActionKind::RevealSelected, "project-a"));
    EXPECT_TRUE(HasAction(result, ProjectManagerActionKind::RefreshSelected, "project-a"));
    EXPECT_TRUE(HasAction(result, ProjectManagerActionKind::ToggleFavorite, "project-a"));
    EXPECT_TRUE(HasAction(result, ProjectManagerActionKind::RemoveSelected, "project-a"));
}

TEST(ProjectManagerSurface, InvalidRowsCannotOpen) {
    for (const auto state : {ProjectManagerRowState::Missing, ProjectManagerRowState::Corrupt}) {
        ProjectManagerSurfaceResult result;
        const ProjectManagerRowView row{.stableId = "project-a", .state = state};
        ASSERT_TRUE(detail::AppendProjectRowActions(
                        row, detail::ProjectManagerRowInput{.rowDoubleClicked = true}, result)
                        .IsOk());
        EXPECT_TRUE(result.actions.empty());
    }
}

TEST(ProjectManagerSurface, ModelRejectsDuplicateOrMissingIdentity) {
    const std::array<ProjectManagerRowView, 2> duplicateRows{{
        ProjectManagerRowView{.stableId = "project-a"},
        ProjectManagerRowView{.stableId = "project-a"},
    }};
    EXPECT_TRUE(detail::ValidateProjectManagerSurfaceModel(
                    ProjectManagerSurfaceViewModel{
                        .rows = std::span<const ProjectManagerRowView>{duplicateRows}})
                    .IsErr());

    const std::array<ProjectManagerRowView, 1> missingRows{{ProjectManagerRowView{}}};
    EXPECT_TRUE(detail::ValidateProjectManagerSurfaceModel(
                    ProjectManagerSurfaceViewModel{
                        .rows = std::span<const ProjectManagerRowView>{missingRows}})
                    .IsErr());
}

TEST(ProjectManagerSurface, ModelRejectsInvalidOrDuplicateFilteredRowIndices) {
    const std::array<ProjectManagerRowView, 2> rows{{
        ProjectManagerRowView{.stableId = "project-a"},
        ProjectManagerRowView{.stableId = "project-b"},
    }};
    const std::array<std::size_t, 1> invalidIndices{{2}};
    EXPECT_TRUE(detail::ValidateProjectManagerSurfaceModel(
                    ProjectManagerSurfaceViewModel{
                        .rows = std::span<const ProjectManagerRowView>{rows},
                        .filteredRowIndices = std::span<const std::size_t>{invalidIndices}})
                    .IsErr());

    const std::array<std::size_t, 2> duplicateIndices{{1, 1}};
    EXPECT_TRUE(detail::ValidateProjectManagerSurfaceModel(
                    ProjectManagerSurfaceViewModel{
                        .rows = std::span<const ProjectManagerRowView>{rows},
                        .filteredRowIndices = std::span<const std::size_t>{duplicateIndices}})
                    .IsErr());
}

TEST(ProjectManagerSurface, InvalidSelectionDoesNotEmitEdit) {
    const std::array<ProjectManagerRowView, 1> rows{{
        ProjectManagerRowView{.stableId = "missing-project",
                              .state = ProjectManagerRowState::Missing,
                              .selected = true},
    }};
    const ProjectManagerSurfaceViewModel model{
        .rows = std::span<const ProjectManagerRowView>{rows},
    };
    ProjectManagerSurfaceResult result;
    ASSERT_TRUE(detail::AppendActionColumnActions(
                    model,
                    detail::ProjectManagerActionColumnInput{.editSelectedClicked = true,
                                                            .revealSelectedClicked = true},
                    result)
                    .IsOk());
    EXPECT_FALSE(HasAction(result, ProjectManagerActionKind::EditSelected, "missing-project"));
    EXPECT_TRUE(HasAction(result, ProjectManagerActionKind::RevealSelected, "missing-project"));
}

TEST(ProjectManagerSurface, ModalActionsRemainTyped) {
    ProjectManagerSurfaceResult result;
    detail::AppendModalActions(ProjectManagerDialogKind::OpenProjectPath,
                               detail::ProjectManagerModalInput{.browseClicked = true,
                                                                .confirmClicked = true,
                                                                .cancelClicked = true},
                               result);
    EXPECT_TRUE(HasAction(result, ProjectManagerActionKind::BrowseOpenProject));
    EXPECT_TRUE(HasAction(result, ProjectManagerActionKind::OpenPathConfirmed));
    EXPECT_TRUE(HasAction(result, ProjectManagerActionKind::CloseDialog));
}

TEST(ProjectManagerSurface, ModalModelRequiresTypedWritableBuffers) {
    EXPECT_TRUE(
        detail::ValidateProjectManagerSurfaceModel(
            ProjectManagerSurfaceViewModel{.dialog =
                                               ProjectManagerDialogView{
                                                   .kind = ProjectManagerDialogKind::NewProject,
                                               }})
            .IsErr());

    std::array<char, 32> projectName{};
    std::array<char, 128> parentFolder{};
    EXPECT_TRUE(
        detail::ValidateProjectManagerSurfaceModel(
            ProjectManagerSurfaceViewModel{.dialog =
                                               ProjectManagerDialogView{
                                                   .kind = ProjectManagerDialogKind::NewProject,
                                                   .projectNameBuffer = projectName.data(),
                                                   .projectNameBufferSize = projectName.size(),
                                                   .parentFolderBuffer = parentFolder.data(),
                                                   .parentFolderBufferSize = parentFolder.size(),
                                               }})
            .IsOk());
}
