#pragma once

#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <span>

namespace duct::tests {
// The extension and baked variants share positions/normals and differ only in effective normal UV.
inline void WriteNormalTransformGltf(const std::filesystem::path& path, bool baked, float rotation,
                                     float scaleX, float scaleY) {
    std::array<float, 24> data{0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1,
                               0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    if (baked) {
        for (std::size_t i = 18; i < data.size(); i += 2) {
            const float x = data[i] * scaleX;
            const float y = data[i + 1] * scaleY;
            data[i] = .2F + std::cos(rotation) * x - std::sin(rotation) * y;
            data[i + 1] = .3F + std::sin(rotation) * x + std::cos(rotation) * y;
        }
    }
    const auto binaryName = path.stem().string() + ".bin";
    std::ofstream binary(path.parent_path() / binaryName, std::ios::binary);
    const auto bytes = std::as_bytes(std::span{data});
    binary.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
    ASSERT_TRUE(binary.good());
    binary.close();
    std::ofstream source(path);
    source
        << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
           R"("extensionsUsed":["KHR_texture_transform"],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"material":0}]}],)"
           R"("materials":[{"normalTexture":{"index":0)";
    if (!baked)
        source << R"(,"extensions":{"KHR_texture_transform":{"offset":[0.2,0.3],"rotation":)"
               << rotation << R"(,"scale":[)" << scaleX << ',' << scaleY << "]}}";
    source
        << R"(}}],"textures":[{"source":0}],"images":[{"uri":"normal.png"}],"buffers":[{"uri":")"
        << binaryName
        << R"(","byteLength":96}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
           R"({"buffer":0,"byteOffset":36,"byteLength":36},{"buffer":0,"byteOffset":72,"byteLength":24}],)"
           R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},)"
           R"({"bufferView":1,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":2,"componentType":5126,"count":3,"type":"VEC2"}]})";
    ASSERT_TRUE(source.good());
}
} // namespace duct::tests
