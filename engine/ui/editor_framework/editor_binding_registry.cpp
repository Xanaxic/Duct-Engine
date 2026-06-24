#include "engine/ui/editor_framework/editor_binding_registry.h"

#include "engine/core/error/error_code.h"

namespace duct::editor_framework {

EditorBindingRegistry::EditorBindingRegistry(const EditorActionRegistry& actions)
    : actions_(&actions) {}

auto EditorBindingRegistry::Bind(EditorActionBindingDesc desc) -> Result<void> {
    auto idResult = actions_->Find(desc.actionName);
    if (idResult.IsErr()) {
        return Result<void>::Err(
            idResult.GetError(),
            "EditorBindingRegistry::Bind: " + std::string(idResult.GetMessage()));
    }
    bindings_.push_back(Binding{
        .actionId = idResult.Unwrap(),
        .context = desc.context,
        .chord = desc.chord,
    });
    return Result<void>::Ok();
}

auto EditorBindingRegistry::Resolve(EditorInputContext context,
                                    const InputChord& chord) const
    -> Result<std::optional<EditorActionId>> {
    for (const auto& binding : bindings_) {
        if (binding.context == context && binding.chord == chord) {
            return Result<std::optional<EditorActionId>>::Ok(binding.actionId);
        }
    }
    return Result<std::optional<EditorActionId>>::Ok(std::nullopt);
}

void EditorBindingRegistry::ForEachBinding(
    const std::function<void(EditorActionId, EditorInputContext, const InputChord&)>& callback)
    const {
    for (const auto& b : bindings_) {
        callback(b.actionId, b.context, b.chord);
    }
}

} // namespace duct::editor_framework
