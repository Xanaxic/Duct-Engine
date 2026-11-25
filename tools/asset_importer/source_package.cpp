#include "source_package.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/path_codec.h"
#include "gltf_preflight.h"
#include "material_asset_output.h"
#include "source_path_internal.h"
#include "tools/asset_manifest_io/gltf_source_description.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>

namespace duct::asset_importer {
namespace {
constexpr std::size_t kInputChunkBytes = 2U * 1024U * 1024U;
constexpr std::size_t kMaxPackageFiles = 4096;

auto CheckCancellation(const std::atomic_bool& cancelled) -> Result<void> {
    if (cancelled.load(std::memory_order_relaxed))
        return Result<void>::Err(ErrorCode::OperationCancelled, "Asset import cancelled",
                                 ErrorSubsystem::Tooling);
    return Result<void>::Ok();
}

auto StageInput(const std::filesystem::path& source, const std::filesystem::path& relative,
                const std::filesystem::path& staging, std::uint64_t& used,
                std::span<std::byte> buffer, const std::atomic_bool& cancelled)
    -> Result<SourcePackageFile> {
    DUCT_TRY(CheckCancellation(cancelled));
    std::error_code ec;
    const auto kind = std::filesystem::status(source, ec);
    if (ec || !std::filesystem::is_regular_file(kind))
        return Result<SourcePackageFile>::Err(
            ErrorCode::InvalidData, "Asset input is not a regular file: " + source.string(),
            ErrorSubsystem::Tooling);
    const auto size = std::filesystem::file_size(source, ec);
    if (ec || size > kMaxSourceFileBytes)
        return Result<SourcePackageFile>::Err(
            ErrorCode::InvalidData,
            "Asset input exceeds the file limit or cannot be inspected: " + source.string(),
            ErrorSubsystem::Tooling);
    if (size > kMaxSourcePackageBytes - used)
        return Result<SourcePackageFile>::Err(ErrorCode::InvalidData,
                                              "Asset package exceeds the staging byte limit",
                                              ErrorSubsystem::Tooling);
    const auto destination = staging / relative;
    const auto canonicalTarget = std::filesystem::weakly_canonical(destination, ec);
    if (ec || canonicalTarget == source || canonicalTarget != destination)
        return Result<SourcePackageFile>::Err(ErrorCode::InvalidPath,
                                              "Cannot stage an asset input over its source: " +
                                                  source.string(),
                                              ErrorSubsystem::Tooling);

    const auto modified = std::filesystem::last_write_time(source, ec);
    std::ifstream input(source, std::ios::binary);
    if (ec || !input)
        return Result<SourcePackageFile>::Err(ErrorCode::InvalidData,
                                              "Cannot open asset input: " + source.string(),
                                              ErrorSubsystem::Tooling);
    core::Sha256Hasher digest;
    std::uint64_t remaining = size;
    DUCT_TRY(io::WriteBinaryStreamAtomic(
        destination,
        [&](std::span<std::byte> chunk) -> Result<std::size_t> {
            DUCT_TRY(CheckCancellation(cancelled));
            if (remaining == 0) {
                const bool end = input.peek() == std::char_traits<char>::eof() && !input.bad();
                if (!end || std::filesystem::last_write_time(source, ec) != modified || ec)
                    return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                                    "Asset input changed while reading: " +
                                                        source.string(),
                                                    ErrorSubsystem::Tooling);
                return Result<std::size_t>::Ok(0);
            }
            const auto count =
                static_cast<std::size_t>(std::min<std::uint64_t>(remaining, chunk.size()));
            if (!input.read(reinterpret_cast<char*>(chunk.data()),
                            static_cast<std::streamsize>(count)))
                return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                                "Asset input changed or could not be read: " +
                                                    source.string(),
                                                ErrorSubsystem::Tooling);
            digest.Update(chunk.first(count));
            remaining -= count;
            return Result<std::size_t>::Ok(count);
        },
        "Stage asset input", buffer));
    used += size;
    return Result<SourcePackageFile>::Ok({source, relative, size, digest.Digest()});
}
} // namespace

