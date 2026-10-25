#include "engine/core/math/packing.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_assets/environment/cube_prefilter.h"
#include "engine/rendering/render_assets/environment/irradiance_probe_convolution.h"
#include "engine/rendering/render_runtime/irradiance_bake_gpu_volume.h"
#include "engine/rendering/render_runtime/lighting_bake_gpu_processor.h"
#include "engine/rendering/render_runtime/reflection_bake_gpu_images.h"
#include "engine/rendering/render_runtime/reflection_cube_encoder.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "tests/shared/irradiance_volume_fixture.h"
#include "tests/shared/rendering/rhi_resource_test_context.h"
#include "tools/texture_codec/texture_codec.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>
#include <tuple>
#include <vector>

namespace {
using namespace duct;
using namespace duct::rhi;
using math::float3;
using math::float4;
using tests::rendering::kResourceBackend;
using tests::rendering::RhiResourceContract;
const std::atomic_bool kRunning{false};

// Explicitly quantize both inputs before the CPU/GPU comparison, as actual capture does.
auto Input(std::uint32_t size, int pattern) -> render_assets::CubeRadiance {
    render_assets::CubeRadiance cube{.size = size};
    for (std::uint32_t face = 0; face < 6; ++face) {
        auto& pixels = cube.faces[face];
        for (std::uint32_t y = 0; y < size; ++y)
            for (std::uint32_t x = 0; x < size; ++x) {
                float distance = 65504;
                float3 rgb{2, 2, 2};
                if (pattern == 1) {
                    distance = ((x + y + face) % 7 == 0) ? 65504.0F
                                                         : ((x + face) % 3 == 0 ? -.125F : 100.0F);
                    rgb = {float(face + 1), float(x + 1) / size, float(y + 1) / size};
                } else if (pattern == 2 || pattern == 3) {
                    distance = face == 0 || (face == 1 && y < size / 2) ? -2.0F : 2.0F;
                    if (pattern == 3 && face == 1 && y == size / 2 && x == size / 2)
                        distance = -2;
                    rgb = {};
                } else if (pattern == 4) {
                    distance = 100;
                    rgb = {10, 10, 10};
                } else if (pattern == 6 || pattern == 7) {
                    distance = pattern == 7 && face == 0 ? 12.0F : 4.0F;
                    rgb = {};
                } else if (pattern >= 10) {
                    const auto group = (pattern - 10) / 3, delta = (pattern - 10) % 3;
                    const auto full = group == 0 ? 2U : 5U, half = group == 0 ? 4U : 1U;
                    bool back = face == full ||
                                (face == half && (group == 0 ? x >= size / 2 : y >= size / 2));
                    if (delta == 1 && face == 3 && x == size / 2 && y == size / 2)
                        back = true;
                    if (delta == 2 && face == full && x == size / 2 && y == size / 2)
                        back = false;
                    distance = back ? -2.0F : 2.0F;
                    rgb = {};
                } else if (pattern == 5) {
                    rgb = {};
                }
                auto q = [](float v) { return math::HalfBitsToFloat(math::FloatToHalfBits(v)); };
                pixels.push_back({q(rgb.x), q(rgb.y), q(rgb.z), q(distance)});
            }
    }
    return cube;
}

struct alignas(16) Word {
    std::uint32_t x{}, y{}, z{}, w{};
};
auto Bits(float4 v) -> Word {
    return std::bit_cast<Word>(v);
}

class LightingBakeGpu : public RhiResourceContract {
  protected:
    void TearDown() override {
        if (query_.IsValid()) {
            device_->WaitIdle();
            device_->DestroyTimestampQueryPool(query_);
            query_ = {};
        }
        RhiResourceContract::TearDown();
    }
    // A bounded one-cube candidate, using production formats and six ordinary 2D images.
    void Initialize(const render_assets::CubeRadiance& cube, std::uint32_t batch = 1) {
        size_ = cube.size;
        batchCount_ = batch;
        auto query = device_->CreateTimestampQueryPool(
            {.count = 2, .debugName = "lighting_bake_processing"});
        ASSERT_TRUE(query.IsOk());
        query_ = query.Unwrap();
        auto library = shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
        ASSERT_TRUE(library.IsOk()) << FormatError(library.GetError());
        auto package =
            library.Unwrap().FindVariantStage({.shader = shader::Id{"render_runtime.lighting_bake"},
                                               .variant = "default",
                                               .entryPoint = shader::EntryPointId{"main"}},
                                              shader::Stage::Compute, kResourceBackend);
        ASSERT_TRUE(package.IsOk()) << FormatError(package.GetError());
        const auto& data = package.Unwrap();
        auto module = device_->CreateShaderModule({.format = data.bytecode.format,
                                                   .stage = ShaderStage::Compute,
                                                   .bytecode = data.bytecode.bytes,
                                                   .entryPoint = "main"});
        ASSERT_TRUE(module.IsOk()) << FormatError(module.GetError());
        shaders_.push_back(module.Unwrap());
        std::array<BindGroupLayoutEntry, 7> entries{};
        for (std::uint32_t b = 0; b < entries.size(); ++b)
            entries[b] = {.binding = b,
                          .type = b == 0 ? BindingType::StorageBuffer
                                         : BindingType::CombinedImageSampler,
                          .stages = ShaderStageMask::Compute};
        auto groups = device_->CreateBindGroupLayout({.bindings = entries});
        ASSERT_TRUE(groups.IsOk()) << FormatError(groups.GetError());
        bindGroupLayouts_.push_back(groups.Unwrap());
        const PushConstantRange push{.stages = ShaderStageMask::Compute, .size = 64};
        auto layout = device_->CreatePipelineLayout(
            {.bindGroupLayouts = std::span{&bindGroupLayouts_.back(), 1},
             .pushConstantRanges = std::span{&push, 1}});
        ASSERT_TRUE(layout.IsOk()) << FormatError(layout.GetError());
        layouts_.push_back(layout.Unwrap());
        auto pipeline = device_->CreateComputePipeline(
            {.computeShader = shaders_.back(), .pipelineLayout = layouts_.back()});
        ASSERT_TRUE(pipeline.IsOk()) << FormatError(pipeline.GetError());
        computePipelines_.push_back(pipeline.Unwrap());
        auto sampler = device_->CreateSampler({});
        ASSERT_TRUE(sampler.IsOk());
        samplers_.push_back(sampler.Unwrap());
        const auto pitch =
            Align(size_ * 8, device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
        for (std::uint32_t source = 0; source < batchCount_ * 6; ++source) {
            auto texture =
                device_->CreateTexture({.width = size_,
                                        .height = size_,
                                        .format = Format::R16G16B16A16_SFloat,
                                        .usage = TextureUsage::Sampled | TextureUsage::TransferDst |
                                                 TextureUsage::TransferSrc});
            ASSERT_TRUE(texture.IsOk()) << FormatError(texture.GetError());
            textures_.push_back(texture.Unwrap());
            std::vector<std::byte> bytes(pitch * size_);
            for (std::uint32_t y = 0; y < size_; ++y)
                for (std::uint32_t x = 0; x < size_; ++x) {
                    const auto p = cube.faces[source % 6][y * size_ + x];
                    const std::array half{math::FloatToHalfBits(p.x), math::FloatToHalfBits(p.y),
                                          math::FloatToHalfBits(p.z), math::FloatToHalfBits(p.w)};
                    std::memcpy(bytes.data() + y * pitch + x * 8, half.data(), 8);
                }
            auto upload = Buffer({.size = bytes.size(),
                                  .usage = BufferUsage::TransferSrc,
                                  .memoryUsage = MemoryUsage::CpuToGpu});
            ASSERT_TRUE(device_->WriteBuffer(upload, 0, bytes).IsOk());
            ASSERT_TRUE(
                device_
                    ->CopyBufferToTexture(upload, texture.Unwrap(),
                                          {.bufferRowLength = static_cast<std::uint32_t>(pitch / 8),
                                           .width = size_,
                                           .height = size_})
                    .IsOk());
        }
        // Each direction is computed once; distance integration uses the original sparse splats.
        std::array<std::vector<Word>, 196> bins;
        for (std::uint32_t face = 0; face < 6; ++face)
            for (std::uint32_t y = 0; y < size_; ++y)
                for (std::uint32_t x = 0; x < size_; ++x) {
                    const auto direction = render_assets::CubeDirection(
                        face, 2 * (x + .5F) / size_ - 1, 2 * (y + .5F) / size_ - 1);
                    const auto area = [](double u, double v) {
                        return std::atan2(u * v, std::sqrt(u * u + v * v + 1));
                    };
                    const double u0 = 2.0 * x / size_ - 1, v0 = 2.0 * y / size_ - 1;
                    const double u1 = 2.0 * (x + 1) / size_ - 1, v1 = 2.0 * (y + 1) / size_ - 1;
                    const double angle = area(u0, v0) - area(u0, v1) - area(u1, v0) + area(u1, v1);
                    const auto index = static_cast<std::uint32_t>(table_.size());
                    table_.push_back(Bits({direction.x, direction.y, direction.z, float(angle)}));
                    const auto uv = math::PackNormalOctahedral(direction);
                    const float px = uv.x * 14 + .5F, py = uv.y * 14 + .5F;
                    const auto ix = std::uint32_t(px), iy = std::uint32_t(py);
                    for (std::uint32_t dy = 0; dy < 2; ++dy)
                        for (std::uint32_t dx = 0; dx < 2; ++dx) {
                            const auto dest =
                                resource::IrradianceBorderSource(ix + dx, iy + dy, 14);
                            const float w = float(angle * (dx ? px - ix : 1 - (px - ix)) *
                                                  (dy ? py - iy : 1 - (py - iy)));
                            bins[(dest[1] - 1) * 14 + dest[0] - 1].push_back(
                                {index, std::bit_cast<std::uint32_t>(w), 0, 0});
                        }
                }
        energyJobs_ = static_cast<std::uint32_t>(table_.size());
        for (std::uint32_t y = 0; y < 6; ++y)
            for (std::uint32_t x = 0; x < 6; ++x) {
                const auto n = math::UnpackNormalOctahedral({(x + .5F) / 6, (y + .5F) / 6});
                table_.push_back(Bits({n.x, n.y, n.z, 0}));
            }
        distanceJobs_ = static_cast<std::uint32_t>(table_.size());
        table_.resize(table_.size() + 196);
        coefficients_ = static_cast<std::uint32_t>(table_.size());
        for (std::uint32_t i = 0; i < 196; ++i) {
            const auto begin = static_cast<std::uint32_t>(table_.size()) - coefficients_;
            table_.insert(table_.end(), bins[i].begin(), bins[i].end());
            table_[distanceJobs_ + i] = {
                begin, static_cast<std::uint32_t>(table_.size()) - coefficients_, 0, 0};
        }
        skyJobs_ = static_cast<std::uint32_t>(table_.size());
        for (std::uint32_t y = 0; y < 6; ++y)
            for (std::uint32_t x = 0; x < 6; ++x) {
                const auto n = math::UnpackNormalOctahedral({(x + .5F) / 6, (y + .5F) / 6});
                for (std::uint32_t level = 0; level < 4; ++level)
                    table_.push_back(Bits({n.x, n.y, n.z, float(level) / 3}));
            }
        reflectionJobs_ = static_cast<std::uint32_t>(table_.size());
        for (std::uint32_t face = 0; face < 6; ++face)
            for (std::uint32_t mip = 0; mip < static_cast<std::uint32_t>(std::bit_width(size_));
                 ++mip) {
                const auto side = size_ >> mip;
                for (std::uint32_t y = 0; y < side; ++y)
                    for (std::uint32_t x = 0; x < side; ++x) {
                        const auto n = render_assets::CubeDirection(face, 2 * (x + .5F) / side - 1,
                                                                    2 * (y + .5F) / side - 1);
                        table_.push_back(Bits(
                            {n.x, n.y, n.z,
                             (size_ == 1 ? 0.0F : float(mip) / float(std::bit_width(size_) - 1))}));
                    }
            }
        reflectionCount_ = static_cast<std::uint32_t>(table_.size()) - reflectionJobs_;
        packJobs_ = static_cast<std::uint32_t>(table_.size());
        resultPitch_ = static_cast<std::uint32_t>(
            Align(64, device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment));
        std::vector<std::uint32_t> refs(resultPitch_ * 32 / 2,
                                        3); // Deterministic unused row padding.
        for (std::uint32_t y = 0; y < 8; ++y)
            for (std::uint32_t x = 0; x < 8; ++x) {
                const auto from = resource::IrradianceBorderSource(x, y, 6);
                const auto i = (from[1] - 1) * 6 + from[0] - 1;
                for (std::uint32_t c = 0; c < 4; ++c)
                    refs[y * resultPitch_ / 2 + x * 4 + c] = i * 4 + c;
            }
        for (std::uint32_t y = 0; y < 16; ++y)
            for (std::uint32_t x = 0; x < 16; ++x) {
                const auto from = resource::IrradianceBorderSource(x, y, 14);
                const auto i = 36 + (from[1] - 1) * 14 + from[0] - 1;
                refs[(8 + y) * resultPitch_ / 2 + x * 2] = i * 4;
                refs[(8 + y) * resultPitch_ / 2 + x * 2 + 1] = i * 4 + 1;
            }
        for (std::uint32_t y = 0; y < 8; ++y)
            for (std::uint32_t x = 0; x < 8; ++x) {
                const auto from = resource::IrradianceBorderSource(x, y, 6);
                const auto i = 232 + ((from[1] - 1) * 6 + from[0] - 1) * 4;
                for (std::uint32_t level = 0; level < 4; ++level)
                    refs[(24 + y) * resultPitch_ / 2 + (level / 2) * 16 + x * 2 + level % 2] =
                        (i + level) * 4;
            }
        for (std::size_t i = 0; i < refs.size(); i += 8)
            table_.push_back({refs[i] | (refs[i + 1] << 16), refs[i + 2] | (refs[i + 3] << 16),
                              refs[i + 4] | (refs[i + 5] << 16),
                              refs[i + 6] | (refs[i + 7] << 16)});
        packCount_ = static_cast<std::uint32_t>(table_.size()) - packJobs_;
        reflectionPackJobs_ = static_cast<std::uint32_t>(table_.size());
        std::uint32_t pixelOffset = 0;
        for (std::uint32_t face = 0; face < 6; ++face)
            for (std::uint32_t mip = 0; mip < static_cast<std::uint32_t>(std::bit_width(size_));
                 ++mip) {
                const auto extent = size_ >> mip;
                const auto mipPitch = static_cast<std::uint32_t>(std::max<std::uint64_t>(
                    16, Align(extent * 8,
                              device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment)));
                const auto offset =
                    Align(reflectionByteCount_,
                          std::max<std::uint64_t>(
                              16, device_->GetFeatureProfile().limits.bufferCopyOffsetAlignment));
                reflectionImages_.push_back({extent, mipPitch, face, mip, offset});
                for (std::uint32_t y = 0; y < extent; ++y)
                    for (std::uint32_t x = 0; x < extent; x += 2) {
                        const auto index = pixelOffset + y * extent + x;
                        table_.push_back(
                            {index, x + 1 < extent ? index + 1 : 0xffffffffU,
                             static_cast<std::uint32_t>((offset + y * mipPitch + x * 8ULL) / 16),
                             0});
                    }
                pixelOffset += extent * extent;
                reflectionByteCount_ = offset + mipPitch * extent;
            }
        reflectionPackCount_ = static_cast<std::uint32_t>(table_.size()) - reflectionPackJobs_;
        outputOffset_ = static_cast<std::uint32_t>(table_.size());
        packedOffset_ = static_cast<std::uint32_t>(
            Align((outputOffset_ + 378 + reflectionCount_) * 16ULL,
                  device_->GetFeatureProfile().limits.bufferCopyOffsetAlignment) /
            16);
        reflectionPackedOffset_ = static_cast<std::uint32_t>(
            Align((packedOffset_ + packCount_) * 16ULL,
                  device_->GetFeatureProfile().limits.bufferCopyOffsetAlignment) /
            16);
        probeDataOffset_ = static_cast<std::uint32_t>(
            Align(reflectionPackedOffset_ * 16ULL + reflectionByteCount_,
                  device_->GetFeatureProfile().limits.bufferCopyOffsetAlignment) /
            16);
        probeStride_ = static_cast<std::uint32_t>(
            Align((probeDataOffset_ - outputOffset_) * 16ULL + resultPitch_,
                  std::max<std::uint64_t>(
                      16, device_->GetFeatureProfile().limits.bufferCopyOffsetAlignment)) /
            16);
        table_.resize(outputOffset_ + probeStride_ * batchCount_);
        work_ = Buffer(
            {.size = table_.size() * 16,
             .usage = BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc,
             .memoryUsage = MemoryUsage::GpuOnly});
        auto upload = Buffer({.size = table_.size() * 16,
                              .usage = BufferUsage::TransferSrc,
                              .memoryUsage = MemoryUsage::CpuToGpu});
        ASSERT_TRUE(device_->WriteBuffer(upload, 0, std::as_bytes(std::span{table_})).IsOk());
        ASSERT_TRUE(device_->CopyBuffer(upload, work_, 0, 0, table_.size() * 16).IsOk());
        readback_ = Buffer({.size = (378 + reflectionCount_) * 16ULL,
                            .usage = BufferUsage::TransferDst,
                            .memoryUsage = MemoryUsage::GpuToCpu});
        for (std::uint32_t instance = 0; instance < batchCount_; ++instance) {
            auto group = device_->AllocateBindGroup(bindGroupLayouts_.back());
            ASSERT_TRUE(group.IsOk());
            bindGroups_.push_back(group.Unwrap());
            std::vector<BindGroupWrite> writes{
                {.bindGroup = group.Unwrap(),
                 .binding = 0,
                 .type = BindingType::StorageBuffer,
                 .buffer = {.buffer = work_, .range = table_.size() * 16, .stride = 16}}};
            for (std::uint32_t face = 0; face < 6; ++face)
                writes.push_back({.bindGroup = group.Unwrap(),
                                  .binding = face + 1,
                                  .type = BindingType::CombinedImageSampler,
                                  .image = {.texture = textures_[instance * 6 + face],
                                            .sampler = samplers_.back()}});
            ASSERT_TRUE(device_->UpdateBindGroup(writes).IsOk());
        }
        for (std::uint32_t instance = 0; instance < batchCount_; ++instance) {
            for (auto [width, height, format] : {std::tuple{8U, 8U, Format::R16G16B16A16_SFloat},
                                                 std::tuple{16U, 24U, Format::R16G16_SFloat}}) {
                auto texture = device_->CreateTexture({.width = width,
                                                       .height = height,
                                                       .format = format,
                                                       .usage = TextureUsage::Sampled |
                                                                TextureUsage::TransferDst |
                                                                TextureUsage::TransferSrc});
                ASSERT_TRUE(texture.IsOk());
                textures_.push_back(texture.Unwrap());
            }
            auto cubeOutput = device_->CreateTexture(
                {.width = size_,
                 .height = size_,
                 .mipLevels = static_cast<std::uint32_t>(std::bit_width(size_)),
                 .arrayLayers = 6,
                 .format = Format::R16G16B16A16_SFloat,
                 .dimension = TextureDimension::TextureCube,
                 .usage = TextureUsage::Sampled | TextureUsage::TransferDst |
                          TextureUsage::TransferSrc});
            ASSERT_TRUE(cubeOutput.IsOk()) << FormatError(cubeOutput.GetError());
            textures_.push_back(cubeOutput.Unwrap());
            auto probeData =
                device_->CreateTexture({.width = 1,
                                        .height = 1,
                                        .format = Format::R16G16B16A16_SFloat,
                                        .usage = TextureUsage::Sampled | TextureUsage::TransferDst |
                                                 TextureUsage::TransferSrc});
            ASSERT_TRUE(probeData.IsOk());
            textures_.push_back(probeData.Unwrap());
        }
    }
    static auto Align(std::uint64_t value, std::uint64_t alignment) -> std::uint64_t {
        return (value + alignment - 1) / alignment * alignment;
    }
    auto ReadImages(std::uint32_t instance = 0) -> std::array<std::vector<std::uint16_t>, 2> {
        std::array<std::vector<std::uint16_t>, 2> result;
        for (std::uint32_t i = 0; i < 2; ++i) {
            const auto height = i == 0 ? 8U : 24U;
            const auto buffer = Buffer({.size = resultPitch_ * height,
                                        .usage = BufferUsage::TransferDst,
                                        .memoryUsage = MemoryUsage::GpuToCpu});
            auto copied =
                device_->CopyTextureToBuffer(OutputTexture(instance, i), buffer,
                                             {.bufferRowLength = resultPitch_ / (i == 0 ? 8U : 4U),
                                              .width = i == 0 ? 8U : 16U,
                                              .height = height});
            EXPECT_TRUE(copied.IsOk()) << FormatError(copied.GetError());
            std::vector<std::byte> bytes(resultPitch_ * height);
            EXPECT_TRUE(device_->ReadBuffer(buffer, 0, bytes).IsOk());
            result[i].resize(height * 32);
            for (std::uint32_t y = 0; y < height; ++y)
                std::memcpy(result[i].data() + y * 32, bytes.data() + y * resultPitch_, 64);
        }
        return result;
    }
    auto ReadReflection(std::uint32_t instance = 0) -> std::vector<std::byte> {
        const auto buffer = Buffer({.size = reflectionByteCount_,
                                    .usage = BufferUsage::TransferDst,
                                    .memoryUsage = MemoryUsage::GpuToCpu});
        std::vector<std::byte> result;
        for (const auto& image : reflectionImages_) {
            const auto readPitch =
                kResourceBackend == Backend::Vulkan ? image.extent * 8 : image.pitch;
            auto copied = device_->CopyTextureToBuffer(OutputTexture(instance, 2), buffer,
                                                       {.bufferRowLength = readPitch / 8,
                                                        .subresource = {image.mip, image.face},
                                                        .width = image.extent,
                                                        .height = image.extent});
            EXPECT_TRUE(copied.IsOk()) << FormatError(copied.GetError());
            std::vector<std::byte> bytes(readPitch * image.extent);
            EXPECT_TRUE(device_->ReadBuffer(buffer, 0, bytes).IsOk());
            for (std::uint32_t y = 0; y < image.extent; ++y)
                result.insert(result.end(), bytes.begin() + y * readPitch,
                              bytes.begin() + y * readPitch + image.extent * 8);
        }
        return result;
    }
    auto Run(bool reflection = false, bool verify = true, std::uint32_t samples = 256)
        -> std::vector<float4> {
        namespace fg = frame_graph;
        auto* commands = BeginCommands();
        if (!commands)
            return {};
        const auto started = std::chrono::steady_clock::now();
        fg::Graph graph;
        resultResources_.clear();
        auto& b = graph.GetBuilder();
        const auto storage = b.ImportBuffer(
            "lighting_work", work_,
            {.sizeBytes = table_.size() * 16,
             .usage = BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst,
             .initialState = ran_ ? ResourceState::CopySrc : ResourceState::Common,
             .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
             .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
        const auto rb =
            b.ImportBuffer("lighting_readback", readback_,
                           {.sizeBytes = (378 + reflectionCount_) * 16ULL,
                            .usage = BufferUsage::TransferDst,
                            .memoryUsage = MemoryUsage::GpuToCpu,
                            .initialState = ResourceState::CopyDst,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                            .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
        std::vector<fg::ResourceHandle> faces;
        for (std::uint32_t face = 0; face < batchCount_ * 6; ++face)
            faces.push_back(
                b.ImportTexture(("lighting_face/" + std::to_string(face)).c_str(), textures_[face],
                                {.width = size_,
                                 .height = size_,
                                 .usage = TextureUsage::Sampled | TextureUsage::TransferDst |
                                          TextureUsage::TransferSrc,
                                 .format = Format::R16G16B16A16_SFloat,
                                 .initialState = ResourceState::ShaderRead,
                                 .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                                 .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                                 .outputKind = fg::FrameOutputKind::Offscreen,
                                 .outputPolicy = fg::FrameOutputPolicy::SameFrame}));
        const std::array<std::uint32_t, 8> counts{
            36, 196, 144, 1, reflectionCount_, packCount_, reflectionPackCount_, 1};
        const std::array<std::uint32_t, 8> jobs{
            energyJobs_, distanceJobs_,       skyJobs_, 0, reflectionJobs_,
            packJobs_,   reflectionPackJobs_, 0};
        const std::array<std::uint32_t, 8> outputs{0,
                                                   36,
                                                   232,
                                                   376,
                                                   378,
                                                   packedOffset_ - outputOffset_,
                                                   reflectionPackedOffset_ - outputOffset_,
                                                   probeDataOffset_ - outputOffset_};
        for (std::uint32_t instance = 0; instance < batchCount_; ++instance) {
            for (const auto op : {3U, 0U, 1U, 2U, 4U, 5U, 6U, 7U}) {
                if ((reflection && op != 3 && op != 4 && op != 6) ||
                    (!reflection && (op == 4 || op == 6)))
                    continue;
                auto added = b.BeginPass(
                    ("lighting_bake/" + std::to_string(instance) + "/" + std::to_string(op))
                        .c_str(),
                    fg::PassType::Compute,
                    [&, op, instance](fg::ExecuteContext& c) -> Result<void> {
                        DUCT_TRY(c.commandList.SetComputePipeline(computePipelines_.back()));
                        DUCT_TRY(c.commandList.SetComputeBindGroup(0, layouts_.back(),
                                                                   bindGroups_[instance]));
                        const std::array<std::uint32_t, 16> p{
                            size_,
                            op,
                            outputOffset_ + instance * probeStride_ + outputs[op],
                            counts[op],
                            (op == 5 || op == 6) ? outputOffset_ + instance * probeStride_ : 0,
                            jobs[op],
                            coefficients_,
                            samples,
                            std::bit_cast<std::uint32_t>(8.0F),
                            0,
                            outputOffset_ + instance * probeStride_ + 377,
                            reflection ? 2U : 0U};
                        DUCT_TRY(c.commandList.PushConstants(layouts_.back(),
                                                             ShaderStageMask::Compute, 0,
                                                             std::as_bytes(std::span{p})));
                        const auto groups = (op == 2 || op == 4 || op == 5 || op == 6)
                                                ? (counts[op] + 63) / 64
                                                : counts[op];
                        return c.commandList.Dispatch(std::min(groups, 65535U),
                                                      (groups + 65534) / 65535, 1);
                    },
                    {.hasSideEffects = true});
                EXPECT_TRUE(added.IsOk()) << FormatError(added.GetError());
                EXPECT_TRUE(b.Write(storage, ResourceState::ShaderWrite,
                                    fg::FrameAccessStage::ComputeShader,
                                    fg::FrameQueueIntent::Graphics)
                                .IsOk());
                for (auto f : std::span(faces).subspan(instance * 6, 6))
                    EXPECT_TRUE(b.Read(f, ResourceState::ShaderRead,
                                       fg::FrameAccessStage::ComputeShader,
                                       fg::FrameQueueIntent::Graphics)
                                    .IsOk());
            }
            for (const auto i : {0U, 1U, 3U}) {
                if (reflection)
                    continue;
                const auto texture = b.ImportTexture(
                    "lighting_result", OutputTexture(instance, i),
                    {.width = i == 3 ? 1U : (i == 0 ? 8U : 16U),
                     .height = i == 3 ? 1U : (i == 0 ? 8U : 24U),
                     .usage = TextureUsage::Sampled | TextureUsage::TransferDst |
                              TextureUsage::TransferSrc,
                     .format = i == 1 ? Format::R16G16_SFloat : Format::R16G16B16A16_SFloat,
                     .initialState =
                         giReady_ ? ResourceState::ShaderRead
                                  : (kResourceBackend == Backend::D3D12 ? ResourceState::Common
                                                                        : ResourceState::Undefined),
                     .discardContentsBeforeFirstWrite =
                         !giReady_ && kResourceBackend == Backend::Vulkan,
                     .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                     .outputKind = fg::FrameOutputKind::Offscreen,
                     .outputPolicy = fg::FrameOutputPolicy::SameFrame});
                resultResources_.push_back(texture);
                EXPECT_TRUE(b.BeginPass(("lighting_write_image/" + std::to_string(instance) + "/" +
                                         std::to_string(i))
                                            .c_str(),
                                        fg::PassType::Copy,
                                        [&, i, instance](fg::ExecuteContext& c) {
                                            return c.commandList.CopyBufferToTexture(
                                                work_,
                                                ((i == 3 ? probeDataOffset_ : packedOffset_) +
                                                 instance * probeStride_) *
                                                        16ULL +
                                                    (i == 1 ? resultPitch_ * 8ULL : 0),
                                                resultPitch_, OutputTexture(instance, i),
                                                {.width = i == 3 ? 1U : (i == 0 ? 8U : 16U),
                                                 .height = i == 3 ? 1U : (i == 0 ? 8U : 24U)});
                                        },
                                        {.hasSideEffects = true})
                                .IsOk());
                EXPECT_TRUE(b.Read(storage, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                                   fg::FrameQueueIntent::Graphics)
                                .IsOk());
                EXPECT_TRUE(b.Write(texture, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                                    fg::FrameQueueIntent::Graphics)
                                .IsOk());
            }
            if (!reflection) {
                EXPECT_TRUE(b.BeginPass(("irradiance_ready/" + std::to_string(instance)).c_str(),
                                        fg::PassType::Compute,
                                        [](fg::ExecuteContext&) { return Result<void>::Ok(); },
                                        {.hasSideEffects = true})
                                .IsOk());
                // Reusing the same imports is required for the graph's resource identity.
                for (const auto t : std::span(resultResources_).last(3))
                    EXPECT_TRUE(b.Read(t, ResourceState::ShaderRead,
                                       fg::FrameAccessStage::ComputeShader,
                                       fg::FrameQueueIntent::Graphics)
                                    .IsOk());
            }
            if (reflection) {
                const auto texture = b.ImportTexture(
                    "lighting_reflection", OutputTexture(instance, 2),
                    {.width = size_,
                     .height = size_,
                     .mipLevels = static_cast<std::uint32_t>(std::bit_width(size_)),
                     .arrayLayers = 6,
                     .dimension = TextureDimension::TextureCube,
                     .usage = TextureUsage::Sampled | TextureUsage::TransferDst |
                              TextureUsage::TransferSrc,
                     .format = Format::R16G16B16A16_SFloat,
                     .initialState = reflectionReady_ ? ResourceState::ShaderRead
                                                      : (kResourceBackend == Backend::D3D12
                                                             ? ResourceState::Common
                                                             : ResourceState::Undefined),
                     .discardContentsBeforeFirstWrite =
                         !reflectionReady_ && kResourceBackend == Backend::Vulkan,
                     .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                     .outputKind = fg::FrameOutputKind::Offscreen,
                     .outputPolicy = fg::FrameOutputPolicy::SameFrame});
                EXPECT_TRUE(
                    b.BeginPass(("reflection_write_image/" + std::to_string(instance)).c_str(),
                                fg::PassType::Copy,
                                [&, instance](fg::ExecuteContext& c) -> Result<void> {
                                    for (const auto& image : reflectionImages_)
                                        DUCT_TRY(c.commandList.CopyBufferToTexture(
                                            work_,
                                            (reflectionPackedOffset_ + instance * probeStride_) *
                                                    16ULL +
                                                image.offset,
                                            image.pitch, OutputTexture(instance, 2),
                                            {.destinationSubresource = {image.mip, image.face},
                                             .width = image.extent,
                                             .height = image.extent}));
                                    return Result<void>::Ok();
                                },
                                {.hasSideEffects = true})
                        .IsOk());
                EXPECT_TRUE(b.Read(storage, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                                   fg::FrameQueueIntent::Graphics)
                                .IsOk());
                EXPECT_TRUE(b.Write(texture, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                                    fg::FrameQueueIntent::Graphics)
                                .IsOk());
                EXPECT_TRUE(b.BeginPass(("reflection_ready/" + std::to_string(instance)).c_str(),
                                        fg::PassType::Compute,
                                        [](fg::ExecuteContext&) { return Result<void>::Ok(); },
                                        {.hasSideEffects = true})
                                .IsOk());
                EXPECT_TRUE(b.Read(texture, ResourceState::ShaderRead,
                                   fg::FrameAccessStage::ComputeShader,
                                   fg::FrameQueueIntent::Graphics)
                                .IsOk());
            }
        }
        const auto count = reflection ? 378 + reflectionCount_ : 378;
        if (verify) {
            EXPECT_TRUE(b.BeginPass("lighting_export", fg::PassType::Copy,
                                    [&](fg::ExecuteContext& c) {
                                        return c.commandList.CopyBufferRegion(
                                            work_, outputOffset_ * 16ULL, readback_, 0,
                                            count * 16ULL);
                                    },
                                    {.hasSideEffects = true})
                            .IsOk());
            EXPECT_TRUE(b.Read(storage, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                               fg::FrameQueueIntent::Graphics)
                            .IsOk());
            EXPECT_TRUE(b.Write(rb, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                                fg::FrameQueueIntent::Graphics)
                            .IsOk());
        }
        auto compiled = graph.Compile();
        EXPECT_TRUE(compiled.IsOk()) << FormatError(compiled.GetError());
        if (compiled.IsErr())
            return {};
        EXPECT_TRUE(commands->ResetTimestamps(query_, 0, 2).IsOk());
        EXPECT_TRUE(commands->WriteTimestamp(query_, 0).IsOk());
        auto executed = graph.Execute(*device_, *commands, {});
        EXPECT_TRUE(executed.IsOk()) << FormatError(executed.GetError());
        if (executed.IsErr())
            return {};
        EXPECT_TRUE(commands->WriteTimestamp(query_, 1).IsOk());
        EXPECT_TRUE(commands->ResolveTimestamps(query_, 0, 2).IsOk());
        if (!SubmitAndWait(*commands))
            return {};
        lastGpuWallMs_ =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started)
                .count();
        std::array<std::uint64_t, 2> ticks{};
        auto ready = device_->ReadTimestamps(query_, 0, 2, ticks);
        EXPECT_TRUE(ready.IsOk() && ready.Unwrap());
        const auto& limits = device_->GetFeatureProfile().limits;
        lastGpuMs_ = TimestampDeltaNs(ticks[0], ticks[1], limits.timestampValidBits,
                                      limits.timestampPeriodNs) /
                     1e6;
        ran_ = true;
        if (reflection)
            reflectionReady_ = true;
        else
            giReady_ = true;
        if (!verify)
            return {};
        std::vector<float4> values(count);
        EXPECT_TRUE(
            device_->ReadBuffer(readback_, 0, std::as_writable_bytes(std::span{values})).IsOk());
        return values;
    }
    std::uint32_t size_{}, energyJobs_{}, distanceJobs_{}, coefficients_{}, skyJobs_{},
        reflectionJobs_{}, reflectionCount_{}, outputOffset_{}, packJobs_{}, packCount_{},
        packedOffset_{}, resultPitch_{};
    auto SubmitAndWait(CommandList& commands) -> bool {
        auto info = device_->GetPresentationTargetInfo(target_);
        EXPECT_TRUE(info.IsOk());
        if (info.IsErr())
            return false;
        RenderingInfo rendering;
        rendering.colorAttachment.target = {.kind =
                                                RenderingAttachmentTargetKind::PresentationTarget,
                                            .presentationTarget = target_};
        rendering.colorAttachment.format = info.Unwrap().colorFormat;
        rendering.colorAttachment.finalState = ResourceState::Present;
        rendering.renderWidth = info.Unwrap().width;
        rendering.renderHeight = info.Unwrap().height;
        EXPECT_TRUE(commands.BeginRendering(rendering).IsOk());
        EXPECT_TRUE(commands.EndRendering().IsOk());
        auto frame = device_->GetFrameResourceContext();
        EXPECT_TRUE(frame.IsOk());
        EXPECT_TRUE(commands.End().IsOk());
        auto submit = device_->SubmitAndPresent(std::move(*batch_), commands);
        batch_.reset();
        EXPECT_TRUE(submit.IsOk()) << FormatError(submit.GetError());
        if (submit.IsErr())
            return false;
        EXPECT_TRUE(device_->WaitForFrameCompletion(frame.Unwrap()).IsOk());
        return !HasFailure();
    }
    void PrepareCpuRoute() {
        rawPitch_ = static_cast<std::uint32_t>(
            Align(size_ * 8, device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment));
        for (std::uint32_t i = 0; i < batchCount_ * 6; ++i)
            cpuReadbacks_.push_back(Buffer({.size = rawPitch_ * size_,
                                            .usage = BufferUsage::TransferDst,
                                            .memoryUsage = MemoryUsage::GpuToCpu}));
        cpuStride_ = Align(std::max<std::uint64_t>(reflectionByteCount_, resultPitch_ * 33ULL),
                           device_->GetFeatureProfile().limits.bufferCopyOffsetAlignment);
        cpuUpload_ = Buffer({.size = cpuStride_ * batchCount_,
                             .usage = BufferUsage::TransferSrc,
                             .memoryUsage = MemoryUsage::CpuToGpu});
    }
    auto CpuRoute(bool reflection, jobs::JobSystem& jobs, std::uint32_t samples = 256) -> double {
        namespace fg = frame_graph;
        auto* commands = BeginCommands();
        if (!commands)
            return 0;
        const auto started = std::chrono::steady_clock::now();
        fg::Graph graph;
        auto& b = graph.GetBuilder();
        std::vector<fg::ResourceHandle> sources;
        for (std::uint32_t i = 0; i < batchCount_ * 6; ++i) {
            const auto source =
                b.ImportTexture(("cpu_source/" + std::to_string(i)).c_str(), textures_[i],
                                {.width = size_,
                                 .height = size_,
                                 .usage = TextureUsage::Sampled | TextureUsage::TransferSrc |
                                          TextureUsage::TransferDst,
                                 .format = Format::R16G16B16A16_SFloat,
                                 .initialState = ResourceState::ShaderRead,
                                 .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                                 .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                                 .outputKind = fg::FrameOutputKind::Offscreen,
                                 .outputPolicy = fg::FrameOutputPolicy::SameFrame});
            sources.push_back(source);
            const auto dest =
                b.ImportBuffer(("cpu_face/" + std::to_string(i)).c_str(), cpuReadbacks_[i],
                               {.sizeBytes = rawPitch_ * size_,
                                .usage = BufferUsage::TransferDst,
                                .memoryUsage = MemoryUsage::GpuToCpu,
                                .initialState = ResourceState::CopyDst,
                                .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                                .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
            EXPECT_TRUE(b.BeginPass(("cpu_readback/" + std::to_string(i)).c_str(),
                                    fg::PassType::Copy,
                                    [&, i](fg::ExecuteContext& c) {
                                        return c.commandList.CopyTextureToBuffer(
                                            textures_[i], cpuReadbacks_[i], rawPitch_);
                                    },
                                    {.hasSideEffects = true})
                            .IsOk());
            EXPECT_TRUE(b.Read(source, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                               fg::FrameQueueIntent::Graphics)
                            .IsOk());
            EXPECT_TRUE(b.Write(dest, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                                fg::FrameQueueIntent::Graphics)
                            .IsOk());
        }
        EXPECT_TRUE(b.BeginPass("cpu_restore_inputs", fg::PassType::Compute,
                                [](fg::ExecuteContext&) { return Result<void>::Ok(); },
                                {.hasSideEffects = true})
                        .IsOk());
        for (auto source : sources)
            EXPECT_TRUE(b.Read(source, ResourceState::ShaderRead,
                               fg::FrameAccessStage::ComputeShader, fg::FrameQueueIntent::Graphics)
                            .IsOk());
        auto compiled = graph.Compile();
        EXPECT_TRUE(compiled.IsOk()) << FormatError(compiled.GetError());
        if (compiled.IsErr())
            return 0;
        auto execute = graph.Execute(*device_, *commands, {});
        EXPECT_TRUE(execute.IsOk()) << FormatError(execute.GetError());
        if (execute.IsErr() || !SubmitAndWait(*commands))
            return 0;
        std::vector<render_assets::CubeRadiance> cubes(batchCount_);
        std::vector<std::byte> raw(rawPitch_ * size_);
        for (std::uint32_t instance = 0; instance < batchCount_; ++instance) {
            auto& cube = cubes[instance];
            cube.size = size_;
            for (std::uint32_t face = 0; face < 6; ++face) {
                EXPECT_TRUE(device_->ReadBuffer(cpuReadbacks_[instance * 6 + face], 0, raw).IsOk());
                cube.faces[face].resize(size_ * size_);
                for (std::uint32_t y = 0; y < size_; ++y)
                    for (std::uint32_t x = 0; x < size_; ++x) {
                        std::array<std::uint16_t, 4> h;
                        std::memcpy(h.data(), raw.data() + y * rawPitch_ + x * 8, 8);
                        cube.faces[face][y * size_ + x] = {
                            math::HalfBitsToFloat(h[0]), math::HalfBitsToFloat(h[1]),
                            math::HalfBitsToFloat(h[2]), math::HalfBitsToFloat(h[3])};
                    }
            }
        }
        const auto computeStarted = std::chrono::steady_clock::now();
        cpuReadbackMs_ =
            std::chrono::duration<double, std::milli>(computeStarted - started).count();
        std::vector<render_assets::CubeMipChain> chains(batchCount_);
        std::vector<render_assets::IrradianceProbeTile> tiles(batchCount_);
        std::vector<std::optional<Error>> failures(reflection ? batchCount_ * 6 : batchCount_);
        if (reflection)
            for (std::uint32_t i = 0; i < batchCount_; ++i) {
                auto prepared = render_assets::PrepareCubePrefilter(cubes[i]);
                EXPECT_TRUE(prepared.IsOk());
                if (prepared.IsErr())
                    return 0;
                chains[i] = std::move(prepared).Unwrap();
            }
        auto task =
            jobs.ParallelFor({.count = reflection ? batchCount_ * 6 : batchCount_,
                              .body =
                                  [&](jobs::JobContext&, std::uint32_t begin, std::uint32_t end) {
                                      for (auto index = begin; index < end; ++index) {
                                          if (reflection) {
                                              auto result = render_assets::PrefilterCubeFace(
                                                  cubes[index / 6], index % 6,
                                                  chains[index / 6].pixels, samples, kRunning);
                                              if (result.IsErr())
                                                  failures[index] = std::move(result).TakeError();
                                          } else {
                                              auto result = render_assets::ConvolveIrradianceProbe(
                                                  cubes[index], 8, true, kRunning);
                                              if (result.IsErr())
                                                  failures[index] = std::move(result).TakeError();
                                              else
                                                  tiles[index] = std::move(result).Unwrap();
                                          }
                                      }
                                  },
                              .grainSize = 1,
                              .debugName = "lighting_cpu_reference"});
        EXPECT_TRUE(task.IsOk());
        if (task.IsErr())
            return 0;
        auto waited = jobs.Wait(task.Unwrap());
        EXPECT_TRUE(waited.IsOk());
        for (const auto& failure : failures) {
            EXPECT_FALSE(failure.has_value()) << FormatError(*failure);
            if (failure)
                return 0;
        }
        const auto uploadStarted = std::chrono::steady_clock::now();
        cpuMathMs_ =
            std::chrono::duration<double, std::milli>(uploadStarted - computeStarted).count();
        std::vector<std::byte> bytes(cpuStride_ * batchCount_);
        std::vector<BlockingCopyCommand> copies;
        for (std::uint32_t instance = 0; instance < batchCount_; ++instance) {
            const auto base = cpuStride_ * instance;
            if (reflection) {
                std::size_t sourceOffset = 0;
                for (const auto& image : reflectionImages_) {
                    for (std::uint32_t y = 0; y < image.extent; ++y)
                        std::memcpy(bytes.data() + base + image.offset + y * image.pitch,
                                    chains[instance].pixels.data() + sourceOffset +
                                        y * image.extent * 8,
                                    image.extent * 8);
                    sourceOffset += image.extent * image.extent * 8;
                    copies.push_back(BlockingBufferToTextureCopy{
                        .src = cpuUpload_,
                        .dst = OutputTexture(instance, 2),
                        .region = {.bufferOffset = base + image.offset,
                                   .bufferRowLength = image.pitch / 8,
                                   .subresource = {image.mip, image.face},
                                   .width = image.extent,
                                   .height = image.extent}});
                }
            } else {
                for (std::uint32_t y = 0; y < 8; ++y)
                    std::memcpy(bytes.data() + base + y * resultPitch_,
                                tiles[instance].irradiance.data() + y * 32, 64);
                for (std::uint32_t y = 0; y < 24; ++y)
                    std::memcpy(bytes.data() + base + (y + 8) * resultPitch_,
                                tiles[instance].geometry.data() + y * 32, 64);
                const std::array<std::uint16_t, 4> probe{
                    0, 0, 0, math::FloatToHalfBits(tiles[instance].IsValid() ? 1.0F : 0.0F)};
                std::memcpy(bytes.data() + base + 32 * resultPitch_, probe.data(), 8);
                for (const auto component : {0U, 1U, 3U})
                    copies.push_back(BlockingBufferToTextureCopy{
                        .src = cpuUpload_,
                        .dst = OutputTexture(instance, component),
                        .region = {.bufferOffset = base + (component == 0   ? 0
                                                           : component == 1 ? 8ULL
                                                                            : 32ULL) *
                                                              resultPitch_,
                                   .bufferRowLength = resultPitch_ / (component == 1 ? 4 : 8),
                                   .width = component == 0   ? 8U
                                            : component == 1 ? 16U
                                                             : 1U,
                                   .height = component == 0   ? 8U
                                             : component == 1 ? 24U
                                                              : 1U}});
            }
        }
        EXPECT_TRUE(device_->WriteBuffer(cpuUpload_, 0, bytes).IsOk());
        auto uploaded = device_->ExecuteBlockingCopyBatch(copies);
        EXPECT_TRUE(uploaded.IsOk()) << FormatError(uploaded.GetError());
        const auto completed = std::chrono::steady_clock::now();
        cpuUploadMs_ = std::chrono::duration<double, std::milli>(completed - uploadStarted).count();
        return std::chrono::duration<double, std::milli>(completed - started).count();
    }
    std::vector<BufferHandle> cpuReadbacks_;
    BufferHandle cpuUpload_{};
    std::uint32_t rawPitch_{};
    std::uint64_t cpuStride_{};
    double cpuReadbackMs_ = 0, cpuMathMs_ = 0, cpuUploadMs_ = 0;
    auto OutputTexture(std::uint32_t instance, std::uint32_t component) const -> TextureHandle {
        return textures_[batchCount_ * 6 + instance * 4 + component];
    }
    std::uint32_t batchCount_ = 1, probeStride_{}, probeDataOffset_{};
    struct ReflectionImage {
        std::uint32_t extent, pitch, face, mip;
        std::uint64_t offset;
    };
    std::vector<ReflectionImage> reflectionImages_;
    std::vector<frame_graph::ResourceHandle> resultResources_;
    std::uint32_t reflectionPackJobs_{}, reflectionPackCount_{}, reflectionPackedOffset_{};
    std::uint64_t reflectionByteCount_{};
    TimestampQueryPoolHandle query_{};
    bool ran_ = false, giReady_ = false, reflectionReady_ = false;
    double lastGpuWallMs_ = 0, lastGpuMs_ = 0;
    std::vector<Word> table_;
    BufferHandle work_{}, readback_{};
};

class LightingBakeInputs : public LightingBakeGpu,
                           public ::testing::WithParamInterface<std::pair<std::uint32_t, int>> {};
TEST_P(LightingBakeInputs, IrradianceDistanceSkyAndRelocationMatchCpu) {
    const auto [size, pattern] = GetParam();
    const auto cube = Input(size, pattern);
    Initialize(cube);
    ASSERT_FALSE(HasFatalFailure());
    auto cpu = render_assets::ConvolveIrradianceProbe(cube, 8, true, kRunning);
    ASSERT_TRUE(cpu.IsOk()) << FormatError(cpu.GetError());
    auto gpu = Run();
    ASSERT_EQ(gpu.size(), 378U);
    const auto& tile = cpu.Unwrap();
    const auto images = ReadImages();
    const auto probeBuffer = Buffer(
        {.size = 256, .usage = BufferUsage::TransferDst, .memoryUsage = MemoryUsage::GpuToCpu});
    EXPECT_TRUE(device_
                    ->CopyTextureToBuffer(
                        OutputTexture(0, 3), probeBuffer,
                        {.bufferRowLength = kResourceBackend == Backend::Vulkan ? 1U : 32U,
                         .width = 1,
                         .height = 1})
                    .IsOk());
    std::array<std::uint16_t, 4> probe{};
    EXPECT_TRUE(
        device_->ReadBuffer(probeBuffer, 0, std::as_writable_bytes(std::span{probe})).IsOk());
    EXPECT_EQ(probe[3], math::FloatToHalfBits(tile.IsValid() ? 1.0F : 0.0F));
    ASSERT_EQ(images[0].size(), tile.irradiance.size());
    ASSERT_EQ(images[1].size(), tile.geometry.size());
    float maxEnergy = 0, maxGeometry = 0;
    for (std::size_t i = 0; i < images[0].size(); ++i) {
        const auto actual = math::HalfBitsToFloat(images[0][i]);
        const auto expected = math::HalfBitsToFloat(tile.irradiance[i]);
        maxEnergy = std::max(maxEnergy, std::abs(actual - expected));
        EXPECT_NEAR(actual, expected, .01F) << i;
    }
    for (std::size_t i = 0; i < images[1].size(); ++i) {
        const auto actual = math::HalfBitsToFloat(images[1][i]);
        const auto expected = math::HalfBitsToFloat(tile.geometry[i]);
        maxGeometry = std::max(maxGeometry, std::abs(actual - expected));
        EXPECT_NEAR(actual, expected, .001F) << i;
    }
    if (pattern == 6 || pattern == 7) {
        float minimum = 1;
        for (std::uint32_t i = 0; i < 256; ++i)
            minimum = std::min(minimum, math::HalfBitsToFloat(images[1][i * 2]));
        std::printf("DISTANCE_BOUND pattern=%d minimum=%.9g expected_min=0.5\n", pattern, minimum);
        EXPECT_GE(minimum, .5F);
    }
    if (pattern == 0 || pattern == 4 || pattern == 5) {
        // Existing CPU contract: uniform sky / distant walls produce exact zero or one geometry.
        std::size_t differences = 0, first = 0;
        for (std::size_t i = 0; i < images[1].size(); ++i)
            if (images[1][i] != tile.geometry[i]) {
                if (differences == 0)
                    first = i;
                ++differences;
            }
        EXPECT_EQ(differences, 0U)
            << "first=" << first << " cpu=" << math::HalfBitsToFloat(tile.geometry[first])
            << " gpu=" << math::HalfBitsToFloat(images[1][first]);
        std::printf("UNIFORM size=%u pattern=%d differences=%zu first=%zu cpu=%.9g gpu=%.9g\n",
                    size, pattern, differences, first, math::HalfBitsToFloat(tile.geometry[first]),
                    math::HalfBitsToFloat(images[1][first]));
    }
    for (std::uint32_t i = 0; i < 36; ++i) {
        const auto offset = ((i / 6 + 1) * 8 + i % 6 + 1) * 4;
        const auto value = std::bit_cast<std::array<float, 4>>(gpu[i]);
        for (std::uint32_t c = 0; c < 4; ++c)
            EXPECT_NEAR(math::HalfBitsToFloat(math::FloatToHalfBits(value[c])),
                        math::HalfBitsToFloat(tile.irradiance[offset + c]), .01F)
                << i << "," << c;
    }
    for (std::uint32_t i = 0; i < 196; ++i) {
        const auto offset = ((i / 14 + 1) * 16 + i % 14 + 1) * 2;
        EXPECT_NEAR(gpu[36 + i].x, math::HalfBitsToFloat(tile.geometry[offset]), .001F) << i;
        EXPECT_NEAR(gpu[36 + i].y, math::HalfBitsToFloat(tile.geometry[offset + 1]), .001F) << i;
        EXPECT_GT(gpu[36 + i].w, 0) << i;
    }
    for (std::uint32_t i = 0; i < 36; ++i)
        for (std::uint32_t level = 0; level < 4; ++level) {
            const auto offset =
                ((16 + i / 6 + 1) * 16 + (level / 2) * 8 + i % 6 + 1) * 2 + level % 2;
            EXPECT_NEAR(gpu[232 + i * 4 + level].x, math::HalfBitsToFloat(tile.geometry[offset]),
                        .001F)
                << i << "," << level;
        }
    EXPECT_NEAR(gpu[376].x, tile.backfaceFraction, 1e-6F);
    EXPECT_EQ(gpu[376].x <= .25F, tile.IsValid());
    EXPECT_EQ(std::bit_cast<Word>(gpu[377]).z, 0U);
    const auto indices = std::bit_cast<Word>(gpu[377]);
    if (pattern == 1)
        EXPECT_EQ(indices.y, 3U);
    auto cpuPosition =
        render_assets::RelocateIrradianceProbe(cube, {2, 4, 6}, {.2F, .4F, -2.6F}, kRunning);
    ASSERT_TRUE(cpuPosition.IsOk());
    float3 moved{.2F, .4F, -2.6F};
    const auto direction = [&](std::uint32_t index) {
        const auto v = std::bit_cast<float4>(table_[index]);
        return float3{v.x, v.y, v.z};
    };
    if (gpu[376].x > .25F)
        moved += direction(indices.y) * (gpu[376].z + .25F);
    else if (gpu[376].y < .5F)
        moved -= direction(indices.x) * (.5F - gpu[376].y);
    moved.x = std::clamp(moved.x, -.9F, .9F);
    moved.y = std::clamp(moved.y, -1.8F, 1.8F);
    moved.z = std::clamp(moved.z, -2.7F, 2.7F);
    const auto expected = cpuPosition.Unwrap();
    std::printf("PROOF size=%u pattern=%d E_max=%.9g geometry_max=%.9g cpu_back=%.9g gpu_back=%.9g "
                "cpu_valid=%d gpu_valid=%d nearest_front=%u nearest_back=%u "
                "cpu_offset=(%.9g,%.9g,%.9g) gpu_offset=(%.9g,%.9g,%.9g)\n",
                size, pattern, maxEnergy, maxGeometry, tile.backfaceFraction, gpu[376].x,
                int(tile.IsValid()), int(gpu[376].x <= .25F), indices.x, indices.y, expected.x,
                expected.y, expected.z, moved.x, moved.y, moved.z);
    EXPECT_EQ(math::FloatToHalfBits(moved.x), math::FloatToHalfBits(expected.x));
    EXPECT_EQ(math::FloatToHalfBits(moved.y), math::FloatToHalfBits(expected.y));
    EXPECT_EQ(math::FloatToHalfBits(moved.z), math::FloatToHalfBits(expected.z));
}
INSTANTIATE_TEST_SUITE_P(SameInput, LightingBakeInputs,
                         ::testing::Values(std::pair{16U, 1}, std::pair{32U, 1}, std::pair{64U, 1},
                                           std::pair{32U, 0}, std::pair{64U, 0}, std::pair{32U, 4},
                                           std::pair{32U, 5}, std::pair{16U, 2}, std::pair{32U, 3},
                                           std::pair{64U, 2}, std::pair{32U, 6}, std::pair{32U, 7},
                                           std::pair{64U, 10}, std::pair{64U, 11},
                                           std::pair{64U, 12}, std::pair{64U, 13},
                                           std::pair{64U, 14}, std::pair{64U, 15}));

TEST_F(LightingBakeGpu, ExactQuarterRemainsValid) {
    const auto cube = Input(32, 2);
    Initialize(cube);
    ASSERT_FALSE(HasFatalFailure());
    auto cpu = render_assets::ConvolveIrradianceProbe(cube, 8, false, kRunning);
    ASSERT_TRUE(cpu.IsOk());
    auto gpu = Run();
    ASSERT_EQ(gpu.size(), 378U);
    EXPECT_TRUE(cpu.Unwrap().IsValid());
    EXPECT_EQ(gpu[376].x <= .25F, cpu.Unwrap().IsValid()) << gpu[376].x;
}

class LightingBakeReflections
    : public LightingBakeGpu,
      public ::testing::WithParamInterface<std::pair<std::uint32_t, std::uint32_t>> {};
TEST_P(LightingBakeReflections, CrossFaceFilterMatchesCpu) {
    const auto [size, samples] = GetParam();
    const auto cube = Input(size, 1);
    Initialize(cube);
    ASSERT_FALSE(HasFatalFailure());
    auto cpu = render_assets::PrepareCubePrefilter(cube);
    ASSERT_TRUE(cpu.IsOk());
    for (std::uint32_t face = 0; face < 6; ++face)
        ASSERT_TRUE(
            render_assets::PrefilterCubeFace(cube, face, cpu.Unwrap().pixels, samples, kRunning)
                .IsOk());
    const auto gpu = Run(true, true, samples);
    ASSERT_EQ(gpu.size(), 378U + reflectionCount_);
    EXPECT_EQ(std::bit_cast<Word>(gpu[377]).z, 0U);
    const auto packed = ReadReflection();
    ASSERT_EQ(packed.size(), cpu.Unwrap().pixels.size());
    std::size_t offset = 0;
    for (const auto& image : reflectionImages_) {
        if (image.mip == 0)
            EXPECT_EQ(std::memcmp(packed.data() + offset, cpu.Unwrap().pixels.data() + offset,
                                  image.extent * image.extent * 8),
                      0)
                << image.face;
        offset += image.extent * image.extent * 8;
    }
    float maximum = 0, packedMaximum = 0;
    for (std::uint32_t i = 0; i < reflectionCount_; ++i) {
        std::array<std::uint16_t, 4> half;
        std::memcpy(half.data(), cpu.Unwrap().pixels.data() + i * 8, 8);
        const auto value = std::bit_cast<std::array<float, 4>>(gpu[378 + i]);
        std::array<std::uint16_t, 4> actual;
        std::memcpy(actual.data(), packed.data() + i * 8, 8);
        for (std::uint32_t c = 0; c < 3; ++c) {
            maximum = std::max(maximum, std::abs(value[c] - math::HalfBitsToFloat(half[c])));
            packedMaximum = std::max(packedMaximum, std::abs(math::HalfBitsToFloat(actual[c]) -
                                                             math::HalfBitsToFloat(half[c])));
        }
    }
    std::printf("Reflection maximum absolute difference: %.9g\n", maximum);
    EXPECT_LT(maximum, .01F);
    EXPECT_LT(packedMaximum, .01F);
    std::printf("REFLECTION size=%u samples=%u raw_max=%.9g packed_max=%.9g\n", size, samples,
                maximum, packedMaximum);
}
INSTANTIATE_TEST_SUITE_P(SameInput, LightingBakeReflections,
                         ::testing::Values(std::pair{32U, 256U}, std::pair{128U, 16U},
                                           std::pair{128U, 64U}, std::pair{128U, 256U}));
class LightingBakeFailures : public LightingBakeGpu, public ::testing::WithParamInterface<int> {};
TEST_P(LightingBakeFailures, InvalidDataIsReportedWithoutAValidResult) {
    const auto kind = GetParam();
    auto cube = Input(kind == 3 ? 1U : 32U, 0);
    if (kind == 0)
        cube.faces[0][0].x = std::numeric_limits<float>::quiet_NaN();
    if (kind == 1)
        cube.faces[0][0].w = std::numeric_limits<float>::infinity();
    if (kind == 2)
        for (auto& face : cube.faces)
            for (auto& p : face)
                p.x = 50000;
    const auto cpu = render_assets::ConvolveIrradianceProbe(cube, 8, true, kRunning);
    ASSERT_TRUE(cpu.IsErr());
    Initialize(cube);
    ASSERT_FALSE(HasFatalFailure());
    const auto gpu = Run();
    ASSERT_EQ(gpu.size(), 378U);
    const auto flags = std::bit_cast<Word>(gpu[377]).z;
    EXPECT_NE(flags & (kind < 2 ? 1U : kind == 2 ? 2U : 4U), 0U);
}
INSTANTIATE_TEST_SUITE_P(SameInput, LightingBakeFailures, ::testing::Values(0, 1, 2, 3));

class LightingBakeProcessing
    : public LightingBakeGpu,
      public ::testing::WithParamInterface<std::pair<std::uint32_t, bool>> {};
TEST_P(LightingBakeProcessing, DISABLED_CompareCompleteProcessingRoutes) {
    const auto [size, reflection] = GetParam();
    const auto batch = reflection ? 6U : size == 32 ? 6U : 2U;
    const auto cube = Input(size, 1);
    Initialize(cube, batch);
    ASSERT_FALSE(HasFatalFailure());
    const auto warm = Run(reflection);
    ASSERT_FALSE(HasFailure());
    ASSERT_EQ(std::bit_cast<Word>(warm[377]).z, 0U);
    for (std::uint32_t i = 0; i < batch; ++i) {
        if (reflection)
            EXPECT_FALSE(ReadReflection(i).empty());
        else
            EXPECT_FALSE(ReadImages(i)[0].empty());
    }
    PrepareCpuRoute();
    ASSERT_FALSE(HasFailure());
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({}).IsOk());
    std::vector<double> cpu, gpu, gpuKernel;
    for (std::uint32_t iteration = 0; iteration < 3; ++iteration) {
        if (iteration % 2 == 0)
            Run(reflection, false);
        const auto cpuMs = CpuRoute(reflection, jobs);
        if (iteration % 2 != 0)
            Run(reflection, false);
        EXPECT_FALSE(HasFailure());
        cpu.push_back(cpuMs);
        gpu.push_back(lastGpuWallMs_);
        gpuKernel.push_back(lastGpuMs_);
        std::printf("PROCESSING backend=%s kind=%s size=%u batch=%u iteration=%u workers=%u "
                    "cpu_ms=%.6f cpu_readback_ms=%.6f cpu_math_ms=%.6f cpu_upload_ms=%.6f "
                    "gpu_ready_ms=%.6f gpu_timestamp_ms=%.6f\n",
                    BackendName(kResourceBackend), reflection ? "reflection" : "irradiance", size,
                    batch, iteration, jobs.WorkerCount(), cpuMs, cpuReadbackMs_, cpuMathMs_,
                    cpuUploadMs_, lastGpuWallMs_, lastGpuMs_);
    }
    EXPECT_TRUE(jobs.Shutdown().IsOk());
    std::sort(cpu.begin(), cpu.end());
    std::sort(gpu.begin(), gpu.end());
    std::sort(gpuKernel.begin(), gpuKernel.end());
    std::printf("PROCESSING_MEDIAN kind=%s size=%u batch=%u cpu_ms=%.6f gpu_ms=%.6f "
                "gpu_timestamp_ms=%.6f ratio=%.6f\n",
                reflection ? "reflection" : "irradiance", size, batch, cpu[1], gpu[1], gpuKernel[1],
                cpu[1] / gpu[1]);
    EXPECT_LT(gpu[1], cpu[1]);
}
INSTANTIATE_TEST_SUITE_P(Batch, LightingBakeProcessing,
                         ::testing::Values(std::pair{32U, false}, std::pair{64U, false},
                                           std::pair{128U, true}));
} // namespace

namespace {
class LightingBakeProduct : public LightingBakeGpu, public ::testing::WithParamInterface<int> {};
TEST_P(LightingBakeProduct, CapturedFacesStayOnGpuAndStatisticsRetireWithTheirFrame) {
    const auto cube = Input(32, GetParam() == 1 ? 2 : 1);
    auto captured = cube;
    for (auto& face : captured.faces)
        for (std::uint32_t y = 0; y < cube.size / 2; ++y)
            for (std::uint32_t x = 0; x < cube.size; ++x)
                std::swap(face[y * cube.size + x], face[(cube.size - 1 - y) * cube.size + x]);
    Initialize(captured);
    auto created = gpu_runtime::Runtime::Create(
        {.device = device_.get(), .debugName = "lighting_product_test"});
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto gpu = std::move(created).Unwrap();
    auto library = shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk());
    auto package =
        library.Unwrap().FindVariantStage({.shader = shader::Id{"render_runtime.lighting_bake"},
                                           .variant = "default",
                                           .entryPoint = shader::EntryPointId{"main"}},
                                          shader::Stage::Compute, kResourceBackend);
    ASSERT_TRUE(package.IsOk());
    auto processorResult =
        render_runtime::LightingBakeGpuProcessor::Create(gpu, package.Unwrap(), 32, 1);
    ASSERT_TRUE(processorResult.IsOk()) << FormatError(processorResult.GetError());
    auto processor = std::move(processorResult).Unwrap();
    std::array<TextureHandle, 3> atlases{};
    for (std::uint32_t i = 0; i < 3; ++i) {
        const auto width = i == 2 ? 1U : (i == 0 ? 8U : 16U),
                   height = i == 2 ? 1U : (i == 0 ? 8U : 24U);
        auto image = gpu.CreateTexture(
            {.width = width,
             .height = height,
             .format = i == 1 ? Format::R16G16_SFloat : Format::R16G16B16A16_SFloat,
             .usage =
                 TextureUsage::Sampled | TextureUsage::TransferDst | TextureUsage::TransferSrc});
        ASSERT_TRUE(image.IsOk());
        atlases[i] = image.Unwrap();
        std::vector<std::byte> zero(width * height * (i == 1 ? 4 : 8));
        auto upload = gpu.UploadTexture2D(
            {.dst = atlases[i],
             .width = width,
             .height = height,
             .format = i == 1 ? Format::R16G16_SFloat : Format::R16G16B16A16_SFloat,
             .data = zero});
        ASSERT_TRUE(upload.IsOk());
        ASSERT_TRUE(gpu.ConsumeUpload(upload.Unwrap()).IsOk());
    }
    auto rollback = device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                           "lighting_product_rollback");
    ASSERT_TRUE(rollback.IsOk());
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    auto frame = device_->GetFrameResourceContext();
    ASSERT_TRUE(frame.IsOk());
    frame_graph::Graph graph;
    for (std::uint32_t face = 0; face < 6; ++face) {
        const auto image = graph.GetBuilder().ImportTexture(
            "captured_radiance", textures_[face],
            {.width = 32,
             .height = 32,
             .usage = TextureUsage::Sampled | TextureUsage::TransferDst | TextureUsage::TransferSrc,
             .format = Format::R16G16B16A16_SFloat,
             .initialState = ResourceState::ShaderRead,
             .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
             .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
             .outputKind = frame_graph::FrameOutputKind::Offscreen,
             .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame});
        ASSERT_TRUE(processor->AppendFace(graph, frame.Unwrap(), 0, face, image).IsOk());
    }
    render_runtime::LightingBakeGpuRequest request{
        .probe = 19,
        .maxDistance = 8,
        .offset = {.125F, -.25F, .375F},
        .irradiance = {render_runtime::LightingBakeGpuTile{atlases[0], 8, 8},
                       render_runtime::LightingBakeGpuTile{atlases[1], 16, 24},
                       render_runtime::LightingBakeGpuTile{atlases[2], 1, 1}}};
    ASSERT_TRUE(processor->AppendProcess(graph, frame.Unwrap(), rollback.Unwrap(), request).IsOk());
    ASSERT_TRUE(processor->AppendReadback(graph).IsOk());
    auto pending = processor->Poll();
    ASSERT_TRUE(pending.IsOk());
    EXPECT_TRUE(pending.Unwrap().empty());
    EXPECT_FALSE(processor->ReadyForBatch());
    if (GetParam() == 2) {
        ASSERT_TRUE(processor->FinishFrame(std::nullopt).IsOk());
        processor->Cancel();
        ASSERT_TRUE(commands->End().IsOk());
        ASSERT_TRUE(device_->AbortPresentationBatch(std::move(*batch_)).IsOk());
        batch_.reset();
    } else {
        auto compiled = graph.Compile();
        ASSERT_TRUE(compiled.IsOk()) << FormatError(compiled.GetError());
        auto executed = graph.Execute(*device_, *commands, {});
        ASSERT_TRUE(executed.IsOk()) << FormatError(executed.GetError());
        ASSERT_TRUE(SubmitAndWait(*commands));
        auto completed = device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                                "lighting_product_submitted");
        ASSERT_TRUE(completed.IsOk());
        ASSERT_TRUE(processor->FinishFrame(completed.Unwrap()).IsOk());
        auto results = processor->Poll();
        ASSERT_TRUE(results.IsOk()) << FormatError(results.GetError());
        ASSERT_EQ(results.Unwrap().size(), 1);
        EXPECT_EQ(results.Unwrap()[0].probe, 19);
        if (GetParam() == 1)
            EXPECT_EQ(results.Unwrap()[0].visibility.backfaceFraction, .25F);
        auto reference = render_assets::ConvolveIrradianceProbe(cube, 8, true, kRunning);
        ASSERT_TRUE(reference.IsOk());
        for (std::uint32_t i = 0; i < 3; ++i) {
            const auto width = i == 2 ? 1U : (i == 0 ? 8U : 16U),
                       height = i == 2 ? 1U : (i == 0 ? 8U : 24U), pixelBytes = i == 1 ? 4U : 8U;
            const auto pitch =
                kResourceBackend == Backend::Vulkan
                    ? width * pixelBytes
                    : static_cast<std::uint32_t>(
                          Align(width * pixelBytes,
                                device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment));
            auto buffer = Buffer({.size = pitch * height,
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});
            ASSERT_TRUE(
                device_
                    ->CopyTextureToBuffer(
                        atlases[i], buffer,
                        {.bufferRowLength = pitch / pixelBytes, .width = width, .height = height})
                    .IsOk());
            std::vector<std::byte> bytes(pitch * height);
            ASSERT_TRUE(device_->ReadBuffer(buffer, 0, bytes).IsOk());
            const std::array<std::uint16_t, 4> data{
                math::FloatToHalfBits(.125F), math::FloatToHalfBits(-.25F),
                math::FloatToHalfBits(.375F),
                math::FloatToHalfBits(reference.Unwrap().IsValid() ? 1.0F : 0.0F)};
            const std::span<const std::uint16_t> expected =
                i == 2 ? std::span<const std::uint16_t>{data}
                       : (i == 0 ? std::span<const std::uint16_t>{reference.Unwrap().irradiance}
                                 : std::span<const std::uint16_t>{reference.Unwrap().geometry});
            for (std::uint32_t y = 0; y < height; ++y)
                for (std::uint32_t x = 0; x < width * pixelBytes / 2; ++x) {
                    std::uint16_t actual;
                    std::memcpy(&actual, bytes.data() + y * pitch + x * 2, 2);
                    const auto value = expected[y * width * pixelBytes / 2 + x];
                    if (i == 2)
                        EXPECT_EQ(actual, value);
                    else
                        EXPECT_NEAR(math::HalfBitsToFloat(actual), math::HalfBitsToFloat(value),
                                    i == 0 ? .01F : .001F)
                            << "image=" << i << " texel=" << x << "," << y;
                }
        }
    }
    auto sharedProgram = render_runtime::LightingBakeGpuProcessor::Create(
        gpu, package.Unwrap(), 32, 1, render_runtime::LightingBakeGpuOperation::Irradiance,
        processor.get());
    ASSERT_TRUE(sharedProgram.IsOk());
    auto* unrelated = BeginCommands();
    ASSERT_NE(unrelated, nullptr);
    auto closed = processor->Shutdown();
    ASSERT_TRUE(closed.IsOk()) << FormatError(closed.GetError());
    processor.reset();
    ASSERT_TRUE(unrelated->End().IsOk());
    ASSERT_TRUE(device_->AbortPresentationBatch(std::move(*batch_)).IsOk());
    batch_.reset();
    ASSERT_TRUE(sharedProgram.Unwrap()->Shutdown().IsOk());
    auto token =
        device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics, "lighting_product_close");
    ASSERT_TRUE(token.IsOk());
    for (auto atlas : atlases)
        ASSERT_TRUE(gpu.RetireTexture(atlas, token.Unwrap()).IsOk());
    gpu.CollectRetired();
}
INSTANTIATE_TEST_SUITE_P(Owner, LightingBakeProduct, ::testing::Values(0, 1, 2));
} // namespace

namespace {
TEST_F(LightingBakeGpu, FinalReflectionEncodingStreamsCompleteResultsWithinAContendedBudget) {
    constexpr std::uint64_t budget = 64;
    auto created = gpu_runtime::Runtime::Create({.device = device_.get(),
                                                 .debugName = "reflection_encoding_budget",
                                                 .readbackQueueCapacityBytes = budget});
    ASSERT_TRUE(created.IsOk());
    auto gpu = std::move(created).Unwrap();
    std::array<resource::ReflectionProbeResourceDesc, 2> metadata;
    for (std::size_t probe = 0; probe < metadata.size(); ++probe) {
        auto& value = metadata[probe];
        value.probeId = {0x7193, probe + 1};
        value.boxMin = {-1, -1, -1};
        value.boxMax = {1, 1, 1};
        value.blendDistance = .25F;
        value.sourceScene = {0x7194, 1};
        value.sourceSceneRevision = "known-constant-blocks";
    }
    auto allocated = render_runtime::ReflectionBakeGpuImages::Create(gpu, metadata, 8, 1);
    ASSERT_TRUE(allocated.IsOk());
    auto images = std::move(allocated).Unwrap();
    const auto sources = images->Sources(0);
    const auto color = [](std::size_t probe, std::size_t face, std::size_t mip, std::uint32_t x,
                          std::uint32_t y) -> std::array<float, 4> {
        // BC6H UF16's zero/max endpoint codes decode exactly to 0/65504. Binary block
        // signatures test addressing without inventing a tolerance for lossy RGB compression.
        // https://learn.microsoft.com/en-us/windows/win32/direct3d11/bc6h-format
        const auto signature = 1 + probe * 64 + face * 8 + mip * 4 + x / 4 + 2 * (y / 4);
        const auto pixel = (y % 4) * 4 + x % 4;
        const bool bit = pixel == 0   ? ((probe + face + mip) & 1) != 0
                         : pixel == 1 ? ((probe + face + mip) & 1) == 0
                                      : ((signature >> ((pixel - 2) % 8)) & 1) != 0;
        const auto value = bit ? 65504.0F : 0.0F;
        return {value, value, value, 1};
    };
    for (std::size_t probe = 0; probe < sources.size(); ++probe)
        for (std::size_t index = 0; index < sources[probe].images.size(); ++index) {
            const auto mip = index % sources[probe].metadata->mipLevels;
            const auto face = index / sources[probe].metadata->mipLevels;
            const auto extent = sources[probe].metadata->size >> mip;
            std::vector<std::byte> pixels(static_cast<std::size_t>(extent) * extent * 8);
            for (std::uint32_t y = 0; y < extent; ++y)
                for (std::uint32_t x = 0; x < extent; ++x) {
                    const auto rgba = color(probe, face, mip, x, y);
                    for (std::size_t channel = 0; channel < 4; ++channel) {
                        const auto half = math::FloatToHalfBits(rgba[channel]);
                        std::memcpy(pixels.data() + (y * extent + x) * 8 + channel * 2, &half, 2);
                    }
                }
            auto uploaded = gpu.UploadTexture2D({.dst = sources[probe].images[index],
                                                 .width = extent,
                                                 .height = extent,
                                                 .format = Format::R16G16B16A16_SFloat,
                                                 .data = pixels});
            ASSERT_TRUE(uploaded.IsOk());
            ASSERT_TRUE(gpu.ConsumeUpload(uploaded.Unwrap()).IsOk());
        }
    auto library = shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk());
    auto package = library.Unwrap().FindVariantStage(
        {.shader = {"render_runtime.reflection_cube_encode"}, .entryPoint = {"main"}},
        shader::Stage::Compute, kResourceBackend);
    ASSERT_TRUE(package.IsOk());
    auto encoding = render_runtime::ReflectionCubeEncoder::Create(gpu, package.Unwrap());
    ASSERT_TRUE(encoding.IsOk());
    auto encoder = std::move(encoding).Unwrap();
    std::vector<resource::ReflectionProbeData> results;
    for (const bool cancelAfterTwo : {true, false}) {
        ASSERT_TRUE(encoder->StartGpu(sources).IsOk());
        auto occupied = gpu.EnqueueReadback(budget, "full readback occupancy");
        ASSERT_TRUE(occupied.IsOk());
        auto proof = device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                            "encoder_budget_blocked");
        ASSERT_TRUE(proof.IsOk());
        frame_graph::Graph deferred;
        const auto deferredStatus = encoder->AppendCommands(deferred, {}, proof.Unwrap());
        EXPECT_TRUE(deferredStatus.IsOk());
        EXPECT_TRUE(deferred.GetBuilder().GetResourceDeclarations().empty());
        ASSERT_TRUE(gpu.AbortReadback(occupied.Unwrap()).IsOk());
        if (deferredStatus.IsErr()) {
            EXPECT_TRUE(encoder->FinishFrame(std::nullopt).IsOk());
            EXPECT_TRUE(encoder->Shutdown().IsOk());
            EXPECT_TRUE(images->Shutdown().IsOk());
            gpu.CollectRetired();
            FAIL() << FormatError(deferredStatus.GetError());
        }
        auto competing = gpu.EnqueueReadback(32, "other readback occupancy");
        ASSERT_TRUE(competing.IsOk());
        auto competingTicket = competing.Unwrap();
        int submissions = 0;
        for (; submissions < 64 && !encoder->IsRetired(); ++submissions) {
            EXPECT_TRUE(encoder->TakeResults().empty()); // No partial probe set escapes.
            auto rollback = device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                                   "encoder_budget_rollback");
            ASSERT_TRUE(rollback.IsOk());
            auto* commands = BeginCommands();
            ASSERT_NE(commands, nullptr);
            auto frame = device_->GetFrameResourceContext();
            ASSERT_TRUE(frame.IsOk());
            frame_graph::Graph graph;
            auto recorded = encoder->AppendCommands(graph, frame.Unwrap(), rollback.Unwrap());
            for (const auto& resource : graph.GetBuilder().GetResourceDeclarations())
                if (resource.buffer.IsValid())
                    EXPECT_LE(resource.bufferDesc.sizeBytes, budget);
            if (recorded.IsOk())
                recorded = graph.Compile();
            if (recorded.IsOk())
                recorded = graph.Execute(*device_, *commands, {});
            if (recorded.IsErr()) {
                EXPECT_TRUE(commands->End().IsOk());
                EXPECT_TRUE(device_->AbortPresentationBatch(std::move(*batch_)).IsOk());
                batch_.reset();
                EXPECT_TRUE(encoder->FinishFrame(std::nullopt).IsOk());
                if (competingTicket.IsValid())
                    EXPECT_TRUE(gpu.AbortReadback(competingTicket).IsOk());
                EXPECT_TRUE(encoder->Shutdown().IsOk());
                EXPECT_TRUE(images->Shutdown().IsOk());
                gpu.CollectRetired();
                FAIL() << FormatError(recorded.GetError());
            }
            ASSERT_TRUE(SubmitAndWait(*commands));
            auto submitted = device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                                    "encoder_budget_submitted");
            ASSERT_TRUE(submitted.IsOk());
            ASSERT_TRUE(encoder->FinishFrame(submitted.Unwrap()).IsOk());
            images->MarkUsed(frame.Unwrap(), submitted.Unwrap());
            EXPECT_LE(gpu.CaptureLedgerSnapshot().readbackQueueInFlightBytes, budget);
            ASSERT_TRUE(encoder->Poll().IsOk());
            if (submissions == 1) {
                ASSERT_TRUE(gpu.AbortReadback(competingTicket).IsOk());
                competingTicket = {};
                if (cancelAfterTwo) {
                    encoder->Cancel();
                    ASSERT_TRUE(encoder->Poll().IsOk());
                    EXPECT_TRUE(encoder->IsRetired());
                    EXPECT_TRUE(encoder->TakeResults().empty());
                    break;
                }
            }
        }
        ASSERT_FALSE(competingTicket.IsValid());
        ASSERT_TRUE(encoder->IsRetired());
        if (!cancelAfterTwo) {
            EXPECT_GT(submissions, 2);
            results = encoder->TakeResults();
        }
        gpu.CollectRetired();
        EXPECT_EQ(gpu.CaptureLedgerSnapshot().readbackQueueInFlightBytes, 0U);
    }
    ASSERT_EQ(results.size(), sources.size());
    for (std::size_t probe = 0; probe < results.size(); ++probe) {
        const auto& desc = *results[probe];
        EXPECT_EQ(desc.probeId, metadata[probe].probeId);
        EXPECT_EQ(desc.sourceSceneRevision, metadata[probe].sourceSceneRevision);
        ASSERT_TRUE(resource::ValidateReflectionProbe(desc).IsOk());
        EXPECT_EQ(desc.format, resource::TextureFormat::BC6H_UFloat);
        std::size_t offset = 0;
        for (std::size_t face = 0; face < 6; ++face)
            for (std::size_t mip = 0; mip < desc.mipLevels; ++mip) {
                const auto extent = desc.size >> mip;
                const auto blocks = (extent + 3) / 4;
                const auto size = static_cast<std::size_t>(blocks) * blocks * 16;
                auto decoded = texture_codec::DecodeImage(
                    {extent, extent, desc.format, std::span(desc.pixels).subspan(offset, size)});
                ASSERT_TRUE(decoded.IsOk());
                ASSERT_EQ(decoded.Unwrap().size(), static_cast<std::size_t>(extent) * extent);
                for (std::uint32_t y = 0; y < extent; ++y)
                    for (std::uint32_t x = 0; x < extent; ++x)
                        for (std::size_t channel = 0; channel < 3; ++channel)
                            EXPECT_FLOAT_EQ(decoded.Unwrap()[y * extent + x][channel],
                                            color(probe, face, mip, x, y)[channel]);
                offset += size;
            }
        EXPECT_EQ(offset, desc.pixels.size());
    }
    ASSERT_TRUE(encoder->Shutdown().IsOk());
    ASSERT_TRUE(images->Shutdown().IsOk());
    gpu.CollectRetired();
    EXPECT_FALSE(gpu.CaptureLeakReport().HasLeaks());
}

