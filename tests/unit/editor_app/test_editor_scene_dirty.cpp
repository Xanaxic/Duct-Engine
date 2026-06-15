#include "editor-app/app/editor_scene_dirty.h"

#include <gtest/gtest.h>

TEST(EditorSceneDirty, LatchesPendingModificationIntoCleanScene) {
    bool sceneDirty = false;

    duct::editor::LatchSceneDirty(sceneDirty, true);

    EXPECT_TRUE(sceneDirty);
}

TEST(EditorSceneDirty, PreservesDirtySceneWhenNoPendingModification) {
    bool sceneDirty = true;

    duct::editor::LatchSceneDirty(sceneDirty, false);

    EXPECT_TRUE(sceneDirty);
}

TEST(EditorSceneDirty, LeavesCleanSceneCleanWhenNoPendingModification) {
    bool sceneDirty = false;

    duct::editor::LatchSceneDirty(sceneDirty, false);

    EXPECT_FALSE(sceneDirty);
}
