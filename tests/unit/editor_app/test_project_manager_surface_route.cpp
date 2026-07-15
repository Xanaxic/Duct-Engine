#include "editor-app/app/manager/project_manager_surface_route.h"

#include "engine/core/error/error_code.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <optional>

namespace {

using namespace duct::editor;

TEST(ProjectManagerSurfaceRoute, AcceptsStartupWithoutError) {
    auto route = ProjectManagerSurfaceRoute::CreatePreview(ProjectManagerPreviewScenario::Projects,
                                                           std::nullopt);

    EXPECT_TRUE(route.IsOk()) << route.GetError().Message();
}

TEST(ProjectManagerSurfaceRoute, AcceptsStartupErrorWithSummary) {
    auto route = ProjectManagerSurfaceRoute::CreatePreview(
        ProjectManagerPreviewScenario::Projects,
        ProjectManagerStartupError{
            .summary = "The project file could not be found.",
            .detail = R"(D:\Projects\Missing\project.toml)",
        });

    EXPECT_TRUE(route.IsOk()) << route.GetError().Message();
}

TEST(ProjectManagerSurfaceRoute, RejectsStartupErrorWithoutSummary) {
    auto route = ProjectManagerSurfaceRoute::CreatePreview(
        ProjectManagerPreviewScenario::Projects,
        ProjectManagerStartupError{
            .detail = R"(D:\Projects\Missing\project.toml)",
        });

    ASSERT_TRUE(route.IsErr());
    EXPECT_EQ(route.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurfaceRoute, FormalRouteRejectsEmptyIndexPath) {
    auto route = ProjectManagerSurfaceRoute::CreateFormal({}, std::nullopt);

    ASSERT_TRUE(route.IsErr());
    EXPECT_EQ(route.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(ProjectManagerSurfaceRoute, FormalRouteAcceptsMissingIndexAsEmptyProductState) {
    auto temp = duct::tests::TempDir::Create("project_manager_formal_route_empty").Unwrap();

    auto route = ProjectManagerSurfaceRoute::CreateFormal(temp.Path() / "recent_projects.toml",
                                                          std::nullopt);

    EXPECT_TRUE(route.IsOk()) << route.GetError().Message();
}

} // namespace
