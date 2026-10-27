#include "lighting_bake_gpu_processor.h"
#include "engine/core/profiler/profiler.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/packing.h"
#include "engine/rendering/render_assets/environment/cube_radiance.h"
#include "engine/rendering/shader_system/shader_types.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"
#include "shaders/common/lighting_bake_constants.inc"

#include <cstddef>
#include <type_traits>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <utility>

namespace duct::render_runtime {
namespace {
using namespace rhi;
namespace fg = frame_graph;
struct Word {
    std::uint32_t x{}, y{}, z{}, w{};
};
static_assert(sizeof(Word) == 16);
enum class Kernel : std::uint32_t {
    Irradiance = DUCT_BAKE_KERNEL_IRRADIANCE,
    Distance = DUCT_BAKE_KERNEL_DISTANCE,
    Sky = DUCT_BAKE_KERNEL_SKY,
    Statistics = DUCT_BAKE_KERNEL_STATISTICS,
    Reflection = DUCT_BAKE_KERNEL_REFLECTION,
    PackIrradiance = DUCT_BAKE_KERNEL_PACK_IRRADIANCE,
    PackReflection = DUCT_BAKE_KERNEL_PACK_REFLECTION,
    PackProbe = DUCT_BAKE_KERNEL_PACK_PROBE,
    ValidateRadiance = DUCT_BAKE_KERNEL_VALIDATE_RADIANCE
};
struct KernelParameters {
    std::uint32_t size;
    Kernel operation;
    std::uint32_t outputOffset, count, directions, jobs, coefficients, sampleCount;
    float maxDistance;
    std::uint32_t flipRows, statisticsOffset, validationComponents;
    math::float3 probeOffset;
    std::uint32_t probeFlags = 0;
};
static_assert(std::is_standard_layout_v<KernelParameters>);
static_assert(sizeof(KernelParameters) == 64 && alignof(KernelParameters) == 4);
static_assert(offsetof(KernelParameters, size) == 0);
static_assert(offsetof(KernelParameters, operation) == 4);
static_assert(offsetof(KernelParameters, outputOffset) == 8);
static_assert(offsetof(KernelParameters, count) == 12);
static_assert(offsetof(KernelParameters, directions) == 16);
static_assert(offsetof(KernelParameters, jobs) == 20);
static_assert(offsetof(KernelParameters, coefficients) == 24);
static_assert(offsetof(KernelParameters, sampleCount) == 28);
static_assert(offsetof(KernelParameters, maxDistance) == 32);
static_assert(offsetof(KernelParameters, flipRows) == 36);
static_assert(offsetof(KernelParameters, statisticsOffset) == 40);
static_assert(offsetof(KernelParameters, validationComponents) == 44);
static_assert(offsetof(KernelParameters, probeOffset) == 48);
static_assert(offsetof(KernelParameters, probeFlags) == 60);
static_assert(DUCT_BAKE_ENERGY_TILE == resource::kIrradianceTileSize);
static_assert(DUCT_BAKE_DISTANCE_TILE == resource::kIrradianceDistanceTileSize);
static_assert(DUCT_BAKE_SKY_LEVELS == resource::kIrradianceSkyRoughnessLevels);

auto Bits(math::float4 v) -> Word {
    return std::bit_cast<Word>(v);
}
auto Align(std::uint64_t value, std::uint64_t alignment) -> std::uint64_t {
    alignment = std::max<std::uint64_t>(1, alignment);
    return (value + alignment - 1) / alignment * alignment;
}
constexpr auto kImageUsage =
    TextureUsage::Sampled | TextureUsage::TransferDst | TextureUsage::TransferSrc;
constexpr auto kWorkUsage =
    BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc;
} // namespace

struct LightingBakeGpuProcessor::Impl {
    explicit Impl(gpu_runtime::Runtime& gpu) : gpu_(gpu) {}
    gpu_runtime::Runtime& gpu_;
    struct Program {
        explicit Program(Device& owner) : device(owner) {}
        ~Program() {
            if (pipeline.IsValid())
                device.DestroyComputePipeline(pipeline);
            if (layout.IsValid())
                device.DestroyPipelineLayout(layout);
            if (groups.IsValid())
                device.DestroyBindGroupLayout(groups);
            if (shader.IsValid())
                device.DestroyShaderModule(shader);
        }
        Device& device;
        ShaderHandle shader{};
        BindGroupLayoutHandle groups{};
        PipelineHandle layout{}, pipeline{};
    };
    std::shared_ptr<Program> program_;
    SamplerHandle sampler_{};
    BufferHandle work_{};
    std::vector<BindGroupHandle> groups_;
    struct Image {
        TextureHandle texture{};
        std::uint32_t width = 0, height = 0, layers = 1, mips = 1;
        Format format = Format::R16G16B16A16_SFloat;
        ResourceState state = ResourceState::Undefined;
        fg::ResourceHandle imported = fg::kInvalidResourceHandle;
        ResourceState plannedState = ResourceState::Undefined;
        bool owned = false;
    };
    std::vector<Image> images_;
    fg::ResourceHandle storage_ = fg::kInvalidResourceHandle;
    bool bufferUsed_ = false, plannedBuffer_ = false, activeFrame_ = false;
    bool cancelled_ = false, untrackable_ = false;
    std::optional<GpuRetirementToken> lastUse_;
    FrameResourceContext lastFrame_{}, plannedFrame_{};
    struct Batch {
        BufferHandle statistics{};
        gpu_runtime::ReadbackTicket ticket{};
        std::vector<LightingBakeGpuRequest> requests;
        FrameResourceContext frame{};
        GpuRetirementToken rollback{};
        std::optional<GpuRetirementToken> submitted;
        std::size_t firstCube = 0;
        bool occupied = false, touched = false, copied = false;
    };
    std::array<Batch, 3> batches_;
    std::optional<std::uint32_t> recording_;
    std::vector<LightingBakeGpuStatistics> completed_;
    LightingBakeGpuOperation operation_ = LightingBakeGpuOperation::Irradiance;
    auto Collect(Batch& batch) -> Result<void>;
    auto CaptureSlot(std::size_t cube) -> Result<std::uint32_t>;
    std::uint32_t size_{}, batchCount_{}, probeStride_{}, probeDataOffset_{};
    std::uint32_t energyJobs_{}, distanceJobs_{}, coefficients_{}, skyJobs_{}, reflectionJobs_{};
    std::uint32_t reflectionCount_{}, outputOffset_{}, packJobs_{}, packCount_{}, packedOffset_{},
        resultPitch_{}, energyPackCount_{}, statisticsOffset_{};
    struct ReflectionImage {
        std::uint32_t extent, pitch, face, mip;
        std::uint64_t offset;
    };
    std::vector<ReflectionImage> reflectionImages_;
    std::uint32_t reflectionPackJobs_{}, reflectionPackCount_{}, reflectionPackedOffset_{};
    std::uint64_t reflectionByteCount_{};
    std::vector<Word> table_;
    std::uint64_t sequence_ = 0;

