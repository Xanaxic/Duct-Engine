#include "engine/core/error/result_macros.h"
#include "engine/core/math/packing.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_assets/environment/cube_prefilter.h"
#include "engine/rendering/render_assets/environment/cube_radiance.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/render_runtime/irradiance_bake_gpu_volume.h"
#include "engine/rendering/render_runtime/lighting_bake_gpu_processor.h"
#include "engine/rendering/render_runtime/lightmap_bake_gpu_processor.h"
#include "engine/rendering/render_runtime/ray_bake_gpu_scene.h"
#include "engine/rendering/render_runtime/reflection_bake_gpu_images.h"
#include "engine/rendering/render_runtime/reflection_cube_encoder.h"
#include "engine/rendering/rhi/rhi_timestamp.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "tests/shared/irradiance_volume_fixture.h"
#include "tests/shared/rendering/rhi_resource_test_context.h"
#include "tools/texture_codec/texture_codec.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <optional>
#include <ranges>
#include <vector>

namespace {
using namespace duct;
using namespace duct::rhi;
using math::float3;
using math::float4;
using render_runtime::LightingBakeGpuOperation;
using tests::rendering::kResourceBackend;
using tests::rendering::RhiResourceContract;

// Captured RGBA16F input is independent of the processing implementation.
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
                } else if (pattern == 20) {
                    const auto d = render_assets::CubeDirection(face, 2 * (x + .5F) / size - 1,
                                                                2 * (y + .5F) / size - 1);
                    const float t = d.x > 0 ? .25F / d.x : 65504;
                    distance =
                        d.x > 0 && std::abs(t * d.y) < .5F && std::abs(t * d.z) < .5F ? t : 65504;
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
                if (pattern == 8 || pattern == 9) {
                    const auto direction = render_assets::CubeDirection(
                        face, 2 * (x + .5F) / size - 1, 2 * (y + .5F) / size - 1);
                    rgb = pattern == 8 ? float3{2 + direction.y, 2 + direction.y, 2 + direction.y}
                                       : float3{};
                    distance = pattern == 9 && direction.y <= 0 ? 100.0F : 65504.0F;
                }
                auto q = [](float v) { return math::HalfBitsToFloat(math::FloatToHalfBits(v)); };
                pixels.push_back({q(rgb.x), q(rgb.y), q(rgb.z), q(distance)});
            }
    }
    return cube;
}

