#include "engine/rendering/d3d12/d3d12_shader.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string_view>
#include <vector>

namespace {

using duct::rhi::ShaderBytecodeFormat;
using duct::rhi::ShaderModuleDesc;
using duct::rhi::ShaderStage;
using duct::rhi::ShaderStageMask;
using duct::rhi::d3d12::D3D12ShaderModule;
using duct::rhi::d3d12::D3D12ShaderResourceBinding;
using duct::rhi::d3d12::D3D12ShaderResourceKind;

[[nodiscard]] auto FixturePath(const char* name) -> std::filesystem::path {
    return std::filesystem::path(DUCT_D3D12_FIXTURE_DIR) / name;
}

[[nodiscard]] auto ShaderPackagePath(const char* name) -> std::filesystem::path {
    return std::filesystem::path(DUCT_SHADER_PACKAGE_DIR) / name;
}

[[nodiscard]] auto ReadBinaryFile(const std::filesystem::path& path) -> std::vector<std::byte> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        ADD_FAILURE() << "Failed to open binary file: " << path.string();
        return {};
    }

    const std::streamsize size = file.tellg();
    if (size < 0) {
        ADD_FAILURE() << "Failed to read binary file size: " << path.string();
        return {};
    }

    std::vector<std::byte> data(static_cast<std::size_t>(size));
    file.seekg(0, std::ios::beg);
    file.read(reinterpret_cast<char*>(data.data()), size);
    if (!file) {
        ADD_FAILURE() << "Failed to read binary file: " << path.string();
        return {};
    }
    return data;
}

[[nodiscard]] auto ReadFixture(const char* name) -> std::vector<std::byte> {
    return ReadBinaryFile(FixturePath(name));
}

[[nodiscard]] auto ReadShaderPackage(const char* name) -> std::vector<std::byte> {
    return ReadBinaryFile(ShaderPackagePath(name));
}

[[nodiscard]] auto MakeDesc(std::span<const std::byte> bytecode, ShaderStage stage,
                            const char* entryPoint) -> ShaderModuleDesc {
    ShaderModuleDesc desc;
    desc.format = ShaderBytecodeFormat::Dxil;
    desc.stage = stage;
    desc.bytecode = bytecode;
    desc.entryPoint = entryPoint;
    return desc;
}

[[nodiscard]] auto FindResource(const D3D12ShaderModule& shader, std::string_view name)
    -> const D3D12ShaderResourceBinding* {
    const auto& resources = shader.Reflection().resources;
    const auto it = std::find_if(resources.begin(), resources.end(),
                                 [name](const auto& binding) { return binding.name == name; });
    return it == resources.end() ? nullptr : &(*it);
}

void ExpectResource(const D3D12ShaderModule& shader, std::string_view name,
                    D3D12ShaderResourceKind kind, std::uint32_t bindPoint,
                    std::uint32_t space = 0u) {
    const D3D12ShaderResourceBinding* resource = FindResource(shader, name);
    ASSERT_NE(resource, nullptr) << "Missing reflected resource: " << name;
    EXPECT_EQ(resource->kind, kind);
    EXPECT_EQ(resource->bindPoint, bindPoint);
    EXPECT_EQ(resource->space, space);
    EXPECT_EQ(resource->count, 1u);
    EXPECT_EQ(resource->stages, ShaderStageMask::Fragment);
}

[[nodiscard]] auto IsMissingDxCompiler(std::string_view message) -> bool {
    return message.find("dxcompiler.dll") != std::string_view::npos;
}

} // namespace

TEST(D3D12Shader, RejectsSpirvBytecode) {
    const std::uint32_t spirvMagic = 0x07230203;
    std::array<std::byte, sizeof(spirvMagic)> bytecode{};
    std::memcpy(bytecode.data(), &spirvMagic, sizeof(spirvMagic));

    ShaderModuleDesc desc;
    desc.format = ShaderBytecodeFormat::Spirv;
    desc.bytecode = std::span<const std::byte>(bytecode);
    desc.entryPoint = "main";

    const auto result = D3D12ShaderModule::Create(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("only accepts DXIL"), std::string_view::npos);
}

TEST(D3D12Shader, RejectsDxilWithoutDxbcContainerMagic) {
    const std::array<std::byte, 4> bytecode{
        std::byte{'N'},
        std::byte{'O'},
        std::byte{'P'},
        std::byte{'E'},
    };

    const auto result =
        D3D12ShaderModule::Create(MakeDesc(bytecode, ShaderStage::Fragment, "PSMain"));
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("DXBC container magic"), std::string_view::npos);
}

