#pragma once

#include "engine/core/error/error_code.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace duct::resource::detail {

[[nodiscard]] inline auto SplitPathComponents(std::string_view path)
    -> std::vector<std::string_view> {
    std::vector<std::string_view> components;
    std::size_t start = 0;
    while (start < path.size()) {
        auto slashPos = path.find('/', start);
        if (slashPos == std::string_view::npos) {
            components.push_back(path.substr(start));
            break;
        }
        components.push_back(path.substr(start, slashPos - start));
        start = slashPos + 1;
    }
    return components;
}

[[nodiscard]] inline auto HasEmptyPathComponents(std::string_view path) -> bool {
    if (path.empty()) {
        return true;
    }
    if (path.front() == '/' || path.back() == '/') {
        return true;
    }
    return path.find("//") != std::string_view::npos;
}

[[nodiscard]] inline auto ContainsParentTraversal(std::string_view path) -> bool {
    auto components = SplitPathComponents(path);
    return std::any_of(components.begin(), components.end(),
                       [](std::string_view c) { return c == ".."; });
}

[[nodiscard]] inline auto ValidateVirtualRoot(std::string_view virtualRoot) -> Result<void> {
    if (virtualRoot.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath, "Virtual root must not be empty");
    }
    if (!virtualRoot.starts_with('/')) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Virtual root must start with '/': " + std::string(virtualRoot));
    }
    if (virtualRoot.find('\\') != std::string_view::npos) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Virtual root must not contain backslashes: " +
                                     std::string(virtualRoot));
    }
    if (virtualRoot == "/") {
        return Result<void>::Ok();
    }
    if (ContainsParentTraversal(virtualRoot)) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Virtual root must not contain '..': " + std::string(virtualRoot));
    }
    if (HasEmptyPathComponents(virtualRoot.substr(1))) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Virtual root must not contain empty components: " +
                                     std::string(virtualRoot));
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto JoinVfsPath(std::string_view virtualRoot, std::string_view relPath)
    -> std::string {
    if (virtualRoot.ends_with('/')) {
        std::string result{virtualRoot};
        result.append(relPath);
        return result;
    }
    std::string result{virtualRoot};
    result.push_back('/');
    result.append(relPath);
    return result;
}

[[nodiscard]] inline auto ResolveManifestTypeHash(ManifestAssetKind kind, std::string_view typeName)
    -> Result<std::uint64_t> {
    if (kind == ManifestAssetKind::Mesh) {
        if (typeName != ResourceTraits<MeshResource>::GetTypeName()) {
            return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                              "typeName does not match kind 'mesh': " +
                                                  std::string(typeName));
        }
        return Result<std::uint64_t>::Ok(ResourceTraits<MeshResource>::GetTypeHash());
    }
    if (kind == ManifestAssetKind::Material) {
        if (typeName != ResourceTraits<MaterialResource>::GetTypeName()) {
            return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                              "typeName does not match kind 'material': " +
                                                  std::string(typeName));
        }
        return Result<std::uint64_t>::Ok(ResourceTraits<MaterialResource>::GetTypeHash());
    }
    if (kind == ManifestAssetKind::AlbedoTexture) {
        if (typeName != ResourceTraits<TextureResource>::GetTypeName()) {
            return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                              "typeName does not match kind 'albedo_texture': " +
                                                  std::string(typeName));
        }
        return Result<std::uint64_t>::Ok(ResourceTraits<TextureResource>::GetTypeHash());
    }
    return Result<std::uint64_t>::Err(
        ErrorCode::InvalidData, "unknown kind '" + std::string(ManifestAssetKindName(kind)) + "'");
}

} // namespace duct::resource::detail