class LightingBakeGpu : public RhiResourceContract {
  protected:
    void TearDown() override {
        if (processor_) {
            EXPECT_TRUE(processor_->Shutdown().IsOk());
            processor_.reset();
        }
        if (reflection_) {
            EXPECT_TRUE(reflection_->Shutdown().IsOk());
            reflection_.reset();
        }
        if (timings_.IsValid()) {
            if (!device_->IsDeviceLost())
                device_->WaitIdle();
            device_->DestroyTimestampQueryPool(timings_);
        }
        if (gpu_) {
            auto token = device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                                "lighting numeric fixture close");
            EXPECT_TRUE(token.IsOk());
            if (token.IsOk())
                for (auto image : atlases_)
                    if (image.IsValid())
                        EXPECT_TRUE(gpu_->RetireTexture(image, token.Unwrap()).IsOk());
            gpu_->CollectRetired();
            EXPECT_FALSE(gpu_->CaptureLeakReport().HasLeaks());
            gpu_.reset();
        }
        if (!rayStructures_.empty()) {
            device_->WaitIdle();
            for (auto structure : rayStructures_ | std::views::reverse)
                device_->DestroyAccelerationStructure(structure);
        }
        RhiResourceContract::TearDown();
    }
    static auto Align(std::uint64_t value, std::uint64_t alignment) -> std::uint64_t {
        return (value + alignment - 1) / alignment * alignment;
    }
    auto Run(const render_assets::CubeRadiance& cube,
             LightingBakeGpuOperation operation = LightingBakeGpuOperation::Irradiance,
             std::uint32_t samples = 256, bool abort = false, bool includeGeometry = true,
             std::uint32_t capacity = 1, std::uint32_t repetitions = 1,
             float3 offset = {.125F, -.25F, .375F},
             const char* packageRoot = DUCT_SHADER_PACKAGE_ROOT, bool invalidProbe = false)
        -> Result<std::vector<render_runtime::LightingBakeGpuStatistics>> {
        size_ = cube.size;
        DUCT_TRY_ASSIGN(auto runtime, gpu_runtime::Runtime::Create({.device = device_.get()}));
        gpu_.emplace(std::move(runtime));
        DUCT_TRY_ASSIGN(auto library, shader::Library::LoadFromPackageRoot(packageRoot));
        DUCT_TRY_ASSIGN(auto package,
                        library.FindVariantStage(
                            {.shader = {"render_runtime.lighting_bake"}, .entryPoint = {"main"}},
                            shader::Stage::Compute, kResourceBackend));
        const auto preparation = std::chrono::steady_clock::now();
        DUCT_TRY_ASSIGN(processor_, render_runtime::LightingBakeGpuProcessor::Create(
                                        *gpu_, package, size_, capacity, operation));
        const double prepareMs = std::chrono::duration<double, std::milli>(
                                     std::chrono::steady_clock::now() - preparation)
                                     .count();
        if (repetitions > 1) {
            DUCT_TRY_ASSIGN(timings_, device_->CreateTimestampQueryPool(
                                          {.count = 2, .debugName = "Lighting work package"}));
            std::printf("[GI_COST_PREPARE] size=%u probes=%u operation=%d ms=%.9g\n", size_,
                        capacity, int(operation), prepareMs);
        }
        for (std::uint32_t face = 0; face < 6; ++face) {
            DUCT_TRY_ASSIGN(
                auto texture,
                device_->CreateTexture({.width = size_,
                                        .height = size_,
                                        .format = Format::R16G16B16A16_SFloat,
                                        .usage = TextureUsage::Sampled | TextureUsage::TransferDst |
                                                 TextureUsage::TransferSrc}));
            textures_.push_back(texture);
            const auto pitch =
                Align(size_ * 8, device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
            std::vector<std::byte> bytes(pitch * size_);
            for (std::uint32_t y = 0; y < size_; ++y)
                for (std::uint32_t x = 0; x < size_; ++x) {
                    // AppendFace consumes ordinary RH camera rows, not cube-space rows.
                    const auto p = cube.faces[face][(size_ - 1 - y) * size_ + x];
                    const std::array half{math::FloatToHalfBits(p.x), math::FloatToHalfBits(p.y),
                                          math::FloatToHalfBits(p.z), math::FloatToHalfBits(p.w)};
                    std::memcpy(bytes.data() + y * pitch + x * 8, half.data(), 8);
                }
            const auto upload = Buffer({.size = bytes.size(),
                                        .usage = BufferUsage::TransferSrc,
                                        .memoryUsage = MemoryUsage::CpuToGpu});
            DUCT_TRY(device_->WriteBuffer(upload, 0, bytes));
            DUCT_TRY(device_->CopyBufferToTexture(
                upload, texture,
                {.bufferRowLength = static_cast<std::uint32_t>(pitch / 8),
                 .width = size_,
                 .height = size_}));
        }
        render_runtime::LightingBakeGpuRequest request{.operation = operation,
                                                       .probe = 19,
                                                       .maxDistance = 8,
                                                       .offset = offset,
                                                       .samples = samples,
                                                       .includeGeometry = includeGeometry,
                                                       .invalidProbe = invalidProbe};
        if (operation == LightingBakeGpuOperation::Reflection) {
            resource::ReflectionProbeResourceDesc metadata;
            metadata.probeId = {0x9181, 1};
            metadata.boxMin = {-1, -1, -1};
            metadata.boxMax = {1, 1, 1};
            metadata.blendDistance = .25F;
            DUCT_TRY_ASSIGN(reflection_, render_runtime::ReflectionBakeGpuImages::Create(
                                             *gpu_, std::span{&metadata, 1}, size_, 1));
            request.reflection = reflection_->Targets(0, 0);
        } else if (operation != LightingBakeGpuOperation::Relocation) {
            for (std::uint32_t i = 0; i < 3; ++i) {
                const auto width = capacity * (i == 2 ? 1U : (i == 0 ? 8U : 16U)),
                           height = i == 2 ? 1U : (i == 0 ? 8U : 24U);
                const auto format = i == 1 ? Format::R16G16_SFloat : Format::R16G16B16A16_SFloat;
                DUCT_TRY_ASSIGN(atlases_[i],
                                gpu_->CreateTexture({.width = width,
                                                     .height = height,
                                                     .format = format,
                                                     .usage = TextureUsage::Sampled |
                                                              TextureUsage::TransferDst |
                                                              TextureUsage::TransferSrc}));
                std::vector<std::byte> zero(width * height * (i == 1 ? 4 : 8));
                DUCT_TRY_ASSIGN(auto upload, gpu_->UploadTexture2D({.dst = atlases_[i],
                                                                    .width = width,
                                                                    .height = height,
                                                                    .format = format,
                                                                    .data = zero}));
                DUCT_TRY(gpu_->ConsumeUpload(upload));
                request.irradiance[i] = {atlases_[i], width, height};
            }
        }
        DUCT_TRY_ASSIGN(auto rollback,
                        device_->IssueCompletedRetirementToken(
                            GpuQueueClass::Graphics, "lighting numeric fixture rollback"));
        std::vector<render_runtime::LightingBakeGpuStatistics> completed;
        for (std::uint32_t repetition = 0; repetition < repetitions; ++repetition) {
            if (repetition > 0)
                DUCT_TRY(processor_->Restart());
            const auto ready = std::chrono::steady_clock::now();
            auto* commands = BeginCommands();
            if (!commands)
                return Result<std::vector<render_runtime::LightingBakeGpuStatistics>>::Err(
                    ErrorCode::BackendFailure, "Test could not begin commands",
                    ErrorSubsystem::Rendering);
            DUCT_TRY_ASSIGN(auto frame, device_->GetFrameResourceContext());
            frame_graph::Graph graph;
            double recordMs = 0;
            auto recorded = [&]() -> Result<void> {
                std::array<frame_graph::ResourceHandle, 6> sources{};
                for (std::uint32_t face = 0; face < 6; ++face) {
                    sources[face] = graph.GetBuilder().ImportTexture(
                        "captured_radiance", textures_[face],
                        {.width = size_,
                         .height = size_,
                         .usage = TextureUsage::Sampled | TextureUsage::TransferDst |
                                  TextureUsage::TransferSrc,
                         .format = Format::R16G16B16A16_SFloat,
                         .initialState =
                             repetition == 0 ? ResourceState::ShaderRead : ResourceState::CopySrc,
                         .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
                         .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
                         .outputKind = frame_graph::FrameOutputKind::Offscreen,
                         .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame});
                }
                for (std::uint32_t slot = 0; slot < capacity; ++slot) {
                    for (std::uint32_t face = 0; face < 6; ++face)
                        DUCT_TRY(processor_->AppendFace(graph, frame, slot, face, sources[face]));
                    request.cube = slot;
                    request.probe = 19 + slot;
                    for (std::uint32_t i = 0; i < 3; ++i)
                        request.irradiance[i].x = slot * (i == 2 ? 1U : (i == 0 ? 8U : 16U));
                    DUCT_TRY(processor_->AppendProcess(graph, frame, rollback, request));
                }
                DUCT_TRY(processor_->AppendReadback(graph));
                EXPECT_TRUE(processor_->Poll().Unwrap().empty());
                EXPECT_FALSE(processor_->ReadyForBatch());
                if (abort)
                    return Result<void>::Ok();
                DUCT_TRY(graph.Compile());
                if (timings_.IsValid()) {
                    DUCT_TRY(commands->ResetTimestamps(timings_, 0, 2));
                    DUCT_TRY(commands->WriteTimestamp(timings_, 0));
                }
                DUCT_TRY(graph.Execute(*device_, *commands, {}));
                recordMs = std::chrono::duration<double, std::milli>(
                               std::chrono::steady_clock::now() - ready)
                               .count();
                if (timings_.IsValid()) {
                    DUCT_TRY(commands->WriteTimestamp(timings_, 1));
                    DUCT_TRY(commands->ResolveTimestamps(timings_, 0, 2));
                }
                return Result<void>::Ok();
            }();
            if (abort || recorded.IsErr()) {
                DUCT_TRY(commands->End());
                DUCT_TRY(device_->AbortPresentationBatch(std::move(*batch_)));
                batch_.reset();
                DUCT_TRY(processor_->FinishFrame(std::nullopt));
                processor_->Cancel();
                DUCT_TRY(std::move(recorded));
                return processor_->Poll();
            }
            if (!SubmitAndWait(*commands))
                return Result<std::vector<render_runtime::LightingBakeGpuStatistics>>::Err(
                    ErrorCode::BackendFailure, "Test submission failed", ErrorSubsystem::Rendering);
            DUCT_TRY_ASSIGN(auto submitted,
                            device_->IssueCompletedRetirementToken(
                                GpuQueueClass::Graphics, "lighting numeric fixture submitted"));
            DUCT_TRY(processor_->FinishFrame(submitted));
            if (reflection_)
                reflection_->MarkUsed(frame, submitted);
            DUCT_TRY_ASSIGN(completed, processor_->Poll());
            if (timings_.IsValid()) {
                const double wallMs = std::chrono::duration<double, std::milli>(
                                          std::chrono::steady_clock::now() - ready)
                                          .count();
                std::array<std::uint64_t, 2> ticks{};
                DUCT_TRY_ASSIGN(const bool available,
                                device_->ReadTimestamps(timings_, 0, 2, ticks));
                EXPECT_TRUE(available);
                const auto& limits = device_->GetFeatureProfile().limits;
                const auto resources = device_->CaptureResourceLeakReport();
                std::uint64_t committedBytes = 0, backingBytes = 0;
                for (const auto& resource : resources.committedResources)
                    committedBytes += resource.bytes;
                for (const auto& resource : resources.backingResources)
                    backingBytes += resource.bytes;
                std::printf("[GI_COST] size=%u probes=%u geometry=%d operation=%d repetition=%u "
                            "gpuMs=%.9g readyToCompleteMs=%.9g cpuRecordMs=%.9g readbackBytes=%u "
                            "rhiCommittedBytes=%llu rhiBackingBytes=%llu\n",
                            size_, capacity, int(includeGeometry), int(operation), repetition,
                            TimestampDeltaNs(ticks[0], ticks[1], limits.timestampValidBits,
                                             limits.timestampPeriodNs) /
                                1e6,
                            wallMs, recordMs, capacity * 32,
                            static_cast<unsigned long long>(committedBytes),
                            static_cast<unsigned long long>(backingBytes));
            }
        }
        return Result<std::vector<render_runtime::LightingBakeGpuStatistics>>::Ok(
            std::move(completed));
    }
    auto ReadHalf(TextureHandle texture, std::uint32_t width, std::uint32_t height,
                  std::uint32_t channels) -> std::vector<std::uint16_t> {
        const auto pitch = Align(width * channels * 2,
                                 device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
        const auto buffer = Buffer({.size = pitch * height,
                                    .usage = BufferUsage::TransferDst,
                                    .memoryUsage = MemoryUsage::GpuToCpu});
        auto copy = device_->CopyTextureToBuffer(
            texture, buffer,
            {.bufferRowLength = static_cast<std::uint32_t>(pitch / (channels * 2)),
             .width = width,
             .height = height});
        EXPECT_TRUE(copy.IsOk()) << FormatError(copy.GetError());
        if (copy.IsErr())
            return {};
        std::vector<std::byte> bytes(pitch * height);
        EXPECT_TRUE(device_->ReadBuffer(buffer, 0, bytes).IsOk());
        std::vector<std::uint16_t> result(width * height * channels);
        for (std::uint32_t y = 0; y < height; ++y)
            std::memcpy(result.data() + y * width * channels, bytes.data() + y * pitch,
                        width * channels * 2);
        return result;
    }
    auto BuildFixtureStructures() -> Result<std::array<AccelerationStructureHandle, 2>> {
        const auto& limits = device_->GetFeatureProfile().limits;
        constexpr auto input =
            BufferUsage::AccelerationStructureBuildInput | BufferUsage::DeviceAddressable;
        constexpr auto memory = MemoryUsage::CpuToGpu;
        const std::array<float3, 3> positions{{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}};
        const std::array<std::uint32_t, 6> indices{0, 0, 0, 0, 1, 2};
        const auto vertices =
            Buffer({.size = sizeof(positions), .usage = input, .memoryUsage = memory});
        const auto ib = Buffer({.size = sizeof(indices), .usage = input, .memoryUsage = memory});
        DUCT_TRY(device_->WriteBuffer(vertices, 0, std::as_bytes(std::span{positions})));
        DUCT_TRY(device_->WriteBuffer(ib, 0, std::as_bytes(std::span{indices})));
        const std::array geometry{AccelerationStructureTriangles{.vertices = vertices,
                                                                 .vertexCount = 3,
                                                                 .vertexStride = sizeof(float3),
                                                                 .indices = ib,
                                                                 .indexOffset = 12,
                                                                 .indexCount = 3}};
        const AccelerationStructureBuildInputs bottom{.triangles = geometry};
        DUCT_TRY_ASSIGN(const auto bs, device_->QueryAccelerationStructureBuildSizes(bottom));
        DUCT_TRY_ASSIGN(const auto blas,
                        device_->CreateAccelerationStructure({.sizeBytes = bs.resultBytes}));
        rayStructures_.push_back(blas);
        const std::array instances{
            AccelerationStructureInstance{.objectToBake = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0},
                                          .blas = blas},
            AccelerationStructureInstance{.objectToBake = {-2, 0, 0, 4, 0, 3, 0, 0, 0, 0, 1, 0},
                                          .instanceCustomIndex = 1,
                                          .blas = blas},
            AccelerationStructureInstance{.objectToBake = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -1},
                                          .instanceCustomIndex = 2,
                                          .blas = blas}};
        const auto instanceBuffer = Buffer({.size = 192, .usage = input, .memoryUsage = memory});
        DUCT_TRY(device_->WriteAccelerationStructureInstances(instanceBuffer, 0, instances));
        const AccelerationStructureBuildInputs all{
            .kind = AccelerationStructureKind::TopLevel,
            .instances = {.buffer = instanceBuffer, .count = 3}};
        const AccelerationStructureBuildInputs mirror{
            .kind = AccelerationStructureKind::TopLevel,
            .instances = {.buffer = instanceBuffer, .offset = 64, .count = 1}};
        DUCT_TRY_ASSIGN(const auto allSize, device_->QueryAccelerationStructureBuildSizes(all));
        DUCT_TRY_ASSIGN(const auto mirrorSize,
                        device_->QueryAccelerationStructureBuildSizes(mirror));
        DUCT_TRY_ASSIGN(const auto top, device_->CreateAccelerationStructure(
                                            {.kind = all.kind, .sizeBytes = allSize.resultBytes}));
        rayStructures_.push_back(top);
        DUCT_TRY_ASSIGN(const auto mirrorTop,
                        device_->CreateAccelerationStructure(
                            {.kind = mirror.kind, .sizeBytes = mirrorSize.resultBytes}));
        rayStructures_.push_back(mirrorTop);
        const auto scratch = Buffer(
            {.size = std::max({bs.scratchBytes, allSize.scratchBytes, mirrorSize.scratchBytes}) +
                     limits.minAccelerationStructureScratchOffsetAlignment - 1,
             .usage = BufferUsage::AccelerationStructureScratch | BufferUsage::DeviceAddressable});
        auto invalidGeometry = geometry;
        invalidGeometry[0].indexOffset++;
        EXPECT_TRUE(
            device_->QueryAccelerationStructureBuildSizes({.triangles = invalidGeometry}).IsErr());
        auto wrongInstance = instances[0];
        wrongInstance.blas = top;
        EXPECT_TRUE(device_
                        ->WriteAccelerationStructureInstances(instanceBuffer, 0,
                                                              std::span{&wrongInstance, 1})
                        .IsErr());
        EXPECT_TRUE(
            device_->WriteAccelerationStructureInstances(instanceBuffer, 1, instances).IsErr());
        const auto barrierBuffer = [](BufferHandle buffer, ResourceState to) {
            return ResourceBarrierDesc{.kind = ResourceBarrierKind::Buffer,
                                       .buffer = buffer,
                                       .before = ResourceState::Common,
                                       .after = to};
        };
        const auto barrierAs = [](AccelerationStructureHandle handle, ResourceState from,
                                  ResourceState to, ShaderStageMask scope = ShaderStageMask::None) {
            return ResourceBarrierDesc{.kind = ResourceBarrierKind::AccelerationStructure,
                                       .accelerationStructure = handle,
                                       .before = from,
                                       .after = to,
                                       .shaderReadDstStages = scope};
        };
        const std::array first{
            barrierBuffer(vertices, ResourceState::AccelerationStructureBuildInputRead),
            barrierBuffer(ib, ResourceState::AccelerationStructureBuildInputRead),
            barrierBuffer(instanceBuffer, ResourceState::AccelerationStructureBuildInputRead),
            barrierBuffer(scratch, ResourceState::AccelerationStructureScratch),
            barrierAs(blas, ResourceState::Undefined, ResourceState::AccelerationStructureBuild),
            barrierAs(top, ResourceState::Undefined, ResourceState::AccelerationStructureBuild),
            barrierAs(mirrorTop, ResourceState::Undefined,
                      ResourceState::AccelerationStructureBuild)};
        const auto record = [&](CommandList& cmd) -> Result<void> {
            DUCT_TRY(cmd.TransitionResources(first));
            DUCT_TRY(cmd.BuildAccelerationStructure(
                {.inputs = bottom, .result = blas, .scratch = scratch}));
            const ResourceBarrierDesc scratchReuse{
                .kind = ResourceBarrierKind::Buffer,
                .buffer = scratch,
                .before = ResourceState::AccelerationStructureScratch,
                .after = ResourceState::AccelerationStructureScratch};
            const std::array tlasInputs{barrierAs(blas, ResourceState::AccelerationStructureBuild,
                                                  ResourceState::AccelerationStructureRead),
                                        scratchReuse};
            DUCT_TRY(cmd.TransitionResources(tlasInputs));
            DUCT_TRY(
                cmd.BuildAccelerationStructure({.inputs = all, .result = top, .scratch = scratch}));
            DUCT_TRY(cmd.TransitionResources(std::span{&scratchReuse, 1}));
            DUCT_TRY(cmd.BuildAccelerationStructure(
                {.inputs = mirror, .result = mirrorTop, .scratch = scratch}));
            const std::array end{
                barrierAs(top, ResourceState::AccelerationStructureBuild,
                          ResourceState::AccelerationStructureRead, ShaderStageMask::Compute),
                barrierAs(mirrorTop, ResourceState::AccelerationStructureBuild,
                          ResourceState::AccelerationStructureRead, ShaderStageMask::Compute)};
            DUCT_TRY(cmd.TransitionResources(end));
            return Result<void>::Ok();
        };
        auto* cmd = BeginCommands();
        if (!cmd)
            return Result<std::array<AccelerationStructureHandle, 2>>::Err(
                ErrorCode::InvalidState, "Could not begin ray fixture", ErrorSubsystem::Rendering);
        EXPECT_TRUE(
            cmd->BuildAccelerationStructure(
                   {.inputs = bottom, .result = blas, .scratch = scratch, .scratchOffset = 1})
                .IsErr());
        DUCT_TRY(record(*cmd));
        DUCT_TRY(device_->AbortPresentationBatch(std::move(*batch_)));
        batch_.reset();
        cmd = BeginCommands();
        if (!cmd)
            return Result<std::array<AccelerationStructureHandle, 2>>::Err(
                ErrorCode::InvalidState, "Could not retry ray fixture", ErrorSubsystem::Rendering);
        DUCT_TRY(record(*cmd));
        if (!SubmitAndWait(*cmd))
            return Result<std::array<AccelerationStructureHandle, 2>>::Err(
                ErrorCode::InvalidState, "Ray fixture build did not submit",
                ErrorSubsystem::Rendering);
        return Result<std::array<AccelerationStructureHandle, 2>>::Ok({top, mirrorTop});
    }

    void QueryComputeFixture(std::string_view fixture, std::span<float4> result,
                             AccelerationStructureHandle tlas = {},
                             std::span<float4> alternate = {},
                             AccelerationStructureHandle alternateTlas = {}) {
        const auto path = std::string(DUCT_RHI_SHADER_DIR) + "/" + std::string(fixture) +
                          (kResourceBackend == Backend::Vulkan ? ".spv" : ".dxil");
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        ASSERT_TRUE(file.is_open()) << path;
        std::vector<std::byte> bytes(static_cast<std::size_t>(file.tellg()));
        file.seekg(0);
        file.read(reinterpret_cast<char*>(bytes.data()),
                  static_cast<std::streamsize>(bytes.size()));
        ASSERT_TRUE(file.good());
        auto shader = device_->CreateShaderModule({.format = kResourceBackend == Backend::Vulkan
                                                                 ? ShaderBytecodeFormat::Spirv
                                                                 : ShaderBytecodeFormat::Dxil,
                                                   .stage = ShaderStage::Compute,
                                                   .bytecode = bytes});
        ASSERT_TRUE(shader.IsOk()) << FormatError(shader.GetError());
        shaders_.push_back(shader.Unwrap());
        const std::array entries{BindGroupLayoutEntry{.binding = 0,
                                                      .type = BindingType::StorageBuffer,
                                                      .stages = ShaderStageMask::Compute},
                                 BindGroupLayoutEntry{.binding = 3,
                                                      .type = BindingType::ReadOnlyStorageBuffer,
                                                      .stages = ShaderStageMask::Compute},
                                 BindGroupLayoutEntry{.binding = 2,
                                                      .type = BindingType::AccelerationStructure,
                                                      .stages = ShaderStageMask::Compute}};
        const auto bindingCount = tlas.IsValid() ? 3U : 2U;
        auto groupLayout =
            device_->CreateBindGroupLayout({.bindings = std::span{entries}.first(bindingCount)});
        ASSERT_TRUE(groupLayout.IsOk());
        bindGroupLayouts_.push_back(groupLayout.Unwrap());
        auto layout = device_->CreatePipelineLayout(
            {.bindGroupLayouts = std::span{&bindGroupLayouts_.back(), 1}});
        ASSERT_TRUE(layout.IsOk());
        layouts_.push_back(layout.Unwrap());
        auto pipeline = device_->CreateComputePipeline(
            {.computeShader = shader.Unwrap(), .pipelineLayout = layout.Unwrap()});
        ASSERT_TRUE(pipeline.IsOk()) << FormatError(pipeline.GetError());
        computePipelines_.push_back(pipeline.Unwrap());
        auto runtime = gpu_runtime::Runtime::Create({.device = device_.get()});
        ASSERT_TRUE(runtime.IsOk()) << FormatError(runtime.GetError());
        gpu_.emplace(std::move(runtime).Unwrap());
        const std::array alphaBytes{0x00800080U, 0xff408000U};
        const auto alphaBuffer = Buffer(
            {.size = sizeof(alphaBytes), .usage = BufferUsage::Storage | BufferUsage::TransferDst});
        const auto alphaUpload =
            gpu_->UploadBuffer({.dst = alphaBuffer, .data = std::as_bytes(std::span{alphaBytes})});
        ASSERT_TRUE(alphaUpload.IsOk()) << FormatError(alphaUpload.GetError());
        ASSERT_TRUE(gpu_->ConsumeUpload(alphaUpload.Unwrap()).IsOk());
        auto* commands = BeginCommands();
        ASSERT_NE(commands, nullptr);
        frame_graph::Graph graph;
        auto& builder = graph.GetBuilder();
        const auto coverage = builder.ImportBuffer(
            "fixture MASK alpha", alphaBuffer,
            {.sizeBytes = sizeof(alphaBytes),
             .usage = BufferUsage::Storage | BufferUsage::TransferDst,
             .initialState = ResourceState::Common,
             .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner});
        const std::array outputs{result, alternate};
        const std::array structures{tlas, alternateTlas};
        std::array<BufferHandle, 2> readbacks{};
        std::array<BindGroupHandle, 2> bindings{};
        const auto count = alternate.empty() ? 1U : 2U;
        for (std::uint32_t i = 0; i < count; ++i) {
            auto group =
                gpu_->AllocateBindGroup({.layout = groupLayout.Unwrap(),
                                         .kind = gpu_runtime::DescriptorKind::StorageBuffer,
                                         .debugName = "fixture ray query"});
            ASSERT_TRUE(group.IsOk());
            bindings[i] = group.Unwrap();
            const auto size = outputs[i].size_bytes();
            const auto buffer =
                Buffer({.size = size, .usage = BufferUsage::Storage | BufferUsage::TransferSrc});
            const auto readback = Buffer({.size = size,
                                          .usage = BufferUsage::TransferDst,
                                          .memoryUsage = MemoryUsage::GpuToCpu});
            readbacks[i] = readback;
            const std::array writes{
                BindGroupWrite{
                    .bindGroup = group.Unwrap(),
                    .binding = 3,
                    .type = BindingType::ReadOnlyStorageBuffer,
                    .buffer = {.buffer = alphaBuffer, .range = sizeof(alphaBytes), .stride = 4}},
                BindGroupWrite{.bindGroup = group.Unwrap(),
                               .binding = 0,
                               .type = BindingType::StorageBuffer,
                               .buffer = {.buffer = buffer, .range = size, .stride = 16}},
                BindGroupWrite{.bindGroup = group.Unwrap(),
                               .binding = 2,
                               .type = BindingType::AccelerationStructure,
                               .accelerationStructure = structures[i]}};
            if (structures[i].IsValid()) {
                auto wrong = writes[2];
                wrong.accelerationStructure = rayStructures_.front();
                EXPECT_TRUE(device_->UpdateBindGroup(std::span{&wrong, 1}).IsErr());
                wrong.accelerationStructure = {structures[i].index, structures[i].generation + 1};
                EXPECT_TRUE(device_->UpdateBindGroup(std::span{&wrong, 1}).IsErr());
            }
            const auto updated = device_->UpdateBindGroup(std::span{writes}.first(bindingCount));
            ASSERT_TRUE(updated.IsOk()) << FormatError(updated.GetError());
            auto as = frame_graph::kInvalidResourceHandle;
            if (structures[i].IsValid()) {
                const auto info = device_->GetAccelerationStructureInfo(structures[i]);
                ASSERT_TRUE(info.IsOk()) << FormatError(info.GetError());
                const auto imported = builder.ImportAccelerationStructure(
                    "fixture TLAS", structures[i],
                    {.sizeBytes = info.Unwrap().sizeBytes,
                     .initialState = ResourceState::AccelerationStructureRead,
                     .initialReadStages = ShaderStageMask::Compute});
                ASSERT_TRUE(imported.IsOk()) << FormatError(imported.GetError());
                as = imported.Unwrap();
            }
            const auto storage = builder.ImportBuffer(
                "compute fixture", buffer,
                {.sizeBytes = size,
                 .usage = BufferUsage::Storage | BufferUsage::TransferSrc,
                 .initialState = ResourceState::Common,
                 .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
                 .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent});
            const auto destination = builder.ImportBuffer(
                "compute fixture readback", readback,
                {.sizeBytes = size,
                 .usage = BufferUsage::TransferDst,
                 .memoryUsage = MemoryUsage::GpuToCpu,
                 .initialState = ResourceState::CopyDst,
                 .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
                 .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent});
            ASSERT_TRUE(
                builder
                    .BeginPass(
                        "compute fixture " + std::to_string(i), frame_graph::PassType::Compute,
                        [&, binding = group.Unwrap(), threads = outputs[i].size()](
                            frame_graph::ExecuteContext& context) -> Result<void> {
                            DUCT_TRY(context.commandList.SetComputePipeline(pipeline.Unwrap()));
                            DUCT_TRY(context.commandList.SetComputeBindGroup(0, layout.Unwrap(),
                                                                             binding));
                            return context.commandList.Dispatch(static_cast<std::uint32_t>(threads),
                                                                1, 1);
                        },
                        {.hasSideEffects = true})
                    .IsOk());
            if (as != frame_graph::kInvalidResourceHandle)
                ASSERT_TRUE(
                    builder
                        .ReadAccelerationStructure(as, frame_graph::FrameAccessStage::ComputeShader,
                                                   frame_graph::FrameQueueIntent::Graphics)
                        .IsOk());
            ASSERT_TRUE(builder
                            .Read(coverage, ResourceState::ShaderRead,
                                  frame_graph::FrameAccessStage::ComputeShader,
                                  frame_graph::FrameQueueIntent::Graphics)
                            .IsOk());
            ASSERT_TRUE(builder
                            .Write(storage, ResourceState::ShaderWrite,
                                   frame_graph::FrameAccessStage::ComputeShader,
                                   frame_graph::FrameQueueIntent::Graphics)
                            .IsOk());
            ASSERT_TRUE(builder
                            .BeginPass("compute fixture readback " + std::to_string(i),
                                       frame_graph::PassType::Copy,
                                       [=](frame_graph::ExecuteContext& context) -> Result<void> {
                                           return context.commandList.CopyBufferRegion(
                                               buffer, 0, readback, 0, size);
                                       },
                                       {.hasSideEffects = true})
                            .IsOk());
            ASSERT_TRUE(builder
                            .Read(storage, ResourceState::CopySrc,
                                  frame_graph::FrameAccessStage::Transfer,
                                  frame_graph::FrameQueueIntent::Graphics)
                            .IsOk());
            ASSERT_TRUE(builder
                            .Write(destination, ResourceState::CopyDst,
                                   frame_graph::FrameAccessStage::Transfer,
                                   frame_graph::FrameQueueIntent::Graphics)
                            .IsOk());
        }
        const auto compiled = graph.Compile();
        ASSERT_TRUE(compiled.IsOk()) << FormatError(compiled.GetError());
        const auto executed = graph.Execute(*device_, *commands, {});
        ASSERT_TRUE(executed.IsOk()) << FormatError(executed.GetError());
        const auto frame = device_->GetFrameResourceContext();
        ASSERT_TRUE(frame.IsOk());
        ASSERT_TRUE(SubmitFixtureCommands(*commands));
        const GpuRetirementToken token{.queue = GpuQueueClass::Graphics,
                                       .progress = device_->GetLastSubmittedGpuProgress(),
                                       .frameSerial = frame.Unwrap().frameSerial};
        for (const auto group : std::span{bindings}.first(count))
            ASSERT_TRUE(gpu_->RetireBindGroup(group, token).IsOk());
        gpu_->CollectRetired();
        ASSERT_TRUE(device_->WaitForFrameCompletion(frame.Unwrap()).IsOk());
        gpu_->CollectRetired();
        EXPECT_FALSE(gpu_->CaptureLeakReport().HasLeaks());
        for (std::uint32_t i = 0; i < count; ++i)
            ASSERT_TRUE(
                device_->ReadBuffer(readbacks[i], 0, std::as_writable_bytes(outputs[i])).IsOk());
    }
    void ExpectBorder(const std::vector<std::uint16_t>& pixels, std::uint32_t width,
                      std::uint32_t inner, std::uint32_t channels, std::uint32_t originX = 0,
                      std::uint32_t originY = 0) {
        for (std::uint32_t y = 0; y < inner + 2; ++y)
            for (std::uint32_t x = 0; x < inner + 2; ++x) {
                const auto from = resource::IrradianceBorderSource(x, y, inner);
                for (std::uint32_t c = 0; c < channels; ++c)
                    EXPECT_EQ(
                        pixels[((originY + y) * width + originX + x) * channels + c],
                        pixels[((originY + from[1]) * width + originX + from[0]) * channels + c]);
            }
    }
    auto SubmitFixtureCommands(CommandList& commands) -> bool {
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
        EXPECT_TRUE(commands.End().IsOk());
        auto submit = device_->SubmitAndPresent(std::move(*batch_), commands);
        batch_.reset();
        EXPECT_TRUE(submit.IsOk()) << FormatError(submit.GetError());
        return submit.IsOk() && !HasFailure();
    }

    auto SubmitAndWait(CommandList& commands) -> bool {
        const auto frame = device_->GetFrameResourceContext();
        EXPECT_TRUE(frame.IsOk());
        if (frame.IsErr() || !SubmitFixtureCommands(commands))
            return false;
        EXPECT_TRUE(device_->WaitForFrameCompletion(frame.Unwrap()).IsOk());
        return !HasFailure();
    }

    std::uint32_t size_ = 0;
    TimestampQueryPoolHandle timings_{};
    std::optional<gpu_runtime::Runtime> gpu_;
    std::vector<AccelerationStructureHandle> rayStructures_;
    std::unique_ptr<render_runtime::LightingBakeGpuProcessor> processor_;
    std::unique_ptr<render_runtime::ReflectionBakeGpuImages> reflection_;
    std::array<TextureHandle, 3> atlases_{};
};