    void PrepareCoefficients() {
        // Each direction is computed once; distance integration uses the original sparse splats.
        std::array<std::vector<Word>, DUCT_BAKE_DISTANCE_COUNT> bins;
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
                    if (operation_ == LightingBakeGpuOperation::Relocation ||
                        operation_ == LightingBakeGpuOperation::Reflection)
                        continue;
                    const auto uv = math::PackNormalOctahedral(direction);
                    const float px = uv.x * DUCT_BAKE_DISTANCE_INNER + .5F,
                                py = uv.y * DUCT_BAKE_DISTANCE_INNER + .5F;
                    const auto ix = std::uint32_t(px), iy = std::uint32_t(py);
                    for (std::uint32_t dy = 0; dy < 2; ++dy)
                        for (std::uint32_t dx = 0; dx < 2; ++dx) {
                            const auto dest = resource::IrradianceBorderSource(
                                ix + dx, iy + dy, DUCT_BAKE_DISTANCE_INNER);
                            const float w = float(angle * (dx ? px - ix : 1 - (px - ix)) *
                                                  (dy ? py - iy : 1 - (py - iy)));
                            bins[(dest[1] - 1) * DUCT_BAKE_DISTANCE_INNER + dest[0] - 1].push_back(
                                {index, std::bit_cast<std::uint32_t>(w), 0, 0});
                        }
                }
        if (operation_ == LightingBakeGpuOperation::Irradiance ||
            operation_ == LightingBakeGpuOperation::SkyVisibility) {
            energyJobs_ = static_cast<std::uint32_t>(table_.size());
            for (std::uint32_t y = 0; y < DUCT_BAKE_ENERGY_INNER; ++y)
                for (std::uint32_t x = 0; x < DUCT_BAKE_ENERGY_INNER; ++x) {
                    const auto n = math::UnpackNormalOctahedral(
                        {(x + .5F) / DUCT_BAKE_ENERGY_INNER, (y + .5F) / DUCT_BAKE_ENERGY_INNER});
                    table_.push_back(Bits({n.x, n.y, n.z, 0}));
                }
            distanceJobs_ = static_cast<std::uint32_t>(table_.size());
            table_.resize(table_.size() + DUCT_BAKE_DISTANCE_COUNT);
            coefficients_ = static_cast<std::uint32_t>(table_.size());
            for (std::uint32_t i = 0; i < DUCT_BAKE_DISTANCE_COUNT; ++i) {
                const auto begin = static_cast<std::uint32_t>(table_.size()) - coefficients_;
                table_.insert(table_.end(), bins[i].begin(), bins[i].end());
                table_[distanceJobs_ + i] = {
                    begin, static_cast<std::uint32_t>(table_.size()) - coefficients_, 0, 0};
            }
            skyJobs_ = static_cast<std::uint32_t>(table_.size());
            for (std::uint32_t y = 0; y < DUCT_BAKE_ENERGY_INNER; ++y)
                for (std::uint32_t x = 0; x < DUCT_BAKE_ENERGY_INNER; ++x) {
                    const auto n = math::UnpackNormalOctahedral(
                        {(x + .5F) / DUCT_BAKE_ENERGY_INNER, (y + .5F) / DUCT_BAKE_ENERGY_INNER});
                    for (std::uint32_t level = 0; level < DUCT_BAKE_SKY_LEVELS; ++level)
                        table_.push_back(
                            Bits({n.x, n.y, n.z, float(level) / (DUCT_BAKE_SKY_LEVELS - 1)}));
                }
        }
        if (operation_ == LightingBakeGpuOperation::Reflection) {
            reflectionJobs_ = static_cast<std::uint32_t>(table_.size());
            for (std::uint32_t face = 0; face < 6; ++face)
                for (std::uint32_t mip = 0; mip < static_cast<std::uint32_t>(std::bit_width(size_));
                     ++mip) {
                    const auto side = size_ >> mip;
                    for (std::uint32_t y = 0; y < side; ++y)
                        for (std::uint32_t x = 0; x < side; ++x) {
                            const auto n = render_assets::CubeDirection(
                                face, 2 * (x + .5F) / side - 1, 2 * (y + .5F) / side - 1);
                            table_.push_back(Bits(
                                {n.x, n.y, n.z,
                                 (size_ == 1 ? 0.0F
                                             : float(mip) / float(std::bit_width(size_) - 1))}));
                        }
                }
            reflectionCount_ = static_cast<std::uint32_t>(table_.size()) - reflectionJobs_;
        }
        if (operation_ == LightingBakeGpuOperation::Irradiance ||
            operation_ == LightingBakeGpuOperation::SkyVisibility) {
            packJobs_ = static_cast<std::uint32_t>(table_.size());
            resultPitch_ = static_cast<std::uint32_t>(
                Align(resource::kIrradianceTileSize * 8,
                      gpu_.GetDevice().GetFeatureProfile().limits.bufferCopyRowPitchAlignment));
            energyPackCount_ = resultPitch_ / 2;
            std::vector<std::uint32_t> refs(
                resultPitch_ *
                    (resource::kIrradianceTileSize + resource::kIrradianceGeometryTileHeight) / 2,
                3); // Deterministic unused row padding.
            for (std::uint32_t y = 0; y < DUCT_BAKE_ENERGY_TILE; ++y)
                for (std::uint32_t x = 0; x < DUCT_BAKE_ENERGY_TILE; ++x) {
                    const auto from =
                        resource::IrradianceBorderSource(x, y, DUCT_BAKE_ENERGY_INNER);
                    const auto i = (from[1] - 1) * DUCT_BAKE_ENERGY_INNER + from[0] - 1;
                    for (std::uint32_t c = 0; c < 4; ++c)
                        refs[y * resultPitch_ / 2 + x * 4 + c] = i * 4 + c;
                }
            for (std::uint32_t y = 0; y < DUCT_BAKE_DISTANCE_TILE; ++y)
                for (std::uint32_t x = 0; x < DUCT_BAKE_DISTANCE_TILE; ++x) {
                    const auto from =
                        resource::IrradianceBorderSource(x, y, DUCT_BAKE_DISTANCE_INNER);
                    const auto i = DUCT_BAKE_DISTANCE_OFFSET +
                                   (from[1] - 1) * DUCT_BAKE_DISTANCE_INNER + from[0] - 1;
                    refs[(DUCT_BAKE_ENERGY_TILE + y) * resultPitch_ / 2 + x * 2] = i * 4;
                    refs[(DUCT_BAKE_ENERGY_TILE + y) * resultPitch_ / 2 + x * 2 + 1] = i * 4 + 1;
                }
            for (std::uint32_t y = 0; y < DUCT_BAKE_ENERGY_TILE; ++y)
                for (std::uint32_t x = 0; x < DUCT_BAKE_ENERGY_TILE; ++x) {
                    const auto from =
                        resource::IrradianceBorderSource(x, y, DUCT_BAKE_ENERGY_INNER);
                    const auto i = DUCT_BAKE_SKY_OFFSET +
                                   ((from[1] - 1) * DUCT_BAKE_ENERGY_INNER + from[0] - 1) *
                                       DUCT_BAKE_SKY_LEVELS;
                    for (std::uint32_t level = 0; level < DUCT_BAKE_SKY_LEVELS; ++level)
                        refs[(resource::kIrradianceTileSize +
                              resource::kIrradianceDistanceTileSize + y) *
                                 resultPitch_ / 2 +
                             (level / 2) * DUCT_BAKE_DISTANCE_TILE + x * 2 + level % 2] =
                            (i + level) * 4;
                }
            for (std::size_t i = 0; i < refs.size(); i += 8)
                table_.push_back({refs[i] | (refs[i + 1] << 16), refs[i + 2] | (refs[i + 3] << 16),
                                  refs[i + 4] | (refs[i + 5] << 16),
                                  refs[i + 6] | (refs[i + 7] << 16)});
            packCount_ = static_cast<std::uint32_t>(table_.size()) - packJobs_;
        }
        if (operation_ == LightingBakeGpuOperation::Reflection) {
            reflectionPackJobs_ = static_cast<std::uint32_t>(table_.size());
            std::uint32_t pixelOffset = 0;
            for (std::uint32_t face = 0; face < 6; ++face)
                for (std::uint32_t mip = 0; mip < static_cast<std::uint32_t>(std::bit_width(size_));
                     ++mip) {
                    const auto extent = size_ >> mip;
                    const auto mipPitch = static_cast<std::uint32_t>(std::max<std::uint64_t>(
                        16, Align(extent * 8, gpu_.GetDevice()
                                                  .GetFeatureProfile()
                                                  .limits.bufferCopyRowPitchAlignment)));
                    const auto offset = Align(
                        reflectionByteCount_,
                        std::max<std::uint64_t>(
                            16,
                            gpu_.GetDevice().GetFeatureProfile().limits.bufferCopyOffsetAlignment));
                    reflectionImages_.push_back({extent, mipPitch, face, mip, offset});
                    for (std::uint32_t y = 0; y < extent; ++y)
                        for (std::uint32_t x = 0; x < extent; x += 2) {
                            const auto index = pixelOffset + y * extent + x;
                            table_.push_back({index, x + 1 < extent ? index + 1 : 0xffffffffU,
                                              static_cast<std::uint32_t>(
                                                  (offset + y * mipPitch + x * 8ULL) / 16),
                                              0});
                        }
                    pixelOffset += extent * extent;
                    reflectionByteCount_ = offset + mipPitch * extent;
                }
            reflectionPackCount_ = static_cast<std::uint32_t>(table_.size()) - reflectionPackJobs_;
        }
        outputOffset_ = static_cast<std::uint32_t>(table_.size());
        packedOffset_ = static_cast<std::uint32_t>(
            Align((outputOffset_ + DUCT_BAKE_RESULT_WORDS + reflectionCount_) * 16ULL,
                  gpu_.GetDevice().GetFeatureProfile().limits.bufferCopyOffsetAlignment) /
            16);
        reflectionPackedOffset_ = static_cast<std::uint32_t>(
            Align((packedOffset_ + packCount_) * 16ULL,
                  gpu_.GetDevice().GetFeatureProfile().limits.bufferCopyOffsetAlignment) /
            16);
        probeDataOffset_ = static_cast<std::uint32_t>(
            Align(reflectionPackedOffset_ * 16ULL + reflectionByteCount_,
                  gpu_.GetDevice().GetFeatureProfile().limits.bufferCopyOffsetAlignment) /
            16);
        probeStride_ = static_cast<std::uint32_t>(
            Align((probeDataOffset_ - outputOffset_) * 16ULL + resultPitch_,
                  std::max<std::uint64_t>(
                      16, gpu_.GetDevice().GetFeatureProfile().limits.bufferCopyOffsetAlignment)) /
            16);
        statisticsOffset_ = outputOffset_ + probeStride_ * batchCount_ *
                                                static_cast<std::uint32_t>(batches_.size());
        table_.resize(statisticsOffset_ +
                      DUCT_BAKE_STATISTICS_WORDS * batchCount_ * batches_.size());
    }

