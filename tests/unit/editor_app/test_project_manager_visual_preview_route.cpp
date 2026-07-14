#include "editor-app/app/manager/project_manager_visual_preview_route.h"

#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

#include <optional>

namespace {

using namespace duct::editor;

TEST(ProjectManagerVisualPreviewRoute, AcceptsStartupWithoutError) {
    auto route = ProjectManagerVisualPreviewRoute::Create(
        ProjectManagerVisualPreviewScenario::Projects, std::nullopt);

    EXPECT_TRUE(route.IsOk()) << route.GetError().Message();
}

TEST(ProjectManagerVisualPreviewRoute, AcceptsStartupErrorWithSummary) {
    auto route = ProjectManagerVisualPreviewRoute::Create(
        ProjectManagerVisualPreviewScenario::Projects,
        ProjectManagerStartupError{
            .summary = "The project file could not be found.",
            .detail = R"(D:\Projects\Missing\project.toml)",
        });

    EXPECT_TRUE(route.IsOk()) << route.GetError().Message();
}

TEST(ProjectManagerVisualPreviewRoute, RejectsStartupErrorWithoutSummary) {
    auto route = ProjectManagerVisualPreviewRoute::Create(
        ProjectManagerVisualPreviewScenario::Projects,
        ProjectManagerStartupError{
            .detail = R"(D:\Projects\Missing\project.toml)",
        });

    ASSERT_TRUE(route.IsErr());
    EXPECT_EQ(route.GetError().Code(), duct::ErrorCode::InvalidData);
}

} // namespace