TEST_F(LightingBakeGpu, RayBuildMeshLeasePinsNativeBuffersUnderResidencyPressure) {
    if (!device_->GetFeatureProfile().supportsInlineRayQuery)
        GTEST_SKIP() << "Device does not support Compute Inline RayQuery";
    auto made = gpu_runtime::Runtime::Create({.device = device_.get()});
    ASSERT_TRUE(made.IsOk()) << FormatError(made.GetError());
    auto& gpu = made.Unwrap();
    render_residency::Manager residency(*device_, gpu, {}, {});
    const resource::MeshResource mesh{{{{0, 0, 0}}, {{1, 0, 0}}, {{0, 1, 0}}}, {0, 1, 2}};
    const resource::Handle<resource::MeshResource> pinned{22, 1}, evictable{23, 1};
    auto acquired = residency.AcquireRayBuildMesh(pinned, mesh);
    ASSERT_TRUE(acquired.IsOk()) << FormatError(acquired.GetError());
    auto lease = std::move(acquired).Unwrap();
    const auto vb = lease->vertices, ib = lease->indices;
    ASSERT_TRUE(residency.GetOrUploadMesh(evictable, mesh).IsOk());
    const GpuMemoryBudgetSnapshot pressure{.sampleSerial = 1,
                                           .heaps = {{.domain = GpuMemoryDomain::DeviceLocal,
                                                      .budgetClass = GpuMemoryBudgetClass::Default,
                                                      .usageBytes = 95,
                                                      .budgetBytes = 100,
                                                      .budgetSupported = true}}};
    EXPECT_EQ(residency.ApplyMemoryPressure(pressure, 400).evictionsPerformed, 1U);
    EXPECT_EQ(residency.GetMesh(evictable), nullptr);
    EXPECT_NE(residency.GetMesh(pinned), nullptr);
    EXPECT_TRUE(device_->GetBufferInfo(vb).IsOk());
    EXPECT_TRUE(device_->GetBufferInfo(ib).IsOk());
    lease.reset();
    EXPECT_EQ(residency.ApplyMemoryPressure(pressure, 401).evictionsPerformed, 1U);
    EXPECT_EQ(residency.GetMesh(pinned), nullptr);
    device_->WaitIdle();
    gpu.CollectRetired();
    EXPECT_TRUE(device_->GetBufferInfo(vb).IsErr());
    EXPECT_TRUE(device_->GetBufferInfo(ib).IsErr());
    EXPECT_FALSE(gpu.CaptureLeakReport().HasLeaks());
}

