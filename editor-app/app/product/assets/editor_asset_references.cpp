#include "editor-app/app/product/editor_asset_references.h"
#include "editor-app/app/workbench/document/editor_scene_file_io.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/ocean.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_database/lighting_bake_package.h"
#include "tools/asset_importer/material_asset_output.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"
#include "tools/asset_manifest_io/gltf_source_description.h"
#include <algorithm>
#include <array>
#include <fstream>
#include <map>
#include <set>

namespace duct::editor {
namespace {

// Dependency files and total reference bytes have separate budgets; scene bytes use
// kMaxSceneFileBytes so opening and reference inspection accept the same scene size.
constexpr std::size_t kMaxReferenceFileBytes = 512U * 1024U * 1024U;
constexpr std::size_t kMaxReferenceScanBytes = 1024U * 1024U * 1024U;

auto InDeletionSet(const std::filesystem::path& path, const std::filesystem::path& source,
                   std::span<const std::filesystem::path> deletionSet) -> bool {
    if (path == source || path == asset_database::SourceMetaPathFor(source) ||
        io::IsPathStrictlyContained(source, path))
        return true;
    return std::ranges::any_of(deletionSet, [&](const auto& root) {
        return path == root || path == asset_database::SourceMetaPathFor(root) ||
               io::IsPathStrictlyContained(root, path);
    });
}
auto ReadReferenceFile(const std::filesystem::path& path,
                       std::size_t limit = kMaxReferenceFileBytes)
    -> Result<std::vector<std::byte>> {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto count = input.tellg();
    if (!input || count < 0 || count > static_cast<std::streamoff>(limit))
        return Result<std::vector<std::byte>>::Err(
            Error(ErrorCode::InvalidState,
                  "Reference file is unreadable or exceeds byte limit: " + path.string(),
                  ErrorSubsystem::Editor));
    std::vector<std::byte> bytes(static_cast<std::size_t>(count));
    input.seekg(0);
    input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!input || input.peek() != std::char_traits<char>::eof())
        return Result<std::vector<std::byte>>::Err(Error(ErrorCode::InvalidState,
                                                         "Reference file changed while reading",
                                                         ErrorSubsystem::Editor));
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}
template <class T>
auto CollectComponentReferences(const ecs::World& world, const core::TypeRegistry& registry,
                                std::vector<core::AssetId>& ids) -> Result<void> {
    DUCT_TRY_ASSIGN(auto type, registry.GetComponentType(T::StaticTypeHash()));
    Result<void> result = Result<void>::Ok();
    world.ForEachEntityWith<const T>([&](ecs::EntityHandle, const T& component) {
        if (result.IsErr())
            return;
        for (const auto& property : type.get().properties) {
            if (property.type != core::PropertyType::AssetId)
                continue;
            auto value = property.template GetValue<core::AssetId>(&component);
            if (value.IsErr()) {
                result = Result<void>::Err(std::move(value).TakeError());
                return;
            }
            if (!value.Unwrap().IsNull())
                ids.push_back(value.Unwrap());
        }
    });
    return result;
}
auto ReferenceFiles(const std::filesystem::path& root, const std::atomic_bool& cancelled)
    -> Result<std::set<std::filesystem::path>> {
    std::set<std::filesystem::path> files;
    std::error_code ec;
    std::filesystem::recursive_directory_iterator it(root, ec), end;
    if (ec)
        return Result<std::set<std::filesystem::path>>::Err(
            Error(ErrorCode::InvalidState, ec.message(), ErrorSubsystem::Editor));
    std::size_t count = 0;
    while (it != end) {
        if (cancelled.load())
            return Result<std::set<std::filesystem::path>>::Err(
                ErrorCode::OperationCancelled, "Reference scan cancelled", ErrorSubsystem::Editor);
        if (++count > 100000)
            return Result<std::set<std::filesystem::path>>::Err(
                Error(ErrorCode::InvalidState, "Reference scan exceeds entry limit",
                      ErrorSubsystem::Editor));
        const auto status = it->symlink_status(ec);
        if (ec || std::filesystem::is_symlink(status))
            return Result<std::set<std::filesystem::path>>::Err(
                Error(ErrorCode::InvalidState,
                      "Reference scan cannot traverse unreadable paths or symbolic links",
                      ErrorSubsystem::Editor));
        const auto path = it->path();
        if (std::filesystem::is_directory(status)) {
            if (path == root / ".git" || path == root / ".duct/trash" ||
                path == root / ".duct/transactions")
                it.disable_recursion_pending();
        } else if (std::filesystem::is_regular_file(status)) {
            if (path != root / ".duct/assets.lock" && path != root / ".duct/asset-transaction.json")
                files.insert(path);
        } else
            return Result<std::set<std::filesystem::path>>::Err(Error(
                ErrorCode::InvalidState, "Reference scan found an unsupported filesystem entry",
                ErrorSubsystem::Editor));
        it.increment(ec);
        if (ec)
            return Result<std::set<std::filesystem::path>>::Err(
                Error(ErrorCode::InvalidState, ec.message(), ErrorSubsystem::Editor));
    }
    return Result<std::set<std::filesystem::path>>::Ok(std::move(files));
}
} // namespace

