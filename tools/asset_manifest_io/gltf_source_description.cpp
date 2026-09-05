#include "gltf_source_description.h"

#include <cstdint>
#include <nlohmann/json.hpp>

namespace duct::asset_manifest_io {
auto ParseGltfSourceDescription(std::span<const std::byte> bytes) -> Result<GltfSourceDescription> {
    const auto fail = [](std::string message) {
        return Result<GltfSourceDescription>::Err(ErrorCode::InvalidData, std::move(message),
                                                  ErrorSubsystem::Tooling);
    };
    const auto integer = [&](std::size_t offset) {
        std::uint32_t value = 0;
        for (unsigned index = 0; index < 4; ++index)
            value |= std::to_integer<std::uint32_t>(bytes[offset + index]) << (index * 8U);
        return value;
    };
    if (bytes.size() >= 4 && integer(0) == 0x46546c67U) {
        if (bytes.size() < 20 || integer(4) != 2 || integer(8) != bytes.size() ||
            integer(16) != 0x4e4f534aU || integer(12) > bytes.size() - 20 || integer(12) % 4 != 0)
            return fail("Invalid GLB source container");
        bytes = bytes.subspan(20, integer(12));
    }
    if (bytes.size() > 64U * 1024U * 1024U)
        return fail("glTF JSON exceeds the source description limit");
    try {
        const auto document = nlohmann::json::parse(bytes.begin(), bytes.end());
        if (!document.is_object())
            return fail("glTF source must be an object");
        GltfSourceDescription description;
        constexpr std::size_t kMaxEntries = 4096;
        for (const auto* collection : {"buffers", "images"}) {
            if (!document.contains(collection))
                continue;
            if (!document[collection].is_array() || document[collection].size() > kMaxEntries)
                return fail("Invalid or oversized glTF input collection");
            for (const auto& entry : document[collection]) {
                if (!entry.is_object())
                    return fail("Invalid glTF input entry");
                if (entry.contains("uri")) {
                    auto uri = entry.at("uri").get<std::string>();
                    if (!uri.starts_with("data:"))
                        description.externalInputUris.push_back(std::move(uri));
                }
            }
        }
        if (document.contains("materials")) {
            if (!document["materials"].is_array() || document["materials"].size() > kMaxEntries)
                return fail("Invalid glTF materials");
            for (const auto& material : document["materials"])
                description.materialNames.push_back(material.value("name", std::string{}));
        }
        return Result<GltfSourceDescription>::Ok(std::move(description));
    } catch (const nlohmann::json::exception& error) {
        return fail("Invalid glTF source description: " + std::string(error.what()));
    }
}
} // namespace duct::asset_manifest_io