TEST_F(LightingBakeGpu, InlineRayQueryUsesTheOriginalRayIntervalAndInstanceIdentity) {
    if (!device_->GetFeatureProfile().supportsInlineRayQuery)
        GTEST_SKIP() << "Device does not support Compute Inline RayQuery";
    const auto structures = BuildFixtureStructures();
    ASSERT_TRUE(structures.IsOk()) << FormatError(structures.GetError());
    std::array<float4, 13> result{}, second{};
    ASSERT_NO_FATAL_FAILURE(QueryComputeFixture(
        "ray_bake_hit_hw.comp", result, structures.Unwrap()[0], second, structures.Unwrap()[1]));
    EXPECT_NEAR(result[0].x, .375F, 1e-6F);
    EXPECT_NEAR(result[0].y, .125F, 1e-6F);
    EXPECT_NEAR(result[0].z, .5F, 1e-6F);
    EXPECT_FLOAT_EQ(result[0].w, 8.F);
    EXPECT_NEAR(result[1].x, 0.F, 1e-6F);
    EXPECT_NEAR(result[1].y, .25F, 1e-6F);
    EXPECT_NEAR(result[1].z, .75F, 1e-6F);
    EXPECT_NEAR(result[2].x, .375F, 1e-6F);
    EXPECT_NEAR(result[2].y, .5F, 1e-6F);
    EXPECT_NEAR(result[2].z, .125F, 1e-6F);
    EXPECT_FLOAT_EQ(result[2].w, 51.F);
    EXPECT_FLOAT_EQ(result[3].x, 3.F);
    EXPECT_FLOAT_EQ(result[3].y, 0.F);
    EXPECT_FLOAT_EQ(result[3].z, 1.F);
    EXPECT_FLOAT_EQ(result[3].w, 1.F);
    for (std::uint32_t i : {4U, 5U}) {
        SCOPED_TRACE(i);
        EXPECT_FLOAT_EQ(result[i].x, 1.F);
        EXPECT_FLOAT_EQ(result[i].y, 1.F);
        EXPECT_LT(result[i].z, result[i].w);
    }
    EXPECT_NEAR(result[4].z, 1e-7F, 1e-10F);
    EXPECT_FLOAT_EQ(result[5].z, 0.F);
    for (std::uint32_t i : {6U, 7U}) {
        SCOPED_TRACE(i);
        EXPECT_FLOAT_EQ(result[i].x, 0.F);
        EXPECT_FLOAT_EQ(result[i].y, 0.F);
    }
    EXPECT_FLOAT_EQ(result[8].y, 3.F);

    EXPECT_FLOAT_EQ(second[8].w, 0.F);
    EXPECT_FLOAT_EQ(second[2].w, 51.F);
    const std::array<float4, 4> mask{{{1, 0, 2, 1}, {1, 1, 1, 0}, {0, 0, 0, 0}, {1, 1, 1, 0}}};
    for (std::size_t i = 0; i < mask.size(); ++i)
        EXPECT_EQ(result[9 + i], mask[i]) << "MASK ray " << i;
}

