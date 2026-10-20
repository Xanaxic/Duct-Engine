#include "reflection_bake_package.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"

#include "tools/asset_database/asset_database.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>
#include <unordered_map>

namespace duct::asset_database {
namespace {
using Json = nlohmann::ordered_json;
auto Bytes(const Json& value) -> Result<std::vector<std::byte>> {
    auto text = value.dump(2) + "\n";
    if (text.size() > kMaxReflectionBakeRecipeBytes)
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData, "Reflection recipe exceeds 1 MiB", ErrorSubsystem::Tooling);
    std::vector<std::byte> bytes(text.size());
    std::memcpy(bytes.data(), text.data(), text.size());
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}
auto Recipe(const ReflectionBakeTarget& target) -> Json {
    return {{"schemaVersion", 1},
            {"sourceScene", core::FormatGuid(target.sourceScene)},
            {"probeId", core::FormatGuid(target.probeId)}};
}
auto RecipePath(const std::filesystem::path& root, const std::filesystem::path& content,
                const std::filesystem::path& recipe) -> Result<std::filesystem::path> {
    std::error_code ec;
    const auto absolute =
        std::filesystem::weakly_canonical(recipe.is_absolute() ? recipe : content / recipe, ec);
    const auto relative = absolute.lexically_relative(content);
    if (ec || relative.empty() || relative.is_absolute() || io::ContainsParentTraversal(relative) ||
        absolute.extension() != ".ductbake")
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, "Bake recipes must be .ductbake files inside project Content",
            ErrorSubsystem::Tooling);
    const auto projectRelative = absolute.lexically_relative(root);
    if (projectRelative.empty() || projectRelative.is_absolute() ||
        io::ContainsParentTraversal(projectRelative))
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "Bake Content must belong to the project",
                                                  ErrorSubsystem::Tooling);
    return Result<std::filesystem::path>::Ok(absolute);
}

auto ValidateRecipe(const std::filesystem::path& absolute, const ReflectionBakeTarget& target)
    -> Result<void> {
    std::ifstream input(absolute, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (!input || size < 0 || size > static_cast<std::streamoff>(kMaxReflectionBakeRecipeBytes))
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Reflection recipe is missing, unreadable or exceeds 1 MiB",
                                 ErrorSubsystem::Tooling);
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    input.read(reinterpret_cast<char*>(bytes.data()), size);
    if (!input)
        return Result<void>::Err(ErrorCode::PlatformFailure, "Cannot read reflection recipe",
                                 ErrorSubsystem::Tooling);
    DUCT_TRY_ASSIGN(auto recipe, InspectReflectionBakeRecipe(bytes));
    if (recipe.sourceScene != target.sourceScene || recipe.probeId != target.probeId)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Reflection bake recipe identity changed or is corrupt",
                                 ErrorSubsystem::Tooling);
    return Result<void>::Ok();
}
auto Update(asset_database::WriteSession& writer, const std::filesystem::path& relative,
            std::vector<std::byte> bytes) -> Result<asset_database::FileUpdate> {
    DUCT_TRY_ASSIGN(auto before, writer.CaptureBeforeHash(relative));
    return Result<asset_database::FileUpdate>::Ok(
        {relative, std::move(bytes), {}, std::move(before)});
}
} // namespace

