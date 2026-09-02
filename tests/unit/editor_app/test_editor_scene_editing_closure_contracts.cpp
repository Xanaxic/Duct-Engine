#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"

#include <gtest/gtest.h>

namespace duct::editor {
namespace {

TEST(EditorSceneEditingClosure, ViewportToolShortcutsDoNotShareNavigationCapture) {
    GTEST_SKIP() << "Viewport keyboard ownership is not yet the tool-shortcut gate";
}

TEST(EditorSceneEditingClosure, RepeatedBoxPlacementUsesAFreshEntityId) {
    GTEST_SKIP() << "Repeatable Box placement is not yet on the product path";
}

TEST(EditorSceneEditingClosure, UnchangedOutputLogDoesNotRebuildProjection) {
    GTEST_SKIP() << "Output Log still uses a full recent-entry snapshot on the product frame";
}

} // namespace
} // namespace duct::editor