TEST_F(LightingBakeGpu, RoundCloneAndCompleteTierExportStreamWithinTheReadbackBudget) {
    constexpr std::uint64_t budget = 4096;
    auto created = gpu_runtime::Runtime::Create({.device = device_.get(),
                                                 .debugName = "lighting_export_test",
                                                 .stagingRingCapacityBytes = budget,
                                                 .readbackQueueCapacityBytes = budget});
    ASSERT_TRUE(created.IsOk());
    auto gpu = std::move(created).Unwrap();
    auto grid = resource::MakeIrradianceGrid({{-1, -1, -1}, {1, 1, 1}}, 2);
    ASSERT_TRUE(grid.IsOk());
    const auto seed = tests::MakeUniformIrradianceVolume({0x7192, 1}, grid.Unwrap(), {2, 4, 8});
    auto initialized = render_runtime::IrradianceBakeGpuVolume::Create(gpu, seed);
    ASSERT_TRUE(initialized.IsOk());
    auto original = std::move(initialized).Unwrap();
    auto copied = render_runtime::IrradianceBakeGpuVolume::Clone(original);
    ASSERT_TRUE(copied.IsOk());
    auto clone = std::move(copied).Unwrap();
    clone->RequestExport();
    resource::IrradianceVolumeData exported;
    int submissions = 0;
    for (; submissions < 64 && !exported; ++submissions) {
        ASSERT_TRUE(clone->Poll().IsOk());
        exported = clone->TakeExport();
        if (exported)
            break;
        auto rollback = device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                               "lighting_export_rollback");
        ASSERT_TRUE(rollback.IsOk());
        auto* commands = BeginCommands();
        ASSERT_NE(commands, nullptr);
        auto frame = device_->GetFrameResourceContext();
        ASSERT_TRUE(frame.IsOk());
        frame_graph::Graph graph;
        auto appended = clone->AppendPrepare(graph);
        if (appended.IsOk())
            appended = clone->AppendExport(graph, frame.Unwrap(), rollback.Unwrap());
        auto compiled =
            appended.IsOk() ? graph.Compile() : Result<void>::Err(Error{appended.GetError()});
        // Restore frame ownership before reporting a graph failure, so the test's diagnostic is
        // not hidden by shutdown attempting to retire resources during an active frame.
        if (compiled.IsErr()) {
            EXPECT_TRUE(clone->FinishFrame(frame.Unwrap(), std::nullopt).IsOk());
            EXPECT_TRUE(commands->End().IsOk());
            EXPECT_TRUE(device_->AbortPresentationBatch(std::move(*batch_)).IsOk());
            batch_.reset();
            FAIL() << FormatError(compiled.GetError());
        }
        auto executed = graph.Execute(*device_, *commands, {});
        if (executed.IsErr()) {
            EXPECT_TRUE(clone->FinishFrame(frame.Unwrap(), std::nullopt).IsOk());
            EXPECT_TRUE(commands->End().IsOk());
            EXPECT_TRUE(device_->AbortPresentationBatch(std::move(*batch_)).IsOk());
            batch_.reset();
            FAIL() << FormatError(executed.GetError());
        }
        ASSERT_TRUE(SubmitAndWait(*commands));
        auto token = device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                            "lighting_export_submitted");
        ASSERT_TRUE(token.IsOk());
        ASSERT_TRUE(clone->FinishFrame(frame.Unwrap(), token.Unwrap()).IsOk());
        EXPECT_LE(gpu.CaptureLedgerSnapshot().readbackQueueInFlightBytes, budget);
    }
    ASSERT_TRUE(exported);
    EXPECT_GT(submissions, 1);
    EXPECT_EQ(exported->irradiance, seed.irradiance);
    EXPECT_EQ(exported->geometry, seed.geometry);
    EXPECT_EQ(exported->probeData, seed.probeData);
    EXPECT_EQ(exported->volumeId, seed.volumeId);
    ASSERT_TRUE(clone->Shutdown().IsOk());
    clone.reset();
    ASSERT_TRUE(original->Shutdown().IsOk());
    original.reset();
    gpu.CollectRetired();
    EXPECT_EQ(gpu.CaptureLedgerSnapshot().readbackTicketCount, 0U);
}
} // namespace
