#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace duct::asset_manifest_io {
struct EnvironmentSourceAttribution {
    std::optional<std::string> url;
    std::optional<std::string> license;
};

struct EnvironmentMetadata {
    std::string input;
    std::string inputSha256;
    std::string output;
    std::string outputSha256;
    std::string encoderProfile;
    std::uint32_t envSize;
    std::uint32_t envMips;
    std::uint32_t irradianceSize;
    std::uint32_t irradianceSamples;
    std::uint32_t prefilterSize;
    std::uint32_t prefilterMips;
    std::uint32_t prefilterSamples;
};

// Preserve attribution only when an existing sidecar describes the identical HDR input.
[[nodiscard]] auto ReadEnvironmentSourceAttribution(const std::filesystem::path& path,
                                                    std::string_view inputSha256)
    -> Result<EnvironmentSourceAttribution>;
[[nodiscard]] auto SerializeEnvironmentMetadata(const EnvironmentMetadata& metadata,
                                                const EnvironmentSourceAttribution& attribution)
    -> std::string;
[[nodiscard]] auto WriteEnvironmentMetadata(const std::filesystem::path& path,
                                            const EnvironmentMetadata& metadata,
                                            const EnvironmentSourceAttribution& attribution)
    -> Result<void>;
} // namespace duct::asset_manifest_io
