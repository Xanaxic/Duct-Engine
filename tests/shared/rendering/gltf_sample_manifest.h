#pragma once

#include "engine/core/error/result.h"

#include <algorithm>
#include <filesystem>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

namespace duct::tests::rendering {

struct GltfSample {
    std::string name;
    std::string tier;
    std::string license;
    std::vector<std::filesystem::path> files;

    [[nodiscard]] auto ModelPath(const std::filesystem::path& root) const -> std::filesystem::path {
        const auto entry = std::find_if(files.begin(), files.end(), [](const auto& path) {
            return path.extension() == ".glb" || path.extension() == ".gltf";
        });
        return root / *entry;
    }

    [[nodiscard]] auto IsGoldenEligible() const -> bool {
        if (tier != "feature" && tier != "standard") {
            return false;
        }
        if (license == "CC-BY-4.0") {
            return true;
        }
        // SciFiHelmet's model LICENSE lists CC0 twice; preserve that expression in the manifest.
        std::string_view remaining = license;
        for (;;) {
            const auto separator = remaining.find(" AND ");
            if (remaining.substr(0, separator) != "CC0-1.0") {
                return false;
            }
            if (separator == std::string_view::npos) {
                return true;
            }
            remaining.remove_prefix(separator + 5);
        }
    }
};

inline void PrintTo(const GltfSample& sample, std::ostream* stream) {
    *stream << sample.name;
}

[[nodiscard]] inline auto CopyGltfSample(const GltfSample& sample,
                                         const std::filesystem::path& root,
                                         const std::filesystem::path& destination)
    -> Result<std::filesystem::path> {
    const auto model = sample.ModelPath({});
    for (const auto& file : sample.files) {
        const auto target = destination / file.lexically_relative(model.parent_path());
        std::error_code error;
        std::filesystem::create_directories(target.parent_path(), error);
        if (!error) {
            std::filesystem::copy_file(root / file, target,
                                       std::filesystem::copy_options::overwrite_existing, error);
        }
        if (error) {
            return Result<std::filesystem::path>::Err(
                ErrorCode::PlatformFailure,
                "Copying sample file " + file.generic_string() + " failed: " + error.message(),
                ErrorSubsystem::IO);
        }
    }
    return Result<std::filesystem::path>::Ok(destination / model.filename());
}

} // namespace duct::tests::rendering
