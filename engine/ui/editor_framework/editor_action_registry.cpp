#include "engine/ui/editor_framework/editor_action_registry.h"

#include "engine/core/error/error_code.h"

namespace duct::editor_framework {

auto EditorActionRegistry::Register(EditorActionDesc desc) -> Result<EditorActionId> {
    if (desc.stableName.empty()) {
        return Result<EditorActionId>::Err(ErrorCode::InvalidData,
                                           "EditorActionRegistry::Register: stableName is empty",
                                           duct::ErrorSubsystem::Editor);
    }
    if (nameToIndex_.count(std::string(desc.stableName)) != 0) {
        return Result<EditorActionId>::Err(
            ErrorCode::InvalidData,
            "EditorActionRegistry::Register: duplicate stableName '" +
                std::string(desc.stableName) + "'",
            duct::ErrorSubsystem::Editor);
    }

    const std::size_t index = entries_.size();
    EditorActionId id{nextHandle_++};

    Entry entry{
        .stableName = std::string(desc.stableName),
        .displayName = std::string(desc.displayName),
        .kind = desc.kind,
        .id = id,
    };
    nameToIndex_.emplace(entry.stableName, index);
    entries_.push_back(std::move(entry));
    return Result<EditorActionId>::Ok(id);
}

auto EditorActionRegistry::Find(std::string_view stableName) const -> Result<EditorActionId> {
    auto it = nameToIndex_.find(std::string(stableName));
    if (it == nameToIndex_.end()) {
        return Result<EditorActionId>::Err(ErrorCode::EntityNotFound,
                                           "EditorActionRegistry::Find: unknown action '" +
                                               std::string(stableName) + "'",
                                           duct::ErrorSubsystem::Editor);
    }
    return Result<EditorActionId>::Ok(entries_[it->second].id);
}

auto EditorActionRegistry::GetKind(EditorActionId id) const -> Result<EditorActionKind> {
    for (const auto& entry : entries_) {
        if (entry.id == id) {
            return Result<EditorActionKind>::Ok(entry.kind);
        }
    }
    return Result<EditorActionKind>::Err(ErrorCode::EntityNotFound,
                                         "EditorActionRegistry::GetKind: unknown action id",
                                         duct::ErrorSubsystem::Editor);
}

auto EditorActionRegistry::Get(EditorActionId id) const -> Result<EditorActionDesc> {
    for (const auto& entry : entries_) {
        if (entry.id == id) {
            return Result<EditorActionDesc>::Ok(EditorActionDesc{
                .stableName = entry.stableName,
                .displayName = entry.displayName,
                .kind = entry.kind,
            });
        }
    }
    return Result<EditorActionDesc>::Err(ErrorCode::EntityNotFound,
                                         "EditorActionRegistry::Get: unknown action id",
                                         duct::ErrorSubsystem::Editor);
}

} // namespace duct::editor_framework
