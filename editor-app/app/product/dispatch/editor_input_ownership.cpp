#include "editor-app/app/product/dispatch/editor_input_ownership.h"

namespace duct::editor {

auto ActiveInputContexts(const InputOwnershipFacts& facts)
    -> std::vector<editor_framework::InputContext> {
    using Ctx = editor_framework::InputContext;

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

auto ResolveGizmoActivationAllowed(const GizmoActivationFacts& facts) noexcept -> bool {
    return facts.paneAllowsActivation && !facts.navigationCaptured;
}

} // namespace duct::editor
