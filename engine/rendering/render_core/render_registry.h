#pragma once

#include "engine/rendering/render_core/render_capabilities.h"
#include "engine/rendering/render_core/render_ids.h"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>

namespace duct::render {

inline constexpr std::uint32_t kRegistryDescriptorVersion = 1;

enum class RegistryLifecycleCompatibility : std::uint8_t {
    RuntimeOnly,
    EditorOnly,
    RuntimeAndEditor,
};

struct RegistryDescriptor {
    RegistryEntryId entryId;
    std::uint32_t descriptorVersion = kRegistryDescriptorVersion;
    std::string extensionDomain;
    std::string declaringModuleId;
    std::string declaringPluginId;
    RegistryLifecycleCompatibility lifecycle =
        RegistryLifecycleCompatibility::RuntimeAndEditor;
    CapabilityRequest capabilityRequirements{};
};

class Registry {
  public:
    [[nodiscard]] auto Register(RegistryDescriptor descriptor) -> Result<void>;

    [[nodiscard]] auto Find(const RegistryEntryId& entryId) const
        -> Result<std::reference_wrapper<const RegistryDescriptor>>;

    [[nodiscard]] auto Size() const noexcept -> std::size_t { return descriptors_.size(); }

  private:
    std::unordered_map<std::string, RegistryDescriptor> descriptors_;
};

[[nodiscard]] auto ValidateRegistryDescriptor(const RegistryDescriptor& descriptor)
    -> Result<void>;

} // namespace duct::render