TEST_F(LightingBakeGpu, SharedTraceReturnsBarycentricsOnTriangleInteriorsAndEdges) {
    std::array<float4, 8> result{};
    ASSERT_NO_FATAL_FAILURE(QueryComputeFixture("ray_bake_hit.comp", result));
    EXPECT_NEAR(result[0].x, .375F, 1.e-6F);
    EXPECT_NEAR(result[0].y, .125F, 1.e-6F);
    EXPECT_NEAR(result[0].z, .5F, 1.e-6F);
    EXPECT_FLOAT_EQ(result[0].w, 1.F);
    EXPECT_NEAR(result[1].x, 0.F, 1.e-6F);
    EXPECT_NEAR(result[1].y, .25F, 1.e-6F);
    EXPECT_NEAR(result[1].z, .75F, 1.e-6F);
    EXPECT_FLOAT_EQ(result[1].w, 1.F);
    EXPECT_FLOAT_EQ(result[2].x, 55.F); // primitive ID, not the BVH array offset
    EXPECT_FLOAT_EQ(result[2].y, 3.F);
    EXPECT_FLOAT_EQ(result[2].z, 9.F);
    EXPECT_FLOAT_EQ(result[2].w, 1.F);
    EXPECT_FLOAT_EQ(result[3].x, 0.F); // excluded participation
    EXPECT_FLOAT_EQ(result[3].y, 0.F); // tMin excludes the surface
    EXPECT_FLOAT_EQ(result[3].z, 0.F); // self-primitive at the origin
    EXPECT_FLOAT_EQ(result[3].w, 1.F); // any-hit accepts the same geometry
    const std::array<float4, 4> mask{{{1, 0, 2, 1}, {1, 1, 1, 0}, {0, 0, 0, 0}, {1, 1, 1, 0}}};
    for (std::size_t i = 0; i < mask.size(); ++i)
        EXPECT_EQ(result[4 + i], mask[i]) << "MASK ray " << i;
}

TEST_F(LightingBakeGpu, MaskCoverageSamplesTexelCentersAndPreservesInclusiveThreshold) {
    std::array<float4, 10> result{};
    ASSERT_NO_FATAL_FAILURE(QueryComputeFixture("ray_bake_mask_sampling.comp", result));
    constexpr std::array<float, 10> expected{1, 0, 1, 0, 1, 1, 0, 1, 1, 0};
    for (std::size_t i = 0; i < expected.size(); ++i)
        EXPECT_FLOAT_EQ(result[i].x, expected[i]) << "coverage sample " << i;
}

TEST_F(LightingBakeGpu, NonFiniteLightmapReadbackRejectsTheReceiverBeforeCompletion) {
    constexpr std::uint32_t size = 32;
    constexpr std::uint32_t skyTexels = 6 * 32 * 32;
    using Uint4 = std::array<std::uint32_t, 4>;
    std::vector<Uint4> scene(4 + skyTexels / 2);
    scene[2] = {0, 0, 4, skyTexels};
    // Empty BVH and a uniform half-NaN sky force a non-finite continuation result.
    std::fill(scene.begin() + 4, scene.end(), Uint4{0x7e00, 0, 0x7e00, 0});
    std::vector<std::array<Uint4, 4>> texels(size * size);
    texels[0] = {Uint4{}, Uint4{0, 0, std::bit_cast<std::uint32_t>(1.F), 0},
                 Uint4{0, 0, std::bit_cast<std::uint32_t>(1.F), 1}, Uint4{0, 1, 0, 0}};

    auto runtime = gpu_runtime::Runtime::Create({.device = device_.get()});
    ASSERT_TRUE(runtime.IsOk()) << FormatError(runtime.GetError());
    gpu_.emplace(std::move(runtime).Unwrap());
    const auto library = shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk()) << FormatError(library.GetError());
    const auto package = library.Unwrap().FindVariantStage(
        {.shader = {"render_runtime.lightmap_bake"}, .entryPoint = {"main"}},
        shader::Stage::Compute, kResourceBackend);
    ASSERT_TRUE(package.IsOk()) << FormatError(package.GetError());
    const std::array tiles{render_runtime::LightmapBakeTile{0, 0, size}};
    auto uploaded = render_runtime::RayBakeGpuScene::Create(*gpu_, scene);
    ASSERT_TRUE(uploaded.IsOk()) << FormatError(uploaded.GetError());
    auto sceneOwner = std::move(uploaded).Unwrap();
    auto created = render_runtime::LightmapBakeGpuProcessor::Create(
        *sceneOwner, package.Unwrap(), std::as_bytes(std::span{texels}), size, size, tiles, 1);
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto processor = std::move(created).Unwrap();
    auto polled = Result<void>::Ok();
    for (unsigned pass = 0; pass < 8 && !processor->IsComplete() && polled.IsOk(); ++pass) {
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
        const GpuRetirementToken submitted{.queue = GpuQueueClass::Graphics,
                                           .progress = device_->GetLastSubmittedGpuProgress(),
                                           .frameSerial = frame.Unwrap().frameSerial};
        ASSERT_TRUE(processor->FinishFrame(submitted).IsOk());
        polled = processor->Poll();
    }
    ASSERT_TRUE(polled.IsErr()) << "Corrupt lightmap incorrectly completed";
    EXPECT_EQ(polled.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(polled.GetError().Message().find("receiver 0"), std::string::npos);
    EXPECT_NE(polled.GetError().Message().find("tile (0, 0, 32)"), std::string::npos);
    EXPECT_NE(polled.GetError().Message().find("L0"), std::string::npos);
    EXPECT_NE(polled.GetError().Message().find("pixel (0, 0)"), std::string::npos);
    EXPECT_FALSE(processor->IsComplete());
    EXPECT_EQ(processor->CompletedTiles(), 0U);
    EXPECT_TRUE(processor->TakePixels().empty());
    EXPECT_TRUE(processor->Poll().IsErr());
    processor->Cancel(); // The editor uses IsComplete to retire a cancelled processor.
    EXPECT_TRUE(processor->IsComplete());
    EXPECT_TRUE(processor->TakePixels().empty());
    EXPECT_TRUE(processor->Shutdown().IsOk());
}

class LightingBakeInputs : public LightingBakeGpu,
                           public ::testing::WithParamInterface<std::pair<std::uint32_t, int>> {};

class LightingBakeCost : public LightingBakeGpu, public ::testing::WithParamInterface<int> {};