auto InspectReflectionBakeRecipe(std::span<const std::byte> bytes)
    -> Result<ReflectionBakeRecipeReferences> {
    using R = Result<ReflectionBakeRecipeReferences>;
    if (bytes.size() > kMaxReflectionBakeRecipeBytes)
        return R::Err(ErrorCode::InvalidData, "Reflection recipe exceeds 1 MiB",
                      ErrorSubsystem::Tooling);
    const auto json = Json::parse(bytes.begin(), bytes.end(), nullptr, false);
    if (json.is_discarded() || !json.is_object() || json.value("schemaVersion", Json{}) != 1 ||
        !json.contains("sourceScene") || !json["sourceScene"].is_string() ||
        !json.contains("probeId") || !json["probeId"].is_string())
        return R::Err(ErrorCode::InvalidData, "Reflection bake recipe schema is invalid",
                      ErrorSubsystem::Tooling);
    DUCT_TRY_ASSIGN(auto sourceScene,
                    core::ParseAssetId(json["sourceScene"].get_ref<const std::string&>()));
    DUCT_TRY_ASSIGN(auto probe, core::ParseGuid(json["probeId"].get_ref<const std::string&>()));
    if (sourceScene.IsNull() || probe.IsNull())
        return R::Err(ErrorCode::InvalidData, "Reflection bake recipe identities must be non-null",
                      ErrorSubsystem::Tooling);
    ReflectionBakeRecipeReferences result{.sourceScene = sourceScene,
                                          .probeId = core::SceneEntityId{probe}};
    // A target recipe has only identities; a published recipe has the complete provenance set.
    const bool published = json.contains("sourceRevision") || json.contains("cubeSize") ||
                           json.contains("samples") || json.contains("sourceAssets");
    if (published) {
        if (!json.contains("sourceRevision") || !json["sourceRevision"].is_string() ||
            json["sourceRevision"].get_ref<const std::string&>().empty() ||
            !json.contains("cubeSize") || !json["cubeSize"].is_number_unsigned() ||
            json["cubeSize"] == 0 || !json.contains("samples") ||
            !json["samples"].is_number_unsigned() || json["samples"] == 0 ||
            !json.contains("sourceAssets") || !json["sourceAssets"].is_array())
            return R::Err(ErrorCode::InvalidData, "Reflection bake recipe provenance is invalid",
                          ErrorSubsystem::Tooling);
        for (const auto& dependency : json["sourceAssets"]) {
            if (!dependency.is_object() || !dependency.contains("assetId") ||
                !dependency["assetId"].is_string() || !dependency.contains("publishedPath") ||
                !dependency["publishedPath"].is_string() ||
                dependency["publishedPath"].get_ref<const std::string&>().empty())
                return R::Err(ErrorCode::InvalidData,
                              "Reflection bake recipe source dependency is invalid",
                              ErrorSubsystem::Tooling);
            DUCT_TRY_ASSIGN(
                auto id, core::ParseAssetId(dependency["assetId"].get_ref<const std::string&>()));
            if (id.IsNull())
                return R::Err(ErrorCode::InvalidData,
                              "Reflection bake recipe source dependency identity is null",
                              ErrorSubsystem::Tooling);
            result.sourceAssets.push_back(id);
        }
    }
    return R::Ok(std::move(result));
}

auto PrepareReflectionBakeTarget(const std::filesystem::path& projectRoot,
                                 const std::filesystem::path& contentRoot,
                                 const std::filesystem::path& recipe, core::AssetId sourceScene,
                                 core::SceneEntityId probeId) -> Result<ReflectionBakeTarget> {
    if (sourceScene.IsNull() || probeId.IsNull())
        return Result<ReflectionBakeTarget>::Err(
            ErrorCode::InvalidData, "Bake target requires source Scene and probe identities",
            ErrorSubsystem::Tooling);
    DUCT_TRY_ASSIGN(auto absolute, RecipePath(projectRoot, contentRoot, recipe));
    ReflectionBakeTarget target{.sourcePath = absolute.lexically_relative(projectRoot),
                                .sourceScene = sourceScene,
                                .probeId = probeId};
    std::error_code ec;
    const bool exists = std::filesystem::exists(absolute, ec);
    if (ec)
        return Result<ReflectionBakeTarget>::Err(ErrorCode::InvalidPath, ec.message(),
                                                 ErrorSubsystem::Tooling);
    if (exists) {
        DUCT_TRY(ValidateRecipe(absolute, target));
        DUCT_TRY_ASSIGN(auto meta, LoadSourceMeta(absolute));
        if (meta.assetId.IsNull() || !meta.subassets.empty())
            return Result<ReflectionBakeTarget>::Err(
                ErrorCode::InvalidData, "Bake source identity is invalid", ErrorSubsystem::Tooling);
        target.assetId = meta.assetId;
        DUCT_TRY(ValidateIdentity(projectRoot, absolute, target.assetId));
    } else {
        const bool sidecar = std::filesystem::exists(SourceMetaPathFor(absolute), ec);
        if (ec || sidecar)
            return Result<ReflectionBakeTarget>::Err(
                ErrorCode::InvalidData, "An orphan bake sidecar already owns this path",
                ErrorSubsystem::Tooling);
        target.assetId = core::GenerateAssetIdV4();
    }
    return Result<ReflectionBakeTarget>::Ok(std::move(target));
}

