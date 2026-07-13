#include "engine/ui/editor_framework/editor_panel_registry.h"

#include "engine/core/error/error_code.h"
#include "engine/core/hash/stable_type_hash.h"
#include "engine/ui/editor_framework/editor_services.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace duct::editor_framework {

namespace {

struct PanelRecord {
    EditorPanelId id{};
    std::string stableName;
    std::string displayTitle;
    EditorDockSlot dockSlot = EditorDockSlot::Center;
    bool open = true;
    bool openByDefault = true;
    EditorPanelDesc desc{};
    std::unique_ptr<IEditorPanel> panel;
};

} // namespace

struct EditorPanelRegistry::Impl {
    std::vector<std::unique_ptr<PanelRecord>> records;
    std::unordered_map<std::uint64_t, std::size_t> handleToIndex;
    std::unordered_map<std::string, std::size_t> nameToIndex;

    [[nodiscard]] auto FindByHandle(EditorPanelId id) const -> const PanelRecord* {
        const auto it = handleToIndex.find(id.value);
        return it == handleToIndex.end() ? nullptr : records[it->second].get();
    }
};

EditorPanelRegistry::EditorPanelRegistry() = default;
EditorPanelRegistry::~EditorPanelRegistry() = default;
EditorPanelRegistry::EditorPanelRegistry(EditorPanelRegistry&&) noexcept = default;
auto EditorPanelRegistry::operator=(EditorPanelRegistry&&) noexcept
    -> EditorPanelRegistry& = default;

auto EditorPanelRegistry::Register(std::unique_ptr<IEditorPanel> panel) -> Result<EditorPanelId> {
    if (!panel) {
        return Result<EditorPanelId>::Err(ErrorCode::InvalidData,
                                          "EditorPanelRegistry::Register: null panel",
                                          duct::ErrorSubsystem::Editor);
    }
    const EditorPanelDesc& desc = panel->Desc();
    if (desc.stableName.empty()) {
        return Result<EditorPanelId>::Err(ErrorCode::InvalidData,
                                          "EditorPanelRegistry::Register: empty stableName",
                                          duct::ErrorSubsystem::Editor);
    }
    if (desc.displayTitle.empty()) {
        return Result<EditorPanelId>::Err(ErrorCode::InvalidData,
                                          "EditorPanelRegistry::Register: empty displayTitle",
                                          duct::ErrorSubsystem::Editor);
    }

    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }

    const auto name = std::string(desc.stableName);
    if (impl_->nameToIndex.find(name) != impl_->nameToIndex.end()) {
        return Result<EditorPanelId>::Err(ErrorCode::AlreadyExists,
                                          "EditorPanelRegistry::Register: duplicate stableName '" +
                                              name + "'",
                                          duct::ErrorSubsystem::Editor);
    }

    const auto handle = EditorPanelId{core::StableTypeHash(desc.stableName)};
    if (handle.value == 0) {
        return Result<EditorPanelId>::Err(ErrorCode::InvalidData,
                                          "EditorPanelRegistry::Register: stableName hashed to 0",
                                          duct::ErrorSubsystem::Editor);
    }
    if (impl_->handleToIndex.find(handle.value) != impl_->handleToIndex.end()) {
        return Result<EditorPanelId>::Err(
            ErrorCode::AlreadyExists,
            "EditorPanelRegistry::Register: stableName hash collision for '" + name + "'",
            duct::ErrorSubsystem::Editor);
    }

    auto record = std::make_unique<PanelRecord>();
    record->id = handle;
    record->stableName = name;
    record->displayTitle = std::string(desc.displayTitle);
    record->dockSlot = desc.defaultDockSlot;
    record->open = desc.openByDefault;
    record->openByDefault = desc.openByDefault;
    record->desc.stableName = record->stableName;
    record->desc.displayTitle = record->displayTitle;
    record->desc.defaultDockSlot = record->dockSlot;
    record->desc.openByDefault = record->openByDefault;
    record->panel = std::move(panel);

    const auto index = impl_->records.size();
    impl_->records.push_back(std::move(record));
    impl_->handleToIndex[handle.value] = index;
    impl_->nameToIndex[impl_->records[index]->stableName] = index;

    return Result<EditorPanelId>::Ok(handle);
}

