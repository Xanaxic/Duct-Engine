#include "engine/core/math/packing.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_residency/lightmap_atlas_residency.h"
#include "engine/rendering/render_runtime/lightmap_bake_gpu_processor.h"
#include "engine/rendering/render_runtime/ray_bake_gpu_scene.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/resource_types/lightmap_codec.h"
#include "shaders/src/common/lightmap_bake_constants.inc"
#include "tests/shared/rendering/rhi_resource_test_context.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace {
using namespace duct;
using namespace duct::rhi;
using tests::rendering::kResourceBackend;

class LightmapMultipage : public tests::rendering::RhiResourceContract {
  protected:
    void TearDown() override {
        if (atlas_) {
            for (const auto group : bindGroups_)
                device_->FreeBindGroup(group);
            bindGroups_.clear();
            device_->WaitIdle();
            const auto buffer = gpu_runtime::RetireAfterCompletedWork(*gpu_, atlas_->rectangles,
                                                                      "Lightmap fixture rects");
            EXPECT_TRUE(buffer.IsOk()) << FormatError(buffer.GetError());
            const auto texture = gpu_runtime::RetireAfterCompletedWork(*gpu_, atlas_->atlas,
                                                                       "Lightmap fixture atlas");
            EXPECT_TRUE(texture.IsOk()) << FormatError(texture.GetError());
        }
        gpu_.reset();
        RhiResourceContract::TearDown();
    }
    std::optional<gpu_runtime::Runtime> gpu_;
    std::optional<render_residency::LightmapAtlasRecord> atlas_;
};

