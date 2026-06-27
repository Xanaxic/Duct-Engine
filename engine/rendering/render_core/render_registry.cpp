#include "render_registry.h"

#include "engine/core/error/error_code.h"

namespace duct::render {

auto ValidateRenderRegistryDescriptor(const RenderRegistryDescriptor& descriptor) -> Result<void> {
    if (!IsValid(descriptor.entryId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderRegistryDescriptor: entryId must be non-empty");
    }
    if (descriptor.descriptorVersion != kRenderRegistryDescriptorVersion) {
        return Result<void>::Err(ErrorCode::SchemaVersionMismatch,
                                 "RenderRegistryDescriptor '" + descriptor.entryId.value +
                                     "': incompatible descriptor version " +
                                     std::to_string(descriptor.descriptorVersion));
    }
    if (descriptor.extensionDomain.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderRegistryDescriptor '" + descriptor.entryId.value +
                                     "': extensionDomain must be non-empty");
    }
    if (descriptor.declaringModuleId.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderRegistryDescriptor '" + descriptor.entryId.value +
                                     "': declaringModuleId must be non-empty");
    }
    if (descriptor.declaringPluginId.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderRegistryDescriptor '" + descriptor.entryId.value +
                                     "': declaringPluginId must be non-empty");
    }
    return Result<void>::Ok();
}

auto RenderRegistry::Register(RenderRegistryDescriptor descriptor) -> Result<void> {
    if (auto validation = ValidateRenderRegistryDescriptor(descriptor); validation.IsErr()) {
        return validation;
    }
    const std::string key = descriptor.entryId.value;
    if (descriptors_.contains(key)) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "RenderRegistry: duplicate descriptor id '" + key + "'");
    }
    descriptors_.emplace(key, std::move(descriptor));
    return Result<void>::Ok();
}

auto RenderRegistry::Find(const RenderRegistryEntryId& entryId) const
    -> Result<std::reference_wrapper<const RenderRegistryDescriptor>> {
    const auto it = descriptors_.find(entryId.value);
    if (it == descriptors_.end()) {
        return Result<std::reference_wrapper<const RenderRegistryDescriptor>>::Err(
            ErrorCode::InvalidData, "RenderRegistry: descriptor not found '" + entryId.value + "'");
    }
    return Result<std::reference_wrapper<const RenderRegistryDescriptor>>::Ok(
        std::cref(it->second));
}

} // namespace duct::render
