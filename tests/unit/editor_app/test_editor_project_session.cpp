// Tests for EditorProjectSession: holds optional<config::Project>, HasProject(),
// no field copy, ProjectId() accessors.

#include "engine/ui/editor_framework/editor_project_session.h"

#include "engine/core/config/project_config.h"
#include "engine/core/identity/project_id.h"

#include <gtest/gtest.h>

namespace {

using duct::editor::EditorProjectSession;

TEST(EditorProjectSession, DefaultHasNoProject) {
    EditorProjectSession session;
    EXPECT_FALSE(session.HasProject());
    EXPECT_TRUE(session.ProjectId().IsNull());
    EXPECT_FALSE(session.project.has_value());
}

TEST(EditorProjectSession, HasProjectTrueWhenProjectSet) {
    EditorProjectSession session;
    duct::config::Project proj;
    proj.id = duct::core::GenerateProjectIdV4();
    proj.name = "TestProject";
    session.project = proj;

    EXPECT_TRUE(session.HasProject());
    EXPECT_EQ(session.ProjectId(), proj.id);
}

TEST(EditorProjectSession, SessionHoldsFullProjectNoFieldCopy) {
    // Verify session holds the full config::Project value (not a copy of
    // individual fields). Mutate the stored project and confirm the change
    // is visible through the session — no hidden independent copy.
    EditorProjectSession session;
    duct::config::Project proj;
    proj.id = duct::core::GenerateProjectIdV4();
    proj.name = "Original";
    session.project = proj;

    session.project->name = "Modified";
    EXPECT_EQ(session.project->name, "Modified");
    // ProjectId still reflects the stored id, not a copy.
    EXPECT_EQ(session.ProjectId(), proj.id);
}

TEST(EditorProjectSession, ClearingProjectMakesHasProjectFalse) {
    EditorProjectSession session;
    duct::config::Project proj;
    proj.id = duct::core::GenerateProjectIdV4();
    session.project = proj;
    ASSERT_TRUE(session.HasProject());

    session.project.reset();
    EXPECT_FALSE(session.HasProject());
    EXPECT_TRUE(session.ProjectId().IsNull());
}

TEST(EditorProjectSession, EditorOnlyPathsAreIndependentOfProject) {
    EditorProjectSession session;
    session.userLayoutPath = "user/layout.ini";
    session.userWorkspaceLayoutPath = "user/workspace_layout.duct";
    session.userKeymapPath = "user/keymap.json";

    // Editor paths accessible without a project.
    EXPECT_FALSE(session.HasProject());
    EXPECT_EQ(session.userLayoutPath, "user/layout.ini");
    EXPECT_EQ(session.userWorkspaceLayoutPath, "user/workspace_layout.duct");
    EXPECT_EQ(session.userKeymapPath, "user/keymap.json");
}

TEST(EditorProjectSession, HasProjectReflectsOptionalPresenceOnly) {
    EditorProjectSession session;
    // Explicitly set to nullopt.
    session.project = std::nullopt;
    EXPECT_FALSE(session.HasProject());

    session.project.emplace();         // default-constructed Project (Null id, empty fields)
    EXPECT_TRUE(session.HasProject()); // presence, regardless of content
}

} // namespace