auto InspectSceneAssetReferences(std::span<const std::byte> bytes)
    -> Result<std::vector<core::AssetId>> {
    if (bytes.size() > kMaxSceneFileBytes)
        return Result<std::vector<core::AssetId>>::Err(
            Error(ErrorCode::InvalidState, "Scene exceeds reference scan byte limit",
                  ErrorSubsystem::Editor));
    core::TypeRegistry registry;
    scene::Serializer serializer(registry);
    ecs::World world;
    scene::World sceneWorld(world);
    DUCT_TRY_ASSIGN(auto loaded, serializer.LoadForEditing(sceneWorld, bytes));
    if (loaded.HasUnknownComponents())
        return Result<std::vector<core::AssetId>>::Err(
            Error(ErrorCode::InvalidState,
                  "Scene contains unknown components; asset references cannot be proven complete",
                  ErrorSubsystem::Editor));
    const std::array supported{scene::Transform::StaticTypeHash(),
                               scene::MeshRenderer::StaticTypeHash(),
                               scene::DirectionalLight::StaticTypeHash(),
                               scene::PointLight::StaticTypeHash(),
                               scene::SpotLight::StaticTypeHash(),
                               scene::RectangleLight::StaticTypeHash(),
                               scene::EnvironmentComponent::StaticTypeHash(),
                               scene::OceanComponent::StaticTypeHash(),
                               scene::ReflectionProbe::StaticTypeHash(),
                               scene::IrradianceVolume::StaticTypeHash()};
    bool complete = true;
    registry.ForEachComponent([&](const auto& type) {
        if (std::ranges::find(supported, type.typeHash) == supported.end())
            complete = false;
    });
    if (!complete)
        return Result<std::vector<core::AssetId>>::Err(
            Error(ErrorCode::InvalidState, "Scene component reference inspection is incomplete",
                  ErrorSubsystem::Editor));
    std::vector<core::AssetId> ids;
    DUCT_TRY(CollectComponentReferences<scene::Transform>(world, registry, ids));
    DUCT_TRY(CollectComponentReferences<scene::MeshRenderer>(world, registry, ids));
    DUCT_TRY(CollectComponentReferences<scene::DirectionalLight>(world, registry, ids));
    DUCT_TRY(CollectComponentReferences<scene::PointLight>(world, registry, ids));
    DUCT_TRY(CollectComponentReferences<scene::SpotLight>(world, registry, ids));
    DUCT_TRY(CollectComponentReferences<scene::RectangleLight>(world, registry, ids));
    DUCT_TRY(CollectComponentReferences<scene::EnvironmentComponent>(world, registry, ids));
    DUCT_TRY(CollectComponentReferences<scene::OceanComponent>(world, registry, ids));
    DUCT_TRY(CollectComponentReferences<scene::ReflectionProbe>(world, registry, ids));
    DUCT_TRY(CollectComponentReferences<scene::IrradianceVolume>(world, registry, ids));
    if (const auto lightmap = sceneWorld.GetBakedLightmapAssetId(); !lightmap.IsNull())
        ids.push_back(lightmap);
    return Result<std::vector<core::AssetId>>::Ok(std::move(ids));
}

