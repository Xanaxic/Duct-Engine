#include "engine/ui/editor_framework/edit_context.h"

#include "engine/core/identity/entity_handle.h"

#include <gtest/gtest.h>

namespace {

TEST(EditContext, StartsWithNoSceneSelectionOrDirtyCommands) {
    duct::editor_framework::EditContext context;

    EXPECT_EQ(context.sceneWorld, nullptr);
    EXPECT_FALSE(context.selection.HasSelection());
    EXPECT_FALSE(context.selection.primary.has_value());
    EXPECT_TRUE(context.selection.selected.empty());
    EXPECT_FALSE(context.commandStack.IsDirty());
}

} // namespace
