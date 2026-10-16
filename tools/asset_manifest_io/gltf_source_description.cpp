#include "gltf_source_description.h"

#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <nlohmann/json.hpp>
#include <utility>

namespace duct::asset_manifest_io {
namespace {

auto ReadGlbU32(std::span<const std::byte> bytes, std::size_t offset) -> std::uint32_t {
    std::uint32_t value = 0;
    for (unsigned index = 0; index < 4; ++index)
        value |= std::to_integer<std::uint32_t>(bytes[offset + index]) << (index * 8U);
    return value;
}
void WriteGlbU32(std::vector<std::byte>& bytes, std::size_t offset, std::uint32_t value) {
    for (unsigned index = 0; index < 4; ++index)
        bytes[offset + index] =
            std::byte{static_cast<std::uint8_t>((value >> (index * 8U)) & 0xffU)};
}
auto ExtractGltfJson(std::span<const std::byte> bytes)
    -> Result<std::pair<std::span<const std::byte>, bool>> {
    if (bytes.size() >= 4 && ReadGlbU32(bytes, 0) == 0x46546c67U) {
        if (bytes.size() < 20 || ReadGlbU32(bytes, 4) != 2 ||
            ReadGlbU32(bytes, 8) != bytes.size() || ReadGlbU32(bytes, 16) != 0x4e4f534aU ||
            ReadGlbU32(bytes, 12) > bytes.size() - 20 || ReadGlbU32(bytes, 12) % 4 != 0)
            return Result<std::pair<std::span<const std::byte>, bool>>::Err(
                ErrorCode::InvalidData, "Invalid GLB source container", ErrorSubsystem::Tooling);
        return Result<std::pair<std::span<const std::byte>, bool>>::Ok(
            {bytes.subspan(20, ReadGlbU32(bytes, 12)), true});
    }
    return Result<std::pair<std::span<const std::byte>, bool>>::Ok({bytes, false});
}
auto ApplyGltfUriRewrites(nlohmann::json& document, std::span<const GltfUriRewrite> rewrites)
    -> Result<void> {
    std::map<std::string, std::string> replacements;
    for (const auto& rewrite : rewrites) {
        if (rewrite.from.empty() || rewrite.to.empty() || rewrite.from == rewrite.to)
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "glTF URI rewrite requires distinct locators",
                                     ErrorSubsystem::Tooling);
        auto [it, inserted] = replacements.emplace(rewrite.from, rewrite.to);
        if (!inserted && it->second != rewrite.to)
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "glTF URI rewrite collides on the same locator",
                                     ErrorSubsystem::Tooling);
    }
    if (replacements.empty())
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "glTF URI rewrite requires at least one locator",
                                 ErrorSubsystem::Tooling);
    std::map<std::string, bool> applied;
    for (const auto& [from, to] : replacements) {
        (void)to;
        applied.emplace(from, false);
    }
    constexpr std::size_t kMaxEntries = 4096;
    for (const auto* collection : {"buffers", "images"}) {
        if (!document.contains(collection))
            continue;
        if (!document[collection].is_array() || document[collection].size() > kMaxEntries)
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Invalid or oversized glTF input collection",
                                     ErrorSubsystem::Tooling);
        for (auto& entry : document[collection]) {
            if (!entry.is_object() || !entry.contains("uri") || !entry.at("uri").is_string())
                continue;
            auto uri = entry.at("uri").get<std::string>();
            auto found = replacements.find(uri);
            if (found == replacements.end())
                continue;
            entry["uri"] = found->second;
            applied[found->first] = true;
        }
    }
    for (const auto& [from, used] : applied) {
        if (!used)
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "glTF URI rewrite did not match a buffers/images locator: " +
                                         from,
                                     ErrorSubsystem::Tooling);
    }
    return Result<void>::Ok();
}
auto PadGltfJsonChunk(std::string json) -> std::vector<std::byte> {
    while (json.size() % 4 != 0)
        json.push_back(' ');
    std::vector<std::byte> bytes(json.size());
    std::memcpy(bytes.data(), json.data(), json.size());
    return bytes;
}
} // namespace

