#include "engine/ui/editor_surfaces/project_list_projection_internal.h"

#include <gtest/gtest.h>

#include <array>
#include <vector>

namespace {

using namespace duct::editor;

constexpr std::array<project_manager::ProjectView, 3> kProjects{{
    project_manager::ProjectView{
        .stableId = "project.favorite",
        .name = "Zeta",
        .path = "D:/Zeta",
        .favorite = true,
    },
    project_manager::ProjectView{
        .stableId = "project.beta",
        .name = "Beta",
        .path = "D:/Work/Beta",
        .searchText = "C:/Manifests/Beta.ductproj",
    },
    project_manager::ProjectView{
        .stableId = "project.alpha",
        .name = "Alpha",
        .path = "D:/Work/Alpha",
    },
}};

} // namespace

TEST(ProjectManagerSurfaceProjection, SearchIsAsciiCaseInsensitiveAndKeepsSourceIdentity) {
    auto projection = project_manager::ResolveProjectListProjection(kProjects, "WORK/BETA", 0, 2);

    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    ASSERT_EQ(projection.Unwrap().visibleSourceIndices.size(), 1U);
    EXPECT_EQ(projection.Unwrap().visibleSourceIndices.front(), 1U);
    EXPECT_EQ(projection.Unwrap().selectedSourceIndex, 1);
}

TEST(ProjectManagerSurfaceProjection, SearchIncludesAppOwnedSupplementalPathText) {
    auto projection =
        project_manager::ResolveProjectListProjection(kProjects, "manifests/beta.ductproj", 0, 0);

    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    ASSERT_EQ(projection.Unwrap().visibleSourceIndices.size(), 1U);
    EXPECT_EQ(projection.Unwrap().visibleSourceIndices.front(), 1U);
}

TEST(ProjectManagerSurfaceProjection, NameSortKeepsFavoritePartitionAndStableIdTieBreak) {
    auto projection = project_manager::ResolveProjectListProjection(kProjects, "", 1, 0);

    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    EXPECT_EQ(projection.Unwrap().visibleSourceIndices, (std::vector<std::size_t>{0U, 2U, 1U}));
    EXPECT_EQ(projection.Unwrap().selectedSourceIndex, 0);
}

TEST(ProjectManagerSurfaceProjection, NoMatchHasNoInvalidSelectedSourceIndex) {
    auto projection = project_manager::ResolveProjectListProjection(kProjects, "not-present", 2, 2);

    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    EXPECT_TRUE(projection.Unwrap().visibleSourceIndices.empty());
    EXPECT_EQ(projection.Unwrap().selectedSourceIndex, -1);
}