TEST_P(LightingBakeCost, ReusesTheProcessorForWarmWorkPackages) {
    const int configuration = GetParam();
    const bool relocation = configuration == 0 || configuration == 5;
    const auto operation =
        relocation ? LightingBakeGpuOperation::Relocation : LightingBakeGpuOperation::Irradiance;
    const std::uint32_t size = relocation ? 16U : (configuration % 2 == 1 ? 32U : 64U);
    const std::uint32_t capacity = configuration == 5 ? 12U : (size == 64 ? 2U : 6U);
#if defined(_MSC_VER) && defined(_WIN32)
    char* root = nullptr;
    std::size_t length = 0;
    ASSERT_EQ(_dupenv_s(&root, &length, "DUCT_LIGHTING_COST_PACKAGE_ROOT"), 0);
    const std::unique_ptr<char, decltype(&std::free)> storage(root, &std::free);
#else
    const auto* root = std::getenv("DUCT_LIGHTING_COST_PACKAGE_ROOT");
#endif
    const auto result =
        Run(Input(size, 0), operation, 256, false, relocation || configuration < 3, capacity, 4,
            {.125F, -.25F, .375F}, root ? root : DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    EXPECT_EQ(result.Unwrap().size(), capacity);
}

INSTANTIATE_TEST_SUITE_P(VisibilityWorkPackages, LightingBakeCost,
                         ::testing::Values(0, 1, 2, 3, 4, 5));

TEST_F(LightingBakeGpu, QueryWithZeroViewBiasDoesNotChangeWithCameraDirection) {
    std::array<float4, 4> result{};
    ASSERT_NO_FATAL_FAILURE(QueryComputeFixture("irradiance_visibility.comp", result));
    std::printf("[GI_VISIBILITY_QUERY] plusView=%.9g minusView=%.9g\n", result[0].x, result[0].y);
    EXPECT_NEAR(result[0].x, result[0].y, 1e-6F);
    // The bright lower plane is behind Ng; only the upper plane with E=1 contributes.
    EXPECT_NEAR(result[0].x, 1.0F, 1e-6F);
}

constexpr double kBiasedInterpolation = [] {
    // Both probes are in front of Ng: dot(Ng, v) = .1 or .7, |v| = sqrt(.5).
    // q.y = .6 * .02, so the upper trilinear fraction is .512.
    constexpr double kInvDistance = 1.4142135623730951;
    const double lower = .5 + .5 * .1 * kInvDistance;
    const double upper = .5 + .5 * .7 * kInvDistance;
    return .512 * upper * upper / (.488 * lower * lower + .512 * upper * upper);
}();

TEST_F(LightingBakeGpu, QueryUsesTheBiasedPositionForInterpolation) {
    std::array<float4, 4> result{};
    ASSERT_NO_FATAL_FAILURE(QueryComputeFixture("irradiance_visibility.comp", result));
    std::printf("[GI_VISIBILITY_QUERY] interpolation=%.9g expected=%.9g\n", result[1].x,
                kBiasedInterpolation);
    EXPECT_NEAR(result[1].x, kBiasedInterpolation, 1e-6);
}

TEST_F(LightingBakeGpu, QueryOwnershipDoesNotMoveAnOutsideReceiverIntoTheVolume) {
    std::array<float4, 4> result{};
    ASSERT_NO_FATAL_FAILURE(QueryComputeFixture("irradiance_visibility.comp", result));
    EXPECT_FLOAT_EQ(result[2].x, 0);
}
TEST_F(LightingBakeGpu, ShadingNormalDoesNotChangeGeometricInterpolation) {
    std::array<float4, 4> result;
    ASSERT_NO_FATAL_FAILURE(QueryComputeFixture("irradiance_visibility.comp", result));
    EXPECT_NEAR(result[3].x, result[3].y, 1e-6F);
    EXPECT_NEAR(result[3].x, kBiasedInterpolation, 1e-6);
}
TEST_P(LightingBakeInputs, IrradianceDistanceSkyAndRelocationObeyIndependentInvariants) {
    const auto [size, pattern] = GetParam();
    const auto cube = Input(size, pattern);
    // Classification is an independent processor input, not inferred from this ray pattern.
    const bool invalidProbe =
        pattern == 1 || pattern == 3 || (pattern >= 10 && pattern < 16 && (pattern - 10) % 3 == 1);
    const auto completed = Run(cube, LightingBakeGpuOperation::Irradiance, 256, false, true, 1, 1,
                               {.125F, -.25F, .375F}, DUCT_SHADER_PACKAGE_ROOT, invalidProbe);
    ASSERT_TRUE(completed.IsOk()) << FormatError(completed.GetError());
    ASSERT_EQ(completed.Unwrap().size(), 1U);
    const auto& visibility = completed.Unwrap()[0].visibility;
    EXPECT_EQ(completed.Unwrap()[0].probe, 19U);
    const auto energy = ReadHalf(atlases_[0], 8, 8, 4);
    const auto geometry = ReadHalf(atlases_[1], 16, 24, 2);
    const auto metadata = ReadHalf(atlases_[2], 1, 1, 4);
    ASSERT_EQ(energy.size(), 256U);
    ASSERT_EQ(geometry.size(), 768U);
    ASSERT_EQ(metadata.size(), 4U);
    EXPECT_EQ(metadata[0], math::FloatToHalfBits(.125F));
    EXPECT_EQ(metadata[1], math::FloatToHalfBits(-.25F));
    EXPECT_EQ(metadata[2], math::FloatToHalfBits(.375F));
    EXPECT_EQ(metadata[3], math::FloatToHalfBits(invalidProbe ? 0.0F : 1.0F));
    for (std::size_t texel = 0; texel < 64; ++texel) {
        EXPECT_FLOAT_EQ(math::HalfBitsToFloat(energy[texel * 4 + 3]), 1);
        for (std::size_t c = 0; c < 3; ++c) {
            const auto value = math::HalfBitsToFloat(energy[texel * 4 + c]);
            EXPECT_TRUE(std::isfinite(value));
            EXPECT_GE(value, 0);
            EXPECT_LE(value, 10 * math::kPi + .05F);
            if (pattern == 0)
                EXPECT_NEAR(value, 2 * math::kPi, .01F);
            if (pattern == 4)
                EXPECT_NEAR(value, 10 * math::kPi, .05F);
            if (pattern != 0 && pattern != 1 && pattern != 4 && pattern != 8)
                EXPECT_FLOAT_EQ(value, 0);
        }
    }
    if (pattern == 8)
        for (std::uint32_t y = 1; y <= 6; ++y)
            for (std::uint32_t x = 1; x <= 6; ++x) {
                const auto n = math::UnpackNormalOctahedral({(x - .5F) / 6, (y - .5F) / 6});
                // Integral of (2 + direction.y) max(0,N.direction) over the sphere.
                const auto expected = 2 * math::kPi + 2 * math::kPi / 3 * n.y;
                EXPECT_NEAR(math::HalfBitsToFloat(energy[(y * 8 + x) * 4]), expected, .02F);
            }
    bool mixedDistance = false;
    for (std::size_t texel = 0; texel < 256; ++texel) {
        const auto first = math::HalfBitsToFloat(geometry[texel * 2]);
        const auto second = math::HalfBitsToFloat(geometry[texel * 2 + 1]);
        EXPECT_TRUE(std::isfinite(first));
        EXPECT_TRUE(std::isfinite(second));
        EXPECT_GE(first, 0);
        EXPECT_LE(first, 1);
        EXPECT_GE(second + .001F, first * first);
        EXPECT_LE(second, 1);
        if (pattern == 0 || pattern == 4 || pattern == 5 || pattern == 8 || pattern == 9) {
            EXPECT_FLOAT_EQ(first, 1);
            EXPECT_FLOAT_EQ(second, 1);
        }
        if (pattern == 2 || pattern == 3 || pattern >= 10) {
            EXPECT_FLOAT_EQ(first, .25F);
            EXPECT_FLOAT_EQ(second, .0625F);
        }
        if (pattern == 6) {
            EXPECT_FLOAT_EQ(first, .5F);
            EXPECT_FLOAT_EQ(second, .25F);
        }
        if (pattern == 7) {
            EXPECT_GE(first, .5F);
            if (first > .55F && first < .95F) {
                mixedDistance = true;
                EXPECT_GT(second, first * first + .01F);
            }
        }
    }
    if (pattern == 7)
        EXPECT_TRUE(mixedDistance); // E[d^2] must not collapse to E[d]^2.
    for (std::uint32_t y = 1; y <= 6; ++y)
        for (std::uint32_t x = 1; x <= 6; ++x)
            for (std::uint32_t level = 0; level < 4; ++level) {
                const auto value = math::HalfBitsToFloat(
                    geometry[((16 + y) * 16 + (level / 2) * 8 + x) * 2 + level % 2]);
                EXPECT_GE(value, 0);
                EXPECT_LE(value, 1);
                if (pattern == 0 || pattern == 5 || pattern == 8)
                    EXPECT_FLOAT_EQ(value, 1);
                if (pattern != 0 && pattern != 1 && pattern != 5 && pattern != 8 && pattern != 9)
                    EXPECT_FLOAT_EQ(value, 0);
                if (pattern == 9) {
                    const auto n = math::UnpackNormalOctahedral({(x - .5F) / 6, (y - .5F) / 6});
                    if (level == 0 && std::abs(n.y) > .1F)
                        EXPECT_FLOAT_EQ(value, n.y > 0 ? 1.0F : 0.0F);
                    if (level == 3)
                        EXPECT_NEAR(value, (1 + n.y) * .5F, .04F);
                }
            }
    if (pattern == 2 || (pattern >= 10 && (pattern - 10) % 3 == 0)) {
        EXPECT_FLOAT_EQ(visibility.backfaceFraction, .25F);
        EXPECT_EQ(metadata[3], math::FloatToHalfBits(1));
    }
    if (pattern == 3 || (pattern >= 10 && (pattern - 10) % 3 == 1)) {
        EXPECT_GT(visibility.backfaceFraction, .25F);
        EXPECT_EQ(metadata[3], 0);
    }
    if (pattern >= 10 && (pattern - 10) % 3 == 2)
        EXPECT_LT(visibility.backfaceFraction, .25F);
    if (pattern == 1) {
        EXPECT_FLOAT_EQ(visibility.nearestFront, 100);
        EXPECT_FLOAT_EQ(visibility.nearestBack, .125F);
        // The first equal nearest back hit is face +X, row 0, column 3; index 0 is sky.
        const auto expected =
            render_assets::CubeDirection(0, 2 * (3 + .5F) / size - 1, 2 * .5F / size - 1);
        EXPECT_NEAR(visibility.backDirection.x, expected.x, 1e-6F);
        EXPECT_NEAR(visibility.backDirection.y, expected.y, 1e-6F);
        EXPECT_NEAR(visibility.backDirection.z, expected.z, 1e-6F);
    }
    ExpectBorder(energy, 8, 6, 4);
    ExpectBorder(geometry, 16, 14, 2);
    ExpectBorder(geometry, 16, 6, 2, 0, 16);
    ExpectBorder(geometry, 16, 6, 2, 8, 16);
}
INSTANTIATE_TEST_SUITE_P(SameInput, LightingBakeInputs,
                         ::testing::Values(std::pair{16U, 1}, std::pair{32U, 1}, std::pair{64U, 1},
                                           std::pair{32U, 0}, std::pair{64U, 0}, std::pair{32U, 4},
                                           std::pair{32U, 5}, std::pair{16U, 2}, std::pair{32U, 3},
                                           std::pair{64U, 2}, std::pair{32U, 6}, std::pair{32U, 7},
                                           std::pair{64U, 10}, std::pair{64U, 11},
                                           std::pair{64U, 12}, std::pair{64U, 13},
                                           std::pair{64U, 14}, std::pair{64U, 15},
                                           std::pair{32U, 8}, std::pair{64U, 9}));

TEST_F(LightingBakeGpu, ExactQuarterRemainsValid) {
    auto completed = Run(Input(32, 2), LightingBakeGpuOperation::Relocation);
    ASSERT_TRUE(completed.IsOk()) << FormatError(completed.GetError());
    ASSERT_EQ(completed.Unwrap().size(), 1U);
    EXPECT_FLOAT_EQ(completed.Unwrap()[0].visibility.backfaceFraction, .25F);
    EXPECT_LE(completed.Unwrap()[0].visibility.backfaceFraction, .25F);
}
TEST_F(LightingBakeGpu, FarthestFrontIndexRetainsItsNonzeroFaceAndPixel) {
    auto cube = Input(32, 6);
    cube.faces[4][3 * 32 + 7].w = 12;
    const auto completed = Run(cube, LightingBakeGpuOperation::Relocation);
    ASSERT_TRUE(completed.IsOk()) << FormatError(completed.GetError());
    ASSERT_EQ(completed.Unwrap().size(), 1U);
    const auto& s = completed.Unwrap()[0].visibility;
    EXPECT_FLOAT_EQ(s.farthestFront, 12);
    // +Z ray: horizontal -0.53125, vertical +0.78125 in the top-down capture.
    const auto expected = math::Normalize(float3{-.53125F, .78125F, 1});
    EXPECT_NEAR(s.farthestFrontDirection.x, expected.x, 1e-6F);
    EXPECT_NEAR(s.farthestFrontDirection.y, expected.y, 1e-6F);
    EXPECT_NEAR(s.farthestFrontDirection.z, expected.z, 1e-6F);
}
TEST_F(LightingBakeGpu, RelocationFarthestTieKeepsTheFirstMeasuredRay) {
    const auto result = Run(Input(32, 6), LightingBakeGpuOperation::Relocation);
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    ASSERT_EQ(result.Unwrap().size(), 1U);
    const auto& s = result.Unwrap()[0].visibility;
    EXPECT_FLOAT_EQ(s.farthestFront, 4);
    const auto expected = math::Normalize(float3{1, 31.0F / 32, 31.0F / 32});
    EXPECT_NEAR(s.farthestFrontDirection.x, expected.x, 1e-6F);
    EXPECT_NEAR(s.farthestFrontDirection.y, expected.y, 1e-6F);
    EXPECT_NEAR(s.farthestFrontDirection.z, expected.z, 1e-6F);
}
TEST_F(LightingBakeGpu, AirBehindAnOpenSheetKeepsValidMetadataDespiteItsBackHits) {
    auto cube = Input(32, 5);
    for (std::uint32_t face = 0; face < 6; ++face)
        for (std::uint32_t y = 0; y < 32; ++y)
            for (std::uint32_t x = 0; x < 32; ++x) {
                const auto d = render_assets::CubeDirection(face, 2 * (x + .5F) / 32 - 1,
                                                            2 * (y + .5F) / 32 - 1);
                const auto t = d.y > 0 ? .1F / d.y : 65504.F;
                cube.faces[face][y * 32 + x].w =
                    d.y > 0 && std::abs(t * d.x) < 1 && std::abs(t * d.z) < 1 ? -t : 65504.F;
            }
    // A finite sheet cannot contain the point (0,-.1,0): exact geometry says air.
    const auto completed = Run(cube);
    ASSERT_TRUE(completed.IsOk());
    EXPECT_GT(completed.Unwrap()[0].visibility.backfaceFraction, .25F);
    EXPECT_LE(completed.Unwrap()[0].visibility.backfaceFraction, .5F);
    const auto metadata = ReadHalf(atlases_[2], 1, 1, 4);
    ASSERT_EQ(metadata.size(), 4U);
    EXPECT_EQ(metadata[3], math::FloatToHalfBits(1));
}

TEST_F(LightingBakeGpu, ClosedSolidCubeInteriorIsEntirelyBackfacingAndInvalid) {
    auto cube = Input(32, 5);
    for (auto& face : cube.faces)
        for (auto& pixel : face)
            pixel.w = -1;
    const auto completed = Run(cube, LightingBakeGpuOperation::Irradiance, 256, false, true, 1, 1,
                               {.125F, -.25F, .375F}, DUCT_SHADER_PACKAGE_ROOT, true);
    ASSERT_TRUE(completed.IsOk());
    ASSERT_EQ(completed.Unwrap().size(), 1U);
    EXPECT_FLOAT_EQ(completed.Unwrap()[0].visibility.backfaceFraction, 1);
    const auto metadata = ReadHalf(atlases_[2], 1, 1, 4);
    ASSERT_EQ(metadata.size(), 4U);
    EXPECT_EQ(metadata[3], 0);
}
TEST_F(LightingBakeGpu, RejectedRelocationRetainsTheValidAirProbeInFinalMetadata) {
    // Radius .9 air cavity centred at original, clipped by a wall .01 m to its left.
    const float3 original{.4375F, 0, 0};
    const auto moved = render_assets::RelocateIrradianceProbe({.nearestFront = .01F,
                                                               .farthestFront = .9F,
                                                               .frontDirection = {-1, 0, 0},
                                                               .farthestFrontDirection = {1, 0, 0}},
                                                              {1, 1, 1}, original, false);
    EXPECT_FLOAT_EQ(moved.x, original.x);
    EXPECT_LT(math::Length(moved), .45F);
    // Independent ray/sphere-cap distances at that same retained air point.
    auto cube = Input(32, 6);
    for (std::uint32_t face = 0; face < 6; ++face)
        for (std::uint32_t y = 0; y < 32; ++y)
            for (std::uint32_t x = 0; x < 32; ++x) {
                const auto d = render_assets::CubeDirection(face, 2 * (x + .5F) / 32 - 1,
                                                            2 * (y + .5F) / 32 - 1);
                const float distance = d.x < 0 ? (std::min)(.9F, -.01F / d.x) : .9F;
                cube.faces[face][y * 32 + x].w =
                    math::HalfBitsToFloat(math::FloatToHalfBits(distance));
            }
    const auto completed =
        Run(cube, LightingBakeGpuOperation::Irradiance, 256, false, true, 1, 1, moved);
    ASSERT_TRUE(completed.IsOk()) << FormatError(completed.GetError());
    const auto metadata = ReadHalf(atlases_[2], 1, 1, 4);
    ASSERT_EQ(metadata.size(), 4U);
    EXPECT_FLOAT_EQ(math::HalfBitsToFloat(metadata[0]), original.x);
    EXPECT_FLOAT_EQ(math::HalfBitsToFloat(metadata[3]), 1);
}
TEST_F(LightingBakeGpu, LaterRoundsDoNotComputeGeometry) {
    const auto completed =
        Run(Input(32, 0), LightingBakeGpuOperation::Irradiance, 256, false, false);
    ASSERT_TRUE(completed.IsOk()) << FormatError(completed.GetError());
    const auto geometry = ReadHalf(atlases_[1], 16, 24, 2);
    ASSERT_EQ(geometry.size(), 768U);
    for (auto bits : geometry)
        EXPECT_EQ(bits, 0);
    const auto energy = ReadHalf(atlases_[0], 8, 8, 4);
    ASSERT_EQ(energy.size(), 256U);
    EXPECT_NEAR(math::HalfBitsToFloat(energy[0]), 2 * math::kPi, .01F);
}
class LightingBakeDistance : public LightingBakeGpu,
                             public ::testing::WithParamInterface<std::uint32_t> {};
TEST_P(LightingBakeDistance, FiniteNearSheetExportsMomentsForIndependentKernelComparison) {
    const auto result = Run(Input(GetParam(), 20));
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto moments = ReadHalf(atlases_[1], 16, 24, 2);
    ASSERT_EQ(moments.size(), 768U);
    for (std::uint32_t y = 0; y < 14; ++y)
        for (std::uint32_t x = 0; x < 14; ++x) {
            const auto at = ((y + 1) * 16 + x + 1) * 2;
            std::printf("[GI_DISTANCE_FIELD] size=%u x=%u y=%u mu=%.9g m2=%.9g\n", GetParam(), x, y,
                        math::HalfBitsToFloat(moments[at]), math::HalfBitsToFloat(moments[at + 1]));
        }
}
INSTANTIATE_TEST_SUITE_P(CaptureResolution, LightingBakeDistance, ::testing::Values(32U, 64U));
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
    const auto completed = Run(cube);
    ASSERT_TRUE(completed.IsErr());
    EXPECT_EQ(completed.GetError().Code(), ErrorCode::InvalidData);
    const auto expectedBit = kind < 2 ? 1U : kind == 2 ? 2U : 4U;
    const auto& message = completed.GetError().Message();
    const auto marker = message.find("flags=");
    ASSERT_NE(marker, std::string::npos) << FormatError(completed.GetError());
    std::uint32_t flags = 0;
    const auto parsed =
        std::from_chars(message.data() + marker + 6, message.data() + message.size(), flags);
    ASSERT_EQ(parsed.ec, std::errc{});
    EXPECT_NE(flags & expectedBit, 0U);
    processor_->Cancel();
    ASSERT_TRUE(processor_->Poll().IsOk());
    EXPECT_TRUE(processor_->IsComplete());
}
INSTANTIATE_TEST_SUITE_P(SameInput, LightingBakeFailures, ::testing::Values(0, 1, 2, 3));