auto CaptureSourcePackage(const std::filesystem::path& source, const std::filesystem::path& staging,
                          const std::atomic_bool& cancelled) -> Result<SourcePackage> {
    DUCT_TRY(CheckCancellation(cancelled));
    std::error_code ec;
    const auto absolute = std::filesystem::canonical(source, ec);
    if (ec)
        return Result<SourcePackage>::Err(ErrorCode::InvalidData,
                                          "Source is unavailable: " + ec.message(),
                                          ErrorSubsystem::Tooling);
    const auto stage = std::filesystem::weakly_canonical(staging, ec);
    if (ec)
        return Result<SourcePackage>::Err(ErrorCode::InvalidPath, "Invalid asset staging path",
                                          ErrorSubsystem::Tooling);
    SourcePackage package;
    package.stagedInput = stage / absolute.filename();
    std::vector<std::byte> buffer(kInputChunkBytes);
    std::uint64_t used = 0;
    DUCT_TRY_ASSIGN(auto root,
                    StageInput(absolute, absolute.filename(), stage, used, buffer, cancelled));
    package.files.push_back(std::move(root));

    const auto extension = detail::LowerExtension(absolute);
    if (extension == ".gltf" || extension == ".glb") {
        DUCT_TRY_ASSIGN(auto json, detail::ReadGltfJson(package.stagedInput));
        DUCT_TRY_ASSIGN(auto description, asset_manifest_io::ParseGltfSourceDescription(
                                              std::as_bytes(std::span{json.data(), json.size()})));
        std::map<std::string, std::filesystem::path> dependencies;
        for (const auto& uri : description.externalInputUris) {
            DUCT_TRY(CheckCancellation(cancelled));
            DUCT_TRY_ASSIGN(auto path, ResolveTextureUriToFile(absolute, uri));
            DUCT_TRY_ASSIGN(auto key,
                            io::PathToGenericUtf8(path.lexically_relative(absolute.parent_path())));
            dependencies.emplace(std::move(key), std::move(path));
        }
        if (dependencies.size() >= kMaxPackageFiles)
            return Result<SourcePackage>::Err(ErrorCode::InvalidData,
                                              "Asset package has too many inputs",
                                              ErrorSubsystem::Tooling);
        package.materialNames = std::move(description.materialNames);
        for (const auto& [key, path] : dependencies) {
            if (path == absolute)
                return Result<SourcePackage>::Err(ErrorCode::InvalidData,
                                                  "Asset source cannot depend on itself",
                                                  ErrorSubsystem::Tooling);
            DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(key));
            DUCT_TRY_ASSIGN(auto file, StageInput(path, relative, stage, used, buffer, cancelled));
            package.files.push_back(std::move(file));
        }
    }
    // Length-delimited locators and digests retain the original package identity. The root
    // locator is anonymous; a move cannot change the artifact identity.
    std::string fingerprint = "duct.gltf-source-package.v1\n";
    for (std::size_t i = 0; i < package.files.size(); ++i) {
        DUCT_TRY_ASSIGN(auto name, io::PathToGenericUtf8(package.files[i].relativePath));
        if (i == 0)
            name.clear();
        fingerprint += std::to_string(name.size()) + ":" + name + ":" +
                       core::FormatSha256Hex(package.files[i].digest) + "\n";
    }
    package.contentHash =
        core::Sha256(std::as_bytes(std::span(fingerprint.data(), fingerprint.size())));
    return Result<SourcePackage>::Ok(std::move(package));
}

auto ValidateSourcePackage(const SourcePackage& package, const std::atomic_bool& cancelled)
    -> Result<void> {
    // A byte comparison preserves detection of same-size edits with unchanged timestamps
    // without hashing any input a second time or retaining the package in RAM.
    std::vector<char> buffer(kInputChunkBytes);
    const auto block = buffer.size() / 2;
    auto* const staged = buffer.data() + block;
    for (const auto& file : package.files) {
        DUCT_TRY(CheckCancellation(cancelled));
        std::ifstream source(file.sourcePath, std::ios::binary);
        std::ifstream captured(package.StagedPath(file), std::ios::binary);
        auto remaining = file.size;
        while (source && captured && remaining != 0) {
            DUCT_TRY(CheckCancellation(cancelled));
            const auto count =
                static_cast<std::streamsize>(std::min<std::uint64_t>(remaining, block));
            source.read(buffer.data(), count);
            captured.read(staged, count);
            if (!source || !captured || std::memcmp(buffer.data(), staged, count) != 0)
                break;
            remaining -= count;
        }
        if (!source || !captured || remaining != 0 ||
            source.peek() != std::char_traits<char>::eof() || source.bad() ||
            captured.peek() != std::char_traits<char>::eof() || captured.bad())
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset source package changed before publication: " +
                                         file.sourcePath.string(),
                                     ErrorSubsystem::Tooling);
    }
    return Result<void>::Ok();
}
} // namespace duct::asset_importer