    auto Initialize(const shader::Package& package) -> Result<void>;
    auto ImportImage(fg::Graph& graph, std::size_t index) -> fg::ResourceHandle;
    auto FindImage(TextureHandle texture, std::uint32_t width, std::uint32_t height, Format format,
                   bool initialized = true) -> std::size_t;
    auto Storage(fg::Graph& graph) -> fg::ResourceHandle;
    void EndImports(bool submitted);
};

LightingBakeGpuProcessor::LightingBakeGpuProcessor(gpu_runtime::Runtime& gpu)
    : impl_(std::make_unique<Impl>(gpu)) {}
LightingBakeGpuProcessor::~LightingBakeGpuProcessor() {
    auto result = Shutdown();
    if (result.IsErr())
        Fatal("LightingBakeGpuProcessor", result.GetError());
}

auto LightingBakeGpuProcessor::Create(gpu_runtime::Runtime& gpu, const shader::Package& package,
                                      std::uint32_t size, std::uint32_t capacity,
                                      LightingBakeGpuOperation operation,
                                      const LightingBakeGpuProcessor* sharedProgram)
    -> Result<std::unique_ptr<LightingBakeGpuProcessor>> {
    if (!std::has_single_bit(size) || capacity == 0 || capacity > 12)
        return Result<std::unique_ptr<LightingBakeGpuProcessor>>::Err(
            ErrorCode::InvalidData,
            "Lighting processing requires a supported cube size and bounded batch",
            ErrorSubsystem::Rendering);
    auto result = std::unique_ptr<LightingBakeGpuProcessor>(new LightingBakeGpuProcessor(gpu));
    if (sharedProgram)
        result->impl_->program_ = sharedProgram->impl_->program_;
    result->impl_->operation_ = operation;
    result->impl_->size_ = size;
    result->impl_->batchCount_ = capacity;
    DUCT_TRY(result->impl_->Initialize(package));
    return Result<std::unique_ptr<LightingBakeGpuProcessor>>::Ok(std::move(result));
}