auto ValidateProjectAssetRemoval(const std::filesystem::path& root,
                                 const std::filesystem::path& content,
                                 const std::filesystem::path& source,
                                 std::span<const core::AssetId> identities,
                                 std::span<const std::byte> activeScene,
                                 const std::atomic_bool& cancelled,
                                 std::span<const std::filesystem::path> deletionSet,
                                 const std::filesystem::path& activeSceneSource) -> Result<void> {
    auto referenced = [&](core::AssetId id) {
        return std::ranges::find(identities, id) != identities.end();
    };
    auto removed = [&](const std::filesystem::path& path) {
        return InDeletionSet(path, source, deletionSet);
    };
    std::set<std::string> referrers;
    const bool activeSceneInternal = !activeSceneSource.empty() && removed(activeSceneSource);
    if (!activeSceneInternal && !identities.empty()) {
        DUCT_TRY_ASSIGN(auto activeIds, InspectSceneAssetReferences(activeScene));
        if (std::ranges::any_of(activeIds, referenced))
            referrers.insert("The open Scene");
    }
    DUCT_TRY_ASSIGN(auto database, asset_database::LoadOrCreateDatabase(root));
    std::set<std::filesystem::path> ownedArtifacts;
    for (const auto& entry : database.GetEntries()) {
        if (referenced(entry.assetId)) {
            DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(entry.latestOutputPath));
            ownedArtifacts.insert(root / relative);
        }
    }
    DUCT_TRY_ASSIGN(auto files, ReferenceFiles(root, cancelled));
    std::map<std::filesystem::path, core::Sha256Digest> inspected;
    std::size_t total = 0;
    for (const auto& path : files) {
        if (identities.empty() || path.extension() != ".ductmanifest")
            continue;
        DUCT_TRY_ASSIGN(auto bytes, ReadReferenceFile(path));
        total += bytes.size();
        if (total > kMaxReferenceScanBytes)
            return Result<void>::Err(Error(ErrorCode::InvalidState,
                                           "Reference scan exceeds byte limit",
                                           ErrorSubsystem::Editor));
        inspected.emplace(path, core::Sha256(bytes));
        DUCT_TRY_ASSIGN(auto manifest, asset_manifest_io::ParseManifestFromJson(bytes));
        for (const auto& entry : manifest.assets) {
            if (!referenced(entry.assetId))
                continue;
            DUCT_TRY_ASSIGN(auto relativePath, io::PathFromUtf8(entry.path));
            ownedArtifacts.insert((path.parent_path() / relativePath).lexically_normal());
        }
    }
    for (const auto& path : files) {
        if (removed(path))
            continue;
        auto extension = path.extension().string();
        std::ranges::transform(extension, extension.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const bool sceneFile = extension == ".ductscene";
        const bool gltf = extension == ".gltf" || extension == ".glb";
        const bool metadata = extension == ".ductmeta";
        const bool manifest = extension == ".ductmanifest";
        const bool material = extension == ".ductmat";
        const bool bakeRecipe = extension == ".ductbake";
        const bool inContent = io::IsPathContained(content, path);
        if (!sceneFile && !gltf && !metadata && !manifest && !material && !bakeRecipe) {
            constexpr std::array leaves{".bin", ".png", ".jpg",      ".jpeg",    ".tga",    ".bmp",
                                        ".hdr", ".exr", ".ductmesh", ".ducttex", ".ductenv"};
            if (inContent && std::ranges::find(leaves, extension) == leaves.end())
                return Result<void>::Err(
                    Error(ErrorCode::InvalidState,
                          "Unsupported reference-bearing Content file: " + path.string(),
                          ErrorSubsystem::Editor));
            continue;
        }
        // The other supported formats reference AssetIds; a path-only query needs glTF URIs.
        if (identities.empty() && !gltf)
            continue;
        DUCT_TRY_ASSIGN(auto bytes,
                        ReadReferenceFile(path, bakeRecipe
                                                    ? asset_database::kMaxLightingBakeRecipeBytes
                                                    : kMaxReferenceFileBytes));
        total += bytes.size();
        if (total > kMaxReferenceScanBytes)
            return Result<void>::Err(Error(ErrorCode::InvalidState,
                                           "Reference scan exceeds byte limit",
                                           ErrorSubsystem::Editor));
        inspected.emplace(path, core::Sha256(bytes));
        if (sceneFile) {
            DUCT_TRY_ASSIGN(auto ids, InspectSceneAssetReferences(bytes));
            if (std::ranges::any_of(ids, referenced))
                referrers.insert(path.string());
        } else if (bakeRecipe) {
            auto recipe = asset_database::InspectLightingBakeRecipe(bytes);
            if (recipe.IsErr())
                return PropagateError(std::move(recipe).TakeError(),
                                      "Inspect reflection bake recipe (" + path.string() + ")");
            if (referenced(recipe.Unwrap().sourceScene) ||
                std::ranges::any_of(recipe.Unwrap().sourceAssets, referenced))
                referrers.insert(path.string());
        } else if (gltf) {
            DUCT_TRY_ASSIGN(auto description, asset_manifest_io::ParseGltfSourceDescription(bytes));
            for (const auto& uri : description.externalInputUris) {
                DUCT_TRY_ASSIGN(auto input, asset_importer::ResolveTextureUriToFile(path, uri));
                std::error_code ec;
                const bool same = std::filesystem::equivalent(input, source, ec);
                if (ec || same || removed(input))
                    referrers.insert(path.string());
            }
        } else if (metadata) {
            auto sourcePath = path;
            sourcePath.replace_extension();
            DUCT_TRY_ASSIGN(auto meta, asset_database::LoadSourceMeta(sourcePath));
            if (referenced(meta.assetId) ||
                std::ranges::any_of(meta.subassets,
                                    [&](const auto& item) { return referenced(item.second); }))
                referrers.insert(path.string());
        } else if (manifest) {
            DUCT_TRY_ASSIGN(auto parsed, asset_manifest_io::ParseManifestFromJson(bytes));
            for (const auto& dependency : parsed.dependencies)
                if (!referenced(dependency.fromAssetId) && referenced(dependency.toAssetId))
                    referrers.insert(path.string());
        } else if (material && !ownedArtifacts.contains(path)) {
            auto decode = [&]() -> Result<resource::MaterialResource> {
                auto current = resource::Traits<resource::MaterialResource>::LoadFromBytes(bytes);
                if (current.IsOk())
                    return current;
                // Keep the scanner's existing offline migration support; current outputs use
                // the runtime codec. No migration or compatibility is added to runtime loads.
                auto migrated = resource::MigrateMaterialBytesToCurrent(bytes);
                if (migrated.IsErr())
                    return PropagateError(
                        std::move(current).TakeError().WithRelated(std::move(migrated).TakeError()),
                        "Inspect material references (" + path.string() + ")");
                return Result<resource::MaterialResource>::Ok(std::move(migrated).Unwrap().first);
            };
            DUCT_TRY_ASSIGN(auto parsed, decode());
            for (const auto& texture : parsed.TextureRefs())
                if (referenced(texture.binding->texture.assetId))
                    referrers.insert(path.string());
        }
    }
    DUCT_TRY_ASSIGN(auto currentFiles, ReferenceFiles(root, cancelled));
    if (files != currentFiles)
        return Result<void>::Err(Error(ErrorCode::InvalidState,
                                       "Project files changed during reference scan",
                                       ErrorSubsystem::Editor));
    for (const auto& [path, expected] : inspected) {
        DUCT_TRY_ASSIGN(auto current, ReadReferenceFile(path));
        if (core::Sha256(current) != expected)
            return Result<void>::Err(Error(ErrorCode::InvalidState,
                                           "Reference file changed during inspection",
                                           ErrorSubsystem::Editor));
    }
    if (!referrers.empty()) {
        std::string message = "External references prevent removal:";
        for (const auto& referrer : referrers)
            message += " " + referrer;
        return Result<void>::Err(
            Error(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor));
    }
    return Result<void>::Ok();
}
} // namespace duct::editor
