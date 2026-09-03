#include "engine/ui/editor_framework/editor_command_registry.h"

#include "engine/core/error/error_code.h"
#include "engine/core/hash/stable_type_hash.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace duct::editor_framework {

namespace {

struct CommandRecord {
    EditorCommandId id{};
    std::string stableName;
    std::string displayName;
    std::string defaultActionName;
    std::unique_ptr<IEditorCommandHandler> handler;
    // desc_'s string_views point at the string members above; valid for the
    // record's lifetime (= registry lifetime).
    EditorCommandDesc desc{};
};

} // namespace

struct EditorCommandRegistry::Impl {
    // Records are heap-stable (unique_ptr) so EditorCommandDesc string_views
    // pointing at record-owned std::string members stay valid across vector
    // growth.
    std::vector<std::unique_ptr<CommandRecord>> records;
    std::unordered_map<std::uint64_t, CommandRecord*> handleToRecord;
    std::unordered_map<std::string, CommandRecord*> nameToRecord;
    std::unordered_map<std::string, CommandRecord*> actionToRecord;

    [[nodiscard]] auto FindByHandle(EditorCommandId id) const -> const CommandRecord* {
        const auto it = handleToRecord.find(id.value);
        return it == handleToRecord.end() ? nullptr : it->second;
    }
};

EditorCommandRegistry::EditorCommandRegistry() = default;
EditorCommandRegistry::~EditorCommandRegistry() = default;
EditorCommandRegistry::EditorCommandRegistry(EditorCommandRegistry&&) noexcept = default;
auto EditorCommandRegistry::operator=(EditorCommandRegistry&&) noexcept
    -> EditorCommandRegistry& = default;

auto EditorCommandRegistry::Register(EditorCommandDesc desc,
                                     std::unique_ptr<IEditorCommandHandler> handler)
    -> Result<EditorCommandId> {
    if (desc.stableName.empty()) {
        return Result<EditorCommandId>::Err(ErrorCode::InvalidData,
                                            "EditorCommandRegistry::Register: empty stableName",
                                            duct::ErrorSubsystem::Editor);
    }
    if (!handler) {
        return Result<EditorCommandId>::Err(ErrorCode::InvalidData,
                                            "EditorCommandRegistry::Register: null handler",
                                            duct::ErrorSubsystem::Editor);
    }

    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }

    const auto name = std::string(desc.stableName);
    if (impl_->nameToRecord.find(name) != impl_->nameToRecord.end()) {
        return Result<EditorCommandId>::Err(
            ErrorCode::AlreadyExists,
            "EditorCommandRegistry::Register: duplicate stableName '" + name + "'",
            duct::ErrorSubsystem::Editor);
    }
    const auto actionName = std::string(desc.defaultActionName);
    if (!actionName.empty() &&
        impl_->actionToRecord.find(actionName) != impl_->actionToRecord.end()) {
        return Result<EditorCommandId>::Err(
            ErrorCode::AlreadyExists,
            "EditorCommandRegistry::Register: duplicate defaultActionName '" + actionName + "'",
            duct::ErrorSubsystem::Editor);
    }

    const auto handle = EditorCommandId{core::StableTypeHash(desc.stableName)};
    if (handle.value == 0) {
        return Result<EditorCommandId>::Err(
            ErrorCode::InvalidData, "EditorCommandRegistry::Register: stableName hashed to 0",
            duct::ErrorSubsystem::Editor);
    }
    if (impl_->handleToRecord.find(handle.value) != impl_->handleToRecord.end()) {
        return Result<EditorCommandId>::Err(
            ErrorCode::AlreadyExists,
            "EditorCommandRegistry::Register: stableName hash collision for '" + name + "'",
            duct::ErrorSubsystem::Editor);
    }

    auto record = std::make_unique<CommandRecord>();
    record->id = handle;
    record->stableName = name;
    record->displayName = std::string(desc.displayName);
    record->defaultActionName = actionName;
    record->handler = std::move(handler);
    record->desc.stableName = record->stableName;
    record->desc.displayName = record->displayName;
    record->desc.defaultActionName = record->defaultActionName;

    auto* raw = record.get();
    impl_->records.push_back(std::move(record));
    impl_->handleToRecord[handle.value] = raw;
    impl_->nameToRecord[raw->stableName] = raw;
    if (!raw->defaultActionName.empty()) {
        impl_->actionToRecord[raw->defaultActionName] = raw;
    }

    return Result<EditorCommandId>::Ok(handle);
}

auto EditorCommandRegistry::Find(std::string_view stableName) const -> Result<EditorCommandId> {
    if (!impl_) {
        return Result<EditorCommandId>::Err(ErrorCode::InvalidData,
                                            "EditorCommandRegistry::Find: unknown stableName",
                                            duct::ErrorSubsystem::Editor);
    }
    const auto it = impl_->nameToRecord.find(std::string(stableName));
    if (it == impl_->nameToRecord.end()) {
        return Result<EditorCommandId>::Err(ErrorCode::InvalidData,
                                            "EditorCommandRegistry::Find: unknown stableName '" +
                                                std::string(stableName) + "'",
                                            duct::ErrorSubsystem::Editor);
    }
    return Result<EditorCommandId>::Ok(it->second->id);
}

auto EditorCommandRegistry::FindByDefaultActionName(std::string_view actionName) const
    -> Result<std::optional<EditorCommandId>> {
    if (actionName.empty()) {
        return Result<std::optional<EditorCommandId>>::Err(
            ErrorCode::InvalidData,
            "EditorCommandRegistry::FindByDefaultActionName: empty action name",
            duct::ErrorSubsystem::Editor);
    }
    if (!impl_) {
        return Result<std::optional<EditorCommandId>>::Ok(std::nullopt);
    }
    const auto it = impl_->actionToRecord.find(std::string(actionName));
    if (it == impl_->actionToRecord.end()) {
        return Result<std::optional<EditorCommandId>>::Ok(std::nullopt);
    }
    return Result<std::optional<EditorCommandId>>::Ok(it->second->id);
}

auto EditorCommandRegistry::CanExecute(EditorCommandId id,
                                       const EditorCommandInvokeContext& ctx) const
    -> Result<bool> {
    if (!impl_) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "EditorCommandRegistry::CanExecute: unknown command id",
                                 duct::ErrorSubsystem::Editor);
    }
    const auto* record = impl_->FindByHandle(id);
    if (record == nullptr) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "EditorCommandRegistry::CanExecute: unknown command id",
                                 duct::ErrorSubsystem::Editor);
    }
    return record->handler->CanExecute(ctx);
}

auto EditorCommandRegistry::Execute(EditorCommandId id, EditorCommandInvokeContext& ctx)
    -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorCommandRegistry::Execute: unknown command id",
                                 duct::ErrorSubsystem::Editor);
    }
    const auto* record = impl_->FindByHandle(id);
    if (record == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorCommandRegistry::Execute: unknown command id",
                                 duct::ErrorSubsystem::Editor);
    }
    return record->handler->Execute(ctx);
}

auto EditorCommandRegistry::Get(EditorCommandId id) const noexcept -> const EditorCommandDesc* {
    if (!impl_) {
        return nullptr;
    }
    const auto* record = impl_->FindByHandle(id);
    return record != nullptr ? &record->desc : nullptr;
}

} // namespace duct::editor_framework