auto LightingBakeGpuProcessor::Impl::Initialize(const shader::Package& package) -> Result<void> {
    auto& device = gpu_.GetDevice();
    if (!program_) {
        program_ = std::make_shared<Program>(device);
        DUCT_TRY(shader::ValidatePackageForBackend(package, device.GetBackend()));
        DUCT_TRY_ASSIGN(program_->shader,
                        device.CreateShaderModule({.format = package.bytecode.format,
                                                   .stage = ShaderStage::Compute,
                                                   .bytecode = package.bytecode.bytes,
                                                   .entryPoint = "main",
                                                   .debugName = "lighting_bake"}));
        std::array<BindGroupLayoutEntry, 7> entries{};
        for (std::uint32_t b = 0; b < entries.size(); ++b)
            entries[b] = {.binding = b,
                          .type = b == 0 ? BindingType::StorageBuffer
                                         : BindingType::CombinedImageSampler,
                          .stages = ShaderStageMask::Compute};
        DUCT_TRY_ASSIGN(program_->groups, device.CreateBindGroupLayout({.bindings = entries}));
        const PushConstantRange push{.stages = ShaderStageMask::Compute,
                                     .size = sizeof(KernelParameters)};
        DUCT_TRY_ASSIGN(program_->layout, device.CreatePipelineLayout(
                                              {.bindGroupLayouts = std::span{&program_->groups, 1},
                                               .pushConstantRanges = std::span{&push, 1}}));
        DUCT_TRY_ASSIGN(program_->pipeline,
                        device.CreateComputePipeline({.computeShader = program_->shader,
                                                      .pipelineLayout = program_->layout,
                                                      .debugName = "lighting_bake"}));
    }
    DUCT_TRY_ASSIGN(sampler_, gpu_.AcquireSampler({}));
    PrepareCoefficients();
    DUCT_TRY_ASSIGN(work_, gpu_.CreateBuffer({.size = table_.size() * 16,
                                              .usage = kWorkUsage,
                                              .memoryUsage = MemoryUsage::GpuOnly,
                                              .debugName = "lighting_bake_work"}));
    DUCT_TRY_ASSIGN(auto upload, gpu_.UploadBuffer({.dst = work_,
                                                    .data = std::as_bytes(std::span{table_}),
                                                    .debugName = "lighting_bake_coefficients"}));
    DUCT_TRY(gpu_.ConsumeUpload(upload));
    images_.reserve(batchCount_ * 6 * batches_.size());
    for (std::uint32_t i = 0; i < batchCount_ * 6 * batches_.size(); ++i) {
        Image image;
        image.width = image.height = size_;
        image.owned = true;
        image.state = device.GetBackend() == Backend::D3D12 ? ResourceState::Common
                                                            : ResourceState::Undefined;
        DUCT_TRY_ASSIGN(image.texture,
                        gpu_.CreateTexture({.width = size_,
                                            .height = size_,
                                            .format = image.format,
                                            .usage = kImageUsage,
                                            .debugName = "lighting_bake_capture_face"}));
        images_.push_back(image);
    }
    for (std::uint32_t slot = 0; slot < batchCount_ * batches_.size(); ++slot) {
        DUCT_TRY_ASSIGN(auto group,
                        gpu_.AllocateBindGroup({.layout = program_->groups,
                                                .kind = gpu_runtime::DescriptorKind::StorageBuffer,
                                                .debugName = "lighting_bake_cube"}));
        groups_.push_back(group);
        std::vector<BindGroupWrite> writes{
            {.bindGroup = group,
             .binding = 0,
             .type = BindingType::StorageBuffer,
             .buffer = {.buffer = work_, .range = table_.size() * 16, .stride = 16}}};
        for (std::uint32_t face = 0; face < 6; ++face)
            writes.push_back(
                {.bindGroup = group,
                 .binding = face + 1,
                 .type = BindingType::CombinedImageSampler,
                 .image = {.texture = images_[slot * 6 + face].texture, .sampler = sampler_}});
        DUCT_TRY(gpu_.UpdateBindGroup(writes));
    }
    for (auto& batch : batches_) {
        batch.requests.reserve(batchCount_);
        DUCT_TRY_ASSIGN(batch.statistics,
                        gpu_.CreateBuffer({.size = 32ULL * batchCount_,
                                           .usage = BufferUsage::TransferDst,
                                           .memoryUsage = MemoryUsage::GpuToCpu,
                                           .debugName = "lighting_bake_batch_statistics"}));
    }
    return Result<void>::Ok();
}

