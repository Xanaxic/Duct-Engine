#pragma once

namespace duct::editor {

/// Latch one-frame editor modifications into the persistent scene dirty flag.
///
/// This must run even when the panel that reported the modification returns an
/// error later in the same frame: a successful write has already changed ECS
/// state and must keep File -> Save enabled.
void LatchSceneDirty(bool& sceneDirty, bool scenePendingModified) noexcept;

} // namespace duct::editor