auto EditorPanelRegistry::Find(std::string_view stableName) const -> Result<EditorPanelId> {
    if (!impl_) {
        return Result<EditorPanelId>::Err(ErrorCode::InvalidData,
                                          "EditorPanelRegistry::Find: unknown stableName",
                                          duct::ErrorSubsystem::Editor);
    }
    const auto it = impl_->nameToIndex.find(std::string(stableName));
    if (it == impl_->nameToIndex.end()) {
        return Result<EditorPanelId>::Err(ErrorCode::InvalidData,
                                          "EditorPanelRegistry::Find: unknown stableName '" +
                                              std::string(stableName) + "'",
                                          duct::ErrorSubsystem::Editor);
    }
    return Result<EditorPanelId>::Ok(impl_->records[it->second]->id);
}

auto EditorPanelRegistry::Get(EditorPanelId id) const noexcept -> IEditorPanel* {
    if (!impl_) {
        return nullptr;
    }
    const auto* record = impl_->FindByHandle(id);
    return record != nullptr ? record->panel.get() : nullptr;
}

auto EditorPanelRegistry::FindDesc(std::string_view stableName) const
    -> Result<const EditorPanelDesc*> {
    if (!impl_) {
        return Result<const EditorPanelDesc*>::Err(
            ErrorCode::InvalidData, "EditorPanelRegistry::FindDesc: unknown stableName",
            duct::ErrorSubsystem::Editor);
    }
    const auto it = impl_->nameToIndex.find(std::string(stableName));
    if (it == impl_->nameToIndex.end()) {
        return Result<const EditorPanelDesc*>::Err(
            ErrorCode::InvalidData,
            "EditorPanelRegistry::FindDesc: unknown stableName '" + std::string(stableName) + "'",
            duct::ErrorSubsystem::Editor);
    }
    return Result<const EditorPanelDesc*>::Ok(&impl_->records[it->second]->desc);
}

auto EditorPanelRegistry::IsOpen(EditorPanelId id) const -> Result<bool> {
    if (!impl_) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "EditorPanelRegistry::IsOpen: unknown panel ID",
                                 duct::ErrorSubsystem::Editor);
    }
    const auto* record = impl_->FindByHandle(id);
    if (record == nullptr) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "EditorPanelRegistry::IsOpen: unknown panel ID",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<bool>::Ok(record->open);
}

auto EditorPanelRegistry::SetOpen(EditorPanelId id, bool open) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorPanelRegistry::SetOpen: unknown panel ID",
                                 duct::ErrorSubsystem::Editor);
    }
    const auto handle = impl_->handleToIndex.find(id.value);
    if (handle == impl_->handleToIndex.end()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorPanelRegistry::SetOpen: unknown panel ID",
                                 duct::ErrorSubsystem::Editor);
    }
    impl_->records[handle->second]->open = open;
    return Result<void>::Ok();
}

auto EditorPanelRegistry::ResetOpenStates() -> Result<void> {
    if (!impl_) {
        return Result<void>::Ok();
    }
    for (auto& record : impl_->records) {
        record->open = record->openByDefault;
    }
    return Result<void>::Ok();
}

auto EditorPanelRegistry::Descriptors() const -> std::vector<EditorPanelDesc> {
    std::vector<EditorPanelDesc> result;
    if (!impl_) {
        return result;
    }
    result.reserve(impl_->records.size());
    for (const auto& record : impl_->records) {
        result.push_back(record->desc);
    }
    return result;
}

auto EditorPanelRegistry::StableLabel(std::string_view stableName) const -> Result<std::string> {
    auto desc = FindDesc(stableName);
    if (desc.IsErr()) {
        return Result<std::string>::Err(std::move(desc).TakeError());
    }
    const auto* panelDesc = desc.Unwrap();
    return Result<std::string>::Ok(std::string(panelDesc->displayTitle) + "###" +
                                   std::string(panelDesc->stableName));
}

auto EditorPanelRegistry::DrawAll(EditorPanelContext& ctx) -> Result<void> {
    if (!impl_) {
        return Result<void>::Ok();
    }
    bool* const previousPanelOpen = ctx.panelOpen;
    for (auto& record : impl_->records) {
        if (!record->open) {
            continue;
        }
        ctx.panelOpen = &record->open;
        auto drawResult = record->panel->Draw(ctx);
        ctx.panelOpen = previousPanelOpen;
        if (drawResult.IsErr()) {
            return drawResult;
        }
    }
    ctx.panelOpen = previousPanelOpen;
    return Result<void>::Ok();
}

} // namespace duct::editor_framework
