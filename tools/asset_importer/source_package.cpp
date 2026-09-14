#include "source_package.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/path_codec.h"
#include "material_asset_output.h"

#include "tools/asset_manifest_io/gltf_source_description.h"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <map>
#include <string>

namespace duct::asset_importer {
namespace {
constexpr std::size_t kMaxInputBytes = 512U * 1024U * 1024U;
constexpr std::size_t kMaxPackageFiles = 4096;

auto CheckCancellation(const std::atomic_bool& cancelled) -> Result<void> {
    if (cancelled.load())
        return Result<void>::Err(ErrorCode::OperationCancelled, "Asset import cancelled",
                                 ErrorSubsystem::Tooling);
    return Result<void>::Ok();
}

auto ReadInput(const std::filesystem::path& path) -> Result<std::vector<std::byte>> {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto count = input.tellg();
    if (!input || count < 0 || static_cast<std::uintmax_t>(count) > kMaxInputBytes)
        return Result<std::vector<std::byte>>::Err(
            Error(ErrorCode::InvalidData, "Cannot read bounded asset input: " + path.string(),
                  ErrorSubsystem::Tooling));
    std::vector<std::byte> bytes(static_cast<std::size_t>(count));
    input.seekg(0);
    input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!input || input.peek() != std::char_traits<char>::eof())
        return Result<std::vector<std::byte>>::Err(
            Error(ErrorCode::InvalidData, "Asset input changed while reading: " + path.string(),
                  ErrorSubsystem::Tooling));
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}

} // namespace

auto CaptureSourcePackage(const std::filesystem::path& source, const std::filesystem::path& staging,
                          const std::atomic_bool& cancelled) -> Result<SourcePackage> {
    DUCT_TRY(CheckCancellation(cancelled));
    std::error_code ec;
    const auto absolute = std::filesystem::canonical(source, ec);
    if (ec)
        return Result<SourcePackage>::Err(Error(ErrorCode::InvalidData,
                                                "Source is unavailable: " + ec.message(),
                                                ErrorSubsystem::Tooling));
    DUCT_TRY_ASSIGN(auto rootBytes, ReadInput(absolute));
    SourcePackage package;
    package.stagedInput = staging / absolute.filename();
    package.files.push_back({absolute, absolute.filename(), std::move(rootBytes)});
    auto extension = absolute.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char value) {
        return static_cast<char>(std::tolower(value));
    });
    if (extension != ".ductscene") {
        DUCT_TRY_ASSIGN(auto description,
                        asset_manifest_io::ParseGltfSourceDescription(package.files.front().bytes));
        std::map<std::string, std::filesystem::path> dependencies;
        for (const auto& uri : description.externalInputUris) {
            DUCT_TRY_ASSIGN(auto path, ResolveTextureUriToFile(absolute, uri));
            DUCT_TRY_ASSIGN(auto key,
                            io::PathToGenericUtf8(path.lexically_relative(absolute.parent_path())));
            dependencies.emplace(std::move(key), std::move(path));
        }
        if (dependencies.size() >= kMaxPackageFiles)
            return Result<SourcePackage>::Err(Error(ErrorCode::InvalidData,
                                                    "Asset package has too many inputs",
                                                    ErrorSubsystem::Tooling));
        package.materialNames = std::move(description.materialNames);
        std::size_t total = package.files.front().bytes.size();
        for (const auto& [key, path] : dependencies) {
            DUCT_TRY(CheckCancellation(cancelled));
            if (path == absolute)
                return Result<SourcePackage>::Err(Error(ErrorCode::InvalidData,
                                                        "Asset source cannot depend on itself",
                                                        ErrorSubsystem::Tooling));
            DUCT_TRY_ASSIGN(auto bytes, ReadInput(path));
            total += bytes.size();
            if (total > 2ULL * kMaxInputBytes)
                return Result<SourcePackage>::Err(Error(ErrorCode::InvalidData,
                                                        "Asset package exceeds byte limit",
                                                        ErrorSubsystem::Tooling));
            DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(key));
            package.files.push_back({path, std::move(relative), std::move(bytes)});
        }
    }
    // Length-delimited locators and content digests define the complete input package.
    std::string fingerprint = "duct.gltf-source-package.v1\n";
    for (const auto& file : package.files) {
        DUCT_TRY(CheckCancellation(cancelled));
        DUCT_TRY_ASSIGN(auto key, io::PathToGenericUtf8(file.relativePath));
        // The root locator is not part of its content identity; moving it preserves artifacts.
        if (&file == &package.files.front())
            key.clear();
        fingerprint += std::to_string(key.size()) + ":" + key + ":" +
                       core::FormatSha256Hex(core::Sha256(file.bytes)) + "\n";
        DUCT_TRY(io::WriteBinaryFileAtomic(staging / file.relativePath, file.bytes,
                                           "Stage asset input"));
    }
    package.contentHash =
        core::Sha256(std::as_bytes(std::span(fingerprint.data(), fingerprint.size())));
    DUCT_TRY(ValidateSourcePackage(package, cancelled));
    return Result<SourcePackage>::Ok(std::move(package));
}

auto ValidateSourcePackage(const SourcePackage& package, const std::atomic_bool& cancelled)
    -> Result<void> {
    for (const auto& file : package.files) {
        DUCT_TRY(CheckCancellation(cancelled));
        DUCT_TRY_ASSIGN(auto current, ReadInput(file.sourcePath));
        if (current != file.bytes)
            return Result<void>::Err(Error(ErrorCode::InvalidData,
                                           "Asset source package changed before publication: " +
                                               file.sourcePath.string(),
                                           ErrorSubsystem::Tooling));
    }
    return Result<void>::Ok();
}
} // namespace duct::asset_importer
