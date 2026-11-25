#pragma once

#include "engine/core/error/result.h"
#include "engine/core/hash/sha256.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace duct::asset_importer {

inline constexpr std::uint64_t kMaxSourceFileBytes = 512ULL * 1024 * 1024;
inline constexpr std::uint64_t kMaxSourcePackageBytes = 8ULL * 1024 * 1024 * 1024;

struct SourcePackageFile {
    std::filesystem::path sourcePath;
    std::filesystem::path relativePath;
    std::uint64_t size = 0;
    core::Sha256Digest digest{};
};

struct SourcePackage {
    std::filesystem::path stagedInput;
    std::vector<SourcePackageFile> files;
    core::Sha256Digest contentHash{};
    std::vector<std::string> materialNames;

    [[nodiscard]] auto StagedPath(const SourcePackageFile& file) const -> std::filesystem::path {
        return stagedInput.parent_path() / file.relativePath;
    }
};

[[nodiscard]] auto CaptureSourcePackage(const std::filesystem::path& source,
                                        const std::filesystem::path& staging,
                                        const std::atomic_bool& cancelled) -> Result<SourcePackage>;
[[nodiscard]] auto ValidateSourcePackage(const SourcePackage& package,
                                         const std::atomic_bool& cancelled) -> Result<void>;

} // namespace duct::asset_importer
