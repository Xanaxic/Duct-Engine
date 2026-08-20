#include "editor_pane_registry.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

template <typename T> [[nodiscard]] auto InvalidData(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

template <typename T> [[nodiscard]] auto InvalidState(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto SizeContractValid(const EditorPaneSizeContract& size) noexcept -> bool {
    return std::isfinite(size.ideal) && std::isfinite(size.usableMinimum) &&
           std::isfinite(size.emergencyMinimum) && size.emergencyMinimum > 0.0F &&
           size.usableMinimum >= size.emergencyMinimum && size.ideal >= size.usableMinimum;
}

[[nodiscard]] auto ValidateDescriptor(const EditorPaneDescriptor& descriptor) -> Result<void> {
    if (descriptor.stableKey.Empty()) {
        return InvalidData<void>("Editor pane stable key must be non-empty");
    }
    if (IsReservedEditorPaneStableKey(descriptor.stableKey)) {
        return InvalidData<void>(
            "Viewport and Tool Station are not ordinary panes and cannot be registered");
    }
    if (descriptor.title.empty()) {
        return InvalidData<void>("Editor pane registration requires a title");
    }
    if (!IsValidEditorPaneCategory(descriptor.category)) {
        return InvalidData<void>("Editor pane category must be Utility or Panel");
    }
    if (descriptor.multiplicity != EditorPaneMultiplicity::SinglePerWorkspace) {
        return InvalidData<void>(
            "Registered editor panes currently require single-instance multiplicity");
    }
    if (descriptor.capabilities.canFloat) {
        return InvalidData<void>("Registered editor panes cannot declare floating capability");
    }
    if (!SizeContractValid(descriptor.sizeContract)) {
        return InvalidData<void>(
            "Editor pane size contract requires finite emergency <= usable <= ideal");
    }
    DUCT_TRY_ASSIGN(const auto expectedRegion, EditorPaneCategoryRegion(descriptor.category));
    const auto& placement = descriptor.defaultPlacement;
    if (placement.workspace != EditorWorkspaceKind::Scene ||
        !IsValidEditorDockRegion(placement.region) || placement.region != expectedRegion ||
        placement.region == EditorDockRegion::Documents || !placement.semanticNode.IsValid()) {
        return InvalidData<void>("Editor pane default placement is illegal for its category");
    }
    return Result<void>::Ok();
}

} // namespace

FrozenEditorPaneRegistry::FrozenEditorPaneRegistry(std::vector<EditorPaneRegistryEntry> entries)
    : entries_(std::move(entries)) {
    for (std::size_t index = 0; index < entries_.size(); ++index) {
        byKey_.emplace(entries_[index].descriptor.stableKey.Value(), index);
        byTypeId_.emplace(entries_[index].typeId.Value(), index);
    }
}

FrozenEditorPaneRegistry::FrozenEditorPaneRegistry(FrozenEditorPaneRegistry&&) noexcept = default;
auto FrozenEditorPaneRegistry::operator=(FrozenEditorPaneRegistry&&) noexcept
    -> FrozenEditorPaneRegistry& = default;
FrozenEditorPaneRegistry::~FrozenEditorPaneRegistry() = default;

auto FrozenEditorPaneRegistry::Resolve(const EditorPaneStableKey& key) const
    -> Result<EditorPaneResolvedRegistration> {
    const auto found = byKey_.find(key.Value());
    if (found == byKey_.end()) {
        return InvalidData<EditorPaneResolvedRegistration>(
            "Frozen editor pane registry has no entry for the requested stable key");
    }
    const auto& entry = entries_[found->second];
    return Result<EditorPaneResolvedRegistration>::Ok({.typeId = entry.typeId,
                                                       .descriptor = &entry.descriptor,
                                                       .provider = entry.provider.get()});
}

auto FrozenEditorPaneRegistry::Resolve(EditorPaneTypeId typeId) const
    -> Result<EditorPaneResolvedRegistration> {
    const auto found = byTypeId_.find(typeId.Value());
    if (found == byTypeId_.end()) {
        return InvalidData<EditorPaneResolvedRegistration>(
            "Frozen editor pane registry has no entry for the requested type id");
    }
    const auto& entry = entries_[found->second];
    return Result<EditorPaneResolvedRegistration>::Ok({.typeId = entry.typeId,
                                                       .descriptor = &entry.descriptor,
                                                       .provider = entry.provider.get()});
}

auto EditorPaneRegistry::RegisterPane(EditorPaneRegistration registration) -> Result<void> {
    if (frozen_) {
        return InvalidState<void>("Editor pane registry cannot register after Freeze");
    }
    if (registration.provider == nullptr) {
        return InvalidData<void>("Editor pane registration requires an owned provider");
    }
    DUCT_TRY(ValidateDescriptor(registration.descriptor));
    const auto duplicate = std::ranges::any_of(pending_, [&](const auto& item) {
        return item.descriptor.stableKey == registration.descriptor.stableKey;
    });
    if (duplicate) {
        return InvalidData<void>("Editor pane stable key must be unique");
    }
    pending_.push_back(std::move(registration));
    return Result<void>::Ok();
}

auto EditorPaneRegistry::Freeze() -> Result<FrozenEditorPaneRegistry> {
    if (frozen_) {
        return InvalidState<FrozenEditorPaneRegistry>("Editor pane registry Freeze may run once");
    }
    frozen_ = true;
    std::vector<EditorPaneRegistration> pending = std::move(pending_);
    pending_.clear();
    std::ranges::sort(pending, [](const auto& left, const auto& right) {
        return left.descriptor.stableKey < right.descriptor.stableKey;
    });
    std::vector<EditorPaneRegistryEntry> entries;
    entries.reserve(pending.size());
    std::uint64_t nextType = 1;
    for (auto& item : pending) {
        entries.push_back({.typeId = EditorPaneTypeId{nextType++},
                           .descriptor = std::move(item.descriptor),
                           .provider = std::move(item.provider)});
    }
    return Result<FrozenEditorPaneRegistry>::Ok(FrozenEditorPaneRegistry{std::move(entries)});
}

auto ResolveEditorPaneLayoutContract(const FrozenEditorPaneRegistry& registry,
                                     const EditorPaneStableKey& key)
    -> Result<EditorPaneLayoutContract> {
    if (IsEditorSceneViewportStableKey(key)) {
        return Result<EditorPaneLayoutContract>::Ok(SceneViewportLayoutContract());
    }
    DUCT_TRY_ASSIGN(auto resolved, registry.Resolve(key));
    return Result<EditorPaneLayoutContract>::Ok(LayoutContractFromDescriptor(*resolved.descriptor));
}

} // namespace duct::editor
