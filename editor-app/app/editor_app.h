#pragma once

// duct_editor_app — editor application entry point.
//
// Application-layer boundary for the editor.  This library wraps
// duct_application by injecting EditorRenderPath as the RenderPathFactory and
// wiring duct_editor_panels into the application lifecycle.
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

#include "engine/core/error/result.h"

namespace duct::editor {

struct EditorLaunchDesc {
    const char* projectPath = nullptr;
    const char* engineResourceRoot = nullptr;
};

/// Build and run the editor application: injects EditorRenderPath via
/// ApplicationDesc::renderPathFactory and runs the app loop.
/// Returns the application's run result.
[[nodiscard]] auto RunEditor(const EditorLaunchDesc& launchDesc = {}) -> duct::Result<void>;

} // namespace duct::editor