auto LightingBakeGpuProcessor::Impl::ImportImage(fg::Graph& graph, std::size_t index)
    -> fg::ResourceHandle {
    auto& image = images_[index];
    if ((image.imported != fg::kInvalidResourceHandle))
        return image.imported;
    activeFrame_ = true;
    image.plannedState = image.state;
    image.imported = graph.GetBuilder().ImportTexture(
        "Lighting bake image", image.texture,
        {.width = image.width,
         .height = image.height,
         .mipLevels = image.mips,
         .arrayLayers = image.layers,
         .dimension =
             image.layers == 6 ? TextureDimension::TextureCube : TextureDimension::Texture2D,
         .usage = kImageUsage,
         .format = image.format,
         .initialState = image.state,
         .discardContentsBeforeFirstWrite = image.state == ResourceState::Undefined,
         .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
         .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
         .outputKind = fg::FrameOutputKind::Offscreen,
         .outputPolicy = fg::FrameOutputPolicy::SameFrame,
         .initialShaderReadStages = ShaderStageMask::Compute,
         .finalShaderReadStages = ShaderStageMask::Compute});
    return image.imported;
}
auto LightingBakeGpuProcessor::Impl::FindImage(TextureHandle texture, std::uint32_t width,
                                               std::uint32_t height, Format format,
                                               bool initialized) -> std::size_t {
    const auto it = std::ranges::find(images_, texture, &Image::texture);
    if (it != images_.end())
        return static_cast<std::size_t>(it - images_.begin());
    images_.push_back({.texture = texture,
                       .width = width,
                       .height = height,
                       .layers = 1,
                       .mips = 1,
                       .format = format,
                       .state = initialized ? ResourceState::ShaderRead
                                            : (gpu_.GetDevice().GetBackend() == Backend::D3D12
                                                   ? ResourceState::Common
                                                   : ResourceState::Undefined)});
    return images_.size() - 1;
}
auto LightingBakeGpuProcessor::Impl::Storage(fg::Graph& graph) -> fg::ResourceHandle {
    if (storage_ == fg::kInvalidResourceHandle)
        storage_ = graph.GetBuilder().ImportBuffer(
            "Lighting bake work", work_,
            {.sizeBytes = table_.size() * 16,
             .usage = kWorkUsage,
             .initialState = bufferUsed_ ? ResourceState::CopySrc : ResourceState::Common,
             .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
             .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
    plannedBuffer_ = activeFrame_ = true;
    return storage_;
}
void LightingBakeGpuProcessor::Impl::EndImports(bool submitted) {
    if (submitted && plannedBuffer_)
        bufferUsed_ = true;
    for (auto& image : images_) {
        if (submitted && (image.imported != fg::kInvalidResourceHandle))
            image.state = image.plannedState;
        image.imported = fg::kInvalidResourceHandle;
    }
    storage_ = fg::kInvalidResourceHandle;
    plannedBuffer_ = activeFrame_ = false;
}

auto LightingBakeGpuProcessor::AppendFace(fg::Graph& graph, FrameResourceContext frame,
                                          std::size_t cube, std::uint32_t face,
                                          fg::ResourceHandle source) -> Result<void> {
    DUCT_PROFILE_SCOPE("Prepare capture copy", duct::profiler::Owner::Scene);
    auto& p = *impl_;
    if (p.cancelled_ || face >= 6)
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Lighting capture is cancelled or face is invalid",
                                 ErrorSubsystem::Rendering);
    p.plannedFrame_ = frame;
    DUCT_TRY_ASSIGN(const auto slot, p.CaptureSlot(cube));
    const auto index = slot * 6 + face;
    auto& batch = p.batches_[*p.recording_];
    batch.touched = true;
    const auto destination = p.ImportImage(graph, index);
    auto& b = graph.GetBuilder();
    DUCT_TRY(b.BeginPass(
        "lighting_bake_capture_face/" + std::to_string(cube) + "/" + std::to_string(face),
        fg::PassType::Copy,
        [source, destination, size = p.size_](fg::ExecuteContext& c) -> Result<void> {
            DUCT_TRY_ASSIGN(auto src, c.ResolveTexture(source, fg::FrameAccessIntent::Read));
            DUCT_TRY_ASSIGN(auto dst, c.ResolveTexture(destination, fg::FrameAccessIntent::Write));
            return c.commandList.CopyTextureRegion(
                {.kind = RenderingAttachmentTargetKind::Texture, .texture = src}, dst,
                {.width = size, .height = size});
        },
        {.hasSideEffects = true}));
    DUCT_TRY(b.Read(source, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                    fg::FrameQueueIntent::Graphics));
    DUCT_TRY(b.Write(destination, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                     fg::FrameQueueIntent::Graphics));
    // FrameGraph finalizes written Offscreen images to ShaderRead, even for a partial cube.
    // Retain that final state, not the copy pass's state, for the next face's frame.
    p.images_[index].plannedState = ResourceState::ShaderRead;
    return Result<void>::Ok();
}

auto LightingBakeGpuProcessor::AppendProcess(fg::Graph& graph, FrameResourceContext frame,
                                             GpuRetirementToken rollback,
                                             const LightingBakeGpuRequest& request)
    -> Result<void> {
    DUCT_PROFILE_SCOPE("Prepare bake processing", duct::profiler::Owner::Scene);
    auto& p = *impl_;
    if (p.cancelled_ || !rollback.IsValid() ||
        !p.gpu_.GetDevice().IsGpuProgressRetired(rollback.progress))
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Lighting processing requires an active owner and rollback proof",
                                 ErrorSubsystem::Rendering);
    p.plannedFrame_ = frame;
    DUCT_TRY_ASSIGN(const auto slot, p.CaptureSlot(request.cube));
    auto& batch = p.batches_[*p.recording_];
    batch.touched = true;
    batch.rollback = rollback;
    const bool first = std::ranges::none_of(
        batch.requests, [&](const auto& value) { return value.cube == request.cube; });
    const auto raw = p.outputOffset_ + slot * p.probeStride_;
    const auto prefix = "lighting_bake/" + std::to_string(++p.sequence_) + "/";
    const auto storage = p.Storage(graph);
    std::array<fg::ResourceHandle, 6> faces{};
    for (std::uint32_t f = 0; f < 6; ++f)
        faces[f] = p.ImportImage(graph, slot * 6 + f);
    const bool reflection = request.operation == LightingBakeGpuOperation::Reflection;
    const bool relocation = request.operation == LightingBakeGpuOperation::Relocation;
    const auto packBegin =
        request.operation == LightingBakeGpuOperation::SkyVisibility ? p.energyPackCount_ : 0U;
    const auto packed = p.packedOffset_ + slot * p.probeStride_;
    const auto reflectionPacked = p.reflectionPackedOffset_ + slot * p.probeStride_;
    const auto probeData = p.probeDataOffset_ + slot * p.probeStride_;
    const auto statistics = p.statisticsOffset_ + slot * DUCT_BAKE_STATISTICS_WORDS;
    struct Dispatch {
        Kernel kernel;
        std::uint32_t count, jobs, output;
        bool perThread = false;
    };
    const std::array dispatches{
        Dispatch{Kernel::Statistics, 1, 0, statistics},
        Dispatch{Kernel::Irradiance, DUCT_BAKE_ENERGY_COUNT, p.energyJobs_, raw},
        Dispatch{Kernel::Distance, DUCT_BAKE_DISTANCE_COUNT, p.distanceJobs_,
                 raw + DUCT_BAKE_DISTANCE_OFFSET},
        Dispatch{Kernel::Sky, DUCT_BAKE_SKY_COUNT, p.skyJobs_, raw + DUCT_BAKE_SKY_OFFSET, true},
        Dispatch{Kernel::Reflection, p.reflectionCount_, p.reflectionJobs_,
                 raw + DUCT_BAKE_RESULT_WORDS, true},
        Dispatch{Kernel::PackIrradiance,
                 request.includeGeometry ? p.packCount_ - packBegin : p.energyPackCount_,
                 p.packJobs_ + packBegin, packed + packBegin, true},
        Dispatch{Kernel::PackReflection, p.reflectionPackCount_, p.reflectionPackJobs_,
                 reflectionPacked, true},
        Dispatch{Kernel::PackProbe, 1, 0, probeData}};
    auto& b = graph.GetBuilder();
    for (const auto& dispatch : dispatches) {
        const auto kernel = dispatch.kernel;
        if (kernel == Kernel::Statistics && !first)
            continue;
        if (kernel != Kernel::Statistics &&
            (relocation ||
             (reflection ? kernel != Kernel::Reflection && kernel != Kernel::PackReflection
                         : kernel == Kernel::Reflection || kernel == Kernel::PackReflection)))
            continue;
        if (kernel == Kernel::Irradiance &&
            request.operation == LightingBakeGpuOperation::SkyVisibility)
            continue;
        if ((kernel == Kernel::Distance || kernel == Kernel::Sky || kernel == Kernel::PackProbe) &&
            !request.includeGeometry)
            continue;
        const KernelParameters parameters{
            .size = p.size_,
            .operation = kernel == Kernel::Statistics &&
                                 request.operation == LightingBakeGpuOperation::Irradiance &&
                                 !request.includeGeometry
                             ? Kernel::ValidateRadiance
                             : kernel,
            .outputOffset = dispatch.output,
            .count = dispatch.count,
            .directions =
                kernel == Kernel::PackIrradiance || kernel == Kernel::PackReflection ? raw : 0U,
            .jobs = dispatch.jobs,
            .coefficients = p.coefficients_,
            .sampleCount = request.samples,
            .maxDistance = request.maxDistance,
            .flipRows = 1,
            .statisticsOffset = statistics + 1,
            .validationComponents = relocation ? 1U : (reflection ? 2U : 0U),
            .probeOffset = request.offset,
            .probeFlags = (relocation ? DUCT_BAKE_PROBE_COLLECT_FARTHEST : 0U) |
                          (request.insideSolid ? DUCT_BAKE_PROBE_INSIDE_SOLID : 0U)};
        DUCT_TRY(b.BeginPass(
            prefix + std::to_string(request.probe) + "/" +
                std::to_string(static_cast<std::uint32_t>(kernel)),
            fg::PassType::Compute,
            [&p, parameters, slot, dispatch](fg::ExecuteContext& c) -> Result<void> {
                DUCT_TRY(c.commandList.SetComputePipeline(p.program_->pipeline));
                DUCT_TRY(c.commandList.SetComputeBindGroup(0, p.program_->layout, p.groups_[slot]));
                DUCT_TRY(c.commandList.PushConstants(p.program_->layout, ShaderStageMask::Compute,
                                                     0, std::as_bytes(std::span{&parameters, 1})));
                const auto groups =
                    dispatch.perThread
                        ? (dispatch.count + DUCT_BAKE_GROUP_SIZE - 1) / DUCT_BAKE_GROUP_SIZE
                        : dispatch.count;
                return c.commandList.Dispatch(std::min(groups, 65535U), (groups + 65534) / 65535,
                                              1);
            },
            {.hasSideEffects = true}));
        DUCT_TRY(b.Write(storage, ResourceState::ShaderWrite, fg::FrameAccessStage::ComputeShader,
                         fg::FrameQueueIntent::Graphics));
        for (auto f : faces)
            DUCT_TRY(b.Read(f, ResourceState::ShaderRead, fg::FrameAccessStage::ComputeShader,
                            fg::FrameQueueIntent::Graphics));
    }
    for (std::uint32_t f = 0; f < 6; ++f)
        p.images_[slot * 6 + f].plannedState = ResourceState::ShaderRead;
    if (!relocation && !reflection) {
        for (std::uint32_t i = 0; i < 3; ++i) {
            if ((i == 0 && request.operation == LightingBakeGpuOperation::SkyVisibility) ||
                (i != 0 && !request.includeGeometry))
                continue;
            const auto tile = request.irradiance[i];
            if (!tile.texture.IsValid())
                return Result<void>::Err(ErrorCode::InvalidData, "Lighting output atlas is missing",
                                         ErrorSubsystem::Rendering);
            const auto imageIndex =
                p.FindImage(tile.texture, tile.width, tile.height,
                            i == 1 ? Format::R16G16_SFloat : Format::R16G16B16A16_SFloat);
            const auto target = tile.image == fg::kInvalidResourceHandle
                                    ? p.ImportImage(graph, imageIndex)
                                    : tile.image;
            const auto offset =
                (i == 2 ? probeData : packed) * 16ULL + (i == 1 ? p.resultPitch_ * 8ULL : 0);
            DUCT_TRY(b.BeginPass(
                prefix + "write_tile/" + std::to_string(i), fg::PassType::Copy,
                [&p, tile, i, offset](fg::ExecuteContext& c) -> Result<void> {
                    const auto width = i == 2 ? 1U : (i == 0 ? 8U : 16U),
                               height = i == 2 ? 1U : (i == 0 ? 8U : 24U);
                    if (tile.mirror.IsValid()) {
                        const auto pixelBytes = i == 1 ? 4U : 8U;
                        for (std::uint32_t y = 0; y < height; ++y)
                            DUCT_TRY(c.commandList.CopyBufferRegion(
                                p.work_, offset + static_cast<std::uint64_t>(y) * p.resultPitch_,
                                tile.mirror,
                                tile.offset + static_cast<std::uint64_t>(y) * tile.rowPitch,
                                width * pixelBytes));
                    }
                    return c.commandList.CopyBufferToTexture(p.work_, offset, p.resultPitch_,
                                                             tile.texture,
                                                             {.destinationOffsetX = tile.x,
                                                              .destinationOffsetY = tile.y,
                                                              .width = width,
                                                              .height = height});
                },
                {.hasSideEffects = true}));
            DUCT_TRY(b.Read(storage, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                            fg::FrameQueueIntent::Graphics));
            DUCT_TRY(b.Write(target, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                             fg::FrameQueueIntent::Graphics));
            if (tile.mirror.IsValid())
                DUCT_TRY(b.Write(tile.storage, ResourceState::CopyDst,
                                 fg::FrameAccessStage::Transfer, fg::FrameQueueIntent::Graphics));
            p.images_[imageIndex].plannedState = ResourceState::ShaderRead;
        }
    }
    if (reflection) {
        if (request.reflection.size() != p.reflectionImages_.size())
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Reflection output requires six complete face/mip chains",
                                     ErrorSubsystem::Rendering);
        std::vector<fg::ResourceHandle> targets;
        for (std::size_t i = 0; i < request.reflection.size(); ++i) {
            const auto& image = p.reflectionImages_[i];
            const auto index = p.FindImage(request.reflection[i], image.extent, image.extent,
                                           Format::R16G16B16A16_SFloat, false);
            targets.push_back(p.ImportImage(graph, index));
            p.images_[index].plannedState = ResourceState::ShaderRead;
        }
        const std::vector<TextureHandle> textures(request.reflection.begin(),
                                                  request.reflection.end());
        DUCT_TRY(b.BeginPass(prefix + "write_reflection", fg::PassType::Copy,
                             [&p, textures, offset = reflectionPacked * 16ULL](
                                 fg::ExecuteContext& c) -> Result<void> {
                                 for (std::size_t i = 0; i < textures.size(); ++i) {
                                     const auto& image = p.reflectionImages_[i];
                                     DUCT_TRY(c.commandList.CopyBufferToTexture(
                                         p.work_, offset + image.offset, image.pitch, textures[i],
                                         {.width = image.extent, .height = image.extent}));
                                 }
                                 return Result<void>::Ok();
                             },
                             {.hasSideEffects = true}));
        DUCT_TRY(b.Read(storage, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                        fg::FrameQueueIntent::Graphics));
        for (auto target : targets)
            DUCT_TRY(b.Write(target, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                             fg::FrameQueueIntent::Graphics));
    }
    if (first)
        batch.requests.push_back(request);
    return Result<void>::Ok();
}

