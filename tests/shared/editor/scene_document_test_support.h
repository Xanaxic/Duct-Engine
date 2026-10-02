#pragma once

#include "engine/ui/editor_framework/editor_command_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document.h"

#include <filesystem>
#include <optional>
#include <string_view>

namespace duct::tests {

class StubSceneCommandContext final : public editor_framework::ICommandContext {
  public:
    [[nodiscard]] auto DocumentType() const noexcept -> editor_framework::DocumentType override {
        return editor_framework::DocumentType::Scene;
    }
};

class StubSceneDocument final : public editor_framework::IDocument {
  public:
    StubSceneDocument() = default;
    StubSceneDocument(editor_framework::ICommandContext& context,
                      editor_framework::CommandStack& commandStack)
        : commandStack_(&commandStack), context_(&context) {}

    // Bindings may point to this document's members, so its address must remain stable.
    StubSceneDocument(const StubSceneDocument&) = delete;
    auto operator=(const StubSceneDocument&) -> StubSceneDocument& = delete;
    StubSceneDocument(StubSceneDocument&&) = delete;
    auto operator=(StubSceneDocument&&) -> StubSceneDocument& = delete;

    [[nodiscard]] auto Id() const noexcept -> editor_framework::DocumentId override {
        return editor_framework::DocumentId::FromTransient(editor_framework::DocumentType::Scene,
                                                           1);
    }

    [[nodiscard]] auto Type() const noexcept -> editor_framework::DocumentType override {
        return editor_framework::DocumentType::Scene;
    }

    [[nodiscard]] auto DisplayName() const noexcept -> std::string_view override { return "Fake"; }

    [[nodiscard]] auto SourcePath() const noexcept
        -> std::optional<std::filesystem::path> override {
        return std::nullopt;
    }

    [[nodiscard]] auto Save() -> Result<void> override { return Result<void>::Ok(); }

    [[nodiscard]] auto IsDirty() const noexcept -> bool override { return false; }

    [[nodiscard]] auto CommandStack() noexcept -> editor_framework::CommandStack& override {
        return *commandStack_;
    }

    [[nodiscard]] auto CommandContext() noexcept -> editor_framework::ICommandContext& override {
        return *context_;
    }

  private:
    editor_framework::CommandStack defaultCommandStack_{};
    StubSceneCommandContext defaultContext_{};
    editor_framework::CommandStack* commandStack_ = &defaultCommandStack_;
    editor_framework::ICommandContext* context_ = &defaultContext_;
};

} // namespace duct::tests
