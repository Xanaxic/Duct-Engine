#include "environment_metadata.h"

#include "engine/core/io/atomic_file.h"

#include <fstream>
#include <nlohmann/json.hpp>

namespace duct::asset_manifest_io {
auto ReadEnvironmentSourceAttribution(const std::filesystem::path& path,
                                      std::string_view inputSha256)
    -> Result<EnvironmentSourceAttribution> {
    std::error_code ec;
    EnvironmentSourceAttribution attribution;
    nlohmann::ordered_json previousMetadata;
    if (std::filesystem::exists(path, ec)) {
        std::ifstream metadataFile(path);
        previousMetadata = nlohmann::ordered_json::parse(metadataFile, nullptr, false);
        if (!previousMetadata.is_object())
            return Result<EnvironmentSourceAttribution>::Err(
                ErrorCode::InvalidData, "Environment metadata is not a JSON object",
                ErrorSubsystem::Tooling);
    }
    if (ec)
        return Result<EnvironmentSourceAttribution>::Err(ErrorCode::InvalidPath, ec.message(),
                                                         ErrorSubsystem::Tooling);
    if (previousMetadata.contains("input_sha256") && previousMetadata["input_sha256"].is_string() &&
        previousMetadata["input_sha256"].get_ref<const std::string&>() == inputSha256) {
        if (previousMetadata.contains("source_url") && previousMetadata["source_url"].is_string())
            attribution.url = previousMetadata["source_url"].get<std::string>();
        if (previousMetadata.contains("source_license") &&
            previousMetadata["source_license"].is_string())
            attribution.license = previousMetadata["source_license"].get<std::string>();
    }
    return Result<EnvironmentSourceAttribution>::Ok(std::move(attribution));
}

auto SerializeEnvironmentMetadata(const EnvironmentMetadata& metadata,
                                  const EnvironmentSourceAttribution& attribution) -> std::string {
    nlohmann::ordered_json json{
        {"tool", "duct_asset_importer --import-environment"},
        {"baker_version", "ductenv-cpu-ibl-v3"},
        {"input", metadata.input},
        {"input_sha256", metadata.inputSha256},
        {"output", metadata.output},
        {"output_sha256", metadata.outputSha256},
        {"format",
         {{"magic", "DENV"},
          {"version", 2},
          {"payload_layout", "face-major mip chains"},
          {"segment_formats",
           {{"env", "BC6H_UF16"}, {"irradiance", "RGBA16F"}, {"prefilter", "BC6H_UF16"}}}}},
        {"parameters",
         {{"env_size", metadata.envSize},
          {"env_mips", metadata.envMips},
          {"irradiance_size", metadata.irradianceSize},
          {"irradiance_samples", metadata.irradianceSamples},
          {"prefilter_size", metadata.prefilterSize},
          {"prefilter_mips", metadata.prefilterMips},
          {"prefilter_samples", metadata.prefilterSamples}}},
        {"encoder_profile", metadata.encoderProfile}};
    if (attribution.url)
        json["source_url"] = *attribution.url;
    if (attribution.license)
        json["source_license"] = *attribution.license;
    return json.dump(2) + "\n";
}

auto WriteEnvironmentMetadata(const std::filesystem::path& path,
                              const EnvironmentMetadata& metadata,
                              const EnvironmentSourceAttribution& attribution) -> Result<void> {
    return io::WriteTextFileAtomic(path, SerializeEnvironmentMetadata(metadata, attribution));
}
} // namespace duct::asset_manifest_io