TEST(D3D12Shader, ReflectsPixelShaderResourcesFromDxilFixture) {
    const std::vector<std::byte> bytecode = ReadFixture("d1_shader_reflection.ps.dxil");
    ASSERT_FALSE(bytecode.empty());

    auto result = D3D12ShaderModule::Create(MakeDesc(bytecode, ShaderStage::Fragment, "PSMain"));
    if (result.IsErr() && IsMissingDxCompiler(result.GetError().Message())) {
        GTEST_SKIP() << result.GetError().Message();
    }

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const D3D12ShaderModule shader = std::move(result).Unwrap();
    EXPECT_TRUE(shader.IsValid());
    EXPECT_EQ(shader.Stage(), ShaderStage::Fragment);
    EXPECT_STREQ(shader.EntryPoint(), "PSMain");
    EXPECT_EQ(shader.Bytecode().size(), bytecode.size());
    EXPECT_EQ(shader.Reflection().resources.size(), 3u);

    ExpectResource(shader, "FrameConstants", D3D12ShaderResourceKind::ConstantBuffer, 0);
    ExpectResource(shader, "baseColorTexture", D3D12ShaderResourceKind::TextureSrv, 1);
    ExpectResource(shader, "baseColorSampler", D3D12ShaderResourceKind::Sampler, 1);
}

TEST(D3D12Shader, ReflectsVertexShaderEntryWithoutResources) {
    const std::vector<std::byte> bytecode = ReadFixture("d1_shader_reflection.vs.dxil");
    ASSERT_FALSE(bytecode.empty());

    auto result = D3D12ShaderModule::Create(MakeDesc(bytecode, ShaderStage::Vertex, "VSMain"));
    if (result.IsErr() && IsMissingDxCompiler(result.GetError().Message())) {
        GTEST_SKIP() << result.GetError().Message();
    }

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const D3D12ShaderModule shader = std::move(result).Unwrap();
    EXPECT_EQ(shader.Stage(), ShaderStage::Vertex);
    EXPECT_STREQ(shader.EntryPoint(), "VSMain");
    EXPECT_TRUE(shader.Reflection().resources.empty());
    ASSERT_EQ(shader.Reflection().inputs.size(), 2u);
    EXPECT_EQ(shader.Reflection().inputs[0].semanticName, "POSITION");
    EXPECT_EQ(shader.Reflection().inputs[0].semanticIndex, 0u);
    EXPECT_EQ(shader.Reflection().inputs[0].registerIndex, 0u);
    EXPECT_FALSE(shader.Reflection().inputs[0].isSystemValue);
    EXPECT_EQ(shader.Reflection().inputs[1].semanticName, "TEXCOORD");
    EXPECT_EQ(shader.Reflection().inputs[1].semanticIndex, 0u);
    EXPECT_EQ(shader.Reflection().inputs[1].registerIndex, 1u);
    EXPECT_FALSE(shader.Reflection().inputs[1].isSystemValue);
}

TEST(D3D12Shader, ReflectsCheckedInTonemapPixelShaderPackage) {
    const std::vector<std::byte> bytecode = ReadShaderPackage("postprocess/tonemap.ps.dxil");
    ASSERT_FALSE(bytecode.empty());

    auto result = D3D12ShaderModule::Create(MakeDesc(bytecode, ShaderStage::Fragment, "main"));
    if (result.IsErr() && IsMissingDxCompiler(result.GetError().Message())) {
        GTEST_SKIP() << result.GetError().Message();
    }

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const D3D12ShaderModule shader = std::move(result).Unwrap();
    EXPECT_TRUE(shader.IsValid());
    EXPECT_EQ(shader.Stage(), ShaderStage::Fragment);
    EXPECT_STREQ(shader.EntryPoint(), "main");
    EXPECT_EQ(shader.Bytecode().size(), bytecode.size());
    EXPECT_EQ(shader.Reflection().resources.size(), 3u);

    ExpectResource(shader, "sceneColor", D3D12ShaderResourceKind::TextureSrv, 0);
    ExpectResource(shader, "sceneColorSampler", D3D12ShaderResourceKind::Sampler, 0);
    ExpectResource(shader, "TonemapParams", D3D12ShaderResourceKind::ConstantBuffer, 0, 1);
}
