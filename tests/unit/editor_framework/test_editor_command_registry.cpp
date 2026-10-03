#include "engine/ui/editor_framework/editor_command_registry.h"

#include <gtest/gtest.h>

namespace {

using namespace duct;
using namespace duct::editor_framework;

class RecordingCommandHandler final : public ICommandHandler {
  public:
    explicit RecordingCommandHandler(bool executable) : executable_(executable) {}

    [[nodiscard]] auto CanExecute(const CommandInvokeContext&) const
        -> Result<CommandAvailability> override {
        return Result<CommandAvailability>::Ok({.executable = executable_});
    }

    [[nodiscard]] auto Execute(CommandInvokeContext&) -> Result<void> override {
        ++executeCount;
        return Result<void>::Ok();
    }

    int executeCount = 0;

  private:
    bool executable_ = false;
};

TEST(EditorCommandRegistry, FindsCommandByDefaultActionName) {
    CommandRegistry registry;
    auto handler = std::make_unique<RecordingCommandHandler>(true);
    auto registered = registry.Register({.stableName = "duct.command.test.save",
                                         .displayName = "Save",
                                         .defaultActionName = "duct.action.test.save"},
                                        std::move(handler));
    ASSERT_TRUE(registered.IsOk());

    auto found = registry.FindByDefaultActionName("duct.action.test.save");
    ASSERT_TRUE(found.IsOk());
    ASSERT_TRUE(found.Unwrap().has_value());
    EXPECT_EQ(*found.Unwrap(), registered.Unwrap());
}

TEST(EditorCommandRegistry, RejectsDuplicateNonEmptyDefaultActionName) {
    CommandRegistry registry;
    ASSERT_TRUE(registry
                    .Register({.stableName = "duct.command.test.first",
                               .displayName = "First",
                               .defaultActionName = "duct.action.test.shared"},
                              std::make_unique<RecordingCommandHandler>(true))
                    .IsOk());

    auto duplicate = registry.Register({.stableName = "duct.command.test.second",
                                        .displayName = "Second",
                                        .defaultActionName = "duct.action.test.shared"},
                                       std::make_unique<RecordingCommandHandler>(true));
    EXPECT_TRUE(duplicate.IsErr());
}

TEST(EditorCommandRegistry, DelegatesCommandAvailabilityToHandler) {
    CommandRegistry registry;
    auto handler = std::make_unique<RecordingCommandHandler>(false);
    auto registered = registry.Register({.stableName = "duct.command.test.disabled",
                                         .displayName = "Disabled",
                                         .defaultActionName = "duct.action.test.disabled"},
                                        std::move(handler));
    ASSERT_TRUE(registered.IsOk());

    const CommandInvokeContext context{};
    auto canExecute = registry.CanExecute(registered.Unwrap(), context);
    ASSERT_TRUE(canExecute.IsOk());
    EXPECT_FALSE(canExecute.Unwrap().executable);
}

} // namespace
