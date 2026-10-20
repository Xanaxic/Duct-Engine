#pragma once

#include "engine/ui/editor_framework/editor_command.h"

#include <memory>
#include <string>
#include <vector>

namespace duct::editor_framework {

// A single undo step. Each child must leave its state unchanged on failure.
class CompositeCommand final : public ICommand {
  public:
    [[nodiscard]] static auto Create(std::string label,
                                     std::vector<std::unique_ptr<ICommand>> commands)
        -> Result<std::unique_ptr<CompositeCommand>>;

    auto Apply(ICommandContext& ctx) -> Result<void> override;
    auto Revert(ICommandContext& ctx) -> Result<void> override;
    auto MergeWith(const ICommand& other) -> bool override;
    [[nodiscard]] auto Label() const -> std::string_view override;
    [[nodiscard]] auto ChangesSourceInputs() const noexcept -> bool override;

  private:
    CompositeCommand(std::string label, std::vector<std::unique_ptr<ICommand>> commands);

    std::string label_;
    std::vector<std::unique_ptr<ICommand>> commands_;
};

} // namespace duct::editor_framework
