#include "tools/asset_manifest_io/asset_manifest_json.h"

#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/asset_registry.h"

#include <string>
#include <string_view>
#include <utility>

namespace duct::asset_manifest_io {

namespace {

[[nodiscard]] auto NormalizeManifestVfsPath(std::string_view rawPath) -> std::string {
    std::string normalized;
    normalized.reserve(rawPath.size());

    for (char ch : rawPath) {
        if (ch == '\\') {
            normalized.push_back('/');
        } else {
            normalized.push_back(ch);
        }
    }

    if (normalized.empty() || normalized.front() != '/') {
        normalized.insert(normalized.begin(), '/');
    }

    std::size_t writePos = 1;
    for (std::size_t readPos = 1; readPos < normalized.size(); ++readPos) {
        if (normalized[readPos] == '/' && normalized[writePos - 1] == '/') {
            continue;
        }
        normalized[writePos++] = normalized[readPos];
    }
    normalized.resize(writePos);

    if (normalized.size() > 1 && normalized.back() == '/') {
        normalized.pop_back();
    }

    return normalized;
}

[[nodiscard]] auto DeriveVirtualRootFromManifestPath(std::string_view normalizedPath)
    -> std::string {
    auto lastSlash = normalizedPath.rfind('/');
    if (lastSlash == std::string_view::npos || lastSlash == 0) {
        return "/";
    }
    return std::string(normalizedPath.substr(0, lastSlash));
}

} // namespace

auto LoadAndMountManifest(duct::io::VFS& vfs, duct::resource::AssetRegistry& registry,
                          std::string_view manifestVfsPath,
                          const duct::resource::ManifestMountDesc* overrideDesc,
                          const resource::AssetKindRegistry& kinds)
    -> duct::Result<duct::resource::ManifestMountResult> {
    auto normalizedPath = NormalizeManifestVfsPath(manifestVfsPath);

    if (!normalizedPath.ends_with(".ductmanifest")) {
        return duct::Result<duct::resource::ManifestMountResult>::Err(
            duct::ErrorCode::InvalidPath,
            "Manifest path must end with .ductmanifest: " + normalizedPath,
            duct::ErrorSubsystem::Tooling);
    }

    auto readResult = vfs.ReadBinary(normalizedPath);
    if (readResult.IsErr()) {
        return duct::Result<duct::resource::ManifestMountResult>::Err(
            std::move(readResult).TakeError());
    }

    auto parseResult = ParseManifestFromJson(std::move(readResult).Unwrap(), kinds);
    if (parseResult.IsErr()) {
        return duct::Result<duct::resource::ManifestMountResult>::Err(
            std::move(parseResult).TakeError());
    }
    auto manifest = std::move(parseResult).Unwrap();

    duct::resource::ManifestMountDesc desc;

    if (overrideDesc != nullptr && !overrideDesc->virtualRoot.empty()) {
        desc.virtualRoot = overrideDesc->virtualRoot;
        desc.allowIdempotent = overrideDesc->allowIdempotent;
    } else {
        desc.virtualRoot = DeriveVirtualRootFromManifestPath(normalizedPath);
        desc.allowIdempotent = (overrideDesc != nullptr) ? overrideDesc->allowIdempotent : true;
    }

    return duct::resource::MountAssetManifest(manifest, registry, desc, kinds);
}

} // namespace duct::asset_manifest_io
