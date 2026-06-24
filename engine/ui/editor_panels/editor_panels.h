#pragma once

// Concrete editor panels: Viewport, Hierarchy, Inspector, AssetBrowser, etc.
// This library MUST NOT depend on duct_application (L12) — dependency
// on the application layer is forbidden at L11.
//
// Layer: L11 (depends on duct_editor_framework, duct_camera)
// Namespace: duct::editor

namespace duct::editor {

// Include concrete panel headers directly.

} // namespace duct::editor
