#include "gltf_preflight.h"

#include "engine/core/error/result_macros.h"

#include "engine/resource/resource_types/resource_binary_io.h"
#include "source_path_internal.h"
#include "tools/asset_manifest_io/gltf_source_description.h"

#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace duct::asset_importer {

namespace {

enum class JsonTokenKind {
    BeginObject,
    EndObject,
    BeginArray,
    EndArray,
    Colon,
    Comma,
    String,
    Other,
    End,
    Invalid,
};

struct JsonToken {
    JsonTokenKind kind = JsonTokenKind::Invalid;
    std::string text;
    std::size_t offset = 0;
};

// Minimal JSON token scanner.
// Parses a string token from `"` to the matching unescaped `"`.
// Handles escapes: \", \\, \/, \b, \f, \n, \r, \t, \uXXXX.
// Does not decode Unicode; only avoids treating escaped quotes as terminators.
// Returns std::nullopt for unterminated strings, invalid escapes, or EOF inside string.
auto ParseJsonString(std::string_view json, std::size_t& pos) -> std::optional<std::string> {
    // pos points to the opening '"'
    ++pos; // skip opening quote
    std::string result;
    result.reserve(64);
    while (pos < json.size()) {
        char c = json[pos];
        if (c == '"') {
            ++pos; // consume closing quote
            return result;
        }
        if (c == '\\') {
            ++pos;
            if (pos >= json.size()) {
                // EOF inside escape sequence
                return std::nullopt;
            }
            char esc = json[pos];
            switch (esc) {
            case '"':
                result += '"';
                break;
            case '\\':
                result += '\\';
                break;
            case '/':
                result += '/';
                break;
            case 'b':
                result += '\b';
                break;
            case 'f':
                result += '\f';
                break;
            case 'n':
                result += '\n';
                break;
            case 'r':
                result += '\r';
                break;
            case 't':
                result += '\t';
                break;
            case 'u':
                // \uXXXX — consume 4 hex digits, append raw text
                if (pos + 4 >= json.size()) {
                    return std::nullopt;
                }
                for (int i = 0; i < 4; ++i) {
                    ++pos;
                    char hc = json[pos];
                    if (!((hc >= '0' && hc <= '9') || (hc >= 'a' && hc <= 'f') ||
                          (hc >= 'A' && hc <= 'F'))) {
                        return std::nullopt;
                    }
                }
                // Append the raw \uXXXX as-is (no Unicode decoding needed for
                // this preflight)
                result += "\\u";
                result += json.substr(pos - 3, 4);
                break;
            default:
                // Invalid escape
                return std::nullopt;
            }
            ++pos;
        } else {
            result += c;
            ++pos;
        }
    }
    // EOF inside string — unterminated
    return std::nullopt;
}

auto NextJsonToken(std::string_view json, std::size_t& pos) -> JsonToken {
    // Skip whitespace
    while (pos < json.size()) {
        char c = json[pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++pos;
        } else {
            break;
        }
    }
    if (pos >= json.size()) {
        return {JsonTokenKind::End, {}, pos};
    }

    char c = json[pos];
    std::size_t tokenOffset = pos;

    switch (c) {
    case '{':
        ++pos;
        return {JsonTokenKind::BeginObject, {}, tokenOffset};
    case '}':
        ++pos;
        return {JsonTokenKind::EndObject, {}, tokenOffset};
    case '[':
        ++pos;
        return {JsonTokenKind::BeginArray, {}, tokenOffset};
    case ']':
        ++pos;
        return {JsonTokenKind::EndArray, {}, tokenOffset};
    case ':':
        ++pos;
        return {JsonTokenKind::Colon, {}, tokenOffset};
    case ',':
        ++pos;
        return {JsonTokenKind::Comma, {}, tokenOffset};
    case '"': {
        auto optStr = ParseJsonString(json, pos);
        if (!optStr.has_value()) {
            return {JsonTokenKind::Invalid, {}, tokenOffset};
        }
        return {JsonTokenKind::String, std::move(*optStr), tokenOffset};
    }
    default:
        // Consume a non-string literal (number, true, false, null)
        ++pos;
        return {JsonTokenKind::Other, {}, tokenOffset};
    }
}

// GLB container constants
constexpr std::uint32_t kGlbMagic = 0x46546C67;
constexpr std::uint32_t kGlbVersion = 2;
constexpr std::uint32_t kChunkTypeJson = 0x4E4F534A;

// Draco detection state machine.
// Tracks JSON structure to determine where KHR_draco_mesh_compression appears.
struct DracoScanState {
    bool inExtensionsRequiredArray = false;
    bool inExtensionsUsedArray = false;
    std::string lastKey;
    int objectDepth = 0;
    int arrayDepth = 0;

