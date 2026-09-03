#include "editor-app/app/product/dispatch/editor_input_ownership.h"

namespace duct::editor {

auto ActiveEditorInputContexts(const EditorInputOwnershipFacts& facts)
    -> std::vector<editor_framework::EditorInputContext> {
    using Ctx = editor_framework::EditorInputContext;

    if (facts.modalOpen) {
        return {Ctx::Modal};
    }
    if (facts.textInputActive) {
        return {Ctx::TextEditing};
    }
    if (facts.navigationCaptured) {
        return {Ctx::Viewport};
    }
    return {Ctx::Panel, Ctx::Workspace, Ctx::Global};
}

auto ResolveEditorGizmoActivationAllowed(const EditorGizmoActivationFacts& facts) noexcept -> bool {
    return facts.paneAllowsActivation && !facts.navigationCaptured;
}

} // namespace duct::editor
