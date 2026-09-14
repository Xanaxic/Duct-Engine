#include "editor_pane_registry.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] constexpr auto CapabilitiesAreKnown(PaneCapabilities capabilities) noexcept -> bool {
    constexpr auto knownCapabilities = PaneCapabilities::Close | PaneCapabilities::Tab |
                                       PaneCapabilities::Split | PaneCapabilities::Float;
    const auto unknownBits =
        static_cast<std::uint8_t>(capabilities) &
        static_cast<std::uint8_t>(~static_cast<std::uint8_t>(knownCapabilities));
    return unknownBits == 0;
}

[[nodiscard]] auto ValidateDescriptor(const PaneDescriptor& descriptor) -> Result<void> {
    if (descriptor.stableKey.value.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Editor pane stable key must be non-empty",
                                 ErrorSubsystem::Editor);
    }
    if (descriptor.title.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Editor pane title must be non-empty",
                                 ErrorSubsystem::Editor);
    }
    if (descriptor.category != PaneCategory::Utility &&
        descriptor.category != PaneCategory::Panel) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor pane category must be Utility or Panel",
                                 ErrorSubsystem::Editor);
    }
    if (static_cast<std::size_t>(descriptor.icon) >= ui_theme::kEditorIconRoleCount) {
        return Result<void>::Err(ErrorCode::InvalidData, "Editor pane icon role is invalid",
                                 ErrorSubsystem::Editor);
    }
    if (!CapabilitiesAreKnown(descriptor.capabilities)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor pane capabilities contain an unknown value",
                                 ErrorSubsystem::Editor);
    }
    if (!workspace::IsValidSizeContract(descriptor.sizeContract)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Editor pane size contract requires finite positive emergency, usable, and ideal "
            "extents in ascending order",
            ErrorSubsystem::Editor);
    }
    if (descriptor.provider == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor pane descriptor requires a provider",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

FrozenPaneRegistry::FrozenPaneRegistry(std::vector<PaneDescriptor> descriptors)
    : descriptors_(std::move(descriptors)) {
    descriptorIndexByKey_.reserve(descriptors_.size());
    for (std::size_t index = 0; index < descriptors_.size(); ++index) {
        descriptorIndexByKey_.emplace(descriptors_[index].stableKey.value, index);
    }
}

auto FrozenPaneRegistry::Find(const PaneStableKey& stableKey) const
    -> Result<std::reference_wrapper<const PaneDescriptor>> {
    const auto found = descriptorIndexByKey_.find(stableKey.value);
    if (found == descriptorIndexByKey_.end()) {
        return Result<std::reference_wrapper<const PaneDescriptor>>::Err(
            ErrorCode::InvalidData,
            "Frozen editor pane registry does not contain the requested stable key",
            ErrorSubsystem::Editor);
    }
    return Result<std::reference_wrapper<const PaneDescriptor>>::Ok(
        std::cref(descriptors_[found->second]));
}

auto PaneRegistry::RegisterPane(PaneDescriptor descriptor) -> Result<void> {
    if (frozen_) {
        return Result<void>::Err(ErrorCode::InvalidState, "Editor pane registry is frozen",
                                 ErrorSubsystem::Editor);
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

auto PaneRegistry::Freeze() -> Result<FrozenPaneRegistry> {
    if (frozen_) {
        return Result<FrozenPaneRegistry>::Err(ErrorCode::InvalidState,
                                               "Editor pane registry is already frozen",
                                               ErrorSubsystem::Editor);
    }
    frozen_ = true;
    return Result<FrozenPaneRegistry>::Ok(FrozenPaneRegistry(std::move(descriptors_)));
}

} // namespace duct::editor