auto LightingBakeGpuProcessor::AppendReadback(fg::Graph& graph) -> Result<void> {
    DUCT_PROFILE_SCOPE("Prepare batch statistics", duct::profiler::Owner::Scene);
    auto& p = *impl_;
    if (!p.recording_)
        return Result<void>::Ok();
    auto& batch = p.batches_[*p.recording_];
    if (batch.requests.empty() || batch.copied)
        return Result<void>::Ok();
    const auto size = 32ULL * batch.requests.size();
    DUCT_TRY_ASSIGN(batch.ticket,
                    p.gpu_.EnqueueReadback({.size = size,
                                            .debugName = "lighting_bake_batch_statistics",
                                            .buffer = batch.statistics}));
    auto& b = graph.GetBuilder();
    const auto storage = p.Storage(graph);
    const auto target =
        b.ImportBuffer("Lighting batch statistics", batch.statistics,
                       {.sizeBytes = 32ULL * p.batchCount_,
                        .usage = BufferUsage::TransferDst,
                        .memoryUsage = MemoryUsage::GpuToCpu,
                        .initialState = ResourceState::CopyDst,
                        .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                        .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
    const auto batchIndex = *p.recording_;
    DUCT_TRY(
        b.BeginPass("lighting_bake/statistics/" + std::to_string(++p.sequence_), fg::PassType::Copy,
                    [&p, batchIndex](fg::ExecuteContext& c) -> Result<void> {
                        auto& batch = p.batches_[batchIndex];
                        return c.commandList.CopyBufferRegion(
                            p.work_, (p.statisticsOffset_ + batchIndex * p.batchCount_ * 2) * 16ULL,
                            batch.statistics, 0, batch.requests.size() * 32ULL);
                    },
                    {.hasSideEffects = true}));
    DUCT_TRY(b.Read(storage, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                    fg::FrameQueueIntent::Graphics));
    DUCT_TRY(b.Write(target, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                     fg::FrameQueueIntent::Graphics));
    batch.copied = true;
    return Result<void>::Ok();
}

auto LightingBakeGpuProcessor::Impl::Collect(Batch& batch) -> Result<void> {
    if (!batch.occupied ||
        (batch.submitted && !gpu_.GetDevice().IsGpuProgressRetired(batch.submitted->progress)))
        return Result<void>::Ok();
    if (batch.ticket.IsValid()) {
        std::vector<Word> words(batch.requests.size() * 2);
        auto read = gpu_.FinishReadback(batch.ticket,
                                        cancelled_ ? std::span<std::byte>{}
                                                   : std::as_writable_bytes(std::span{words}));
        if (batch.ticket.IsValid())
            return read;
        auto requests = std::move(batch.requests);
        batch.requests.clear();
        batch.occupied = batch.copied = false;
        batch.submitted.reset();
        DUCT_TRY(std::move(read));
        if (!cancelled_) {
            for (std::size_t i = 0; i < requests.size(); ++i) {
                const auto flags = words[i * 2 + 1];
                if (flags.z != 0)
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Lighting processing rejected source/output (flags=" +
                                                 std::to_string(flags.z) + ")",
                                             ErrorSubsystem::Rendering);
                const auto statistics = std::bit_cast<math::float4>(words[i * 2]);
                const auto direction = [&](std::uint32_t index) {
                    if (index >= 6 * size_ * size_)
                        return math::float3{};
                    const auto v = std::bit_cast<math::float4>(table_[index]);
                    return math::float3{v.x, v.y, v.z};
                };
                completed_.push_back(
                    {.probe = requests[i].probe,
                     .visibility = {.backfaceFraction = statistics.x,
                                    .nearestFront = statistics.y,
                                    .nearestBack = statistics.z,
                                    .farthestFront = statistics.w,
                                    .frontDirection = direction(flags.x),
                                    .backDirection = direction(flags.y),
                                    .farthestFrontDirection = direction(flags.w)}});
            }
        }
    } else if (cancelled_ && !batch.touched) {
        batch.requests.clear();
        batch.occupied = false;
        batch.submitted.reset();
        recording_.reset();
    }
    return Result<void>::Ok();
}

auto LightingBakeGpuProcessor::Impl::CaptureSlot(std::size_t cube) -> Result<std::uint32_t> {
    if (!recording_) {
        for (std::uint32_t i = 0; i < batches_.size(); ++i) {
            auto& batch = batches_[i];
            if (batch.occupied && (!batch.submitted || !gpu_.GetDevice().IsGpuProgressRetired(
                                                           batch.submitted->progress)))
                continue;
            DUCT_TRY(Collect(batch));
            if (batch.occupied)
                continue;
            batch.occupied = true;
            batch.firstCube = cube - cube % batchCount_;
            recording_ = i;
            break;
        }
    }
    if (!recording_ || batches_[*recording_].firstCube != cube - cube % batchCount_)
        return Result<std::uint32_t>::Err(ErrorCode::InvalidState,
                                          "Lighting capture has no available batch slot",
                                          ErrorSubsystem::Rendering);
    return Result<std::uint32_t>::Ok(*recording_ * batchCount_ + cube % batchCount_);
}

auto LightingBakeGpuProcessor::FinishFrame(std::optional<GpuRetirementToken> submitted)
    -> Result<void> {
    auto& p = *impl_;
    for (auto& batch : p.batches_) {
        if (!batch.touched)
            continue;
        if (submitted) {
            batch.submitted = submitted;
            batch.frame = p.plannedFrame_;
            if (batch.ticket.IsValid()) {
                DUCT_TRY(p.gpu_.SubmitReadback(batch.ticket, *submitted));
                p.recording_.reset();
            } else if (!batch.requests.empty()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Lighting batch statistics were not recorded",
                                         ErrorSubsystem::Rendering);
            }
        } else {
            if (batch.ticket.IsValid()) {
                DUCT_TRY(p.gpu_.AbortReadback(batch.ticket));
                batch.ticket = {};
            }
            batch.requests.clear();
            batch.copied = false;
            // A preceding partial cube may still be in flight. Keep its completion proof.
            if (!batch.submitted ||
                p.gpu_.GetDevice().IsGpuProgressRetired(batch.submitted->progress)) {
                batch.occupied = false;
                p.recording_.reset();
            }
        }
        batch.touched = false;
    }
    if (submitted && p.activeFrame_) {
        p.lastUse_ = submitted;
        p.lastFrame_ = p.plannedFrame_;
    }
    p.EndImports(submitted.has_value());
    return Result<void>::Ok();
}

auto LightingBakeGpuProcessor::Poll() -> Result<std::vector<LightingBakeGpuStatistics>> {
    auto& p = *impl_;
    if (p.gpu_.GetDevice().IsDeviceLost())
        return Result<std::vector<LightingBakeGpuStatistics>>::Err(
            ErrorCode::DeviceLost, "Lighting processing device lost", ErrorSubsystem::Rendering);
    for (auto& batch : p.batches_)
        if (!batch.touched && batch.submitted)
            DUCT_TRY(p.Collect(batch));
    return Result<std::vector<LightingBakeGpuStatistics>>::Ok(std::exchange(p.completed_, {}));
}

bool LightingBakeGpuProcessor::ReadyForBatch() const noexcept {
    const auto& p = *impl_;
    if (p.cancelled_)
        return false;
    if (p.recording_)
        return p.batches_[*p.recording_].requests.empty();
    return std::ranges::any_of(p.batches_, [&](const auto& batch) {
        return !batch.occupied || (batch.submitted && p.gpu_.GetDevice().IsGpuProgressRetired(
                                                          batch.submitted->progress));
    });
}

bool LightingBakeGpuProcessor::IsComplete() const noexcept {
    return !impl_->activeFrame_ && !impl_->recording_ && impl_->completed_.empty() &&
           std::ranges::none_of(impl_->batches_, [](const auto& batch) { return batch.occupied; });
}

auto LightingBakeGpuProcessor::Restart() -> Result<void> {
    if (!IsComplete())
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Lighting stage must retire before restarting",
                                 ErrorSubsystem::Rendering);
    impl_->cancelled_ = false;
    impl_->images_.resize(impl_->batchCount_ * 6 * impl_->batches_.size());
    return Result<void>::Ok();
}

