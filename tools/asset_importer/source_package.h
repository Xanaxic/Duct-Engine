#pragma once

#include "engine/core/error/result.h"
#include "engine/core/hash/sha256.h"

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace duct::asset_importer {

struct SourcePackageFile {
    std::filesystem::path sourcePath;
    std::filesystem::path relativePath;
    std::vector<std::byte> bytes;
};

struct SourcePackage {
    std::filesystem::path stagedInput;
    std::vector<SourcePackageFile> files;
    core::Sha256Digest contentHash{};
    std::vector<std::string> materialNames;
};

[[nodiscard]] auto CaptureSourcePackage(const std::filesystem::path& source,
                                        const std::filesystem::path& staging,
                                        const std::atomic_bool& cancelled) -> Result<SourcePackage>;
[[nodiscard]] auto ValidateSourcePackage(const SourcePackage& package,
                                         const std::atomic_bool& cancelled) -> Result<void>;

} // namespace duct::asset_importer