auto MeasureGltfNodeDepth(std::string_view json) -> Result<std::size_t> {
    // Parser callbacks see decoded keys before the DOM replaces duplicate members.
    // Root keys are at depth 1; keys in a nodes[] object are at depth 3.
    bool inNodes = false;
    bool inChildren = false;
    bool seenNodes = false;
    bool seenChildren = false;
    bool duplicateGraphKey = false;
    std::string_view shapeError;
    std::vector<nlohmann::json> childrenByNode;
    const auto readGraph = [&](int depth, nlohmann::json::parse_event_t event,
                               nlohmann::json& value) {
        using Event = nlohmann::json::parse_event_t;
        if (event == Event::key && depth == 1) {
            inNodes = value == "nodes";
            if (inNodes)
                duplicateGraphKey |= std::exchange(seenNodes, true);
            return inNodes;
        } else if (inNodes && depth == 1 &&
                   (event == Event::object_start || event == Event::value)) {
            shapeError = "glTF nodes must be an array";
            return false;
        } else if (inNodes && event == Event::object_start && depth == 2) {
            seenChildren = false;
            inChildren = false;
        } else if (inNodes && event == Event::key && depth == 3) {
            inChildren = value == "children";
            if (inChildren)
                duplicateGraphKey |= std::exchange(seenChildren, true);
            return inChildren;
        } else if (inNodes && inChildren &&
                   ((depth == 3 && event == Event::object_start) ||
                    (depth == 4 &&
                     (event == Event::object_start || event == Event::array_start)))) {
            shapeError = "glTF child node index is invalid";
            return false;
        } else if (inNodes && depth == 2) {
            if (event == Event::object_end) {
                const auto children = value.find("children");
                childrenByNode.push_back(children == value.end() ? nlohmann::json::array()
                                                                 : std::move(*children));
                // Keep only graph edges. Discard each completed node so the callback
                // parser's discarded-member scan never walks an accumulated nodes array.
                return false;
            }
            if (event == Event::value || event == Event::array_start) {
                shapeError = "glTF node must be an object";
                return false;
            }
        }
        return true;
    };
    nlohmann::json document;
    try {
        document = nlohmann::json::parse(json, readGraph);
    } catch (const nlohmann::json::exception& error) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        "Invalid glTF JSON: " + std::string(error.what()),
                                        ErrorSubsystem::Tooling);
    }
    if (duplicateGraphKey)
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        "Duplicate glTF nodes or children key",
                                        ErrorSubsystem::Tooling);
    if (!document.is_object())
        return Result<std::size_t>::Err(ErrorCode::InvalidData, "glTF source must be an object",
                                        ErrorSubsystem::Tooling);
    if (!shapeError.empty())
        return Result<std::size_t>::Err(ErrorCode::InvalidData, std::string(shapeError),
                                        ErrorSubsystem::Tooling);
    const auto nodes = document.find("nodes");
    if (nodes == document.end())
        return Result<std::size_t>::Ok(0);
    if (!nodes->is_array())
        return Result<std::size_t>::Err(ErrorCode::InvalidData, "glTF nodes must be an array",
                                        ErrorSubsystem::Tooling);

    std::vector<std::size_t> remainingParents(childrenByNode.size(), 0);
    for (const auto& children : childrenByNode) {
        if (!children.is_array())
            return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                            "glTF node children must be an array",
                                            ErrorSubsystem::Tooling);
        for (const auto& child : children) {
            if (!child.is_number_unsigned() || child.get<std::uint64_t>() >= childrenByNode.size())
                return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                                "glTF child node index is invalid",
                                                ErrorSubsystem::Tooling);
            ++remainingParents[child.get<std::size_t>()];
        }
    }

    // Topological traversal covers shared descendants and disconnected cycles without
    // recursion. Edge arrays move from the parser; there is no second graph representation.
    std::vector<std::size_t> ready;
    ready.reserve(childrenByNode.size());
    std::vector<std::size_t> depths(childrenByNode.size(), 1);
    for (std::size_t i = 0; i < childrenByNode.size(); ++i) {
        if (remainingParents[i] == 0)
            ready.push_back(i);
    }
    std::size_t maxDepth = 0;
    for (std::size_t next = 0; next < ready.size(); ++next) {
        const auto index = ready[next];
        maxDepth = std::max(maxDepth, depths[index]);
        for (const auto& child : childrenByNode[index]) {
            const auto childIndex = child.get<std::size_t>();
            depths[childIndex] = std::max(depths[childIndex], depths[index] + 1);
            if (--remainingParents[childIndex] == 0)
                ready.push_back(childIndex);
        }
    }
    if (ready.size() != childrenByNode.size())
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        "glTF node hierarchy contains a cycle",
                                        ErrorSubsystem::Tooling);
    return Result<std::size_t>::Ok(maxDepth);
}