auto PublishReflectionBake(
    const std::filesystem::path& root, const std::filesystem::path& content,
    std::span<const ReflectionBakeTarget> targets,
    std::span<const resource::ReflectionProbeData> probes, std::uint32_t sampleCount,
    std::span<const ReflectionBakeSourceAsset> sourceAssets, const std::atomic_bool& cancelled,
    const std::function<void(asset_database::CommitStage, std::size_t)>& observe)
    -> Result<ReflectionBakePublication> {
    if (targets.empty() || targets.size() != probes.size() || sampleCount == 0)
        return Result<ReflectionBakePublication>::Err(
            ErrorCode::InvalidData,
            "Publishing requires targets for every probe in a complete stage",
            ErrorSubsystem::Tooling);
    DUCT_TRY_ASSIGN(auto writer, asset_database::WriteSession::Begin(root));
    DUCT_TRY_ASSIGN(auto database, asset_database::LoadOrCreateDatabase(root));
    std::vector<asset_database::FileUpdate> updates;
    std::set<std::string> identities, probeIdentities, paths;
    std::unordered_map<core::AssetId, std::string, core::AssetIdHash> sources;
    for (const auto& source : sourceAssets)
        sources.emplace(source.assetId, source.publishedPath);
    std::vector<resource::ManifestEntry> artifacts;
    for (const auto& target : targets) {
        if (target.assetId.IsNull() || target.probeId.IsNull() || target.sourceScene.IsNull() ||
            !identities.insert(core::FormatGuid(target.assetId)).second ||
            !probeIdentities.insert(core::FormatGuid(target.probeId)).second)
            return Result<ReflectionBakePublication>::Err(
                ErrorCode::InvalidData, "Bake target identities must be non-null and distinct",
                ErrorSubsystem::Tooling);
        const auto found = std::ranges::find_if(
            probes, [&](const auto& data) { return data && data->probeId == target.probeId; });
        if (found == probes.end() || (*found)->sourceScene != target.sourceScene ||
            (*found)->sourceSceneRevision.empty())
            return Result<ReflectionBakePublication>::Err(
                ErrorCode::InvalidData, "Bake result does not belong to its source target",
                ErrorSubsystem::Tooling);
        const auto& data = **found;
        DUCT_TRY(resource::ValidateReflectionProbe(data));
        DUCT_TRY_ASSIGN(auto source, RecipePath(root, content, root / target.sourcePath));
        DUCT_TRY_ASSIGN(auto pathKey, io::PathToGenericUtf8(source));
        if (!paths.insert(pathKey).second)
            return Result<ReflectionBakePublication>::Err(ErrorCode::InvalidData,
                                                          "Bake targets must have distinct paths",
                                                          ErrorSubsystem::Tooling);
        DUCT_TRY_ASSIGN(auto recipeBefore, writer->CaptureBeforeHash(target.sourcePath));
        SourceMeta metadata{.assetId = target.assetId};
        if (!recipeBefore.empty()) {
            DUCT_TRY(ValidateRecipe(source, target));
            DUCT_TRY_ASSIGN(metadata, LoadSourceMeta(source));
            if (metadata.assetId != target.assetId || !metadata.subassets.empty())
                return Result<ReflectionBakePublication>::Err(
                    ErrorCode::InvalidData, "Bake target identity changed before publication",
                    ErrorSubsystem::Tooling);
        } else {
            DUCT_TRY_ASSIGN(auto before,
                            writer->CaptureBeforeHash(SourceMetaPathFor(target.sourcePath)));
            if (!before.empty())
                return Result<ReflectionBakePublication>::Err(
                    ErrorCode::InvalidData, "An orphan bake sidecar already owns this path",
                    ErrorSubsystem::Tooling);
        }
        auto recipe = Recipe(target);
        recipe["sourceRevision"] = data.sourceSceneRevision;
        recipe["cubeSize"] = data.size;
        recipe["samples"] = sampleCount;
        recipe["sourceAssets"] = Json::array();
        for (auto id : data.sourceAssets) {
            const auto path = sources.find(id);
            if (path == sources.end() || path->second.empty())
                return Result<ReflectionBakePublication>::Err(
                    ErrorCode::AssetNotFound, "Bake source dependency was not frozen",
                    ErrorSubsystem::Tooling);
            recipe["sourceAssets"].push_back(
                {{"assetId", core::FormatGuid(id)}, {"publishedPath", path->second}});
        }
        DUCT_TRY_ASSIGN(auto recipeBytes, Bytes(recipe));
        const auto hash = core::Sha256(recipeBytes);
        const auto artifact =
            core::DeriveArtifactId({.assetId = target.assetId,
                                    .sourceContentHash = hash,
                                    .importerProfile = asset_database::kReflectionBakeProfile,
                                    .platform = "portable",
                                    .format = "DRFL:1"});
        const auto output = std::filesystem::path(".duct/artifacts") / core::FormatGuid(artifact) /
                            "reflection.ductreflection";
        const std::string typeName(
            resource::Traits<resource::ReflectionProbeResource>::GetTypeName());
        DUCT_TRY(database
                     .PrepareDerivedAsset(source, resource::asset_kind_ids::kReflectionProbe,
                                          typeName, output, metadata)
                     .Map([](auto) {}));
        DUCT_TRY(database
                     .RecordArtifact(target.assetId, hash,
                                     std::string(asset_database::kReflectionBakeProfile),
                                     "portable", "DRFL:1", output)
                     .Map([](auto) {}));
        DUCT_TRY_ASSIGN(auto sourceName, io::PathToGenericUtf8(source.filename()));
        metadata.imported = asset_database::SourceImportRecord{
            .importerProfile = std::string(asset_database::kReflectionBakeProfile),
            .inputFingerprints = {{sourceName, core::FormatSha256Hex(hash)}},
            .materialSlots = {}};
        DUCT_TRY_ASSIGN(auto metadataBytes, asset_database::SerializeSourceMeta(metadata));
        DUCT_TRY_ASSIGN(auto cubeBytes, resource::WriteReflectionProbeToBytes(
                                            resource::ReflectionProbeResource{*found}));
        DUCT_TRY_ASSIGN(auto cube, Update(*writer, output, std::move(cubeBytes)));
        updates.push_back(std::move(cube));
        updates.emplace_back(target.sourcePath, std::move(recipeBytes), std::nullopt,
                             std::move(recipeBefore));
        DUCT_TRY_ASSIGN(auto sidecar,
                        Update(*writer, asset_database::SourceMetaPathFor(target.sourcePath),
                               std::move(metadataBytes)));
        updates.push_back(std::move(sidecar));
        DUCT_TRY_ASSIGN(auto outputPath, io::PathToGenericUtf8(output));
        artifacts.push_back({target.assetId, artifact, typeName, std::move(outputPath),
                             resource::asset_kind_ids::kReflectionProbe, 0});
    }
    DUCT_TRY_ASSIGN(auto databaseBytes, asset_database::WriteDatabaseToJson(database));
    DUCT_TRY_ASSIGN(auto index,
                    Update(*writer, asset_database::PathForProject(root).lexically_relative(root),
                           std::move(databaseBytes)));
    updates.push_back(std::move(index));
    DUCT_TRY_ASSIGN(auto committed, writer->Commit(updates, cancelled, {}, {}, observe));
    writer.reset();
    return Result<ReflectionBakePublication>::Ok({std::move(committed), std::move(artifacts)});
}
} // namespace duct::asset_database
