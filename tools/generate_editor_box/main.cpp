#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/math/vec2.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace {

using duct::ErrorCode;
using duct::ErrorSubsystem;
using duct::Result;

[[nodiscard]] auto MakeUnitBoxMesh() -> duct::resource::MeshResource {
    struct Face {
        duct::math::float3 normal{};
        duct::math::float3 tangent{};
        std::array<duct::math::float3, 4> corners{};
    };

    constexpr float kH = 0.5F;
    const std::array<Face, 6> faces{{
        {.normal = {1.0F, 0.0F, 0.0F},
         .tangent = {0.0F, 0.0F, -1.0F},
         .corners = {{{kH, -kH, kH}, {kH, -kH, -kH}, {kH, kH, -kH}, {kH, kH, kH}}}},
        {.normal = {-1.0F, 0.0F, 0.0F},
         .tangent = {0.0F, 0.0F, 1.0F},
         .corners = {{{-kH, -kH, -kH}, {-kH, -kH, kH}, {-kH, kH, kH}, {-kH, kH, -kH}}}},
        {.normal = {0.0F, 1.0F, 0.0F},
         .tangent = {1.0F, 0.0F, 0.0F},
         .corners = {{{-kH, kH, kH}, {kH, kH, kH}, {kH, kH, -kH}, {-kH, kH, -kH}}}},
        {.normal = {0.0F, -1.0F, 0.0F},
         .tangent = {1.0F, 0.0F, 0.0F},
         .corners = {{{-kH, -kH, -kH}, {kH, -kH, -kH}, {kH, -kH, kH}, {-kH, -kH, kH}}}},
        {.normal = {0.0F, 0.0F, 1.0F},
         .tangent = {1.0F, 0.0F, 0.0F},
         .corners = {{{-kH, -kH, kH}, {kH, -kH, kH}, {kH, kH, kH}, {-kH, kH, kH}}}},
        {.normal = {0.0F, 0.0F, -1.0F},
         .tangent = {-1.0F, 0.0F, 0.0F},
         .corners = {{{kH, -kH, -kH}, {-kH, -kH, -kH}, {-kH, kH, -kH}, {kH, kH, -kH}}}},
    }};
    constexpr std::array<duct::math::float2, 4> kUvs{{
        {0.0F, 1.0F},
        {1.0F, 1.0F},
        {1.0F, 0.0F},
        {0.0F, 0.0F},
    }};

    std::vector<duct::resource::StaticMeshVertex> vertices;
    vertices.reserve(24);
    std::vector<std::uint32_t> indices;
    indices.reserve(36);
    for (const Face& face : faces) {
        const auto base = static_cast<std::uint32_t>(vertices.size());
        for (std::size_t corner = 0; corner < face.corners.size(); ++corner) {
            duct::resource::StaticMeshVertex vertex{};
            vertex.position = face.corners[corner];
            vertex.normal = face.normal;
            vertex.texCoord0 = kUvs[corner];
            vertex.tangent = {face.tangent.x, face.tangent.y, face.tangent.z, 1.0F};
            vertices.push_back(vertex);
        }
        indices.insert(indices.end(), {base, base + 1U, base + 2U, base, base + 2U, base + 3U});
    }
    return duct::resource::MeshResource(std::move(vertices), std::move(indices));
}

[[nodiscard]] auto MakeEditorBoxMaterial() -> duct::resource::MaterialResource {
    return duct::resource::MaterialResource(duct::math::float4{0.72F, 0.72F, 0.72F, 1.0F}, 0.0F,
                                            0.4F);
}

[[nodiscard]] auto WriteBytes(const std::filesystem::path& path, std::span<const std::byte> bytes)
    -> Result<void> {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        return Result<void>::Err(ErrorCode::PermissionDenied,
                                 "Failed to open editor box output: " + path.string(),
                                 ErrorSubsystem::IO);
    }
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    if (!file) {
        return Result<void>::Err(ErrorCode::DiskFull,
                                 "Failed to write editor box output: " + path.string(),
                                 ErrorSubsystem::IO);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto WriteMetadata(const std::filesystem::path& outputPath,
                                 std::span<const std::byte> bytes, std::string_view magic,
                                 std::uint32_t version, nlohmann::json parameters) -> Result<void> {
    const nlohmann::json metadata{
        {"tool", "duct_generate_editor_box"},
        {"baker_version", "editor-box-procedural-v1"},
        {"output", outputPath.generic_string()},
        {"output_sha256", duct::core::FormatSha256Hex(duct::core::Sha256(bytes))},
        {"format", {{"magic", magic}, {"version", version}}},
        {"parameters", std::move(parameters)},
    };
    auto metadataPath = outputPath;
    metadataPath += ".meta.json";
    std::ofstream file(metadataPath, std::ios::trunc);
    if (!file) {
        return Result<void>::Err(ErrorCode::PermissionDenied,
                                 "Failed to open editor box metadata: " + metadataPath.string(),
                                 ErrorSubsystem::IO);
    }
    file << metadata.dump(2) << '\n';
    if (!file) {
        return Result<void>::Err(ErrorCode::DiskFull,
                                 "Failed to write editor box metadata: " + metadataPath.string(),
                                 ErrorSubsystem::IO);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto Generate(const std::filesystem::path& outputDirectory) -> Result<void> {
    std::error_code error;
    std::filesystem::create_directories(outputDirectory, error);
    if (error) {
        return Result<void>::Err(ErrorCode::PermissionDenied,
                                 "Failed to create editor box output directory: " + error.message(),
                                 ErrorSubsystem::IO);
    }

    auto meshBytes = duct::resource::WriteMeshToBytes(MakeUnitBoxMesh());
    if (meshBytes.IsErr()) {
        return Result<void>::Err(std::move(meshBytes).TakeError());
    }
    auto materialBytes = duct::resource::WriteMaterialToBytes(MakeEditorBoxMaterial());
    if (materialBytes.IsErr()) {
        return Result<void>::Err(std::move(materialBytes).TakeError());
    }

    const auto meshPath = outputDirectory / "editor_box.ductmesh";
    const auto materialPath = outputDirectory / "editor_box.ductmat";
    auto meshWrite = WriteBytes(meshPath, meshBytes.Unwrap());
    if (meshWrite.IsErr()) {
        return meshWrite;
    }
    auto materialWrite = WriteBytes(materialPath, materialBytes.Unwrap());
    if (materialWrite.IsErr()) {
        return materialWrite;
    }
    DUCT_TRY(WriteMetadata(
        meshPath, meshBytes.Unwrap(), "DMSH", 2,
        {{"shape", "unit_box"}, {"half_extent", 0.5F}, {"vertex_count", 24}, {"index_count", 36}}));
    return WriteMetadata(materialPath, materialBytes.Unwrap(), "DMAT", 3,
                         {{"material_model", "StandardPBR"},
                          {"base_color", {0.72, 0.72, 0.72, 1.0}},
                          {"metallic", 0.0},
                          {"roughness", 0.4}});
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "Usage: duct_generate_editor_box <output-directory>\n");
        return 1;
    }

    auto generated = Generate(std::filesystem::path{argv[1]});
    if (generated.IsErr()) {
        const std::string message{generated.GetError().Message()};
        std::fprintf(stderr, "duct_generate_editor_box failed: %s\n", message.c_str());
        return 1;
    }
    return 0;
}