    // Path tracking for primitive-level extensions detection.
    bool inMeshesArray = false;
    bool inPrimitivesArray = false;
    bool inPrimitiveObject = false;
    bool inPrimitiveExtensionsObject = false;

    // Path tracking for top-level asset metadata extraction.
    bool inAssetObject = false;
    int assetObjectLevel = -1;

    std::string assetVersion;
    std::string assetGenerator;

    // Record the objectDepth at which we entered the primitive and its
    // extensions.
    int primitiveObjectLevel = -1;
    int primitiveExtensionsLevel = -1;

    // Record the arrayDepth at which tracked arrays were entered,
    // so EndArray only clears flags at the correct nesting level.
    int meshesArrayDepth = -1;
    int primitivesArrayDepth = -1;
    int extensionsRequiredArrayDepth = -1;
    int extensionsUsedArrayDepth = -1;

    GltfDracoUsage dracoUsage = GltfDracoUsage::None;
    bool malformed = false;
};

auto ScanGltfJsonForDraco(std::string_view json) -> GltfPreflightReport {
    DracoScanState state;
    std::size_t pos = 0;
    std::string pendingString; // Most recent string token; may be key or value

    while (true) {
        auto token = NextJsonToken(json, pos);
        if (token.kind == JsonTokenKind::End) {
            break;
        }
        if (token.kind == JsonTokenKind::Invalid) {
            GltfPreflightReport report;
            report.malformedContainer = true;
            report.message =
                "JSON scan error: invalid token at offset " + std::to_string(token.offset);
            return report;
        }

        switch (token.kind) {
        case JsonTokenKind::BeginObject:
            state.objectDepth++;
            // Check if we're entering a primitive object inside the primitives
            // array.
            if (state.inPrimitivesArray && !state.inPrimitiveObject) {
                state.inPrimitiveObject = true;
                state.primitiveObjectLevel = state.objectDepth;
            }
            // Check if we're entering a primitive's extensions object.
            if (state.inPrimitiveObject && !state.inPrimitiveExtensionsObject &&
                state.lastKey == "extensions") {
                state.inPrimitiveExtensionsObject = true;
                state.primitiveExtensionsLevel = state.objectDepth;
            }
            // Check if we're entering the top-level "asset" object.
            if (!state.inAssetObject && state.lastKey == "asset" && state.objectDepth == 2) {
                state.inAssetObject = true;
                state.assetObjectLevel = state.objectDepth;
            }
            // Flush pending string as a value (not a key).
            if (!pendingString.empty()) {
                pendingString.clear();
            }
            break;

        case JsonTokenKind::EndObject: {
            // Flush pending string as a value before exiting scope.
            if (!pendingString.empty()) {
                if (state.inAssetObject) {
                    if (state.lastKey == "version" && state.assetVersion.empty()) {
                        state.assetVersion = pendingString;
                    } else if (state.lastKey == "generator" && state.assetGenerator.empty()) {
                        state.assetGenerator = pendingString;
                    }
                }
                if (state.inExtensionsRequiredArray &&
                    pendingString == "KHR_draco_mesh_compression") {
                    state.dracoUsage = GltfDracoUsage::Required;
                }
                if (state.inExtensionsUsedArray && pendingString == "KHR_draco_mesh_compression" &&
                    state.dracoUsage == GltfDracoUsage::None) {
                    state.dracoUsage = GltfDracoUsage::UsedOnly;
                }
                pendingString.clear();
            }
            // Exit tracked object scopes.
            if (state.inPrimitiveExtensionsObject &&
                state.objectDepth == state.primitiveExtensionsLevel) {
                state.inPrimitiveExtensionsObject = false;
                state.primitiveExtensionsLevel = -1;
            }
            if (state.inPrimitiveObject && state.objectDepth == state.primitiveObjectLevel) {
                state.inPrimitiveObject = false;
                state.primitiveObjectLevel = -1;
            }
            if (state.inAssetObject && state.objectDepth == state.assetObjectLevel) {
                state.inAssetObject = false;
                state.assetObjectLevel = -1;
            }
            state.objectDepth--;
            break;
        }

        case JsonTokenKind::BeginArray:
            state.arrayDepth++;
            // Track "meshes" array at top level.
            if (state.lastKey == "meshes" && state.objectDepth == 1) {
                state.inMeshesArray = true;
                state.meshesArrayDepth = state.arrayDepth;
            }
            // Track "primitives" array inside a mesh.
            if (state.lastKey == "primitives" && state.inMeshesArray && !state.inPrimitiveObject) {
                state.inPrimitivesArray = true;
                state.primitivesArrayDepth = state.arrayDepth;
            }
            // Track "extensionsRequired" array at top level.
            if (state.lastKey == "extensionsRequired" && state.objectDepth == 1) {
                state.inExtensionsRequiredArray = true;
                state.extensionsRequiredArrayDepth = state.arrayDepth;
            }
            // Track "extensionsUsed" array at top level.
            if (state.lastKey == "extensionsUsed" && state.objectDepth == 1) {
                state.inExtensionsUsedArray = true;
                state.extensionsUsedArrayDepth = state.arrayDepth;
            }
            // Flush pending string as a value.
            if (!pendingString.empty()) {
                pendingString.clear();
            }
            break;

        case JsonTokenKind::EndArray: {
            // Flush pending string as a value before exiting scope.
            if (!pendingString.empty()) {
                if (state.inAssetObject) {
                    if (state.lastKey == "version" && state.assetVersion.empty()) {
                        state.assetVersion = pendingString;
                    } else if (state.lastKey == "generator" && state.assetGenerator.empty()) {
                        state.assetGenerator = pendingString;
                    }
                }
                if (state.inExtensionsRequiredArray &&
                    pendingString == "KHR_draco_mesh_compression") {
                    state.dracoUsage = GltfDracoUsage::Required;
                }
                if (state.inExtensionsUsedArray && pendingString == "KHR_draco_mesh_compression" &&
                    state.dracoUsage == GltfDracoUsage::None) {
                    state.dracoUsage = GltfDracoUsage::UsedOnly;
                }
                pendingString.clear();
            }
            // Exit tracked array scopes — only when leaving the exact
            // nesting level where the array was entered.
            if (state.inExtensionsRequiredArray &&
                state.arrayDepth == state.extensionsRequiredArrayDepth) {
                state.inExtensionsRequiredArray = false;
                state.extensionsRequiredArrayDepth = -1;
            }
            if (state.inExtensionsUsedArray && state.arrayDepth == state.extensionsUsedArrayDepth) {
                state.inExtensionsUsedArray = false;
                state.extensionsUsedArrayDepth = -1;
            }
            if (state.inPrimitivesArray && state.arrayDepth == state.primitivesArrayDepth) {
                state.inPrimitivesArray = false;
                state.primitivesArrayDepth = -1;
            }
            if (state.inMeshesArray && state.arrayDepth == state.meshesArrayDepth) {
                state.inMeshesArray = false;
                state.meshesArrayDepth = -1;
            }
            state.arrayDepth--;
            break;
        }

        case JsonTokenKind::Colon:
            // The pending string becomes a key.
            if (!pendingString.empty()) {
                state.lastKey = std::move(pendingString);
                pendingString.clear();
                // Check for primitive-level Draco extension key.
                if (state.inPrimitiveExtensionsObject &&
                    state.lastKey == "KHR_draco_mesh_compression") {
                    state.dracoUsage = GltfDracoUsage::Primitive;
                }
            }
            break;

        case JsonTokenKind::Comma:
            // The pending string was a value.
            if (!pendingString.empty()) {
                if (state.inAssetObject) {
                    if (state.lastKey == "version" && state.assetVersion.empty()) {
                        state.assetVersion = pendingString;
                    } else if (state.lastKey == "generator" && state.assetGenerator.empty()) {
                        state.assetGenerator = pendingString;
                    }
                }
                if (state.inExtensionsRequiredArray &&
                    pendingString == "KHR_draco_mesh_compression") {
                    state.dracoUsage = GltfDracoUsage::Required;
                }
                if (state.inExtensionsUsedArray && pendingString == "KHR_draco_mesh_compression" &&
                    state.dracoUsage == GltfDracoUsage::None) {
                    state.dracoUsage = GltfDracoUsage::UsedOnly;
                }
                pendingString.clear();
            }
            break;

        case JsonTokenKind::String:
            // If there was a pending string, it was a value (not followed by
            // colon).
            if (!pendingString.empty()) {
                if (state.inAssetObject) {
                    if (state.lastKey == "version" && state.assetVersion.empty()) {
                        state.assetVersion = pendingString;
                    } else if (state.lastKey == "generator" && state.assetGenerator.empty()) {
                        state.assetGenerator = pendingString;
                    }
                }
                if (state.inExtensionsRequiredArray &&
                    pendingString == "KHR_draco_mesh_compression") {
                    state.dracoUsage = GltfDracoUsage::Required;
                }
                if (state.inExtensionsUsedArray && pendingString == "KHR_draco_mesh_compression" &&
                    state.dracoUsage == GltfDracoUsage::None) {
                    state.dracoUsage = GltfDracoUsage::UsedOnly;
                }
            }
            pendingString = std::move(token.text);
            break;

        case JsonTokenKind::Other:
            // Numbers, true, false, null — not relevant.
            // Flush pending string as a value.
            if (!pendingString.empty()) {
                if (state.inAssetObject) {
                    if (state.lastKey == "version" && state.assetVersion.empty()) {
                        state.assetVersion = pendingString;
                    } else if (state.lastKey == "generator" && state.assetGenerator.empty()) {
                        state.assetGenerator = pendingString;
                    }
                }
                if (state.inExtensionsRequiredArray &&
                    pendingString == "KHR_draco_mesh_compression") {
                    state.dracoUsage = GltfDracoUsage::Required;
                }
                if (state.inExtensionsUsedArray && pendingString == "KHR_draco_mesh_compression" &&
                    state.dracoUsage == GltfDracoUsage::None) {
                    state.dracoUsage = GltfDracoUsage::UsedOnly;
                }
                pendingString.clear();
            }
            break;

        case JsonTokenKind::End:
        case JsonTokenKind::Invalid:
            break;
        }

        // Early exit: once we've found the highest-priority usage, we can stop.
        if (state.dracoUsage == GltfDracoUsage::Required ||
            state.dracoUsage == GltfDracoUsage::Primitive) {
            break;
        }
    }

    // Flush any remaining pending string (could be a value at end of array).
    if (!pendingString.empty()) {
        if (state.inAssetObject) {
            if (state.lastKey == "version" && state.assetVersion.empty()) {
                state.assetVersion = pendingString;
            } else if (state.lastKey == "generator" && state.assetGenerator.empty()) {
                state.assetGenerator = pendingString;
            }
        }
        if (state.inExtensionsRequiredArray && pendingString == "KHR_draco_mesh_compression") {
            state.dracoUsage = GltfDracoUsage::Required;
        }
        if (state.inExtensionsUsedArray && pendingString == "KHR_draco_mesh_compression" &&
            state.dracoUsage == GltfDracoUsage::None) {
            state.dracoUsage = GltfDracoUsage::UsedOnly;
        }
    }

    GltfPreflightReport report;
    report.dracoUsage = state.dracoUsage;
    report.malformedContainer = state.malformed;
    report.assetVersion = std::move(state.assetVersion);
    report.assetGenerator = std::move(state.assetGenerator);

    switch (state.dracoUsage) {
    case GltfDracoUsage::Required:
        report.message = "glTF uses extensionsRequired with KHR_draco_mesh_compression";
        break;
    case GltfDracoUsage::Primitive:
        report.message = "glTF primitive uses KHR_draco_mesh_compression extension";
        break;
    case GltfDracoUsage::UsedOnly:
        report.message = "glTF lists KHR_draco_mesh_compression in extensionsUsed (no "
                         "decoder available)";
        break;
    case GltfDracoUsage::None:
        report.message = "No Draco usage detected";
        break;
    }

    return report;
}

// Existing Assimp glTF fixtures reach 20 levels. A 256-level import passes on the
// default Windows stack, while a deep chain overflows inside Assimp before our traversal.
constexpr std::size_t kMaxGltfNodeDepth = 256;
constexpr std::size_t kMaxGltfJsonBytes = 16U * 1024U * 1024U;

// Read a .gltf text file up to a 16 MiB cap.
auto ReadGltfFile(const std::filesystem::path& path) -> duct::Result<std::string> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return duct::Result<std::string>::Err(duct::ErrorCode::FileNotFound,
                                              "Failed to open .gltf file: " + path.string(),
                                              duct::ErrorSubsystem::Tooling);
    }
    auto size = file.tellg();
    if (size < 0) {
        return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                              "Failed to determine .gltf file size",
                                              duct::ErrorSubsystem::Tooling);
    }
    if (size > static_cast<std::streamsize>(kMaxGltfJsonBytes)) {
        return duct::Result<std::string>::Err(
            duct::ErrorCode::InvalidData,
            ".gltf file exceeds 16 MiB size cap: " + std::to_string(size) + " bytes",
            duct::ErrorSubsystem::Tooling);
    }
    std::string content(static_cast<std::size_t>(size), '\0');
    file.seekg(0);
    file.read(content.data(), size);
    if (!file.good()) {
        return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                              "Failed to read .gltf file: " + path.string(),
                                              duct::ErrorSubsystem::Tooling);
    }
    return duct::Result<std::string>::Ok(std::move(content));
}