class LightingBakeReflections
    : public LightingBakeGpu,
      public ::testing::WithParamInterface<std::pair<std::uint32_t, std::uint32_t>> {};
TEST_P(LightingBakeReflections, CompleteFaceMipChainsPreserveConstantRadiance) {
    const auto [size, samples] = GetParam();
    const auto completed = Run(Input(size, 0), LightingBakeGpuOperation::Reflection, samples);
    ASSERT_TRUE(completed.IsOk()) << FormatError(completed.GetError());
    const auto images = reflection_->Targets(0, 0);
    ASSERT_EQ(images.size(), 6ULL * std::bit_width(size));
    for (std::size_t image = 0; image < images.size(); ++image) {
        const auto extent = size >> (image % std::bit_width(size));
        const auto actual = ReadHalf(images[image], extent, extent, 4);
        ASSERT_EQ(actual.size(), extent * extent * 4ULL);
        for (std::size_t texel = 0; texel < actual.size(); texel += 4) {
            for (std::size_t c = 0; c < 3; ++c)
                EXPECT_NEAR(math::HalfBitsToFloat(actual[texel + c]), 2, .01F);
            EXPECT_FLOAT_EQ(math::HalfBitsToFloat(actual[texel + 3]), 1);
        }
    }
}
INSTANTIATE_TEST_SUITE_P(SameInput, LightingBakeReflections,
                         ::testing::Values(std::pair{32U, 256U}, std::pair{128U, 16U},
                                           std::pair{128U, 64U}, std::pair{128U, 256U},
                                           std::pair{1U, 256U}));

class ReflectionHdrConstants : public LightingBakeGpu,
                               public ::testing::WithParamInterface<float> {};
