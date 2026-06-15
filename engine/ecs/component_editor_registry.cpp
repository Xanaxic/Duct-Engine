#include "engine/ecs/component_editor_registry.h"

#include <string>
#include <utility>

namespace duct::ecs {

auto ComponentEditorRegistry::RegisterAccessor(std::uint64_t typeHash, Accessor accessor)
    -> Result<void> {
    if (typeHash == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ComponentEditorRegistry: typeHash must not be 0");
    }
    if (!accessor) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ComponentEditorRegistry: accessor must not be empty");
    }
    if (accessors_.contains(typeHash)) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "ComponentEditorRegistry: accessor already registered");
    }
    accessors_.emplace(typeHash, std::move(accessor));
    return Result<void>::Ok();
}

auto ComponentEditorRegistry::GetInstance(World& world, EntityHandle entity,
                                          std::uint64_t typeHash) const
    -> Result<MutableComponentInstanceView> {
    auto it = accessors_.find(typeHash);
    if (it == accessors_.end()) {
        return Result<MutableComponentInstanceView>::Err(
            ErrorCode::ComponentTypeNotFound,
            "ComponentEditorRegistry: no accessor registered for type hash");
    }

    auto resolved = it->second(world, entity);
    if (resolved.IsErr()) {
        return Result<MutableComponentInstanceView>::Err(resolved.GetError(),
                                                         std::string(resolved.GetMessage()));
    }

    return Result<MutableComponentInstanceView>::Ok(
        MutableComponentInstanceView{.instance = resolved.Unwrap(), .typeHash = typeHash});
}

auto ComponentEditorRegistry::Contains(std::uint64_t typeHash) const noexcept -> bool {
    return accessors_.contains(typeHash);
}

} // namespace duct::ecs