void LightingBakeGpuProcessor::Cancel() noexcept {
    impl_->cancelled_ = true;
}
void LightingBakeGpuProcessor::NotifyUntrackableSubmission() noexcept {
    impl_->untrackable_ = true;
    Cancel();
}

auto LightingBakeGpuProcessor::Shutdown(std::optional<GpuRetirementToken> unusedResources)
    -> Result<void> {
    auto& p = *impl_;
    auto& device = p.gpu_.GetDevice();
    p.cancelled_ = true;
    if (!p.work_.IsValid() && !p.sampler_.IsValid() && !p.program_)
        return Result<void>::Ok();
    if (device.IsDeviceLost()) {
        for (auto& batch : p.batches_)
            if (batch.ticket.IsValid()) {
                DUCT_TRY(p.gpu_.AbortReadback(batch.ticket));
                batch.ticket = {};
            }
    } else {
        if (p.untrackable_)
            device.WaitIdle();
        for (auto& batch : p.batches_)
            if (batch.submitted && !device.IsGpuProgressRetired(batch.submitted->progress))
                DUCT_TRY(device.WaitForFrameCompletion(batch.frame));
        if (p.lastUse_ && !device.IsGpuProgressRetired(p.lastUse_->progress))
            DUCT_TRY(device.WaitForFrameCompletion(p.lastFrame_));
        DUCT_TRY(FinishFrame(std::nullopt));
        for (auto& batch : p.batches_)
            DUCT_TRY(p.Collect(batch));
        auto proof = p.lastUse_;
        if (!proof)
            for (const auto& batch : p.batches_)
                if (batch.rollback.IsValid()) {
                    proof = batch.rollback;
                    break;
                }
        if (!proof)
            proof = unusedResources;
        if (!proof) {
            DUCT_TRY_ASSIGN(proof, device.IssueCompletedRetirementToken(
                                       GpuQueueClass::Graphics, "lighting_bake_unused_shutdown"));
        }
        const auto token = *proof;
        for (auto& image : p.images_)
            if (image.owned && image.texture.IsValid()) {
                DUCT_TRY(p.gpu_.RetireTexture(image.texture, token));
                image.texture.Reset();
            }
        for (auto& group : p.groups_)
            if (group.IsValid()) {
                DUCT_TRY(p.gpu_.RetireBindGroup(group, token));
                group.Reset();
            }
        for (auto& batch : p.batches_)
            if (batch.statistics.IsValid()) {
                DUCT_TRY(p.gpu_.RetireBuffer(batch.statistics, token));
                batch.statistics.Reset();
            }
        if (p.work_.IsValid()) {
            DUCT_TRY(p.gpu_.RetireBuffer(p.work_, token));
            p.work_.Reset();
        }
        if (p.sampler_.IsValid()) {
            DUCT_TRY(p.gpu_.ReleaseSampler(p.sampler_, token));
            p.sampler_.Reset();
        }
    }
    p.program_.reset();
    return Result<void>::Ok();
}
} // namespace duct::render_runtime