auto ParseGltfSourceDescription(std::span<const std::byte> bytes) -> Result<GltfSourceDescription> {
    DUCT_TRY_ASSIGN(auto extracted, ExtractGltfJson(bytes));
    bytes = extracted.first;
    if (bytes.size() > 64U * 1024U * 1024U)
        return Result<GltfSourceDescription>::Err(ErrorCode::InvalidData,
                                                  "glTF JSON exceeds the source description limit",
                                                  ErrorSubsystem::Tooling);
    try {
        const auto document = nlohmann::json::parse(bytes.begin(), bytes.end());
        if (!document.is_object())
            return Result<GltfSourceDescription>::Err(
                ErrorCode::InvalidData, "glTF source must be an object", ErrorSubsystem::Tooling);
        GltfSourceDescription description;
        constexpr std::size_t kMaxEntries = 4096;
        for (const auto* collection : {"buffers", "images"}) {
            if (!document.contains(collection))
                continue;
            if (!document[collection].is_array() || document[collection].size() > kMaxEntries)
                return Result<GltfSourceDescription>::Err(
                    ErrorCode::InvalidData, "Invalid or oversized glTF input collection",
                    ErrorSubsystem::Tooling);
            for (const auto& entry : document[collection]) {
                if (!entry.is_object())
                    return Result<GltfSourceDescription>::Err(ErrorCode::InvalidData,
                                                              "Invalid glTF input entry",
                                                              ErrorSubsystem::Tooling);
                if (entry.contains("uri")) {
                    auto uri = entry.at("uri").get<std::string>();
                    if (!uri.starts_with("data:"))
                        description.externalInputUris.push_back(std::move(uri));
                }
            }
        }
        if (document.contains("materials")) {
            if (!document["materials"].is_array() || document["materials"].size() > kMaxEntries)
                return Result<GltfSourceDescription>::Err(
                    ErrorCode::InvalidData, "Invalid glTF materials", ErrorSubsystem::Tooling);
            for (const auto& material : document["materials"]) {
                const auto index = description.materialNames.size();
                const auto name = material.value("name", std::string{});
                description.materialNames.push_back(name);
                const auto pbr = material.value("pbrMetallicRoughness", nlohmann::json::object());
                for (const std::string_view slot :
                     {"baseColorTexture", "metallicRoughnessTexture", "normalTexture",
                      "emissiveTexture", "occlusionTexture"}) {
                    const auto& parent =
                        slot == "baseColorTexture" || slot == "metallicRoughnessTexture" ? pbr
                                                                                         : material;
                    if (!parent.contains(slot))
                        continue;
                    const auto& info = parent.at(slot);
                    const auto extensions = info.value("extensions", nlohmann::json::object());
                    if (!extensions.contains("KHR_texture_transform"))
                        continue;
                    const auto& transform = extensions.at("KHR_texture_transform");
                    if (!transform.contains("texCoord"))
                        continue;
                    const auto selected = transform.at("texCoord").get<std::uint32_t>();
                    const auto ordinary = info.value("texCoord", std::uint32_t{0});
                    description.materialWarnings.push_back(
                        "glTF material " + std::to_string(index) + " \"" + name + "\" slot " +
                        std::string(slot) +
                        ": KHR_texture_transform.texCoord=" + std::to_string(selected) +
                        " is unsupported and ignored; using ordinary UVWSRC=" +
                        std::to_string(ordinary) + "; offset/rotation/scale are preserved");
                }
            }
        }
        return Result<GltfSourceDescription>::Ok(std::move(description));
    } catch (const nlohmann::json::exception& error) {
        return Result<GltfSourceDescription>::Err(
            ErrorCode::InvalidData, "Invalid glTF source description: " + std::string(error.what()),
            ErrorSubsystem::Tooling);
    }
}

