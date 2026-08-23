#include "editor_pane_registry.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

template <typename Value> [[nodiscard]] auto InvalidData(std::string message) -> Result<Value> {
    return Result<Value>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

template <typename Value> [[nodiscard]] auto InvalidState(std::string message) -> Result<Value> {
    return Result<Value>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] constexpr auto CapabilitiesAreKnown(EditorPaneCapabilities capabilities) noexcept
    -> bool {
    constexpr auto knownCapabilities = EditorPaneCapabilities::Close | EditorPaneCapabilities::Tab |
                                       EditorPaneCapabilities::Split |
                                       EditorPaneCapabilities::Float;
    const auto unknownBits =
        static_cast<std::uint8_t>(capabilities) &
        static_cast<std::uint8_t>(~static_cast<std::uint8_t>(knownCapabilities));
    return unknownBits == 0;
}

[[nodiscard]] auto ExtentIsFiniteAndPositive(const EditorPaneLogicalExtent& extent) noexcept
    -> bool {
    return std::isfinite(extent.width) && std::isfinite(extent.height) && extent.width > 0.0F &&
           extent.height > 0.0F;
}

[[nodiscard]] constexpr auto ExtentFitsWithin(const EditorPaneLogicalExtent& inner,
                                              const EditorPaneLogicalExtent& outer) noexcept
    -> bool {
    return inner.width <= outer.width && inner.height <= outer.height;
}

[[nodiscard]] auto SizeContractIsValid(const EditorPaneSizeContract& contract) noexcept -> bool {
    return ExtentIsFiniteAndPositive(contract.ideal) &&
           ExtentIsFiniteAndPositive(contract.usableMinimum) &&
           ExtentIsFiniteAndPositive(contract.emergencyMinimum) &&
           ExtentFitsWithin(contract.emergencyMinimum, contract.usableMinimum) &&
           ExtentFitsWithin(contract.usableMinimum, contract.ideal);
}

[[nodiscard]] auto ValidateDescriptor(const EditorPaneDescriptor& descriptor) -> Result<void> {
    if (descriptor.stableKey.value.empty()) {
        return InvalidData<void>("Editor pane stable key must be non-empty");
    }
    if (descriptor.title.empty()) {
        return InvalidData<void>("Editor pane title must be non-empty");
    }
    if (descriptor.category != EditorPaneCategory::Utility &&
        descriptor.category != EditorPaneCategory::Panel) {
        return InvalidData<void>("Editor pane category must be Utility or Panel");
    }
    if (static_cast<std::size_t>(descriptor.icon) >= ui_theme::kEditorIconRoleCount) {
        return InvalidData<void>("Editor pane icon role is invalid");
    }
    if (!CapabilitiesAreKnown(descriptor.capabilities)) {
        return InvalidData<void>("Editor pane capabilities contain an unknown value");
    }
    if (!SizeContractIsValid(descriptor.sizeContract)) {
        return InvalidData<void>(
            "Editor pane size contract requires finite positive emergency, usable, and ideal "
            "extents in ascending order");
    }
    if (descriptor.provider == nullptr) {
        return InvalidData<void>("Editor pane descriptor requires a provider");
    }
    return Result<void>::Ok();
}

} // namespace

FrozenEditorPaneRegistry::FrozenEditorPaneRegistry(std::vector<EditorPaneDescriptor> descriptors)
    : descriptors_(std::move(descriptors)) {
    descriptorIndexByKey_.reserve(descriptors_.size());
    for (std::size_t index = 0; index < descriptors_.size(); ++index) {
        descriptorIndexByKey_.emplace(descriptors_[index].stableKey.value, index);
    }
}

auto FrozenEditorPaneRegistry::Find(const EditorPaneStableKey& stableKey) const
    -> Result<std::reference_wrapper<const EditorPaneDescriptor>> {
    const auto found = descriptorIndexByKey_.find(stableKey.value);
    if (found == descriptorIndexByKey_.end()) {
        return InvalidData<std::reference_wrapper<const EditorPaneDescriptor>>(
            "Frozen editor pane registry does not contain the requested stable key");
    }
    return Result<std::reference_wrapper<const EditorPaneDescriptor>>::Ok(
        std::cref(descriptors_[found->second]));
}

auto EditorPaneRegistry::RegisterPane(EditorPaneDescriptor descriptor) -> Result<void> {
    if (frozen_) {
        return InvalidState<void>("Editor pane registry is frozen");
    }
    auto valid = ValidateDescriptor(descriptor);
    if (valid.IsErr()) {
        return valid;
    }
    const auto duplicate = std::ranges::any_of(descriptors_, [&](const auto& registered) {
        return registered.stableKey == descriptor.stableKey;
    });
    if (duplicate) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "Editor pane stable key is already registered",
                                 ErrorSubsystem::Editor);
    }
    descriptors_.push_back(std::move(descriptor));
    return Result<void>::Ok();
}

auto EditorPaneRegistry::Freeze() -> Result<FrozenEditorPaneRegistry> {
    if (frozen_) {
        return InvalidState<FrozenEditorPaneRegistry>("Editor pane registry is already frozen");
    }
    frozen_ = true;
    return Result<FrozenEditorPaneRegistry>::Ok(FrozenEditorPaneRegistry(std::move(descriptors_)));
}

} // namespace duct::editor
