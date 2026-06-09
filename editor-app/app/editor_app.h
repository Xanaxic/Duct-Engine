#pragma once

// duct_editor_app — placeholder (E0)
//
// Application-layer boundary for the editor.  This library wraps
// duct_application by injecting a RenderPathFactory and wiring
// duct_editor_panels into the application lifecycle.
//
// It is the ONLY place in the editor that is allowed to include
// engine/application headers.  Panels and widgets MUST NOT depend on
// this library.
//
// Layer: L12 (depends on duct_application, duct_editor_panels)
// Namespace: duct::editor
//
// Forbidden includes in this file and its TUs:
//   engine/application/internal/application_internal.h

namespace duct::editor {

// Placeholder — no public API in E0.

} // namespace duct::editor