auto RewriteGltfSourceUris(std::span<const std::byte> bytes,
                           std::span<const GltfUriRewrite> rewrites)
    -> Result<std::vector<std::byte>> {
    if (bytes.size() > 64U * 1024U * 1024U)
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "glTF JSON exceeds the source description limit",
                                                   ErrorSubsystem::Tooling);
    DUCT_TRY_ASSIGN(auto extracted, ExtractGltfJson(bytes));
    if (extracted.first.size() > 64U * 1024U * 1024U)
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "glTF JSON exceeds the source description limit",
                                                   ErrorSubsystem::Tooling);
    nlohmann::json document;
    try {
        document = nlohmann::json::parse(extracted.first.begin(), extracted.first.end());
    } catch (const nlohmann::json::exception& error) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData, "Invalid glTF source description: " + std::string(error.what()),
            ErrorSubsystem::Tooling);
    }
    if (!document.is_object())
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData, "glTF source must be an object", ErrorSubsystem::Tooling);
    DUCT_TRY(ApplyGltfUriRewrites(document, rewrites));
    std::string json;
    try {
        json = document.dump();
    } catch (const nlohmann::json::exception& error) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData, "Cannot serialize rewritten glTF: " + std::string(error.what()),
            ErrorSubsystem::Tooling);
    }
    if (!extracted.second) {
        if (json.size() > 64U * 1024U * 1024U)
            return Result<std::vector<std::byte>>::Err(
                ErrorCode::InvalidData, "Rewritten glTF JSON exceeds the source description limit",
                ErrorSubsystem::Tooling);
        std::vector<std::byte> rewritten(json.size());
        std::memcpy(rewritten.data(), json.data(), json.size());
        return Result<std::vector<std::byte>>::Ok(std::move(rewritten));
    }
    auto chunk = PadGltfJsonChunk(std::move(json));
    const auto jsonChunkLength = ReadGlbU32(bytes, 12);
    const auto restOffset = static_cast<std::size_t>(20) + jsonChunkLength;
    if (restOffset > bytes.size())
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData, "Invalid GLB source container", ErrorSubsystem::Tooling);
    const auto rest = bytes.subspan(restOffset);
    const auto total = static_cast<std::uint64_t>(20) + chunk.size() + rest.size();
    if (total > 64U * 1024U * 1024U || total > 0xffffffffULL)
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData, "Rewritten GLB exceeds the source description limit",
            ErrorSubsystem::Tooling);
    std::vector<std::byte> rebuilt(static_cast<std::size_t>(total));
    std::memcpy(rebuilt.data(), bytes.data(), 12);
    WriteGlbU32(rebuilt, 8, static_cast<std::uint32_t>(total));
    WriteGlbU32(rebuilt, 12, static_cast<std::uint32_t>(chunk.size()));
    WriteGlbU32(rebuilt, 16, 0x4e4f534aU);
    std::memcpy(rebuilt.data() + 20, chunk.data(), chunk.size());
    if (!rest.empty())
        std::memcpy(rebuilt.data() + 20 + chunk.size(), rest.data(), rest.size());
    return Result<std::vector<std::byte>>::Ok(std::move(rebuilt));
}
} // namespace duct::asset_manifest_io
