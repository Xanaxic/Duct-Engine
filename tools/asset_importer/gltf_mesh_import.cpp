#include "gltf_mesh_import.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/math/double3.h"
#include "engine/core/math/mat3.h"

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>
#include <xatlas.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <numeric>
#include <span>

namespace duct::asset_importer {
namespace {

auto Finite(math::float3 v) -> bool {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

auto Unit(math::float3 v, math::float3 fallback) -> math::float3 {
    const float squared = math::Dot(v, v);
    return Finite(v) && squared > 0 && std::isfinite(squared) ? v / std::sqrt(squared) : fallback;
}

void Warn(MeshImportResult& result, const MeshImportOptions& options, std::string message) {
    if (result.warnings.size() >= options.maxWarnings)
        return;
    if (result.warnings.size() == options.maxWarnings - 1)
        message = "additional import warnings suppressed";
    result.warnings.push_back({MeshImportWarningSeverity::Warn, std::move(message)});
}

auto ImageUri(const cgltf_data& data, const cgltf_texture_view& view) -> std::string {
    if (!view.texture || !view.texture->image)
        return {};
    const auto& image = *view.texture->image;
    if (!image.uri || std::string_view(image.uri).starts_with("data:"))
        return "*" + std::to_string(&image - data.images);
    return image.uri;
}

auto Sampling(const cgltf_texture_view& view) -> resource::TextureSampling {
    resource::TextureSampling result;
    result.texCoord = static_cast<std::uint32_t>(view.texcoord);
    if (view.has_transform) {
        result.transform.offset = {view.transform.offset[0], view.transform.offset[1]};
        result.transform.rotation = view.transform.rotation;
        result.transform.scale = {view.transform.scale[0], view.transform.scale[1]};
        if (view.transform.has_texcoord)
            result.texCoord = static_cast<std::uint32_t>(view.transform.texcoord);
    }
    if (!view.texture || !view.texture->sampler)
        return result;
    const auto& sampler = *view.texture->sampler;
    const auto wrap = [](cgltf_wrap_mode mode) {
        switch (mode) {
        case cgltf_wrap_mode_repeat:
            return resource::TextureWrap::Repeat;
        case cgltf_wrap_mode_clamp_to_edge:
            return resource::TextureWrap::Clamp;
        case cgltf_wrap_mode_mirrored_repeat:
            return resource::TextureWrap::Mirror;
        }
        return static_cast<resource::TextureWrap>(UINT32_MAX);
    };
    result.sampler.wrapU = wrap(sampler.wrap_s);
    result.sampler.wrapV = wrap(sampler.wrap_t);
    result.sampler.magFilter = sampler.mag_filter == cgltf_filter_type_nearest
                                   ? resource::TextureFilter::Nearest
                               : sampler.mag_filter == cgltf_filter_type_linear ||
                                       sampler.mag_filter == cgltf_filter_type_undefined
                                   ? resource::TextureFilter::Linear
                                   : static_cast<resource::TextureFilter>(UINT32_MAX);
    switch (sampler.min_filter) {
    case cgltf_filter_type_nearest:
        result.sampler.minFilter = resource::TextureMinFilter::Nearest;
        break;
    case cgltf_filter_type_linear:
        result.sampler.minFilter = resource::TextureMinFilter::Linear;
        break;
    case cgltf_filter_type_nearest_mipmap_nearest:
        result.sampler.minFilter = resource::TextureMinFilter::NearestMipmapNearest;
        break;
    case cgltf_filter_type_linear_mipmap_nearest:
        result.sampler.minFilter = resource::TextureMinFilter::LinearMipmapNearest;
        break;
    case cgltf_filter_type_nearest_mipmap_linear:
        result.sampler.minFilter = resource::TextureMinFilter::NearestMipmapLinear;
        break;
    case cgltf_filter_type_linear_mipmap_linear:
    case cgltf_filter_type_undefined:
        break;
    default:
        result.sampler.minFilter = static_cast<resource::TextureMinFilter>(UINT32_MAX);
        break;
    }
    return result;
}

auto Material(const cgltf_data& data, const cgltf_material& source, std::uint32_t index)
    -> MaterialSlotInfo {
    MaterialSlotInfo result;
    result.materialSlot = index; // glTF source index, never a traversal or name-derived index.
    result.materialName = source.name ? source.name : "";
    const auto& pbr = source.pbr_metallic_roughness;
    const std::array views{&pbr.base_color_texture, &source.normal_texture,
                           &pbr.metallic_roughness_texture, &source.emissive_texture,
                           &source.occlusion_texture};
    const std::array uris{&result.albedoTextureUri, &result.normalTextureUri,
                          &result.metallicRoughnessTextureUri, &result.emissiveTextureUri,
                          &result.occlusionTextureUri};
    for (std::size_t i = 0; i < views.size(); ++i) {
        *uris[i] = ImageUri(data, *views[i]);
        result.textureSampling[i] = Sampling(*views[i]);
    }
    std::copy_n(pbr.base_color_factor, 4, result.baseColorFactor.begin());
    result.metallicFactor = pbr.metallic_factor;
    result.roughnessFactor = pbr.roughness_factor;
    for (std::size_t i = 0; i < 3; ++i)
        result.emissiveFactor[i] =
            source.emissive_factor[i] *
            (source.has_emissive_strength ? source.emissive_strength.emissive_strength : 1.0F);
    result.normalScale = source.normal_texture.scale;
    result.occlusionStrength = source.occlusion_texture.scale;
    result.alphaMode = source.alpha_mode == cgltf_alpha_mode_mask    ? "MASK"
                       : source.alpha_mode == cgltf_alpha_mode_blend ? "BLEND"
                                                                     : "OPAQUE";
    result.alphaCutoff = source.alpha_cutoff;
    result.doubleSided = source.double_sided != 0;
    result.hasTransmission = source.has_transmission != 0;
    return result;
}

auto ReadImages(const cgltf_data& data) -> Result<std::vector<EmbeddedTextureSource>> {
    std::vector<EmbeddedTextureSource> result;
    for (cgltf_size i = 0; i < data.images_count; ++i) {
        const auto& image = data.images[i];
        if (image.uri && !std::string_view(image.uri).starts_with("data:"))
            continue;
        EmbeddedTextureSource source;
        source.uri = "*" + std::to_string(i);
        source.formatHint = image.mime_type ? image.mime_type : "";
        if (image.buffer_view) {
            const auto* bytes = cgltf_buffer_view_data(image.buffer_view);
            if (!bytes)
                return Result<std::vector<EmbeddedTextureSource>>::Err(
                    ErrorCode::InvalidData, "glTF embedded image has no buffer data",
                    ErrorSubsystem::Tooling);
            source.bytes.resize(image.buffer_view->size);
            std::memcpy(source.bytes.data(), bytes, source.bytes.size());
        } else if (image.uri) {
            const std::string_view uri(image.uri);
            const auto comma = uri.find(',');
            if (comma == std::string_view::npos || !uri.substr(0, comma).ends_with(";base64"))
                return Result<std::vector<EmbeddedTextureSource>>::Err(
                    ErrorCode::InvalidData, "glTF image data URI must use base64",
                    ErrorSubsystem::Tooling);
            const auto encoded = uri.substr(comma + 1);
            if (encoded.empty() || encoded.size() % 4 != 0)
                return Result<std::vector<EmbeddedTextureSource>>::Err(
                    ErrorCode::InvalidData, "Invalid glTF image base64 length",
                    ErrorSubsystem::Tooling);
            const auto size = encoded.size() / 4 * 3 - (encoded.ends_with("==")  ? 2
                                                        : encoded.ends_with("=") ? 1
                                                                                 : 0);
            void* memory = nullptr;
            const cgltf_options options{};
            const auto decoded = cgltf_load_buffer_base64(&options, size, encoded.data(), &memory);
            std::unique_ptr<void, decltype(&std::free)> owned(memory, &std::free);
            if (decoded != cgltf_result_success)
                return Result<std::vector<EmbeddedTextureSource>>::Err(
                    ErrorCode::AssetCorrupted, "Invalid glTF image base64 data",
                    ErrorSubsystem::Tooling);
            source.bytes.resize(size);
            std::memcpy(source.bytes.data(), memory, size);
        }
        result.push_back(std::move(source));
    }
    return Result<std::vector<EmbeddedTextureSource>>::Ok(std::move(result));
}

auto Attribute(const cgltf_primitive& primitive, cgltf_attribute_type type, int index,
               cgltf_size count, cgltf_size components) -> Result<std::vector<float>> {
    const auto* accessor = cgltf_find_accessor(&primitive, type, index);
    if (!accessor)
        return Result<std::vector<float>>::Ok({});
    if (accessor->count != count || cgltf_num_components(accessor->type) != components)
        return Result<std::vector<float>>::Err(
            ErrorCode::InvalidData, "glTF vertex attribute has incompatible count or shape",
            ErrorSubsystem::Tooling);
    std::vector<float> values(count * components);
    if (cgltf_accessor_unpack_floats(accessor, values.data(), values.size()) != values.size())
        return Result<std::vector<float>>::Err(
            ErrorCode::InvalidData, "Cannot read glTF vertex attribute", ErrorSubsystem::Tooling);
    return Result<std::vector<float>>::Ok(std::move(values));
}

struct Geometry {
    std::vector<resource::StaticMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<resource::MeshResource::SubMesh> submeshes;
    bool needsLightmapUvs = false;
    bool hasTiledUv1 = false;
};

auto GenerateLightmapUvs(Geometry& geometry, const MeshImportOptions& options,
                         MeshImportResult& result) -> Result<void> {
    const std::unique_ptr<xatlas::Atlas, decltype(&xatlas::Destroy)> atlas(xatlas::Create(),
                                                                           &xatlas::Destroy);
    std::vector<std::uint32_t> firstVertices;
    firstVertices.reserve(geometry.submeshes.size());
    std::vector<std::uint32_t> localIndices;
    for (const auto& part : geometry.submeshes) {
        const auto indices = std::span{geometry.indices}.subspan(part.indexOffset, part.indexCount);
        const auto [first, last] = std::ranges::minmax(indices);
        firstVertices.push_back(first);
        localIndices.resize(indices.size());
        std::ranges::transform(indices, localIndices.begin(),
                               [first](auto index) { return index - first; });
        const auto& v = geometry.vertices[first];
        const xatlas::MeshDecl input{
            .vertexPositionData = &v.position,
            .vertexNormalData = &v.normal,
            .vertexUvData = &v.texCoord0,
            .indexData = localIndices.data(),
            .vertexCount = last - first + 1,
            .vertexPositionStride = sizeof(resource::StaticMeshVertex),
            .vertexNormalStride = sizeof(resource::StaticMeshVertex),
            .vertexUvStride = sizeof(resource::StaticMeshVertex),
            .indexCount = part.indexCount,
            .indexFormat = xatlas::IndexFormat::UInt32,
        };
        const auto error = xatlas::AddMesh(atlas.get(), input,
                                           static_cast<std::uint32_t>(geometry.submeshes.size()));
        if (error != xatlas::AddMeshError::Success)
            return Result<void>::Err(ErrorCode::InvalidData,
                                     std::string("xatlas could not add glTF primitive: ") +
                                         xatlas::StringForEnum(error),
                                     ErrorSubsystem::Tooling);
    }
    constexpr std::uint32_t kResolution = 1024;
    constexpr std::uint32_t kPadding = 4;
    xatlas::PackOptions pack{.padding = kPadding, .resolution = kResolution, .bruteForce = false};
    xatlas::ComputeCharts(atlas.get(), {.normalDeviationWeight = 4.F, .maxIterations = 1});
    xatlas::PackCharts(atlas.get(), pack);
    const auto maxDim = std::max(atlas->width, atlas->height);
    if (!detail::CanRefineLightmapAtlas(maxDim, atlas->chartCount)) {
        Warn(result, options,
             "xatlas first pack: " + std::to_string(atlas->width) + "x" +
                 std::to_string(atlas->height) + ", " + std::to_string(atlas->chartCount) +
                 " charts exceed the single-page refinement budget. Lightmap UVs not generated; "
                 "split fragmented geometry or import with --no-lightmap-uv.");
        return Result<void>::Ok();
    }
    if (maxDim > kResolution) {
        // Reserve the guard in receiver texels, not just in the larger packing image.
        pack.padding = static_cast<std::uint32_t>(
                           std::ceil(static_cast<double>(kPadding) * maxDim / kResolution)) +
                       1;
        xatlas::PackCharts(atlas.get(), pack);
    }
    if (atlas->atlasCount != 1 || atlas->meshCount != geometry.submeshes.size() ||
        atlas->width == 0 || atlas->height == 0)
        return Result<void>::Err(ErrorCode::InvalidData, "xatlas did not generate a lightmap page",
                                 ErrorSubsystem::Tooling);

    const float invWidth = 1.F / static_cast<float>(atlas->width);
    const float invHeight = 1.F / static_cast<float>(atlas->height);
    std::vector<bool> reused(geometry.vertices.size());
    std::vector<std::uint32_t> remap;
    for (std::size_t i = 0; i < geometry.submeshes.size(); ++i) {
        const auto& packed = atlas->meshes[i];
        const auto& part = geometry.submeshes[i];
        remap.resize(packed.vertexCount);
        for (std::uint32_t j = 0; j < packed.vertexCount; ++j) {
            const auto& uv = packed.vertexArray[j];
            const auto original = firstVertices[i] + uv.xref;
            auto vertex = geometry.vertices[original];
            vertex.texCoord1 = uv.atlasIndex < 0
                                   ? math::float2{}
                                   : math::float2{std::clamp(uv.uv[0] * invWidth, 0.F, 1.F),
                                                  std::clamp(uv.uv[1] * invHeight, 0.F, 1.F)};
            if (!reused[original]) {
                reused[original] = true;
                geometry.vertices[original] = vertex;
                remap[j] = original;
            } else {
                if (geometry.vertices.size() == options.maxVertices)
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "xatlas seam vertices exceed import cap",
                                             ErrorSubsystem::Tooling);
                remap[j] = static_cast<std::uint32_t>(geometry.vertices.size());
                geometry.vertices.push_back(vertex);
            }
        }
        for (std::uint32_t j = 0; j < part.indexCount; ++j)
            geometry.indices[part.indexOffset + j] = remap[packed.indexArray[j]];
    }
    return Result<void>::Ok();
}

auto AppendPrimitive(const cgltf_data& data, const cgltf_node& node,
                     const cgltf_primitive& primitive, Geometry& output, MeshImportResult& result,
                     const MeshImportOptions& options) -> Result<void> {
    if (primitive.type != cgltf_primitive_type_triangles &&
        primitive.type != cgltf_primitive_type_triangle_strip &&
        primitive.type != cgltf_primitive_type_triangle_fan)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "glTF point/line primitives are not supported",
                                 ErrorSubsystem::Tooling);
    if (primitive.targets_count || primitive.has_draco_mesh_compression)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "glTF morph targets and Draco geometry are not supported",
                                 ErrorSubsystem::Tooling);
    const auto* position = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
    if (!position || !position->count)
        return Result<void>::Err(ErrorCode::InvalidData, "glTF mesh has no position data",
                                 ErrorSubsystem::Tooling);
    const auto count = position->count;
    if (count > options.maxVertices || output.vertices.size() > options.maxVertices - count)
        return Result<void>::Err(ErrorCode::InvalidData, "vertex count exceeds cap",
                                 ErrorSubsystem::Tooling);
    const auto indexCount = primitive.indices ? primitive.indices->count : count;
    const bool triangles = primitive.type == cgltf_primitive_type_triangles;
    if (indexCount < 3 || (triangles && indexCount % 3 != 0))
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "glTF primitive has an invalid triangle index count",
                                 ErrorSubsystem::Tooling);
    const auto expandedCount = triangles ? indexCount : (indexCount - 2) * 3;
    if (expandedCount > options.maxIndices ||
        output.indices.size() > options.maxIndices - expandedCount)
        return Result<void>::Err(ErrorCode::InvalidData, "index count exceeds cap",
                                 ErrorSubsystem::Tooling);
    std::vector<std::uint32_t> sourceIndices(indexCount);
    if (primitive.indices) {
        if (cgltf_accessor_unpack_indices(primitive.indices, sourceIndices.data(),
                                          sizeof(std::uint32_t), indexCount) != indexCount)
            return Result<void>::Err(ErrorCode::InvalidData, "Cannot read glTF indices",
                                     ErrorSubsystem::Tooling);
    } else {
        std::iota(sourceIndices.begin(), sourceIndices.end(), 0U);
    }
    if (std::ranges::any_of(sourceIndices, [count](auto i) { return i >= count; }))
        return Result<void>::Err(ErrorCode::InvalidData, "glTF index is outside the vertex array",
                                 ErrorSubsystem::Tooling);
    std::vector<std::uint32_t> indices;
    indices.reserve(expandedCount);
    if (triangles) {
        indices = std::move(sourceIndices);
    } else {
        for (std::size_t i = 2; i < sourceIndices.size(); ++i) {
            const auto a = primitive.type == cgltf_primitive_type_triangle_fan ? 0 : i - 2;
            const bool flip = primitive.type == cgltf_primitive_type_triangle_strip && i % 2 != 0;
            indices.insert(indices.end(), {sourceIndices[a], sourceIndices[flip ? i : i - 1],
                                           sourceIndices[flip ? i - 1 : i]});
        }
    }
    DUCT_TRY_ASSIGN(auto positions,
                    Attribute(primitive, cgltf_attribute_type_position, 0, count, 3));
    DUCT_TRY_ASSIGN(auto normals, Attribute(primitive, cgltf_attribute_type_normal, 0, count, 3));
    DUCT_TRY_ASSIGN(auto uv, Attribute(primitive, cgltf_attribute_type_texcoord, 0, count, 2));
    DUCT_TRY_ASSIGN(auto uv1, Attribute(primitive, cgltf_attribute_type_texcoord, 1, count, 2));
    const auto* colorAccessor = cgltf_find_accessor(&primitive, cgltf_attribute_type_color, 0);
    const auto colorComponents = colorAccessor ? cgltf_num_components(colorAccessor->type) : 4;
    if (colorComponents != 3 && colorComponents != 4)
        return Result<void>::Err(ErrorCode::InvalidData, "glTF COLOR_0 must be vec3 or vec4",
                                 ErrorSubsystem::Tooling);
    DUCT_TRY_ASSIGN(auto color,
                    Attribute(primitive, cgltf_attribute_type_color, 0, count, colorComponents));
    DUCT_TRY_ASSIGN(auto tangents, Attribute(primitive, cgltf_attribute_type_tangent, 0, count, 4));
    if (normals.empty())
        Warn(result, options, "mesh has no normals; using default (0,1,0)");
    if (uv.empty())
        Warn(result, options, "mesh has no texture coordinates; using (0,0)");
    if (tangents.empty())
        Warn(result, options, "mesh has no tangents; generating tangent basis");
    const auto vectorAt = [](const std::vector<float>& values, std::size_t i) {
        return math::float3{values[i * 3], values[i * 3 + 1], values[i * 3 + 2]};
    };
    std::vector<math::float3> generatedTangents, generatedBitangents;
    if (tangents.empty()) {
        generatedTangents.resize(count);
        generatedBitangents.resize(count);
        const auto normalSampling = primitive.material && primitive.material->normal_texture.texture
                                        ? Sampling(primitive.material->normal_texture)
                                        : resource::TextureSampling{};
        const auto& tangentUv = normalSampling.texCoord == 1 ? uv1 : uv;
        const auto& transform = normalSampling.transform;
        const float cosine = std::cos(transform.rotation);
        const float sine = std::sin(transform.rotation);
        const auto uvDelta = [&](std::size_t from, std::size_t to) {
            const float x = (tangentUv[to * 2] - tangentUv[from * 2]) * transform.scale.x;
            const float y = (tangentUv[to * 2 + 1] - tangentUv[from * 2 + 1]) * transform.scale.y;
            // The offset cancels in the derivative; rotate the scaled difference as in the shader.
            return math::float2{cosine * x - sine * y, sine * x + cosine * y};
        };
        if (!tangentUv.empty()) {
            for (std::size_t i = 0; i < indices.size(); i += 3) {
                const auto a = indices[i], b = indices[i + 1], c = indices[i + 2];
                const auto edge1 = vectorAt(positions, b) - vectorAt(positions, a);
                const auto edge2 = vectorAt(positions, c) - vectorAt(positions, a);
                const auto d1 = uvDelta(a, b);
                const auto d2 = uvDelta(a, c);
                const float det = d1.x * d2.y - d1.y * d2.x;
                if (std::isfinite(det) && std::abs(det) > 1e-8F) {
                    const auto t = (edge1 * d2.y - edge2 * d1.y) / det;
                    const auto bvec = (edge2 * d1.x - edge1 * d2.x) / det;
                    for (const auto corner : {a, b, c}) {
                        generatedTangents[corner] += t;
                        generatedBitangents[corner] += bvec;
                    }
                }
            }
        }
    }
    float world[16];
    cgltf_node_transform_world(&node, world);
    const auto linear =
        math::float3x3::FromColumns({world[0], world[1], world[2]}, {world[4], world[5], world[6]},
                                    {world[8], world[9], world[10]});
    // Normal direction is unchanged by a common positive scale. Remove it before the
    // inverse's singularity test so centimeter-scale nodes are not mistaken for singular ones.
    float scale = 0;
    for (const auto& column : linear.m)
        for (const auto element : column)
            scale = (std::max)(scale, std::abs(element));
    auto normalizedLinear = linear;
    if (scale > 0)
        for (auto& column : normalizedLinear.m)
            for (auto& element : column)
                element /= scale;
    auto inverse = normalizedLinear.TryInverse();
    const auto normalMatrix =
        inverse.IsOk() ? inverse.Unwrap().Transposed() : math::float3x3::Identity();
    if (inverse.IsErr())
        Warn(result, options, "normal transform is singular; using default (0,1,0)");
    const float reflection = linear.Determinant() < 0 ? -1.0F : 1.0F;
    const auto base = static_cast<std::uint32_t>(output.vertices.size());
    bool completeUv1 = !uv1.empty();
    for (std::size_t i = 0; i < count; ++i) {
        resource::StaticMeshVertex vertex{};
        vertex.position =
            linear * vectorAt(positions, i) + math::float3{world[12], world[13], world[14]};
        if (!Finite(vertex.position))
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Mesh contains non-finite transformed position data",
                                     ErrorSubsystem::Tooling);
        const auto normal = normals.empty() ? math::float3{0, 1, 0} : vectorAt(normals, i);
        vertex.normal =
            inverse.IsOk() ? Unit(normalMatrix * normal, {0, 1, 0}) : math::float3{0, 1, 0};
        vertex.texCoord0 = uv.empty() ? math::float2{} : math::float2{uv[i * 2], uv[i * 2 + 1]};
        vertex.texCoord1 = uv1.empty() ? math::float2{} : math::float2{uv1[i * 2], uv1[i * 2 + 1]};
        if (!color.empty()) {
            const auto at = i * colorComponents;
            vertex.color = {color[at], color[at + 1], color[at + 2],
                            colorComponents == 4 ? color[at + 3] : 1.0F};
        }
        if (!std::isfinite(vertex.texCoord0.x) || !std::isfinite(vertex.texCoord0.y)) {
            vertex.texCoord0 = {};
            Warn(result, options, "mesh has non-finite texture coordinates; clamping to (0,0)");
        }
        if (!std::isfinite(vertex.texCoord1.x) || !std::isfinite(vertex.texCoord1.y)) {
            completeUv1 = false;
            vertex.texCoord1 = {};
            Warn(result, options, "mesh has non-finite TEXCOORD_1; clamping to (0,0)");
        }
        const auto lightUv = vertex.texCoord1;
        output.hasTiledUv1 |= lightUv.x < 0 || lightUv.x > 1 || lightUv.y < 0 || lightUv.y > 1;
        auto tangent = tangents.empty() ? generatedTangents[i]
                                        : math::float3{tangents[i * 4], tangents[i * 4 + 1],
                                                       tangents[i * 4 + 2]};
        float sign =
            tangents.empty()
                ? (math::Dot(math::Cross(normal, tangent), generatedBitangents[i]) < 0 ? -1.0F
                                                                                       : 1.0F)
                : tangents[i * 4 + 3];
        tangent = linear * tangent;
        const auto fallback = Unit(math::Cross(vertex.normal, std::abs(vertex.normal.z) < 0.9F
                                                                  ? math::float3{0, 0, 1}
                                                                  : math::float3{0, 1, 0}),
                                   {1, 0, 0});
        tangent = Unit(tangent - vertex.normal * math::Dot(vertex.normal, tangent), fallback);
        vertex.tangent = {tangent.x, tangent.y, tangent.z, (sign < 0 ? -1.0F : 1.0F) * reflection};
        output.vertices.push_back(vertex);
    }
    resource::MeshResource::SubMesh submesh;
    submesh.indexOffset = static_cast<std::uint32_t>(output.indices.size());
    submesh.indexCount = static_cast<std::uint32_t>(indices.size());
    submesh.materialSlot = static_cast<std::uint32_t>(
        primitive.material ? cgltf_material_index(&data, primitive.material)
                           : data.materials_count);
    const auto point = [](math::float3 p) { return math::double3{p.x, p.y, p.z}; };
    for (std::size_t i = 0; i < indices.size(); i += 3) {
        if (completeUv1) {
            const auto& a = output.vertices[base + indices[i]];
            const auto& b = output.vertices[base + indices[i + 1]];
            const auto& c = output.vertices[base + indices[i + 2]];
            const double ux = double(b.texCoord1.x) - a.texCoord1.x;
            const double uy = double(b.texCoord1.y) - a.texCoord1.y;
            const double vx = double(c.texCoord1.x) - a.texCoord1.x;
            const double vy = double(c.texCoord1.y) - a.texCoord1.y;
            if (ux * vy == uy * vx &&
                math::Cross(point(b.position) - point(a.position),
                            point(c.position) - point(a.position)) != math::double3{})
                completeUv1 = false;
        }
        output.indices.push_back(base + indices[i]);
        output.indices.push_back(base + indices[i + (reflection < 0 ? 2 : 1)]);
        output.indices.push_back(base + indices[i + (reflection < 0 ? 1 : 2)]);
    }
    output.needsLightmapUvs |= !completeUv1;
    output.submeshes.push_back(submesh);
    return Result<void>::Ok();
}

