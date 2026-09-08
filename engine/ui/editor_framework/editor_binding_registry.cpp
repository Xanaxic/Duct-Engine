#include "engine/ui/editor_framework/editor_binding_registry.h"

#include "engine/core/error/error_code.h"

namespace duct::editor_framework {

BindingRegistry::BindingRegistry(const ActionRegistry& actions)
    : actions_(&actions) {}

auto BindingRegistry::Bind(ActionBindingDesc desc) -> Result<void> {
    auto idResult = actions_->Find(desc.actionName);
    if (idResult.IsErr()) {
        return duct::PropagateError(std::move(idResult).TakeError(), "EditorBindingRegistry::Bind");
    }
    for (const auto& binding : bindings_) {
        if (binding.context == desc.context && binding.chord == desc.chord) {
            return Result<void>::Err(
                ErrorCode::AlreadyExists,
                "EditorBindingRegistry::Bind: chord is already owned in this context",
                duct::ErrorSubsystem::Editor);
        }
    }
    bindings_.push_back(Binding{
        .actionId = idResult.Unwrap(),
        .context = desc.context,
        .chord = desc.chord,
    });
    return Result<void>::Ok();
}

auto BindingRegistry::Resolve(InputContext context, const InputChord& chord) const
    -> Result<std::optional<ActionId>> {
    for (const auto& binding : bindings_) {
        if (binding.context == context && binding.chord == chord) {
            return Result<std::optional<ActionId>>::Ok(binding.actionId);
        }
    }
    return Result<std::optional<ActionId>>::Ok(std::nullopt);
}

void BindingRegistry::ForEachBinding(
    const std::function<void(ActionId, InputContext, const InputChord&)>& callback)
    const {
    for (const auto& b : bindings_) {
        callback(b.actionId, b.context, b.chord);
    }
}

} // namespace duct::editor_framework
