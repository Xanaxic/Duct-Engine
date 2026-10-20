#include "engine/ui/editor_framework/editor_composite_command.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"

#include <algorithm>
#include <utility>

namespace duct::editor_framework {

auto CompositeCommand::Create(std::string label, std::vector<std::unique_ptr<ICommand>> commands)
    -> Result<std::unique_ptr<CompositeCommand>> {
    if (commands.empty()) {
        return Result<std::unique_ptr<CompositeCommand>>::Err(
            ErrorCode::InvalidData, "CompositeCommand requires child commands",
            ErrorSubsystem::Editor);
    }
    for ([[maybe_unused]] const auto& command : commands) {
        DUCT_ASSERT(command != nullptr, "CompositeCommand child must be present");
    }
    return Result<std::unique_ptr<CompositeCommand>>::Ok(std::unique_ptr<CompositeCommand>(
        new CompositeCommand(std::move(label), std::move(commands))));
}

CompositeCommand::CompositeCommand(std::string label,
                                   std::vector<std::unique_ptr<ICommand>> commands)
    : label_(std::move(label)), commands_(std::move(commands)) {}

auto CompositeCommand::Apply(ICommandContext& ctx) -> Result<void> {
    for (std::size_t index = 0; index < commands_.size(); ++index) {
        auto applied = commands_[index]->Apply(ctx);
        if (applied.IsOk()) {
            continue;
        }
        auto error = std::move(applied).TakeError();
        while (index > 0) {
            auto reverted = commands_[--index]->Revert(ctx);
            if (reverted.IsErr()) {
                error = std::move(error).WithRelated(std::move(reverted).TakeError());
            }
        }
        return Result<void>::Err(std::move(error));
    }
    return Result<void>::Ok();
}

auto CompositeCommand::Revert(ICommandContext& ctx) -> Result<void> {
    for (std::size_t remaining = commands_.size(); remaining > 0; --remaining) {
        auto reverted = commands_[remaining - 1]->Revert(ctx);
        if (reverted.IsOk()) {
            continue;
        }
        auto error = std::move(reverted).TakeError();
        for (std::size_t index = remaining; index < commands_.size(); ++index) {
            auto applied = commands_[index]->Apply(ctx);
            if (applied.IsErr()) {
                error = std::move(error).WithRelated(std::move(applied).TakeError());
            }
        }
        return Result<void>::Err(std::move(error));
    }
    return Result<void>::Ok();
}

auto CompositeCommand::MergeWith(const ICommand&) -> bool {
    return false;
}

auto CompositeCommand::Label() const -> std::string_view {
    return label_;
}

auto CompositeCommand::ChangesSourceInputs() const noexcept -> bool {
    return std::ranges::any_of(commands_,
                               [](const auto& command) { return command->ChangesSourceInputs(); });
}

} // namespace duct::editor_framework
