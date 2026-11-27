#include "lighting_bake_package.h"

#include "shaders/src/common/lightmap_bake_constants.inc"

#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/resource/resource_types/lightmap_codec.h"

#include "tools/asset_database/asset_database.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
#include <set>
#include <unordered_map>

namespace duct::asset_database {
namespace {
using Json = nlohmann::ordered_json;
auto Bytes(const Json& value) -> Result<std::vector<std::byte>> {
    auto text = value.dump(2) + "\n";
    if (text.size() > kMaxLightingBakeRecipeBytes)
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData, "Reflection recipe exceeds 1 MiB", ErrorSubsystem::Tooling);
    std::vector<std::byte> bytes(text.size());
    std::memcpy(bytes.data(), text.data(), text.size());
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}
auto Recipe(const LightingBakeTarget& target) -> Json {
    Json recipe{{"schemaVersion", 1}, {"sourceScene", core::FormatGuid(target.sourceScene)}};
    if (target.kind == resource::asset_kind_ids::kIrradianceVolume) {
        recipe["kind"] = target.kind.value;
        recipe["volumeId"] = core::FormatGuid(target.entity);
    } else if (target.kind == resource::asset_kind_ids::kSurfaceLightmap) {
        recipe["kind"] = target.kind.value;
    } else
        recipe["probeId"] = core::FormatGuid(target.entity);
    if (!target.inputRevision.empty())
        recipe["inputRevision"] = target.inputRevision;
    return recipe;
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

auto ValidateRecipe(const std::filesystem::path& absolute, const LightingBakeTarget& target)
    -> Result<void> {
    std::ifstream input(absolute, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (!input || size < 0 || size > static_cast<std::streamoff>(kMaxLightingBakeRecipeBytes))
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Reflection recipe is missing, unreadable or exceeds 1 MiB",
                                 ErrorSubsystem::Tooling);
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    input.read(reinterpret_cast<char*>(bytes.data()), size);
    if (!input)
        return Result<void>::Err(ErrorCode::PlatformFailure, "Cannot read reflection recipe",
                                 ErrorSubsystem::Tooling);
    DUCT_TRY_ASSIGN(auto recipe, InspectLightingBakeRecipe(bytes));
    if (recipe.sourceScene != target.sourceScene || recipe.entity != target.entity ||
        recipe.kind != target.kind)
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

auto InspectLightingBakeRecipe(std::span<const std::byte> bytes)
    -> Result<LightingBakeRecipeReferences> {
    using R = Result<LightingBakeRecipeReferences>;
    if (bytes.size() > kMaxLightingBakeRecipeBytes)
        return R::Err(ErrorCode::InvalidData, "Reflection recipe exceeds 1 MiB",
                      ErrorSubsystem::Tooling);
    const auto json = Json::parse(bytes.begin(), bytes.end(), nullptr, false);
    if (json.is_discarded() || !json.is_object() || json.value("schemaVersion", Json{}) != 1 ||
        !json.contains("sourceScene") || !json["sourceScene"].is_string())
        return R::Err(ErrorCode::InvalidData, "Lighting bake recipe schema is invalid",
                      ErrorSubsystem::Tooling);
    auto kind = resource::asset_kind_ids::kReflectionProbe;
    if (json.contains("kind")) {
        if (!json["kind"].is_string())
            return R::Err(ErrorCode::InvalidData, "Lighting bake kind must be a string",
                          ErrorSubsystem::Tooling);
        DUCT_TRY_ASSIGN(
            kind, resource::DefaultAssetKinds().Parse(json["kind"].get_ref<const std::string&>()));
    }
    if (kind != resource::asset_kind_ids::kReflectionProbe &&
        kind != resource::asset_kind_ids::kIrradianceVolume &&
        kind != resource::asset_kind_ids::kSurfaceLightmap)
        return R::Err(ErrorCode::InvalidData, "Unsupported lighting bake kind",
                      ErrorSubsystem::Tooling);
    const bool surface = kind == resource::asset_kind_ids::kSurfaceLightmap;
    DUCT_TRY_ASSIGN(auto sourceScene,
                    core::ParseAssetId(json["sourceScene"].get_ref<const std::string&>()));
    core::SceneEntityId owner{};
    if (!surface) {
        const auto key =
            kind == resource::asset_kind_ids::kReflectionProbe ? "probeId" : "volumeId";
        if (!json.contains(key) || !json[key].is_string())
            return R::Err(ErrorCode::InvalidData, "Lighting bake owner identity is missing",
                          ErrorSubsystem::Tooling);
        DUCT_TRY_ASSIGN(auto id, core::ParseGuid(json[key].get_ref<const std::string&>()));
        owner = core::SceneEntityId{id};
    }
    if (sourceScene.IsNull() || (!surface && owner.IsNull()))
        return R::Err(ErrorCode::InvalidData, "Lighting bake identities must be non-null",
                      ErrorSubsystem::Tooling);
    LightingBakeRecipeReferences result{.sourceScene = sourceScene, .entity = owner, .kind = kind};
    if (json.contains("inputRevision")) {
        if (!json["inputRevision"].is_string() ||
            json["inputRevision"].get_ref<const std::string&>().empty())
            return R::Err(ErrorCode::InvalidData, "Lighting input revision is invalid",
                          ErrorSubsystem::Tooling);
        result.inputRevision = json["inputRevision"].get<std::string>();
    }
    // A target recipe has only identities; a published recipe has the complete provenance set.
    const bool published = json.contains("sourceRevision") || json.contains("cubeSize") ||
                           json.contains("samples") || json.contains("sourceAssets") ||
                           json.contains("gridCounts") ||
                           (surface && (json.contains("dependencies") || json.contains("width") ||
                                        json.contains("height") || json.contains("surfaceCount")));
    if (published) {
        const auto dependencies = surface ? "dependencies" : "sourceAssets";
        if (!json.contains("sourceRevision") || !json["sourceRevision"].is_string() ||
            json["sourceRevision"].get_ref<const std::string&>().empty() ||
            (kind == resource::asset_kind_ids::kReflectionProbe &&
             (!json.contains("cubeSize") || !json["cubeSize"].is_number_unsigned() ||
              json["cubeSize"] == 0 || !json.contains("samples") ||
              !json["samples"].is_number_unsigned() || json["samples"] == 0)) ||
            !json.contains(dependencies) || !json[dependencies].is_array())
            return R::Err(ErrorCode::InvalidData, "Reflection bake recipe provenance is invalid",
                          ErrorSubsystem::Tooling);
        if (kind == resource::asset_kind_ids::kIrradianceVolume &&
            (!json.contains("gridCounts") || !json["gridCounts"].is_array() ||
             json["gridCounts"].size() != 3 ||
             std::ranges::any_of(json["gridCounts"], [](const auto& n) {
                 return !n.is_number_unsigned() || n < 1 || n > resource::kIrradianceProbeLimit;
             })))
            return R::Err(ErrorCode::InvalidData, "Irradiance recipe grid counts are invalid",
                          ErrorSubsystem::Tooling);
        const auto positiveAtMost = [&](const char* key, std::uint32_t limit) {
            const auto item = json.find(key);
            return item != json.end() && item->is_number_unsigned() && *item > 0 && *item <= limit;
        };
        constexpr auto maxU32 = std::numeric_limits<std::uint32_t>::max();
        if (surface && (!positiveAtMost("width", maxU32) || !positiveAtMost("height", maxU32) ||
                        !positiveAtMost("surfaceCount", maxU32)))
            return R::Err(ErrorCode::InvalidData, "Surface lightmap recipe layout is invalid",
                          ErrorSubsystem::Tooling);
        if (surface && json.contains("layoutVersion")) {
            if (json["layoutVersion"] != 2 || !positiveAtMost("pageCount", maxU32) ||
                !positiveAtMost("preferredPageEdge", maxU32) ||
                !positiveAtMost("samplePairs", maxU32) || !json.contains("texelsPerMeter") ||
                !json["texelsPerMeter"].is_number())
                return R::Err(ErrorCode::InvalidData, "Lightmap recipe quality is invalid",
                              ErrorSubsystem::Tooling);
            const float density = json["texelsPerMeter"].get<float>();
            if (!std::isfinite(density) || density <= 0)
                return R::Err(ErrorCode::InvalidData, "Lightmap recipe density is invalid",
                              ErrorSubsystem::Tooling);
            result.lightmapQuality =
                LightmapRecipeQuality{density, json["preferredPageEdge"].get<std::uint32_t>(),
                                      json["samplePairs"].get<std::uint32_t>()};
            if (json.contains("samplingProfile") || json.contains("denoiserProfile")) {
                const auto tier = json.find("qualityTier");
                const auto pilot = json.find("pilotPairs");
                const auto quotas = json.find("productionQuotas");
                if (!json.contains("samplingProfile") || !json["samplingProfile"].is_string() ||
                    !json.contains("denoiserProfile") || !json["denoiserProfile"].is_string() ||
                    tier == json.end() || !tier->is_number_unsigned() || *tier > 1 ||
                    pilot == json.end() || !pilot->is_number_unsigned() || quotas == json.end() ||
                    !quotas->is_array() || quotas->empty() ||
                    std::ranges::any_of(
                        *quotas, [](const auto& q) { return !q.is_number_unsigned() || q == 0; }))
                    return R::Err(ErrorCode::InvalidData, "Lightmap recipe sampling is invalid",
                                  ErrorSubsystem::Tooling);
                auto& quality = *result.lightmapQuality;
                if (json["samplingProfile"] == kLightmapSamplingProfile &&
                    json["denoiserProfile"] == kLightmapDenoiserProfile) {
                    const bool fixed = *pilot == 0 && *quotas == Json::array({quality.samplePairs});
                    const bool adaptive =
                        *tier == 1 && *pilot == DUCT_LM_PILOT_PAIRS &&
                        quality.samplePairs == DUCT_LM_FINAL_MAX_PAIRS &&
                        *quotas == Json::array({DUCT_LM_FINAL_MIN_PAIRS, DUCT_LM_FINAL_MID_PAIRS,
                                                DUCT_LM_FINAL_MAX_PAIRS});
                    if (!(fixed || adaptive))
                        return R::Err(ErrorCode::InvalidData, "Lightmap recipe budget is invalid",
                                      ErrorSubsystem::Tooling);
                    quality.qualityTier = tier->get<std::uint32_t>();
                    quality.pilotPairs = pilot->get<std::uint32_t>();
                }
            }
        }
        for (const auto& dependency : json[dependencies]) {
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

auto PrepareLightingBakeTarget(const std::filesystem::path& projectRoot,
                               const std::filesystem::path& contentRoot,
                               const std::filesystem::path& recipe, core::AssetId sourceScene,
                               core::SceneEntityId probeId, resource::AssetKindId kind)
    -> Result<LightingBakeTarget> {
    const bool surface = kind == resource::asset_kind_ids::kSurfaceLightmap;
    if (sourceScene.IsNull() || (probeId.IsNull() != surface))
        return Result<LightingBakeTarget>::Err(
            ErrorCode::InvalidData, "Bake target requires a Scene and the owner for its kind",
            ErrorSubsystem::Tooling);
    DUCT_TRY_ASSIGN(auto absolute, RecipePath(projectRoot, contentRoot, recipe));
    LightingBakeTarget target{.sourcePath = absolute.lexically_relative(projectRoot),
                              .sourceScene = sourceScene,
                              .entity = probeId,
                              .kind = kind};
    std::error_code ec;
    const bool exists = std::filesystem::exists(absolute, ec);
    if (ec)
        return Result<LightingBakeTarget>::Err(ErrorCode::InvalidPath, ec.message(),
                                               ErrorSubsystem::Tooling);
    if (exists) {
        DUCT_TRY(ValidateRecipe(absolute, target));
        DUCT_TRY_ASSIGN(auto meta, LoadSourceMeta(absolute));
        if (meta.assetId.IsNull() || !meta.subassets.empty())
            return Result<LightingBakeTarget>::Err(
                ErrorCode::InvalidData, "Bake source identity is invalid", ErrorSubsystem::Tooling);
        target.assetId = meta.assetId;
        DUCT_TRY(ValidateIdentity(projectRoot, absolute, target.assetId));
    } else {
        const bool sidecar = std::filesystem::exists(SourceMetaPathFor(absolute), ec);
        if (ec || sidecar)
            return Result<LightingBakeTarget>::Err(ErrorCode::InvalidData,
                                                   "An orphan bake sidecar already owns this path",
                                                   ErrorSubsystem::Tooling);
        target.assetId = core::GenerateAssetIdV4();
    }
    return Result<LightingBakeTarget>::Ok(std::move(target));
}

auto PrepareSurfaceLightmapBakeTarget(const std::filesystem::path& projectRoot,
                                      const std::filesystem::path& contentRoot,
                                      const std::filesystem::path& scenePath,
                                      core::AssetId sourceScene) -> Result<LightingBakeTarget> {
    auto folder = scenePath.stem();
    folder += "_Lighting";
    const auto filename = "Surface Lightmap " + core::FormatGuid(sourceScene) + ".ductbake";
    const auto scene = scenePath.is_absolute() ? scenePath : projectRoot / scenePath;
    return PrepareLightingBakeTarget(projectRoot, contentRoot,
                                     scene.parent_path() / folder / filename, sourceScene, {},
                                     resource::asset_kind_ids::kSurfaceLightmap);
}

auto PublishLightingBake(
    const std::filesystem::path& root, const std::filesystem::path& content,
    std::span<const LightingBakeTarget> targets,
    std::span<const resource::ReflectionProbeData> probes, std::uint32_t sampleCount,
    std::span<const LightingBakeSourceAsset> sourceAssets, const std::atomic_bool& cancelled,
    const std::function<void(asset_database::CommitStage, std::size_t)>& observe,
    std::span<const resource::IrradianceVolumeData> irradiance,
    const std::optional<resource::LightmapResourceDesc>& lightmap,
    std::string_view lightmapSourceRevision) -> Result<LightingBakePublication> {
    const auto surfaceTargets = std::ranges::count(
        targets, resource::asset_kind_ids::kSurfaceLightmap, &LightingBakeTarget::kind);
    if (targets.empty() || surfaceTargets != static_cast<int>(lightmap.has_value()) ||
        targets.size() != probes.size() + irradiance.size() + lightmap.has_value() ||
        (!probes.empty() && sampleCount == 0))
        return Result<LightingBakePublication>::Err(
            ErrorCode::InvalidData,
            "Publishing requires targets for every result in a complete stage",
            ErrorSubsystem::Tooling);
    std::uint64_t maxFileBytes = asset_database::kMaxFileBytes;
    if (lightmap) {
        DUCT_TRY_ASSIGN(const auto header, resource::EncodeLightmapHeader(*lightmap));
        const auto payload = lightmap->planes.ByteCount();
        if (payload > std::numeric_limits<std::uint64_t>::max() - header.size())
            return Result<LightingBakePublication>::Err(
                ErrorCode::InvalidData, "DLM0 staged file length is not representable",
                ErrorSubsystem::Tooling);
        maxFileBytes = std::max(maxFileBytes, header.size() + payload);
    }
    DUCT_TRY_ASSIGN(auto writer, asset_database::WriteSession::Begin(root, maxFileBytes));
    DUCT_TRY_ASSIGN(auto database, asset_database::LoadOrCreateDatabase(root));
    std::vector<asset_database::FileUpdate> updates;
    std::set<std::string> identities, probeIdentities, paths;
    std::unordered_map<core::AssetId, std::string, core::AssetIdHash> sources;
    for (const auto& source : sourceAssets)
        sources.emplace(source.assetId, source.publishedPath);
    std::vector<resource::ManifestEntry> artifacts;
    for (const auto& target : targets) {
        const bool surface = target.kind == resource::asset_kind_ids::kSurfaceLightmap;
        if (target.assetId.IsNull() || target.entity.IsNull() != surface ||
            target.sourceScene.IsNull() ||
            !identities.insert(core::FormatGuid(target.assetId)).second ||
            (!surface &&
             !probeIdentities
                  .insert(std::string(target.kind.value) + core::FormatGuid(target.entity))
                  .second))
            return Result<LightingBakePublication>::Err(
                ErrorCode::InvalidData, "Bake target identities must be non-null and distinct",
                ErrorSubsystem::Tooling);
        const bool gi = target.kind == resource::asset_kind_ids::kIrradianceVolume;
        const auto giFound = std::ranges::find_if(irradiance, [&](const auto& data) {
            return data && data->description.volumeId == target.entity;
        });
        const auto volume =
            giFound == irradiance.end() ? resource::IrradianceVolumeData{} : *giFound;
        const auto found = std::ranges::find_if(
            probes, [&](const auto& data) { return data && data->probeId == target.entity; });
        if ((gi && (!volume || volume->description.volumeId != target.entity)) ||
            (!surface && !gi &&
             (target.kind != resource::asset_kind_ids::kReflectionProbe || found == probes.end())))
            return Result<LightingBakePublication>::Err(
                ErrorCode::InvalidData, "Bake result does not belong to its source target",
                ErrorSubsystem::Tooling);
        const auto sourceScene = surface ? lightmap->sourceScene
                                 : gi    ? volume->description.sourceScene
                                         : (*found)->sourceScene;
        const std::string_view revision = surface ? lightmapSourceRevision
                                          : gi    ? volume->description.sourceSceneRevision
                                                  : (*found)->sourceSceneRevision;
        const auto& dependencies = surface ? lightmap->dependencies
                                   : gi    ? volume->description.sourceAssets
                                           : (*found)->sourceAssets;
        if (sourceScene != target.sourceScene || revision.empty())
            return Result<LightingBakePublication>::Err(
                ErrorCode::InvalidData, "Bake result does not belong to its source target",
                ErrorSubsystem::Tooling);
        const auto profile = surface ? kSurfaceLightmapBakeProfile
                             : gi    ? kIrradianceBakeProfile
                                     : kReflectionBakeProfile;
        const auto format = surface ? "DLM0:" + std::to_string(resource::kLightmapFormatVersion)
                            : gi
                                ? "DIRV:" + std::to_string(resource::kIrradianceVolumeFormatVersion)
                                : std::string("DRFL:2");
        DUCT_TRY_ASSIGN(auto descriptor, resource::DefaultAssetKinds().Find(target.kind));
        const std::string typeName = descriptor.get().typeName;
        DUCT_TRY_ASSIGN(auto source, RecipePath(root, content, root / target.sourcePath));
        DUCT_TRY_ASSIGN(auto pathKey, io::PathToGenericUtf8(source));
        if (!paths.insert(pathKey).second)
            return Result<LightingBakePublication>::Err(ErrorCode::InvalidData,
                                                        "Bake targets must have distinct paths",
                                                        ErrorSubsystem::Tooling);
        DUCT_TRY_ASSIGN(auto recipeBefore, writer->CaptureBeforeHash(target.sourcePath));
        SourceMeta metadata{.assetId = target.assetId};
        if (!recipeBefore.empty()) {
            DUCT_TRY(ValidateRecipe(source, target));
            DUCT_TRY_ASSIGN(metadata, LoadSourceMeta(source));
            if (metadata.assetId != target.assetId || !metadata.subassets.empty())
                return Result<LightingBakePublication>::Err(
                    ErrorCode::InvalidData, "Bake target identity changed before publication",
                    ErrorSubsystem::Tooling);
        } else {
            DUCT_TRY_ASSIGN(auto before,
                            writer->CaptureBeforeHash(SourceMetaPathFor(target.sourcePath)));
            if (!before.empty())
                return Result<LightingBakePublication>::Err(
                    ErrorCode::InvalidData, "An orphan bake sidecar already owns this path",
                    ErrorSubsystem::Tooling);
        }
        auto recipe = Recipe(target);
        recipe["sourceRevision"] = revision;
        if (surface) {
            if (!target.inputRevision.empty() && target.inputRevision != lightmap->inputRevision)
                return Result<LightingBakePublication>::Err(
                    ErrorCode::InvalidData, "Surface lightmap input revision disagrees with target",
                    ErrorSubsystem::Tooling);
            if (!lightmap->inputRevision.empty())
                recipe["inputRevision"] = lightmap->inputRevision;
            const auto quality = target.lightmapQuality.value_or(LightmapRecipeQuality{});
            recipe["layoutVersion"] = 2;
            recipe["width"] = lightmap->pageWidth;
            recipe["height"] = lightmap->pageHeight;
            recipe["pageCount"] = lightmap->pageCount;
            recipe["texelsPerMeter"] = quality.texelsPerMeter;
            recipe["preferredPageEdge"] = quality.pageEdge;
            recipe["samplePairs"] = quality.samplePairs;
            if (quality.qualityTier) {
                recipe["samplingProfile"] = kLightmapSamplingProfile;
                recipe["denoiserProfile"] = kLightmapDenoiserProfile;
                recipe["qualityTier"] = *quality.qualityTier;
                recipe["pilotPairs"] = quality.pilotPairs;
                recipe["productionQuotas"] =
                    quality.pilotPairs != 0
                        ? Json::array({DUCT_LM_FINAL_MIN_PAIRS, DUCT_LM_FINAL_MID_PAIRS,
                                       DUCT_LM_FINAL_MAX_PAIRS})
                        : Json::array({quality.samplePairs});
            }
            recipe["surfaceCount"] = lightmap->surfaces.size();
        } else if (gi)
            recipe["gridCounts"] = volume->description.grid.counts;
        else {
            recipe["cubeSize"] = (*found)->size;
            recipe["samples"] = sampleCount;
        }
        const auto dependencyKey = surface ? "dependencies" : "sourceAssets";
        recipe[dependencyKey] = Json::array();
        for (auto id : dependencies) {
            const auto path = sources.find(id);
            if (path == sources.end() || path->second.empty())
                return Result<LightingBakePublication>::Err(ErrorCode::AssetNotFound,
                                                            "Bake source dependency was not frozen",
                                                            ErrorSubsystem::Tooling);
            recipe[dependencyKey].push_back(
                {{"assetId", core::FormatGuid(id)}, {"publishedPath", path->second}});
        }
        DUCT_TRY_ASSIGN(auto recipeBytes, Bytes(recipe));
        const auto hash = core::Sha256(recipeBytes);
        const auto artifact = core::DeriveArtifactId({.assetId = target.assetId,
                                                      .sourceContentHash = hash,
                                                      .importerProfile = profile,
                                                      .platform = "portable",
                                                      .format = format});
        const auto output = std::filesystem::path(".duct/artifacts") / core::FormatGuid(artifact) /
                            (surface ? "lightmap.ductlightmap"
                             : gi    ? "irradiance.ductirradiance"
                                     : "reflection.ductreflection");
        DUCT_TRY(database.PrepareDerivedAsset(source, target.kind, typeName, output, metadata)
                     .Map([](auto) {}));
        DUCT_TRY(database
                     .RecordArtifact(target.assetId, hash, std::string(profile), "portable", format,
                                     output)
                     .Map([](auto) {}));
        DUCT_TRY_ASSIGN(auto sourceName, io::PathToGenericUtf8(source.filename()));
        metadata.imported = asset_database::SourceImportRecord{
            .importerProfile = std::string(profile),
            .inputFingerprints = {{sourceName, core::FormatSha256Hex(hash)}},
            .materialSlots = {}};
        DUCT_TRY_ASSIGN(auto metadataBytes, asset_database::SerializeSourceMeta(metadata));
        if (surface) {
            const auto staged = writer->StagingRoot() / "surface-lightmap.ductlightmap";
            DUCT_TRY_ASSIGN(const auto written,
                            resource::WriteLightmapFile(staged, *lightmap, cancelled));
            DUCT_TRY_ASSIGN(auto before, writer->CaptureBeforeHash(output));
            updates.push_back(FileUpdate::FromStaging(
                output, {staged, written.size, written.digest}, {}, std::move(before)));
        } else {
            DUCT_TRY_ASSIGN(auto payload, gi ? resource::WriteIrradianceVolumeToBytes(
                                                   resource::IrradianceVolumeResource{volume})
                                             : resource::WriteReflectionProbeToBytes(
                                                   resource::ReflectionProbeResource{*found}));
            DUCT_TRY_ASSIGN(auto update, Update(*writer, output, std::move(payload)));
            updates.push_back(std::move(update));
        }
        updates.emplace_back(target.sourcePath, std::move(recipeBytes), std::nullopt,
                             std::move(recipeBefore));
        DUCT_TRY_ASSIGN(auto sidecar,
                        Update(*writer, asset_database::SourceMetaPathFor(target.sourcePath),
                               std::move(metadataBytes)));
        updates.push_back(std::move(sidecar));
        DUCT_TRY_ASSIGN(auto outputPath, io::PathToGenericUtf8(output));
        artifacts.push_back(
            {target.assetId, artifact, typeName, std::move(outputPath), target.kind, 0});
    }
    DUCT_TRY_ASSIGN(auto databaseBytes, asset_database::WriteDatabaseToJson(database));
    DUCT_TRY_ASSIGN(auto index,
                    Update(*writer, asset_database::PathForProject(root).lexically_relative(root),
                           std::move(databaseBytes)));
    updates.push_back(std::move(index));
    DUCT_TRY_ASSIGN(auto committed, writer->Commit(updates, cancelled, {}, {}, observe));
    writer.reset();
    return Result<LightingBakePublication>::Ok({std::move(committed), std::move(artifacts)});
}
} // namespace duct::asset_database