auto AppendNode(const cgltf_data& data, const cgltf_node& node, Geometry& geometry,
                MeshImportResult& result, const MeshImportOptions& options) -> Result<void> {
    if (node.skin || node.has_mesh_gpu_instancing)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "glTF skins and GPU instancing are not supported",
                                 ErrorSubsystem::Tooling);
    if (node.mesh) {
        for (cgltf_size i = 0; i < node.mesh->primitives_count; ++i) {
            DUCT_TRY(
                AppendPrimitive(data, node, node.mesh->primitives[i], geometry, result, options));
        }
    }
    for (cgltf_size i = 0; i < node.children_count; ++i) {
        DUCT_TRY(AppendNode(data, *node.children[i], geometry, result, options));
    }
    return Result<void>::Ok();
}
} // namespace

auto ImportMeshGltf(const std::filesystem::path& path, const MeshImportOptions& options)
    -> Result<MeshImportResult> {
    const cgltf_options parserOptions{};
    cgltf_data* parsed = nullptr;
    const auto read = cgltf_parse_file(&parserOptions, path.string().c_str(), &parsed);
    std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(parsed, &cgltf_free);
    if (read != cgltf_result_success)
        return Result<MeshImportResult>::Err(ErrorCode::AssetCorrupted,
                                             "cgltf could not parse source (result " +
                                                 std::to_string(read) + ")",
                                             ErrorSubsystem::Tooling);
    const auto buffers = cgltf_load_buffers(&parserOptions, data.get(), path.string().c_str());
    if (buffers != cgltf_result_success)
        return Result<MeshImportResult>::Err(ErrorCode::AssetCorrupted,
                                             "cgltf could not load buffers (result " +
                                                 std::to_string(buffers) + ")",
                                             ErrorSubsystem::Tooling);
    const auto valid = cgltf_validate(data.get());
    if (valid != cgltf_result_success)
        return Result<MeshImportResult>::Err(ErrorCode::InvalidData,
                                             "cgltf validation failed (result " +
                                                 std::to_string(valid) + ")",
                                             ErrorSubsystem::Tooling);
    if (data->animations_count || data->skins_count)
        return Result<MeshImportResult>::Err(ErrorCode::InvalidData,
                                             "glTF animations and skins are not supported",
                                             ErrorSubsystem::Tooling);
    for (cgltf_size i = 0; i < data->buffer_views_count; ++i)
        if (data->buffer_views[i].has_meshopt_compression)
            return Result<MeshImportResult>::Err(ErrorCode::InvalidData,
                                                 "glTF meshopt compression is not supported",
                                                 ErrorSubsystem::Tooling);
    MeshImportResult result;
    for (cgltf_size i = 0; i < data->materials_count; ++i)
        result.materialSlots.push_back(
            Material(*data, data->materials[i], static_cast<std::uint32_t>(i)));
    MaterialSlotInfo defaultMaterial;
    defaultMaterial.materialSlot = static_cast<std::uint32_t>(data->materials_count);
    result.materialSlots.push_back(std::move(defaultMaterial));
    DUCT_TRY_ASSIGN(result.embeddedTextures, ReadImages(*data));
    Geometry geometry;
    const auto* scene = data->scene ? data->scene : data->scenes_count ? &data->scenes[0] : nullptr;
    if (scene) {
        result.sceneName = scene->name ? scene->name : "";
        for (cgltf_size i = 0; i < scene->nodes_count; ++i) {
            DUCT_TRY(AppendNode(*data, *scene->nodes[i], geometry, result, options));
        }
    } else {
        for (cgltf_size i = 0; i < data->nodes_count; ++i) {
            if (!data->nodes[i].parent) {
                DUCT_TRY(AppendNode(*data, data->nodes[i], geometry, result, options));
            }
        }
    }
    if (geometry.vertices.empty() || geometry.indices.empty())
        return Result<MeshImportResult>::Err(ErrorCode::InvalidData,
                                             "glTF scene contains no triangle geometry",
                                             ErrorSubsystem::Tooling);
    if (options.generateLightmapUvs && geometry.needsLightmapUvs) {
        if (geometry.hasTiledUv1)
            return Result<MeshImportResult>::Err(
                ErrorCode::InvalidData,
                "glTF mixes tiled TEXCOORD_1 with missing or degenerate lightmap UVs",
                ErrorSubsystem::Tooling);
        const auto start = std::chrono::steady_clock::now();
        DUCT_TRY(GenerateLightmapUvs(geometry, options, result), path.string());
        result.lightmapUvSeconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    } else if (!options.generateLightmapUvs &&
               (geometry.needsLightmapUvs || geometry.hasTiledUv1)) {
        Warn(result, options,
             "Lightmap UV generation disabled; source TEXCOORD_1 is not bakeable.");
    }
    for (cgltf_size i = 0; i < data->meshes_count; ++i)
        result.sourceMeshCount += static_cast<std::uint32_t>(data->meshes[i].primitives_count);
    result.subMeshCount = static_cast<std::uint32_t>(geometry.submeshes.size());
    MeshImportResult completed(resource::MeshResource(std::move(geometry.vertices),
                                                      std::move(geometry.indices),
                                                      std::move(geometry.submeshes)),
                               result.sourceMeshCount);
    completed.subMeshCount = result.subMeshCount;
    completed.lightmapUvSeconds = result.lightmapUvSeconds;
    completed.materialSlots = std::move(result.materialSlots);
    for (const auto& submesh : completed.mesh.GetSubMeshes())
        completed.materialSlotCount =
            std::max(completed.materialSlotCount, submesh.materialSlot + 1);
    completed.embeddedTextures = std::move(result.embeddedTextures);
    completed.warnings = std::move(result.warnings);
    completed.warningCount = static_cast<std::uint32_t>(completed.warnings.size());
    completed.sceneName = std::move(result.sceneName);
    DUCT_TRY(resource::ValidateMeshAsset(completed.mesh));
    return Result<MeshImportResult>::Ok(std::move(completed));
}
} // namespace duct::asset_importer
