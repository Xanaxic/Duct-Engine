#include "engine/ui/editor_framework/editor_action_registry.h"

#include "engine/core/error/error_code.h"

namespace duct::editor_framework {

auto ActionRegistry::Register(ActionDesc desc) -> Result<ActionId> {
    if (desc.stableName.empty()) {
        return Result<ActionId>::Err(ErrorCode::InvalidData,
                                     "EditorActionRegistry::Register: stableName is empty",
                                     duct::ErrorSubsystem::Editor);
    }
    if (nameToIndex_.count(std::string(desc.stableName)) != 0) {
        return Result<ActionId>::Err(ErrorCode::InvalidData,
                                     "EditorActionRegistry::Register: duplicate stableName '" +
                                         std::string(desc.stableName) + "'",
                                     duct::ErrorSubsystem::Editor);
    }

    const std::size_t index = entries_.size();
    ActionId id{nextHandle_++};

    Entry entry{
        .stableName = std::string(desc.stableName),
        .displayName = std::string(desc.displayName),
        .kind = desc.kind,
        .id = id,
    };
    nameToIndex_.emplace(entry.stableName, index);
    entries_.push_back(std::move(entry));
    return Result<ActionId>::Ok(id);
}

auto ActionRegistry::Find(std::string_view stableName) const -> Result<ActionId> {
    auto it = nameToIndex_.find(std::string(stableName));
    if (it == nameToIndex_.end()) {
        return Result<ActionId>::Err(ErrorCode::EntityNotFound,
                                     "EditorActionRegistry::Find: unknown action '" +
                                         std::string(stableName) + "'",
                                     duct::ErrorSubsystem::Editor);
    }
    return Result<ActionId>::Ok(entries_[it->second].id);
}

auto ActionRegistry::GetKind(ActionId id) const -> Result<ActionKind> {
    for (const auto& entry : entries_) {
        if (entry.id == id) {
            return Result<ActionKind>::Ok(entry.kind);
        }
    }
    return Result<ActionKind>::Err(ErrorCode::EntityNotFound,
                                   "EditorActionRegistry::GetKind: unknown action id",
                                   duct::ErrorSubsystem::Editor);
}

auto ActionRegistry::Get(ActionId id) const -> Result<ActionDesc> {
    for (const auto& entry : entries_) {
        if (entry.id == id) {
            return Result<ActionDesc>::Ok(ActionDesc{
                .stableName = entry.stableName,
                .displayName = entry.displayName,
                .kind = entry.kind,
            });
        }
    }
    return Result<ActionDesc>::Err(ErrorCode::EntityNotFound,
                                   "EditorActionRegistry::Get: unknown action id",
                                   duct::ErrorSubsystem::Editor);
}

} // namespace duct::editor_framework
