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
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <numbers>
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

[[nodiscard]] auto MakePreviewSphere() -> duct::resource::MeshResource {
    constexpr std::uint32_t kLongitudeSegments = 32;
    constexpr std::uint32_t kLatitudeSegments = 16;
    constexpr float kRadius = 0.5F;
    std::vector<duct::resource::StaticMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    for (std::uint32_t row = 0; row <= kLatitudeSegments; ++row) {
        const float v = float(row) / float(kLatitudeSegments);
        const float theta = v * std::numbers::pi_v<float>;
        for (std::uint32_t column = 0; column <= kLongitudeSegments; ++column) {
            const float u = float(column) / float(kLongitudeSegments);
            const float phi = u * 2.0F * std::numbers::pi_v<float>;
            const duct::math::float3 normal{std::sin(theta) * std::cos(phi), std::cos(theta),
                                            std::sin(theta) * std::sin(phi)};
            vertices.push_back({.position = normal * kRadius,
                                .normal = normal,
                                .texCoord0 = {u, v},
                                .tangent = {-std::sin(phi), 0.0F, std::cos(phi), 1.0F}});
        }
    }
    for (std::uint32_t row = 0; row < kLatitudeSegments; ++row) {
        for (std::uint32_t column = 0; column < kLongitudeSegments; ++column) {
            const auto a = row * (kLongitudeSegments + 1) + column;
            const auto b = a + kLongitudeSegments + 1;
            if (row != 0)
                indices.insert(indices.end(), {a, a + 1, b});
            if (row + 1 != kLatitudeSegments)
                indices.insert(indices.end(), {a + 1, b + 1, b});
        }
    }
    const auto count = static_cast<std::uint32_t>(indices.size());
    return duct::resource::MeshResource(std::move(vertices), std::move(indices), {{0, count, 0}});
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

[[nodiscard]] auto MakeScenePreviewTriangle() -> duct::resource::MeshResource {
    // Preserve the positions, UVs, normals and winding of the checked-in preview fixture.
    return duct::resource::MeshResource(
        {{{0, -0.5F, 0}, {0, 0, 1}, {0, 0}, {1, 0, 0, 1}},
         {{0.5F, 0.5F, 0}, {0, 0, 1}, {1, 0}, {1, 0, 0, 1}},
         {{-0.5F, 0.5F, 0}, {0, 0, 1}, {0, 1}, {1, 0, 0, 1}}},
        {0, 1, 2}, std::vector<duct::resource::MeshResource::SubMesh>{{0, 3, 0}});
}

[[nodiscard]] auto WriteMetadata(const std::filesystem::path& outputPath,
                                 std::span<const std::byte> bytes, std::string_view magic,
                                 std::uint32_t version, nlohmann::json parameters,
                                 std::string_view recipe = "editor-box-procedural-v1")
    -> Result<void> {
    const nlohmann::json metadata{
        {"tool", "duct_generate_editor_box"},
        {"baker_version", recipe},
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
        meshPath, meshBytes.Unwrap(), "DMSH", 3,
        {{"shape", "unit_box"}, {"half_extent", 0.5F}, {"vertex_count", 24}, {"index_count", 36}}));
    DUCT_TRY(WriteMetadata(materialPath, materialBytes.Unwrap(), "DMAT", 5,
                           {{"material_model", "StandardPBR"},
                            {"base_color", {0.72, 0.72, 0.72, 1.0}},
                            {"metallic", 0.0},
                            {"roughness", 0.4}}));
    DUCT_TRY_ASSIGN(auto sphereBytes, duct::resource::WriteMeshToBytes(MakePreviewSphere()));
    const auto spherePath = outputDirectory / "preview_sphere.ductmesh";
    DUCT_TRY(WriteBytes(spherePath, sphereBytes));
    DUCT_TRY(WriteMetadata(spherePath, sphereBytes, "DMSH", 3,
                           {{"shape", "uv_sphere"},
                            {"radius", 0.5},
                            {"longitude_segments", 32},
                            {"latitude_segments", 16},
                            {"vertex_count", 561},
                            {"index_count", 2880},
                            {"submesh_count", 1}},
                           "preview-sphere-procedural-v1"));
    DUCT_TRY_ASSIGN(auto previewBytes,
                    duct::resource::WriteMeshToBytes(MakeScenePreviewTriangle()));
    const auto previewPath = outputDirectory / "scene_preview.ductmesh";
    DUCT_TRY(WriteBytes(previewPath, previewBytes));
    return WriteMetadata(previewPath, previewBytes, "DMSH", 3,
                         {{"shape", "preview_triangle"}, {"vertex_count", 3}, {"index_count", 3}},
                         "preview-triangle-procedural-v1");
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
