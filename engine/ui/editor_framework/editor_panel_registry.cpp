#include "engine/ui/editor_framework/editor_panel_registry.h"

#include "engine/core/error/error_code.h"
#include "engine/core/hash/stable_type_hash.h"

#include <imgui.h>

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
                                          "EditorPanelRegistry::Register: null panel");
    }
    const EditorPanelDesc& desc = panel->Desc();
    if (desc.stableName.empty()) {
        return Result<EditorPanelId>::Err(ErrorCode::InvalidData,
                                          "EditorPanelRegistry::Register: empty stableName");
    }
    if (desc.displayTitle.empty()) {
        return Result<EditorPanelId>::Err(ErrorCode::InvalidData,
                                          "EditorPanelRegistry::Register: empty displayTitle");
    }

    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }

    const auto name = std::string(desc.stableName);
    if (impl_->nameToIndex.find(name) != impl_->nameToIndex.end()) {
        return Result<EditorPanelId>::Err(ErrorCode::AlreadyExists,
                                          "EditorPanelRegistry::Register: duplicate stableName '" +
                                              name + "'");
    }

    const auto handle = EditorPanelId{core::StableTypeHash(desc.stableName)};
    if (handle.value == 0) {
        return Result<EditorPanelId>::Err(ErrorCode::InvalidData,
                                          "EditorPanelRegistry::Register: stableName hashed to 0");
    }
    if (impl_->handleToIndex.find(handle.value) != impl_->handleToIndex.end()) {
        return Result<EditorPanelId>::Err(
            ErrorCode::AlreadyExists,
            "EditorPanelRegistry::Register: stableName hash collision for '" + name + "'");
    }

    auto record = std::make_unique<PanelRecord>();
    record->id = handle;
    record->stableName = name;
    record->displayTitle = std::string(desc.displayTitle);
    record->dockSlot = desc.defaultDockSlot;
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
                                          "EditorPanelRegistry::Find: unknown stableName");
    }
    const auto it = impl_->nameToIndex.find(std::string(stableName));
    if (it == impl_->nameToIndex.end()) {
        return Result<EditorPanelId>::Err(ErrorCode::InvalidData,
                                          "EditorPanelRegistry::Find: unknown stableName '" +
                                              std::string(stableName) + "'");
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
            ErrorCode::InvalidData, "EditorPanelRegistry::FindDesc: unknown stableName");
    }
    const auto it = impl_->nameToIndex.find(std::string(stableName));
    if (it == impl_->nameToIndex.end()) {
        return Result<const EditorPanelDesc*>::Err(
            ErrorCode::InvalidData,
            "EditorPanelRegistry::FindDesc: unknown stableName '" + std::string(stableName) + "'");
    }
    return Result<const EditorPanelDesc*>::Ok(&impl_->records[it->second]->desc);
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
        return Result<std::string>::Err(desc.GetError(), std::string(desc.GetMessage()));
    }
    const auto* panelDesc = desc.Unwrap();
    return Result<std::string>::Ok(std::string(panelDesc->displayTitle) + "###" +
                                   std::string(panelDesc->stableName));
}

auto EditorPanelRegistry::DrawAll(EditorPanelContext& ctx) -> Result<void> {
    if (!impl_) {
        return Result<void>::Ok();
    }
    // Each panel owns its own ImGui::Begin/End (using its stable label
    // "Title###stableName"). The registry only iterates and delegates Draw.
    for (auto& record : impl_->records) {
        auto drawResult = record->panel->Draw(ctx);
        if (drawResult.IsErr()) {
            return drawResult;
        }
    }
    return Result<void>::Ok();
}

// ---- PlannedStubPanel ----

PlannedStubPanel::PlannedStubPanel(EditorPanelDesc desc, std::string_view futureOwnerTarget,
                                   std::string_view futureDependencies)
    : stableName_(desc.stableName), displayTitle_(desc.displayTitle),
      futureOwnerTarget_(futureOwnerTarget), futureDependencies_(futureDependencies) {
    desc_.stableName = stableName_;
    desc_.displayTitle = displayTitle_;
    desc_.defaultDockSlot = desc.defaultDockSlot;
    desc_.openByDefault = desc.openByDefault;
}

auto PlannedStubPanel::Desc() const noexcept -> const EditorPanelDesc& {
    return desc_;
}

auto PlannedStubPanel::Draw(EditorPanelContext& /*ctx*/) -> Result<void> {
    const std::string label = displayTitle_ + "###" + stableName_;
    ImGui::Begin(label.c_str());
    ImGui::TextDisabled("Not implemented");
    if (!futureOwnerTarget_.empty()) {
        ImGui::Text("Owner target: %s", futureOwnerTarget_.c_str());
    }
    if (!futureDependencies_.empty()) {
        ImGui::TextDisabled("Required dependencies: %s", futureDependencies_.c_str());
    }
    ImGui::End();
    return Result<void>::Ok();
}

} // namespace duct::editor_framework
