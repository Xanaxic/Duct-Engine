#include "component_snapshot.h"

namespace duct::ecs {

ErasedComponentBlob::~ErasedComponentBlob() = default;
ErasedComponentBlob::ErasedComponentBlob(ErasedComponentBlob&&) noexcept = default;
auto ErasedComponentBlob::operator=(ErasedComponentBlob&&) noexcept
    -> ErasedComponentBlob& = default;

auto ErasedComponentBlob::Data() const noexcept -> const void* {
    return value_ == nullptr ? nullptr : value_->Data();
}

auto ComponentSnapshotRegistry::Contains(ComponentTypeId type) const noexcept -> bool {
    return entries_.find(type) != entries_.end();
}

auto ComponentSnapshotRegistry::GetDiagnosticName(ComponentTypeId type) const noexcept
    -> std::optional<std::string_view> {
    const auto found = entries_.find(type);
    if (found == entries_.end()) {
        return std::nullopt;
    }
    return found->second.diagnosticName;
}

auto ComponentSnapshotRegistry::Clone(ComponentTypeId type, const void* instance) const
    -> Result<ErasedComponentBlob> {
    const auto found = entries_.find(type);
    if (found == entries_.end()) {
        return Result<ErasedComponentBlob>::Err(
            ErrorCode::ComponentTypeNotFound,
            "No component snapshot codec is registered for ComponentTypeId " + std::to_string(type),
            duct::ErrorSubsystem::ECS);
    }
    return found->second.capture(instance);
}

auto ComponentSnapshotRegistry::Restore(World& world, EntityHandle entity,
                                        const ErasedComponentBlob& blob) const -> Result<void> {
    const auto found = entries_.find(blob.Type());
    if (found == entries_.end()) {
        return Result<void>::Err(ErrorCode::ComponentTypeNotFound,
                                 "No component snapshot codec is registered for ComponentTypeId " +
                                     std::to_string(blob.Type()),
                                 duct::ErrorSubsystem::ECS);
    }
    if (!world.IsEntityValid(entity)) {
        return Result<void>::Err(ErrorCode::EntityNotFound,
                                 "Cannot restore a component onto an invalid entity",
                                 duct::ErrorSubsystem::ECS);
    }
    return found->second.restore(world, entity, blob);
}

} // namespace duct::ecs