// Read a .glb file, validate the container header, and extract the JSON chunk.
auto ReadGlbJsonChunk(const std::filesystem::path& path) -> duct::Result<std::string> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return duct::Result<std::string>::Err(duct::ErrorCode::FileNotFound,
                                              "Failed to open .glb file: " + path.string(),
                                              duct::ErrorSubsystem::Tooling);
    }
    auto fileSize = file.tellg();
    if (fileSize < 0) {
        return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                              "Failed to determine .glb file size",
                                              duct::ErrorSubsystem::Tooling);
    }
    if (fileSize < 12) {
        return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                              ".glb file too small for GLB header",
                                              duct::ErrorSubsystem::Tooling);
    }

    // Read 12-byte header
    std::byte header[12];
    file.seekg(0);
    file.read(reinterpret_cast<char*>(header), 12);
    if (!file.good()) {
        return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                              "Failed to read .glb header",
                                              duct::ErrorSubsystem::Tooling);
    }

    std::uint32_t magic = resource::detail::ReadU32LE(header);
    std::uint32_t version = resource::detail::ReadU32LE(header + 4);
    std::uint32_t totalLength = resource::detail::ReadU32LE(header + 8);

    if (magic != kGlbMagic) {
        return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                              "Invalid GLB magic: 0x" + std::to_string(magic) +
                                                  " (expected 0x46546C67)",
                                              duct::ErrorSubsystem::Tooling);
    }
    if (version != kGlbVersion) {
        return duct::Result<std::string>::Err(
            duct::ErrorCode::InvalidData,
            "Unsupported GLB version: " + std::to_string(version) + " (expected 2)",
            duct::ErrorSubsystem::Tooling);
    }
    if (totalLength != static_cast<std::uint32_t>(fileSize)) {
        return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                              "GLB total length (" + std::to_string(totalLength) +
                                                  ") does not match file size (" +
                                                  std::to_string(fileSize) + ")",
                                              duct::ErrorSubsystem::Tooling);
    }

    // Parse chunks to find the JSON chunk
    std::uint64_t offset = 12;
    bool foundJson = false;
    std::string jsonData;

    while (offset + 8 <= static_cast<std::uint64_t>(fileSize)) {
        std::byte chunkHeader[8];
        file.seekg(static_cast<std::streamoff>(offset));
        file.read(reinterpret_cast<char*>(chunkHeader), 8);
        if (!file.good()) {
            return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                                  "Failed to read GLB chunk header at offset " +
                                                      std::to_string(offset),
                                                  duct::ErrorSubsystem::Tooling);
        }

        std::uint32_t chunkLength = resource::detail::ReadU32LE(chunkHeader);
        std::uint32_t chunkType = resource::detail::ReadU32LE(chunkHeader + 4);

        // Validate chunk length
        std::uint64_t chunkEnd =
            static_cast<std::uint64_t>(offset) + 8 + static_cast<std::uint64_t>(chunkLength);
        if (chunkEnd > static_cast<std::uint64_t>(fileSize)) {
            return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                                  "GLB chunk length exceeds file size at offset " +
                                                      std::to_string(offset),
                                                  duct::ErrorSubsystem::Tooling);
        }
        if (chunkLength > static_cast<std::uint32_t>(std::numeric_limits<std::streamsize>::max())) {
            return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                                  "GLB chunk too large at offset " +
                                                      std::to_string(offset),
                                                  duct::ErrorSubsystem::Tooling);
        }

        if (chunkType == kChunkTypeJson) {
            if (foundJson) {
                return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                                      "GLB contains multiple JSON chunks",
                                                      duct::ErrorSubsystem::Tooling);
            }
            if (chunkLength > kMaxGltfJsonBytes) {
                return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                                      "GLB JSON chunk exceeds 16 MiB size cap: " +
                                                          std::to_string(chunkLength) + " bytes",
                                                      duct::ErrorSubsystem::Tooling);
            }
            jsonData.resize(chunkLength);
            file.seekg(static_cast<std::streamoff>(offset + 8));
            file.read(jsonData.data(), static_cast<std::streamsize>(chunkLength));
            if (!file.good()) {
                return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                                      "Failed to read GLB JSON chunk at offset " +
                                                          std::to_string(offset),
                                                      duct::ErrorSubsystem::Tooling);
            }
            foundJson = true;
            // Continue parsing chunks to validate structure, but we have the
            // JSON.
        }

        offset = chunkEnd;
    }

    if (!foundJson) {
        return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                              "GLB file has no JSON chunk",
                                              duct::ErrorSubsystem::Tooling);
    }

    return duct::Result<std::string>::Ok(std::move(jsonData));
}

} // namespace

