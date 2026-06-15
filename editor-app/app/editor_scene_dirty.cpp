#include "editor_scene_dirty.h"

namespace duct::editor {

void LatchSceneDirty(bool& sceneDirty, bool scenePendingModified) noexcept {
    sceneDirty = sceneDirty || scenePendingModified;
}

} // namespace duct::editor
