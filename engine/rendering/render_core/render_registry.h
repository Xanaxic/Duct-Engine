#pragma once

#include "engine/rendering/render_core/render_capabilities.h"
#include "engine/rendering/render_core/render_ids.h"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>

namespace duct::render {

inline constexpr std::uint32_t kRenderRegistryDescriptorVersion = 1;

enum class RenderRegistryLifecycleCompatibility : std::uint8_t {
    RuntimeOnly,
    EditorOnly,
    RuntimeAndEditor,
};

struct RenderRegistryDescriptor {
    RenderRegistryEntryId entryId;
    std::uint32_t descriptorVersion = kRenderRegistryDescriptorVersion;
    std::string extensionDomain;
    std::string declaringModuleId;
    std::string declaringPluginId;
    RenderRegistryLifecycleCompatibility lifecycle =
        RenderRegistryLifecycleCompatibility::RuntimeAndEditor;
    RenderCapabilityRequest capabilityRequirements{};
};

class RenderRegistry {
  public:
    [[nodiscard]] auto Register(RenderRegistryDescriptor descriptor) -> Result<void>;

    [[nodiscard]] auto Find(const RenderRegistryEntryId& entryId) const
        -> Result<std::reference_wrapper<const RenderRegistryDescriptor>>;

    [[nodiscard]] auto Size() const noexcept -> std::size_t { return descriptors_.size(); }

  private:
    std::unordered_map<std::string, RenderRegistryDescriptor> descriptors_;
};

[[nodiscard]] auto ValidateRenderRegistryDescriptor(const RenderRegistryDescriptor& descriptor)
    -> Result<void>;

} // namespace duct::render