auto RunGltfPreflight(const std::filesystem::path& path) -> duct::Result<GltfPreflightReport> {
    auto ext = detail::LowerExtension(path);

    std::string jsonContent;
    if (ext == ".gltf") {
        auto result = ReadGltfFile(path);
        if (result.IsErr()) {
            return duct::Result<GltfPreflightReport>::Err(std::move(result).TakeError());
        }
        jsonContent = std::move(result).Unwrap();
    } else if (ext == ".glb") {
        auto result = ReadGlbJsonChunk(path);
        if (result.IsErr()) {
            return duct::Result<GltfPreflightReport>::Err(std::move(result).TakeError());
        }
        jsonContent = std::move(result).Unwrap();
    } else {
        // Non-gltf/glb files skip preflight.
        GltfPreflightReport report;
        report.message = "not a glTF file; skipping preflight";
        return duct::Result<GltfPreflightReport>::Ok(report);
    }

    auto report = ScanGltfJsonForDraco(jsonContent);
    if (!report.malformedContainer) {
        DUCT_TRY_ASSIGN(auto nodeDepth, asset_manifest_io::MeasureGltfNodeDepth(jsonContent));
        if (nodeDepth > kMaxGltfNodeDepth) {
            return duct::Result<GltfPreflightReport>::Err(
                duct::ErrorCode::InvalidData,
                "glTF node depth exceeds limit " + std::to_string(kMaxGltfNodeDepth) + ", actual " +
                    std::to_string(nodeDepth),
                duct::ErrorSubsystem::Tooling);
        }
        // Direct imports retain the same source collection limits as ProjectAssets.
        auto source = asset_manifest_io::ParseGltfSourceDescription(
            std::as_bytes(std::span{jsonContent.data(), jsonContent.size()}));
        if (source.IsErr())
            return duct::PropagateError(std::move(source).TakeError(),
                                        "validating glTF source collections");
    }
    return duct::Result<GltfPreflightReport>::Ok(report);
}

} // namespace duct::asset_importer
