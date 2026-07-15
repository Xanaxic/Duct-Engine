#include "editor-app/app/manager/project_manager/product/project_manager_product_session.h"

#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <fstream>
#include <string_view>

TEST(ProjectManagerProductSession, CorruptIndexExposesRecoveryWithoutWritableActions) {
    auto temp = duct::tests::TempDir::Create("project_manager_product_session_corrupt").Unwrap();
    const auto indexPath = temp.Path() / "recent_projects.toml";
    std::ofstream out(indexPath, std::ios::binary | std::ios::trunc);
    out << "not a project index";
    out.close();

    auto session = duct::editor::ProjectManagerProductSession::Create(indexPath);

    ASSERT_TRUE(session.IsOk()) << session.GetError().Message();
    EXPECT_EQ(session.Unwrap().IndexState(), duct::editor::ProjectManagerIndexState::IndexError);
    const auto feedback = session.Unwrap().OperationFeedbackView();
    ASSERT_TRUE(feedback.has_value());
    EXPECT_EQ(feedback->title, "Recent Projects List Is Unavailable");
    EXPECT_EQ(feedback->summary, "Duct couldn't read the recent projects list.");
    EXPECT_EQ(feedback->recovery, duct::editor::ProjectManagerRecoveryAction::ResetRecentProjects);
    EXPECT_FALSE(feedback->summary.empty());
    EXPECT_NE(feedback->detail.find(indexPath.string()), std::string_view::npos);
    const auto content = session.Unwrap().ContentView();
    EXPECT_FALSE(content.capabilities.newProject);
    EXPECT_FALSE(content.capabilities.importProject);
    EXPECT_FALSE(content.capabilities.scanFolder);
}
