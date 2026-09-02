#include "editor-app/app/product/dispatch/editor_input_ownership.h"

namespace duct::editor {

auto ActiveEditorInputContexts(const EditorInputOwnershipFacts& facts)
    -> std::vector<editor_framework::EditorInputContext> {
    using Ctx = editor_framework::EditorInputContext;

    if (facts.modalOpen) {
        return {Ctx::Panel, Ctx::Global};
    }
    if (facts.navigationCaptured) {
        return {Ctx::Viewport, Ctx::Global};
    }
    if (facts.viewportImageFocused && !facts.textInputActive) {
        return {Ctx::Gizmo, Ctx::Viewport, Ctx::Panel, Ctx::Global};
    }
    return {Ctx::Panel, Ctx::Global};
}

} // namespace duct::editor