TEST_F(LightmapMultipage, IdenticalUvsUseIndependentPlanesAndFourPageJunctionIsContinuous) {
    constexpr std::uint32_t extent = 8, pages = 7;
    resource::LightmapResourceDesc desc{
        .pageWidth = extent, .pageHeight = extent, .pageCount = pages};
    for (std::uint32_t i = 0; i < 66; ++i) {
        desc.surfaces.push_back({.entity = {1, i + 1},
                                 .mesh = {2, 1},
                                 .artifact = {3, 1},
                                 .uvScaleBias = {.25F, .25F, 0, 0},
                                 .pageIndex = i % 3});
    }
    desc.surfaces.push_back({.entity = {1, 67},
                             .mesh = {2, 2},
                             .artifact = {3, 2},
                             .uvScaleBias = {1, 1, 0, 0},
                             .pageIndex = 3,
                             .tilesX = 2,
                             .tilesY = 2});
    std::vector<std::uint16_t> pixels(extent * extent * pages * 8);
    for (std::uint32_t p = 0; p < pages; ++p) {
        for (std::uint32_t component = 0; component < 2; ++component) {
            for (std::uint32_t y = 0; y < extent; ++y) {
                for (std::uint32_t x = 0; x < extent; ++x) {
                    const auto gx = std::clamp(
                        (static_cast<int>(p) - 3) % 2 * 6 + static_cast<int>(x) - 1, 0, 11);
                    const auto gy = std::clamp(
                        (static_cast<int>(p) - 3) / 2 * 6 + static_cast<int>(y) - 1, 0, 11);
                    const auto base = p < 3 ? static_cast<float>(p + 1) * .125F
                                            : static_cast<float>(gx + 2 * gy) / 64.F;
                    const auto index = (((2 * p + component) * extent + y) * extent + x) * 4;
                    pixels[index] = math::FloatToHalfBits(component == 0 ? base : -base);
                    pixels[index + 3] = math::FloatToHalfBits(component == 0 ? 1.F : .25F);
                }
            }
        }
    }
    const auto data = std::as_bytes(std::span{pixels});
    desc.planes = resource::LightmapPlaneSource::FromMemory({data.begin(), data.end()});
    auto runtime = gpu_runtime::Runtime::Create({.device = device_.get()});
    ASSERT_TRUE(runtime.IsOk()) << FormatError(runtime.GetError());
    gpu_.emplace(std::move(runtime).Unwrap());
    auto resident = render_residency::UploadLightmapAtlas(*device_, *gpu_, desc);
    ASSERT_TRUE(resident.IsOk()) << FormatError(resident.GetError());
    atlas_ = std::move(resident).Unwrap();
    EXPECT_EQ(atlas_->defaultSlot, 67U);
    const auto sampler = device_->CreateSampler({.minFilter = FilterMode::Linear,
                                                 .magFilter = FilterMode::Linear,
                                                 .addressU = AddressMode::ClampToEdge,
                                                 .addressV = AddressMode::ClampToEdge});
    ASSERT_TRUE(sampler.IsOk());
    samplers_.push_back(sampler.Unwrap());

    constexpr auto backend = duct::tests::rendering::kResourceBackend;
    const auto path = std::filesystem::path(DUCT_RHI_SHADER_DIR) /
                      (backend == Backend::Vulkan ? "lightmap_multipage.comp.spv"
                                                  : "lightmap_multipage.comp.dxil");
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    ASSERT_TRUE(file.is_open()) << path;
    const auto count = file.tellg();
    ASSERT_GT(count, 0);
    std::vector<std::byte> shaderBytes(static_cast<std::size_t>(count));
    file.seekg(0);
    ASSERT_TRUE(file.read(reinterpret_cast<char*>(shaderBytes.data()), count));
    const auto shader = device_->CreateShaderModule({.format = backend == Backend::Vulkan
                                                                   ? ShaderBytecodeFormat::Spirv
                                                                   : ShaderBytecodeFormat::Dxil,
                                                     .stage = ShaderStage::Compute,
                                                     .bytecode = shaderBytes});
    ASSERT_TRUE(shader.IsOk()) << shader.GetError().Message();
    shaders_.push_back(shader.Unwrap());
    const std::array entries{
        BindGroupLayoutEntry{0, BindingType::CombinedImageSampler, ShaderStageMask::Compute},
        BindGroupLayoutEntry{1, BindingType::StorageBuffer, ShaderStageMask::Compute}};
    const auto groupLayout = device_->CreateBindGroupLayout({.bindings = entries});
    ASSERT_TRUE(groupLayout.IsOk()) << groupLayout.GetError().Message();
    bindGroupLayouts_.push_back(groupLayout.Unwrap());
    const auto layout = device_->CreatePipelineLayout(
        {.bindGroupLayouts = std::span{&bindGroupLayouts_.back(), 1}});
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    layouts_.push_back(layout.Unwrap());
    const auto pso = device_->CreateComputePipeline(
        {.computeShader = shader.Unwrap(), .pipelineLayout = layout.Unwrap()});
    ASSERT_TRUE(pso.IsOk()) << pso.GetError().Message();
    computePipelines_.push_back(pso.Unwrap());

    std::array<std::array<float, 4>, 8> actual{};
    const auto output =
        Buffer({.size = sizeof(actual), .usage = BufferUsage::Storage | BufferUsage::TransferSrc});
    const auto readback = Buffer({.size = sizeof(actual),
                                  .usage = BufferUsage::TransferDst,
                                  .memoryUsage = MemoryUsage::GpuToCpu});
    const auto group = device_->AllocateBindGroup(groupLayout.Unwrap());
    ASSERT_TRUE(group.IsOk());
    bindGroups_.push_back(group.Unwrap());
    const std::array writes{
        BindGroupWrite{.bindGroup = group.Unwrap(),
                       .binding = 0,
                       .type = BindingType::CombinedImageSampler,
                       .image = {.texture = atlas_->atlas, .sampler = sampler.Unwrap()}},
        BindGroupWrite{.bindGroup = group.Unwrap(),
                       .binding = 1,
                       .type = BindingType::StorageBuffer,
                       .buffer = {.buffer = output, .range = sizeof(actual), .stride = 16}},
    };
    ASSERT_TRUE(device_->UpdateBindGroup(writes).IsOk());

    namespace fg = duct::frame_graph;
    fg::Graph graph;
    auto& b = graph.GetBuilder();
    const auto image = b.ImportTexture(
        "Lightmap atlas", atlas_->atlas,
        {.width = extent,
         .height = extent,
         .arrayLayers = pages * 2,
         .usage = TextureUsage::Sampled | TextureUsage::TransferDst,
         .format = Format::R16G16B16A16_SFloat,
         .initialState = ResourceState::ShaderRead,
         .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
         .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
         .outputKind = fg::FrameOutputKind::Offscreen,
         .outputPolicy = fg::FrameOutputPolicy::SameFrame,
         .initialShaderReadStages = ShaderStageMask::Fragment | ShaderStageMask::Compute});
    const auto values =
        b.ImportBuffer("Lightmap sample results", output,
                       {.sizeBytes = sizeof(actual),
                        .usage = BufferUsage::Storage | BufferUsage::TransferSrc,
                        .initialState = ResourceState::Common,
                        .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner});
    const auto destination =
        b.ImportBuffer("Lightmap sample readback", readback,
                       {.sizeBytes = sizeof(actual),
                        .usage = BufferUsage::TransferDst,
                        .memoryUsage = MemoryUsage::GpuToCpu,
                        .initialState = ResourceState::CopyDst,
                        .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner});
    ASSERT_TRUE(b.BeginPass("Sample multipage Lightmap", fg::PassType::Compute,
                            [&](fg::ExecuteContext& c) -> duct::Result<void> {
                                DUCT_TRY(c.commandList.SetComputePipeline(pso.Unwrap()));
                                DUCT_TRY(c.commandList.SetComputeBindGroup(0, layout.Unwrap(),
                                                                           group.Unwrap()));
                                return c.commandList.Dispatch(1, 1, 1);
                            })
                    .IsOk());
    ASSERT_TRUE(b.Read(image, ResourceState::ShaderRead, fg::FrameAccessStage::ComputeShader,
                       fg::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(b.Write(values, ResourceState::ShaderWrite, fg::FrameAccessStage::ComputeShader,
                        fg::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(b.BeginPass("Read Lightmap samples", fg::PassType::Copy,
                            [&](fg::ExecuteContext& c) {
                                return c.commandList.CopyBufferRegion(output, 0, readback, 0,
                                                                      sizeof(actual));
                            },
                            {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(b.Read(values, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                       fg::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(b.Write(destination, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                        fg::FrameQueueIntent::Graphics)
                    .IsOk());
    const auto compiled = graph.Compile();
    ASSERT_TRUE(compiled.IsOk()) << compiled.GetError().Message();
    auto* commands = BeginCommands();
    ASSERT_NE(commands, nullptr);
    const auto executed = graph.Execute(*device_, *commands, {});
    ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();
    ASSERT_TRUE(SubmitAndWait(*commands));
    ASSERT_TRUE(device_->ReadBuffer(readback, 0, std::as_writable_bytes(std::span{actual})).IsOk());

    for (std::uint32_t i = 0; i < actual.size(); ++i) {
        SCOPED_TRACE(i);
        constexpr float center = 16.5F;
        // Binary-exact phases straddle both seams without exercising sampler phase rounding.
        constexpr float delta = 12.F / 128.F;
        constexpr std::array expected{.125F,
                                      .25F,
                                      .375F,
                                      (center - delta) / 64.F,
                                      (center + delta) / 64.F,
                                      (center - 2 * delta) / 64.F,
                                      (center + 2 * delta) / 64.F,
                                      center / 64.F};
        EXPECT_NEAR(actual[i][0], expected[i], 1e-4F);
        EXPECT_NEAR(actual[i][1], -expected[i], 1e-4F);
        EXPECT_FLOAT_EQ(actual[i][2], 1.F);
        EXPECT_FLOAT_EQ(actual[i][3], .25F);
    }
}

TEST_F(LightmapMultipage, OddCoreSplitsPreserveTraceAndFilterBytes) {
    constexpr std::uint32_t width = 149, height = 9, split = 73, halo = DUCT_LM_HALO;
    constexpr std::uint32_t skyTexels = 6 * 32 * 32;
    using Word = std::array<std::uint32_t, 4>;
    std::vector<Word> light(4 + skyTexels / 2);
    light[2] = {0, 0, 4, skyTexels};
    for (std::uint32_t face = 0; face < 6; ++face) {
        const auto value = math::FloatToHalfBits(static_cast<float>(face + 1) * .125F);
        std::fill_n(light.begin() + 4 + face * 512, 512,
                    Word{value | (std::uint32_t{value} << 16), value,
                         value | (std::uint32_t{value} << 16), value});
    }

    auto runtime = gpu_runtime::Runtime::Create({.device = device_.get()});
    ASSERT_TRUE(runtime.IsOk()) << FormatError(runtime.GetError());
    gpu_.emplace(std::move(runtime).Unwrap());
    const auto library = shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk()) << FormatError(library.GetError());
    const auto package = library.Unwrap().FindVariantStage(
        {.shader = {"render_runtime.lightmap_bake"}, .entryPoint = {"main"}},
        shader::Stage::Compute, kResourceBackend);
    ASSERT_TRUE(package.IsOk()) << FormatError(package.GetError());
    auto uploaded = render_runtime::RayBakeGpuScene::Create(*gpu_, light);
    ASSERT_TRUE(uploaded.IsOk()) << FormatError(uploaded.GetError());
    auto scene = std::move(uploaded).Unwrap();
    auto created =
        render_runtime::LightmapBakeGpuProcessor::Create(*scene, package.Unwrap(), width, 2);
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto processor = std::move(created).Unwrap();
    const auto run = [&](std::uint32_t origin, std::uint32_t workWidth, std::uint32_t start,
                         std::uint32_t coreWidth, std::vector<std::byte>& destination) {
        std::vector<std::array<Word, 4>> items(workWidth * height);
        constexpr auto one = std::bit_cast<std::uint32_t>(1.F);
        for (std::uint32_t y = 0; y < height; ++y) {
            for (std::uint32_t x = 0; x < workWidth; ++x) {
                auto& item = items[y * workWidth + x];
                const auto px = std::bit_cast<std::uint32_t>((origin + x) * .02F);
                const auto py = std::bit_cast<std::uint32_t>(y * .02F);
                item = {Word{px, py, 0, UINT32_MAX}, Word{0, 0, one, 0}, Word{0, 0, one, 1},
                        Word{std::bit_cast<std::uint32_t>(.04F), 1, 0, 0}};
            }
        }
        const auto begun = processor->BeginBlock({.seedLo = 23,
                                                  .seedHi = 89,
                                                  .receiverW = width,
                                                  .receiverH = height,
                                                  .originX = origin,
                                                  .width = workWidth,
                                                  .height = height,
                                                  .coreX = start - origin,
                                                  .coreW = coreWidth,
                                                  .coreH = height},
                                                 std::as_bytes(std::span{items}));
        ASSERT_TRUE(begun.IsOk()) << FormatError(begun.GetError());
        for (unsigned frameIndex = 0; frameIndex < 12 && !processor->IsComplete(); ++frameIndex) {
            auto* commands = BeginCommands();
            ASSERT_NE(commands, nullptr);
            const auto frame = device_->GetFrameResourceContext();
            ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
            frame_graph::Graph graph;
            const auto appended = processor->Append(graph, frame.Unwrap());
            ASSERT_TRUE(appended.IsOk()) << FormatError(appended.GetError());
            ASSERT_TRUE(graph.Compile().IsOk());
            const auto executed = graph.Execute(*device_, *commands, {});
            ASSERT_TRUE(executed.IsOk()) << FormatError(executed.GetError());
            ASSERT_TRUE(SubmitAndWait(*commands));
            ASSERT_TRUE(processor
                            ->FinishFrame({GpuRetirementToken{
                                .queue = GpuQueueClass::Graphics,
                                .progress = device_->GetLastSubmittedGpuProgress(),
                                .frameSerial = frame.Unwrap().frameSerial}})
                            .IsOk());
            const auto ready = processor->Poll();
            ASSERT_TRUE(ready.IsOk()) << FormatError(ready.GetError());
        }
        ASSERT_TRUE(processor->IsComplete());
        const auto pixels = processor->CorePixels();
        ASSERT_EQ(pixels.size(), 16ULL * coreWidth * height);
        for (std::uint32_t plane = 0; plane < 2; ++plane)
            for (std::uint32_t y = 0; y < height; ++y)
                std::memcpy(destination.data() + 8ULL * ((plane * height + y) * width + start),
                            pixels.data() + 8ULL * (plane * height + y) * coreWidth,
                            8ULL * coreWidth);
    };
    std::vector<std::byte> reference(16 * width * height), divided(reference.size());
    ASSERT_NO_FATAL_FAILURE(run(0, width, 0, width, reference));
    ASSERT_NO_FATAL_FAILURE(run(0, split + halo, 0, split, divided));
    ASSERT_NO_FATAL_FAILURE(run(split - halo, width - split + halo, split, width - split, divided));
    std::uint16_t validity = 0;
    std::memcpy(&validity, reference.data() + 6, sizeof(validity));
    ASSERT_EQ(validity, math::FloatToHalfBits(1.F));
    EXPECT_FALSE(std::ranges::equal(std::span{reference}.first(6),
                                    std::span{reference}.subspan(8ULL * (width - 1), 6)));
    EXPECT_TRUE(std::ranges::equal(reference, divided));
    ASSERT_TRUE(processor->Shutdown().IsOk());
    ASSERT_TRUE(scene->Shutdown().IsOk());
    gpu_->CollectRetired();
    EXPECT_FALSE(device_->CaptureResourceLeakReport().HasLeaks());
}

} // namespace