TEST_P(ReflectionHdrConstants, EveryRoughnessMipPreservesRadianceThroughBc6h) {
    constexpr auto size = 16U;
    const float level = GetParam();
    auto cube = Input(size, 0);
    for (auto& face : cube.faces)
        std::ranges::fill(face, float4{level, level, level, 1});
    const auto filtered = Run(cube, LightingBakeGpuOperation::Reflection, 256);
    ASSERT_TRUE(filtered.IsOk()) << FormatError(filtered.GetError());
    float maxLinearError = 0;
    const auto images = reflection_->Targets(0, 0);
    const auto levels = std::bit_width(size);
    for (std::size_t i = 0; i < images.size(); ++i) {
        const auto extent = size >> (i % levels);
        const auto pixels = ReadHalf(images[i], extent, extent, 4);
        ASSERT_EQ(pixels.size(), extent * extent * 4ULL);
        for (std::size_t p = 0; p < pixels.size(); ++p)
            if (p % 4 != 3)
                maxLinearError = std::max(maxLinearError,
                                          std::abs(math::HalfBitsToFloat(pixels[p]) / level - 1));
    }
    EXPECT_LE(maxLinearError, .005F);
    auto library = shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk()) << FormatError(library.GetError());
    const auto package = library.Unwrap().FindVariantStage(
        {.shader = {"render_runtime.reflection_cube_encode"}, .entryPoint = {"main"}},
        shader::Stage::Compute, kResourceBackend);
    ASSERT_TRUE(package.IsOk()) << FormatError(package.GetError());
    auto created = render_runtime::ReflectionCubeEncoder::Create(*gpu_, package.Unwrap());
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto encoder = std::move(created).Unwrap();
    ASSERT_TRUE(encoder->StartGpu(reflection_->Sources(0)).IsOk());
    for (int i = 0; i < 64 && !encoder->IsRetired(); ++i) {
        auto rollback = device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                               "constant BC6H rollback");
        ASSERT_TRUE(rollback.IsOk());
        auto* commands = BeginCommands();
        ASSERT_NE(commands, nullptr);
        auto frame = device_->GetFrameResourceContext();
        ASSERT_TRUE(frame.IsOk());
        frame_graph::Graph graph;
        auto append = encoder->AppendCommands(graph, frame.Unwrap(), rollback.Unwrap());
        ASSERT_TRUE(append.IsOk()) << FormatError(append.GetError());
        ASSERT_TRUE(graph.Compile().IsOk());
        auto executed = graph.Execute(*device_, *commands, {});
        ASSERT_TRUE(executed.IsOk()) << FormatError(executed.GetError());
        ASSERT_TRUE(SubmitAndWait(*commands));
        auto token = device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                            "constant BC6H submitted");
        ASSERT_TRUE(token.IsOk());
        ASSERT_TRUE(encoder->FinishFrame(token.Unwrap()).IsOk());
        reflection_->MarkUsed(frame.Unwrap(), token.Unwrap());
        ASSERT_TRUE(encoder->Poll().IsOk());
    }
    const auto encoded = encoder->TakeResults();
    ASSERT_EQ(encoded.size(), 1U);
    const auto& desc = *encoded.front();
    EXPECT_EQ(desc.format, resource::TextureFormat::BC6H_UFloat);
    ASSERT_EQ(desc.mipLevels, levels);
    float maxEncodedError = 0;
    std::size_t offset = 0;
    for (unsigned face = 0; face < 6; ++face) {
        for (unsigned mip = 0; mip < levels; ++mip) {
            const auto extent = size >> mip;
            const auto blocks = (extent + 3) / 4;
            const auto bytes = static_cast<std::size_t>(blocks) * blocks * 16;
            const auto decoded = texture_codec::DecodeImage(
                {extent, extent, desc.format, std::span(desc.pixels).subspan(offset, bytes)});
            ASSERT_TRUE(decoded.IsOk()) << FormatError(decoded.GetError());
            for (const auto& pixel : decoded.Unwrap())
                for (unsigned channel = 0; channel < 3; ++channel)
                    maxEncodedError =
                        std::max(maxEncodedError, std::abs(pixel[channel] / level - 1));
            offset += bytes;
        }
    }
    EXPECT_EQ(offset, desc.pixels.size());
    EXPECT_LE(maxEncodedError, .03F);
    std::printf("[PROBE_HDR] constant=%g linear_relative=%g bc6h_relative=%g\n", level,
                maxLinearError, maxEncodedError);
    ASSERT_TRUE(encoder->Shutdown().IsOk());
}
INSTANTIATE_TEST_SUITE_P(SceneLinear, ReflectionHdrConstants, ::testing::Values(.25F, 1.F, 16.F));

TEST_F(LightingBakeGpu, IsolatedHdrSpotMatchesHighSampleCpuGgxEnergy) {
    constexpr auto size = 8U;
    constexpr int face = 4, mip = 1;
    auto cube = Input(size, 0);
    for (auto& surface : cube.faces)
        std::ranges::fill(surface, float4{0, 0, 0, 1});
    for (unsigned y : {3U, 4U})
        for (unsigned x : {3U, 4U})
            cube.faces[face][y * size + x] = {64, 64, 64, 1};
    const auto filtered = Run(cube, LightingBakeGpuOperation::Reflection, 2048);
    ASSERT_TRUE(filtered.IsOk()) << FormatError(filtered.GetError());
    auto reference = render_assets::PrepareCubePrefilter(cube);
    ASSERT_TRUE(reference.IsOk()) << FormatError(reference.GetError());
    const std::atomic_bool cancelled{false};
    ASSERT_TRUE(
        render_assets::PrefilterCubeFace(cube, face, reference.Unwrap().pixels, 16384, cancelled)
            .IsOk());
    constexpr auto extent = size >> mip;
    const auto filteredFace =
        ReadHalf(reflection_->Targets(0, 0)[face * std::bit_width(size) + mip], extent, extent, 4);
    ASSERT_EQ(filteredFace.size(), 4ULL * extent * extent);
    const auto& cpu = reference.Unwrap().pixels;
    const auto origin = (cpu.size() / 6) * face + size * size * 8;
    const auto solidAngle = [](double x, double y) {
        return std::atan2(x * y, std::sqrt(x * x + y * y + 1));
    };
    double gpuEnergy = 0, cpuEnergy = 0;
    for (unsigned y = 0; y < extent; ++y) {
        for (unsigned x = 0; x < extent; ++x) {
            const auto u = 2.0 * x / extent - 1, v = 2.0 * y / extent - 1, s = 2.0 / extent;
            const auto solid = solidAngle(u + s, v + s) - solidAngle(u + s, v) -
                               solidAngle(u, v + s) + solidAngle(u, v);
            const auto pixel = y * extent + x;
            std::uint16_t expected;
            std::memcpy(&expected, cpu.data() + origin + pixel * 8, sizeof(expected));
            cpuEnergy += math::HalfBitsToFloat(expected) * solid;
            gpuEnergy += math::HalfBitsToFloat(filteredFace[pixel * 4]) * solid;
        }
    }
    ASSERT_GT(cpuEnergy, 0);
    EXPECT_NEAR(gpuEnergy, cpuEnergy, .05 * cpuEnergy);
    std::printf("[PROBE_HDR] spot_energy_gpu=%.8g cpu=%.8g relative=%.8g\n", gpuEnergy, cpuEnergy,
                std::abs(gpuEnergy / cpuEnergy - 1));
}
TEST_F(LightingBakeGpu, ReflectionMipZeroPreservesAllFacePixelsAndRows) {
    const auto cube = Input(32, 1);
    const auto completed = Run(cube, LightingBakeGpuOperation::Reflection);
    ASSERT_TRUE(completed.IsOk()) << FormatError(completed.GetError());
    const auto images = reflection_->Targets(0, 0);
    for (std::size_t face = 0; face < 6; ++face) {
        const auto actual = ReadHalf(images[face * 6], 32, 32, 4);
        ASSERT_EQ(actual.size(), 32U * 32 * 4);
        for (std::size_t pixel = 0; pixel < cube.faces[face].size(); ++pixel) {
            const auto p = cube.faces[face][pixel];
            const std::array expected{p.x, p.y, p.z, 1.0F};
            for (std::size_t c = 0; c < 4; ++c)
                EXPECT_EQ(actual[pixel * 4 + c], math::FloatToHalfBits(expected[c]));
        }
    }
}
TEST_F(LightingBakeGpu, ReflectionRoughnessOneMatchesCosineIntegralOfDirectionalRadiance) {
    const auto completed = Run(Input(16, 8), LightingBakeGpuOperation::Reflection, 1024);
    ASSERT_TRUE(completed.IsOk()) << FormatError(completed.GetError());
    const auto images = reflection_->Targets(0, 0);
    ASSERT_EQ(images.size(), 30U);
    // L(d)=2+d.y; the roughness-one normalized cosine integral is 2+(2/3)N.y.
    // Use the environment filter's existing 1024-sample / .025 precision contract.
    const std::array expected{2.0F, 2.0F, 2 + 2.0F / 3, 2 - 2.0F / 3, 2.0F, 2.0F};
    for (std::size_t face = 0; face < 6; ++face) {
        const auto pixel = ReadHalf(images[face * 5 + 4], 1, 1, 4);
        ASSERT_EQ(pixel.size(), 4U);
        for (std::size_t channel = 0; channel < 3; ++channel)
            EXPECT_NEAR(math::HalfBitsToFloat(pixel[channel]), expected[face], .025F);
    }
}

TEST_F(LightingBakeGpu, AbortedProductFrameReturnsNoStatisticsAndRetires) {
    const auto completed = Run(Input(32, 0), LightingBakeGpuOperation::Irradiance, 256, true);
    ASSERT_TRUE(completed.IsOk());
    EXPECT_TRUE(completed.Unwrap().empty());
    EXPECT_TRUE(processor_->IsComplete());
    auto library = shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk());
    auto package = library.Unwrap().FindVariantStage(
        {.shader = {"render_runtime.lighting_bake"}, .entryPoint = {"main"}},
        shader::Stage::Compute, kResourceBackend);
    ASSERT_TRUE(package.IsOk());
    auto shared = render_runtime::LightingBakeGpuProcessor::Create(
        *gpu_, package.Unwrap(), 32, 1, LightingBakeGpuOperation::Irradiance, processor_.get());
    ASSERT_TRUE(shared.IsOk());
    auto* unrelated = BeginCommands();
    ASSERT_NE(unrelated, nullptr);
    ASSERT_TRUE(processor_->Shutdown().IsOk());
    processor_.reset();
    ASSERT_TRUE(unrelated->End().IsOk());
    ASSERT_TRUE(device_->AbortPresentationBatch(std::move(*batch_)).IsOk());
    batch_.reset();
    ASSERT_TRUE(shared.Unwrap()->Shutdown().IsOk());
}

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
    ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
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
    EXPECT_EQ(exported->description.irradiance, seed.irradiance);
    EXPECT_EQ(exported->description.geometry, seed.geometry);
    EXPECT_EQ(exported->description.probeData, seed.probeData);
    EXPECT_EQ(exported->description.volumeId, seed.volumeId);
    ASSERT_TRUE(clone->Shutdown().IsOk());
    clone.reset();
    ASSERT_TRUE(original->Shutdown().IsOk());
    original.reset();
    gpu.CollectRetired();
    EXPECT_EQ(gpu.CaptureLedgerSnapshot().readbackTicketCount, 0U);
}

} // namespace
