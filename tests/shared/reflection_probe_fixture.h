#pragma once

#include "engine/resource/resource_types/reflection_probe_resource.h"

#include <filesystem>
#include <fstream>
#include <iterator>

namespace duct::tests {
inline auto ReadReflectionProbeFixture(std::string_view name)
    -> Result<resource::ReflectionProbeResource> {
    const auto path = std::filesystem::path(DUCT_REFLECTION_FIXTURE_DIR) / name;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return Result<resource::ReflectionProbeResource>::Err(
            ErrorCode::FileNotFound, "Cannot open reflection fixture: " + path.string(),
            ErrorSubsystem::Resource);
    }
    const std::string bytes{std::istreambuf_iterator<char>{file}, {}};
    return resource::Traits<resource::ReflectionProbeResource>::LoadFromBytes(
        std::as_bytes(std::span{bytes.data(), bytes.size()}));
}
} // namespace duct::tests
