#pragma once

#include "editor-app/app/product/panes/editor_scene_pane_providers.h"
#include "editor-app/app/workspace/editor_pane_identity.h"
#include "editor-app/app/workspace/editor_pane_registry.h"

#include <cstdlib>
#include <utility>

namespace duct::editor::test_support {

inline auto CreateFormalFrozenEditorPaneRegistry() -> Result<FrozenEditorPaneRegistry> {
    EditorPaneRegistry registry;
    auto registered = RegisterFormalScenePanes(registry);
    if (registered.IsErr()) {
        return Result<FrozenEditorPaneRegistry>::Err(std::move(registered).TakeError());
    }
    return registry.Freeze();
}

inline auto SharedFormalFrozenEditorPaneRegistry() -> const FrozenEditorPaneRegistry& {
    static FrozenEditorPaneRegistry registry = [] {
        auto created = test_support::CreateFormalFrozenEditorPaneRegistry();
        if (created.IsErr()) {
            std::abort();
        }
        return std::move(created).Unwrap();
    }();
    return registry;
}

} // namespace duct::editor::test_support
