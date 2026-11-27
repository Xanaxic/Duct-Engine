#include "editor-app/app/product/editor_irradiance_bake_processor.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/core/math/packing.h"
#include "engine/rendering/render_assets/environment/irradiance_probe_relocation.h"
#include "engine/rendering/render_runtime/ray_bake_gpu_scene.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "shaders/src/common/irradiance_bake_parameters.inc"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <utility>

namespace duct::editor {
namespace {
namespace fg = frame_graph;
using namespace rhi;
using render_runtime::BakeUint4;
using render_runtime::IrradianceBakeParameters;
using render_runtime::RayBakeGpuScene;
constexpr auto kStorage =
    BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc;
constexpr std::uint32_t kSlots = 32, kGridWords = 4 * kSlots, kSlotWords = 3 * kSlots;
constexpr std::uint32_t kGeometry = DUCT_PROBE_MOMENT_COUNT,
                        kDirections = DUCT_PROBE_DIRECTION_COUNT;
constexpr std::uint32_t kStride = 16 * kGeometry + 4 * kDirections, kEnergyUnit = 128;
constexpr std::uint32_t kFault = kGridWords + kSlotWords, kUploadWords = kFault + kSlots;
constexpr std::uint32_t kHit = kUploadWords, kStats = kHit + kSlots * kStride;
constexpr std::uint32_t kReduced = kStats + 5 * kSlots,
                        kEnergy = kReduced + kSlots * (kGeometry + kDirections);
constexpr std::uint32_t kPath = kEnergy + 3 * kSlots * kDirections,
                        kPacked = kPath + kSlots * kEnergyUnit;
constexpr std::uint32_t kWork = kPacked + kSlots * DUCT_PROBE_PACK_WORDS;
constexpr std::uint32_t kReadback = kSlots * (DUCT_PROBE_PACK_WORDS + 1);
constexpr auto kWord = sizeof(BakeUint4);
static_assert((kWork + kUploadWords + kReadback) * kWord <= 32u * 1024u * 1024u);

auto Bits(float f) {
    return std::bit_cast<std::uint32_t>(f);
}
auto Float(std::uint32_t v) {
    return std::bit_cast<float>(v);
}
auto Point(const BakeUint4& v) -> math::float3 {
    return {Float(v[0]), Float(v[1]), Float(v[2])};
}
auto Words(math::float3 p, float w) -> BakeUint4 {
    return {Bits(p.x), Bits(p.y), Bits(p.z), Bits(w)};
}

enum class Step { Relocate, Revalidate, Geometry, Energy, Pack, Complete };
enum class Readback { None, Placement, Validity, Energy, Packed };
constexpr std::array kPlacementCounts{64u, 256u, 1024u};

struct ProbeProgress {
    Step step = Step::Relocate;
    std::uint32_t cursor = 0;
    std::uint32_t tier = 0;
};

struct ProbeDispatch {
    IrradianceBakeParameters parameters;
    std::uint32_t groups;
    std::uint32_t stage;
};

struct ProbeFrame {
    ProbeProgress next;
    Readback readback = Readback::None;
    std::vector<ProbeDispatch> passes;
    std::uint32_t rays = 0, paths = 0;
};
auto Failure(ErrorCode code, std::string detail) -> Result<void> {
    return Result<void>::Err(code, std::move(detail), ErrorSubsystem::Rendering);
}

void WriteTile(std::span<std::byte> atlas, std::span<const std::byte> tile, std::uint32_t index,
               std::uint32_t columns, std::size_t rowBytes, std::size_t rows) {
    const auto x = index % columns, y = index / columns;
    for (std::size_t row = 0; row < rows; ++row)
        std::memcpy(atlas.data() + ((y * rows + row) * columns + x) * rowBytes,
                    tile.data() + row * rowBytes, rowBytes);
}
} // namespace

struct IrradianceBakeProcessor::Impl {
    explicit Impl(RayBakeGpuScene& ray)
        : scene(ray), gpu(ray.GetRuntime()), device(gpu.GetDevice()) {}
    RayBakeGpuScene& scene;
    gpu_runtime::Runtime& gpu;
    Device& device;
    Contains contains;
    std::vector<resource::IrradianceVolumeResourceDesc> volumes;
    struct Probe {
        std::uint32_t grid, sky;
    };
    std::vector<Probe> probes;
    std::array<BakeUint4, kUploadWords> upload{};
    std::uint32_t completed = 0, slots = 0, inactive = 0, invalid = 0, placement = 0;
    std::array<std::uint32_t, kPlacementCounts.size()> moved{};
    std::array<bool, kSlots> nominalInside{};
    std::array<std::uint32_t, kPlacementCounts.size()> placementCounts{}, revalidationCounts{};
    ProbeProgress progress;
    ProbeFrame recordedFrame;
    bool preview = false, uploadDirty = true, cancelled = false, untrackable = false;
    bool recorded = false, pending = false;
    std::uint32_t geometryBudget = 4096, energyBudget = 1024;
    BufferHandle work{}, staging{}, readback{};
    BindGroupLayoutHandle bindings{};
    BindGroupHandle group{};
    ShaderHandle shader{};
    PipelineHandle layout{}, pipeline{};
    TimestampQueryPoolHandle timer{};
    gpu_runtime::ReadbackTicket ticket{};
    FrameResourceContext frame{};
    std::optional<GpuRetirementToken> token;
    ResourceState workState = ResourceState::Common;
    std::uint32_t outputWords = 0, dispatches = 0, copies = 0;
    std::array<double, 3> gpuNs{};
    double readbackMs = 0, queryMs = 0;
    std::chrono::steady_clock::time_point submittedAt{};

    auto Initialize(const shader::Package& package) -> Result<void> {
        const auto& limits = device.GetFeatureProfile().limits;
        if (kWork * kWord > limits.maxStorageBufferRange)
            return Failure(ErrorCode::InvalidData,
                           "Irradiance workspace exceeds storage buffer limit");
        DUCT_TRY(shader::ValidatePackageForBackend(package, device.GetBackend()));
        DUCT_TRY_ASSIGN(shader, device.CreateShaderModule({.format = package.bytecode.format,
                                                           .stage = ShaderStage::Compute,
                                                           .bytecode = package.bytecode.bytes,
                                                           .entryPoint = "main",
                                                           .debugName = "irradiance_bake"}));
        DUCT_TRY_ASSIGN(bindings, device.CreateBindGroupLayout({.bindings = scene.TraceLayout()}));
        constexpr PushConstantRange push{.stages = ShaderStageMask::Compute,
                                         .size = DUCT_PROBE_PUSH_BYTES};
        DUCT_TRY_ASSIGN(layout,
                        device.CreatePipelineLayout({.bindGroupLayouts = std::span{&bindings, 1},
                                                     .pushConstantRanges = std::span{&push, 1}}));
        DUCT_TRY_ASSIGN(pipeline, device.CreateComputePipeline({.computeShader = shader,
                                                                .pipelineLayout = layout,
                                                                .debugName = "irradiance_bake"}));
        DUCT_TRY_ASSIGN(
            work, gpu.CreateBuffer(
                      {.size = kWork * kWord, .usage = kStorage, .debugName = "irradiance_work"}));
        DUCT_TRY_ASSIGN(staging, gpu.CreateBuffer({.size = kUploadWords * kWord,
                                                   .usage = BufferUsage::TransferSrc,
                                                   .memoryUsage = MemoryUsage::CpuToGpu,
                                                   .debugName = "irradiance_upload"}));
        DUCT_TRY_ASSIGN(readback, gpu.CreateBuffer({.size = kReadback * kWord,
                                                    .usage = BufferUsage::TransferDst,
                                                    .memoryUsage = MemoryUsage::GpuToCpu,
                                                    .debugName = "irradiance_readback"}));
        DUCT_TRY_ASSIGN(group,
                        gpu.AllocateBindGroup({.layout = bindings,
                                               .kind = gpu_runtime::DescriptorKind::StorageBuffer,
                                               .debugName = "irradiance_bake"}));
        DUCT_TRY(scene.BindTrace(group, work, kWork * kWord));
        if (limits.timestampQueries) {
            DUCT_TRY_ASSIGN(timer, device.CreateTimestampQueryPool(
                                       {.count = 6, .debugName = "irradiance_bake"}));
        }
        return Result<void>::Ok();
    }

    void Batch() {
        inactive = invalid = 0;
        moved = {};
        progress = {};
        slots = std::min(kSlots, static_cast<std::uint32_t>(probes.size()) - completed);
        if (slots == 0) {
            progress.step = Step::Complete;
            return;
        }
        placement = SlotMask();
        for (std::uint32_t i = 0; i < slots; ++i) {
            const auto p = probes[completed + i];
            const auto interior = volumes[p.grid].grid.IrradianceIndex(p.sky);
            if (!interior)
                inactive |= 1u << i;
            upload[kGridWords + 3 * i] = {p.grid, p.sky, interior.value_or(UINT32_MAX), 0};
            upload[kGridWords + 3 * i + 1] = {};
            upload[kGridWords + 3 * i + 2] = {};
            upload[kFault + i] = {UINT32_MAX, 0, 0, 0};
        }
        uploadDirty = true;
    }

    auto SlotMask() const -> std::uint32_t { return UINT32_MAX >> (kSlots - slots); }
    auto GeometryCount() const -> std::uint32_t {
        return (preview ? 4u : 16u) * kGeometry + 4 * kDirections;
    }
    auto InitialEnergySamples() const -> std::uint32_t { return preview ? kEnergyUnit : 1024u; }
    auto EnergyCheckpoint(std::uint32_t cursor) const -> std::uint32_t {
        const auto first = InitialEnergySamples();
        return cursor < first ? first : cursor / kEnergyUnit * kEnergyUnit + kEnergyUnit;
    }

    auto PlanFrame() const -> ProbeFrame {
        ProbeFrame plan{.next = progress, .passes = {}};
        auto& [step, cursor, tier] = plan.next;
        // Charge the same frame quota for all stages. The measured per-kind ceilings never
        // exceed the hard limits, so the sum of the two hard-limit fractions is also <= 1.
        auto quota = std::uint64_t{geometryBudget} * energyBudget;
        const auto add = [&](std::uint32_t op, std::uint32_t stage, std::uint32_t mask,
                             std::uint32_t first, std::uint32_t count, std::uint32_t groups) {
            plan.passes.push_back({{.op = op,
                                    .tier = preview ? 0u : 1u,
                                    .activeSlots = slots,
                                    .sampleFirst = first,
                                    .sampleCount = count,
                                    .flags = SlotMask() & ~mask,
                                    .gridBase = 0,
                                    .slotBase = kGridWords,
                                    .hitBase = kHit,
                                    .statsBase = kStats,
                                    .geometryBase = kReduced,
                                    .energyBase = kEnergy,
                                    .pathBase = kPath,
                                    .packedBase = kPacked,
                                    .faultBase = kFault,
                                    .sampleStride = kStride},
                                   groups,
                                   stage});
        };
        const auto trace = [&](std::uint32_t op, std::uint32_t stage, std::uint32_t mask,
                               std::uint32_t end, bool energy) {
            const auto active = static_cast<std::uint32_t>(std::popcount(mask));
            const auto unit = energy ? 32u : 1u;
            const auto cost = energy ? geometryBudget : energyBudget;
            const auto limit = energy ? kEnergyUnit : 256u;
            const auto count =
                std::min({end - cursor, limit, static_cast<std::uint32_t>(quota / cost / active)});
            const auto aligned = count / unit * unit;
            if (aligned == 0)
                return false;
            add(op, stage, mask, cursor, aligned, (aligned + 63) / 64);
            if (energy)
                add(DUCT_PROBE_ENERGY_REDUCE, stage, mask, cursor, aligned, kDirections);
            (energy ? plan.paths : plan.rays) += aligned * active;
            quota -= std::uint64_t{aligned} * active * cost;
            cursor += aligned;
            return true;
        };
        for (;;) {
            switch (step) {
            case Step::Relocate: {
                const auto end = kPlacementCounts[tier];
                if (!trace(DUCT_PROBE_RELOCATE_TRACE, 0, placement, end, false))
                    return plan;
                if (cursor == end) {
                    add(DUCT_PROBE_RELOCATE_REDUCE, 0, placement, 0, end, 1);
                    plan.readback = Readback::Placement;
                    return plan;
                }
                break;
            }
            case Step::Revalidate: {
                // Each selected tier retains its original prefix, and only moved probes
                // participate. Higher tiers share the shorter prefix without retracing it.
                std::uint32_t mask = 0;
                for (auto i = tier; i < moved.size(); ++i)
                    mask |= moved[i];
                if (mask != 0) {
                    const auto end = kPlacementCounts[tier];
                    if (!trace(DUCT_PROBE_RELOCATE_TRACE, 0, mask, end, false))
                        return plan;
                    if (cursor != end)
                        break;
                    if (moved[tier] != 0)
                        add(DUCT_PROBE_REVALIDATE, 0, moved[tier], 0, end, 1);
                }
                if (++tier == moved.size() || mask == 0) {
                    step = Step::Geometry;
                    cursor = 0;
                    // Keep the stats copy in this frame, after the first geometry work.
                    // Geometry overwrites hit samples, not the relocation statistics.
                    if (((moved[0] | moved[1] | moved[2]) & ~inactive) != 0)
                        plan.readback = Readback::Validity;
                }
                break;
            }
            case Step::Geometry: {
                const auto mask = SlotMask() & ~invalid;
                const auto end = GeometryCount();
                if (mask != 0) {
                    if (!trace(DUCT_PROBE_GEOMETRY_TRACE, 1, mask, end, false))
                        return plan;
                    if (cursor != end)
                        break;
                    add(DUCT_PROBE_GEOMETRY_REDUCE, 1, mask, 0, 0, kGeometry + kDirections);
                }
                cursor = 0;
                step = inactive == SlotMask() ? Step::Pack : Step::Energy;
                // Wait only when the CPU needs to exclude newly invalid moved slots
                // before dividing the energy budget (or when pack needs the same readback).
                if (plan.readback == Readback::Validity)
                    return plan;
                break;
            }
            case Step::Energy: {
                const auto checkpoint = EnergyCheckpoint(cursor);
                if (!trace(DUCT_PROBE_ENERGY_TRACE, 2, SlotMask() & ~inactive, checkpoint, true))
                    return plan;
                if (cursor == checkpoint) {
                    if (cursor == (preview ? 512u : 4096u)) {
                        step = Step::Pack;
                        break;
                    }
                    add(DUCT_PROBE_ENERGY_STATUS, 2, SlotMask() & ~inactive, 0, 0, 1);
                    plan.readback = Readback::Energy;
                    return plan;
                }
                break;
            }
            case Step::Pack:
                add(DUCT_PROBE_PACK, 2, SlotMask(), 0, 0, (DUCT_PROBE_PACK_WORDS + 63) / 64);
                plan.readback = Readback::Packed;
                return plan;
            case Step::Complete:
                return plan;
            }
        }
    }

    auto CopyUpload(fg::Builder& b, fg::ResourceHandle dst) -> Result<void> {
        DUCT_TRY(device.WriteBuffer(staging, 0, std::as_bytes(std::span{upload})));
        const auto src =
            b.ImportBuffer("Probe input staging", staging,
                           {.sizeBytes = kUploadWords * kWord,
                            .usage = BufferUsage::TransferSrc,
                            .memoryUsage = MemoryUsage::CpuToGpu,
                            .initialState = ResourceState::CopySrc,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner});
        DUCT_TRY(b.BeginPass("Probe upload", fg::PassType::Copy,
                             [this](fg::ExecuteContext& c) {
                                 return c.commandList.CopyBufferRegion(staging, 0, work, 0,
                                                                       kUploadWords * kWord);
                             },
                             {.hasSideEffects = true}));
        DUCT_TRY(b.Read(src, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                        fg::FrameQueueIntent::Graphics));
        return b.Write(dst, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                       fg::FrameQueueIntent::Graphics);
    }

    auto Dispatch(fg::Builder& b, fg::ResourceHandle w,
                  const RayBakeGpuScene::TraceResources& trace, IrradianceBakeParameters p,
                  std::uint32_t groups, std::uint32_t stage, bool timeBegin, bool timeEnd)
        -> Result<void> {
        DUCT_TRY(b.BeginPass(
            "Probe bake/" + std::to_string(p.op) +
                (p.op == DUCT_PROBE_ENERGY_TRACE || p.op == DUCT_PROBE_ENERGY_REDUCE ||
                         p.op == DUCT_PROBE_RELOCATE_TRACE || p.op == DUCT_PROBE_GEOMETRY_TRACE ||
                         p.op == DUCT_PROBE_REVALIDATE
                     ? "/" + std::to_string(p.op == DUCT_PROBE_REVALIDATE ? p.sampleCount
                                                                          : p.sampleFirst)
                     : std::string{}),
            fg::PassType::Compute,
            [this, p, groups, stage, timeBegin, timeEnd](fg::ExecuteContext& c) -> Result<void> {
                auto& cmd = c.commandList;
                if (timeBegin && timer.IsValid()) {
                    DUCT_TRY(cmd.ResetTimestamps(timer, 2 * stage, 2));
                    DUCT_TRY(cmd.WriteTimestamp(timer, 2 * stage));
                }
                DUCT_TRY(cmd.SetComputePipeline(pipeline));
                DUCT_TRY(cmd.SetComputeBindGroup(0, layout, group));
                DUCT_TRY(cmd.PushConstants(layout, ShaderStageMask::Compute, 0,
                                           std::as_bytes(std::span{&p, 1})));
                DUCT_TRY(cmd.Dispatch(p.activeSlots, groups, 1));
                if (timeEnd && timer.IsValid()) {
                    DUCT_TRY(cmd.WriteTimestamp(timer, 2 * stage + 1));
                    DUCT_TRY(cmd.ResolveTimestamps(timer, 2 * stage, 2));
                }
                return Result<void>::Ok();
            },
            {.hasSideEffects = true}));
        DUCT_TRY(scene.ReadTrace(b, trace));
        return b.ReadWriteStorage(w);
    }

    auto CopyOutput(fg::Builder& b, fg::ResourceHandle src, std::uint32_t at, std::uint32_t words,
                    bool faults = false) -> Result<void> {
        outputWords = words;
        const auto size = (words + (faults ? slots : 0)) * kWord;
        DUCT_TRY_ASSIGN(
            ticket, gpu.EnqueueReadback(
                        {.size = size, .debugName = "irradiance_readback", .buffer = readback}));
        const auto dst =
            b.ImportBuffer("Probe readback staging", readback,
                           {.sizeBytes = kReadback * kWord,
                            .usage = BufferUsage::TransferDst,
                            .memoryUsage = MemoryUsage::GpuToCpu,
                            .initialState = ResourceState::CopyDst,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner});
        DUCT_TRY(
            b.BeginPass("Probe readback", fg::PassType::Copy,
                        [this, at, words, faults](fg::ExecuteContext& c) -> Result<void> {
                            DUCT_TRY(c.commandList.CopyBufferRegion(work, at * kWord, readback, 0,
                                                                    words * kWord));
                            if (faults)
                                DUCT_TRY(c.commandList.CopyBufferRegion(
                                    work, kFault * kWord, readback, words * kWord, slots * kWord));
                            return Result<void>::Ok();
                        },
                        {.hasSideEffects = true}));
        DUCT_TRY(b.Read(src, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                        fg::FrameQueueIntent::Graphics));
        return b.Write(dst, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                       fg::FrameQueueIntent::Graphics);
    }

    void ApplyPlacement(std::span<const BakeUint4> data) {
        const auto began = std::chrono::steady_clock::now();
        const auto tier = progress.tier;
        std::uint32_t extend = 0;
        for (std::uint32_t i = 0; i < slots; ++i) {
            const auto bit = 1u << i;
            if ((placement & bit) == 0)
                continue;
            const auto id = probes[completed + i];
            const auto& grid = volumes[id.grid].grid;
            const auto position = grid.SkyPosition(id.sky);
            if (tier == 0)
                nominalInside[i] = contains(position);
            const bool inside = nominalInside[i];
            const auto d = data[5 * i];
            const render_assets::IrradianceProbeStatistics s{Float(d[0]),
                                                             Float(d[1]),
                                                             Float(d[2]),
                                                             Float(d[3]),
                                                             Point(data[5 * i + 2]),
                                                             Point(data[5 * i + 3]),
                                                             Point(data[5 * i + 4])};
            const auto spacing = grid.Spacing();
            const auto threshold = render_assets::kIrradianceBackfaceThreshold;
            const bool suspect = s.backfaceFraction >= threshold;
            const bool needsMore =
                tier == 0 ? inside || s.backfaceFraction >= .4375F ||
                                s.nearestFront < .25F * std::min({spacing.x, spacing.y, spacing.z})
                          : tier == 1 && (std::abs(s.backfaceFraction - threshold) <= .0625F ||
                                          inside != suspect);
            if (needsMore) {
                extend |= bit;
                continue;
            }
            ++placementCounts[tier];
            const auto displacement =
                render_assets::RelocateIrradianceProbe(s, spacing, {}, inside);
            const auto half = [](float x) {
                return math::HalfBitsToFloat(math::FloatToHalfBits(x));
            };
            const math::float3 offset{half(displacement.x), half(displacement.y),
                                      half(displacement.z)};
            const bool changed = offset.x != 0 || offset.y != 0 || offset.z != 0;
            if (changed) {
                moved[tier] |= bit;
                ++revalidationCounts[tier];
                upload[kGridWords + 3 * i + 1] = Words(offset, 0);
                upload[kGridWords + 3 * i + 2][3] = contains(position + offset) ? 1u : 0u;
            } else {
                // Same quantized origin and same deterministic prefix: no second trace.
                const bool valid = !inside && !suspect;
                upload[kGridWords + 3 * i + 1] = Words({}, valid ? 1.0F : 0.0F);
                if (!valid)
                    invalid |= bit;
            }
        }
        if (extend != 0) {
            placement = extend;
            ++progress.tier;
        } else {
            progress = {.step = (moved[0] | moved[1] | moved[2]) != 0 ? Step::Revalidate
                                                                      : Step::Geometry};
            inactive |= invalid;
            uploadDirty = true;
        }
        queryMs +=
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began)
                .count();
    }

    auto Store(std::span<const BakeUint4> data) -> Result<void> {
        for (std::uint32_t i = 0; i < slots; ++i) {
            const auto id = probes[completed + i];
            auto& v = volumes[id.grid];
            if (data[outputWords + i][0] != UINT32_MAX)
                return Failure(ErrorCode::InvalidData,
                               std::format("Irradiance grid {}, probe {} has non-finite or "
                                           "unrepresentable data (word {})",
                                           id.grid, id.sky, data[outputWords + i][0]));
            const auto tile =
                std::as_bytes(data.subspan(i * DUCT_PROBE_PACK_WORDS, DUCT_PROBE_PACK_WORDS));
            if (const auto interior = v.grid.IrradianceIndex(id.sky)) {
                const auto atlas = resource::MakeIrradianceAtlasLayout(
                    static_cast<std::uint32_t>(v.grid.ProbeCount()));
                WriteTile(v.irradiance, tile.first(512), *interior, atlas.columns, 64, 8);
            }
            const auto atlas = resource::MakeIrradianceGeometryLayout(v.grid);
            WriteTile(v.geometry, tile.subspan(512, 1536), id.sky, atlas.columns, 64, 24);
            std::memcpy(v.probeData.data() + id.sky * 8, tile.data() + 2048, 8);
        }
        completed += slots;
        Batch();
        return Result<void>::Ok();
    }

    auto Advance(std::span<const BakeUint4> data) -> Result<void> {
        progress = recordedFrame.next;
        switch (recordedFrame.readback) {
        case Readback::None:
            break;
        case Readback::Placement:
            ApplyPlacement(data);
            break;
        case Readback::Validity: {
            const auto revalidated = moved[0] | moved[1] | moved[2];
            for (std::uint32_t i = 0; i < slots; ++i)
                if ((revalidated & (1u << i)) != 0 &&
                    (upload[kGridWords + 3 * i + 2][3] != 0 ||
                     Float(data[5 * i][0]) >= render_assets::kIrradianceBackfaceThreshold))
                    invalid |= 1u << i;
            inactive |= invalid;
            if (progress.step == Step::Energy && inactive == SlotMask())
                progress.step = Step::Pack;
            break;
        }
        case Readback::Energy:
            for (std::uint32_t i = 0; i < slots; ++i)
                if ((inactive & (1u << i)) == 0 && !data[i][0] &&
                    !(data[i][1] && progress.cursor < InitialEnergySamples() + 2 * kEnergyUnit))
                    inactive |= 1u << i;
            if (inactive == SlotMask())
                progress.step = Step::Pack;
            break;
        case Readback::Packed:
            return Store(data);
        }
        return Result<void>::Ok();
    }
};

IrradianceBakeProcessor::IrradianceBakeProcessor(RayBakeGpuScene& scene)
    : impl_(std::make_unique<Impl>(scene)) {}
IrradianceBakeProcessor::~IrradianceBakeProcessor() {
    const auto result = Shutdown();
    if (result.IsErr())
        Fatal("IrradianceBakeProcessor", result.GetError());
}

auto IrradianceBakeProcessor::WorkBytes() -> std::uint64_t {
    return (kWork + kUploadWords + kReadback) * kWord;
}
auto IrradianceBakeProcessor::Create(RayBakeGpuScene& scene, const shader::Package& package,
                                     math::double3 origin,
                                     std::vector<resource::IrradianceVolumeResourceDesc> volumes,
                                     Contains contains, bool preview)
    -> Result<std::unique_ptr<IrradianceBakeProcessor>> {
    auto processor = std::unique_ptr<IrradianceBakeProcessor>(new IrradianceBakeProcessor(scene));
    auto& p = *processor->impl_;
    DUCT_ASSERT(volumes.size() <= kSlots && !volumes.empty(),
                "Irradiance set layout must be validated");
    p.volumes = std::move(volumes);
    p.contains = std::move(contains);
    p.preview = preview;
    for (std::uint32_t i = 0; i < p.volumes.size(); ++i) {
        const auto& v = p.volumes[i];
        const auto& g = v.grid;
        const auto id = v.volumeId;
        const auto low = g.bounds.min;
        p.upload[4 * i] =
            Words({static_cast<float>(low.x - origin.x), static_cast<float>(low.y - origin.y),
                   static_cast<float>(low.z - origin.z)},
                  v.maxDistance);
        p.upload[4 * i + 1] = Words(g.Spacing(), 0);
        p.upload[4 * i + 2] = {g.counts[0], g.counts[1], g.counts[2], 0};
        p.upload[4 * i + 3] = {
            static_cast<std::uint32_t>(id.lo), static_cast<std::uint32_t>(id.lo >> 32),
            static_cast<std::uint32_t>(id.hi), static_cast<std::uint32_t>(id.hi >> 32)};
        for (std::uint32_t j = 0; j < g.SkyProbeCount(); ++j)
            p.probes.push_back({i, j});
    }
    p.Batch();
    DUCT_TRY(p.Initialize(package));
    return Result<std::unique_ptr<IrradianceBakeProcessor>>::Ok(std::move(processor));
}

auto IrradianceBakeProcessor::Append(fg::Graph& graph, FrameResourceContext frame) -> Result<void> {
    auto& p = *impl_;
    if (p.cancelled || p.pending || p.recorded || p.progress.step == Step::Complete)
        return Result<void>::Ok();
    auto& b = graph.GetBuilder();
    DUCT_TRY_ASSIGN(const auto trace, p.scene.ImportTrace(b));
    const auto w =
        b.ImportBuffer("Probe bake work", p.work,
                       {.sizeBytes = kWork * kWord,
                        .usage = kStorage,
                        .initialState = p.workState,
                        .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner});
    p.recorded = true;
    p.frame = frame;
    if (p.uploadDirty)
        DUCT_TRY(p.CopyUpload(b, w));
    p.recordedFrame = p.PlanFrame();
    const auto& passes = p.recordedFrame.passes;
    DUCT_ASSERT(!passes.empty(), "Probe frame must make progress");
    for (std::size_t i = 0; i < passes.size(); ++i) {
        const auto& command = passes[i];
        const bool first = i == 0 || passes[i - 1].stage != command.stage;
        const bool last = i + 1 == passes.size() || passes[i + 1].stage != command.stage;
        DUCT_TRY(p.Dispatch(b, w, trace, command.parameters, command.groups, command.stage, first,
                            last));
    }
    switch (p.recordedFrame.readback) {
    case Readback::Placement:
    case Readback::Validity:
        return p.CopyOutput(b, w, kStats, 5 * p.slots);
    case Readback::Energy:
        return p.CopyOutput(b, w, kStats, p.slots);
    case Readback::Packed:
        return p.CopyOutput(b, w, kPacked, p.slots * DUCT_PROBE_PACK_WORDS, true);
    case Readback::None:
        return Result<void>::Ok();
    }
    return Result<void>::Ok();
}

auto IrradianceBakeProcessor::FinishFrame(std::optional<GpuRetirementToken> submitted)
    -> Result<void> {
    auto& p = *impl_;
    if (!std::exchange(p.recorded, false))
        return Result<void>::Ok();
    if (!submitted) {
        if (p.ticket.IsValid()) {
            DUCT_TRY(p.gpu.AbortReadback(p.ticket));
            p.ticket = {};
        }
        return Result<void>::Ok();
    }
    p.token = submitted;
    p.pending = true;
    p.scene.RecordSubmission(*submitted);
    p.uploadDirty = false;
    p.workState = p.ticket.IsValid() ? ResourceState::CopySrc : ResourceState::ShaderWrite;
    p.submittedAt = std::chrono::steady_clock::now();
    ++p.dispatches;
    if (p.ticket.IsValid()) {
        ++p.copies;
        DUCT_TRY(p.gpu.SubmitReadback(p.ticket, *submitted));
    }
    return Result<void>::Ok();
}

auto IrradianceBakeProcessor::Poll() -> Result<void> {
    auto& p = *impl_;
    if (p.device.IsDeviceLost())
        return Failure(ErrorCode::DeviceLost, "Irradiance bake device lost");
    if (!p.pending || !p.device.IsGpuProgressRetired(p.token->progress))
        return Result<void>::Ok();
    p.pending = false;
    std::vector<BakeUint4> data;
    if (p.ticket.IsValid()) {
        if (!p.cancelled)
            data.resize(p.outputWords +
                        (p.recordedFrame.readback == Readback::Packed ? p.slots : 0));
        DUCT_TRY(p.gpu.FinishReadback(p.ticket, std::as_writable_bytes(std::span{data})));
        p.readbackMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                                  p.submittedAt)
                            .count();
    }
    if (p.cancelled)
        return Result<void>::Ok();
    if (p.timer.IsValid()) {
        std::array<double, 3> elapsed{};
        std::array<bool, 3> measured{};
        for (const auto& pass : p.recordedFrame.passes) {
            const auto stage = pass.stage;
            if (std::exchange(measured[stage], true))
                continue;
            std::array<std::uint64_t, 2> ticks{};
            DUCT_TRY_ASSIGN(const auto ready,
                            p.device.ReadTimestamps(p.timer, 2 * stage, 2, ticks));
            if (ready) {
                const auto& limits = p.device.GetFeatureProfile().limits;
                elapsed[stage] = TimestampDeltaNs(ticks[0], ticks[1], limits.timestampValidBits,
                                                  limits.timestampPeriodNs);
                p.gpuNs[stage] += elapsed[stage];
            }
        }
        const auto adjust = [](std::uint32_t& budget, std::uint32_t samples, double ns,
                               double minimum, double maximum) {
            if (samples == 0 || ns <= 0)
                return;
            auto target = 8e6 * samples / ns;
            if (ns > 15e6)
                target = std::min(target, budget * .5);
            budget = static_cast<std::uint32_t>(std::clamp(target, minimum, maximum));
        };
        adjust(p.geometryBudget, p.recordedFrame.rays, elapsed[0] + elapsed[1], 4096, 65536);
        adjust(p.energyBudget, p.recordedFrame.paths, elapsed[2], 1024, 16384);
    }
    return p.Advance(data);
}

auto IrradianceBakeProcessor::IsComplete() const -> bool {
    return impl_->progress.step == Step::Complete ||
           (impl_->cancelled && !impl_->pending && !impl_->recorded);
}
auto IrradianceBakeProcessor::Total() const -> std::uint32_t {
    return static_cast<std::uint32_t>(impl_->probes.size());
}
auto IrradianceBakeProcessor::Completed() const -> std::uint32_t {
    return impl_->completed;
}
auto IrradianceBakeProcessor::TakeData() -> Result<std::vector<resource::IrradianceVolumeData>> {
    auto& p = *impl_;
    DUCT_ASSERT(p.progress.step == Step::Complete && !p.cancelled,
                "Only completed irradiance can be published");
    std::vector<resource::IrradianceVolumeData> data;
    for (auto& v : p.volumes) {
        DUCT_TRY(resource::ValidateIrradianceVolume(v));
        data.push_back(std::make_shared<const resource::IrradianceVolumeContent>(std::move(v)));
    }
    DUCT_LOG_INFO(log::Category{"LightingBake"},
                  "Irradiance GPU: probes=%u frames=%u readbacks=%u relocate_ms=%.3f "
                  "geometry_ms=%.3f energy_pack_ms=%.3f readback_wait_ms=%.3f shell_query_ms=%.3f "
                  "placement_64_256_1024=%u/%u/%u retraced_64_256_1024=%u/%u/%u",
                  Total(), p.dispatches, p.copies, p.gpuNs[0] / 1e6, p.gpuNs[1] / 1e6,
                  p.gpuNs[2] / 1e6, p.readbackMs, p.queryMs, p.placementCounts[0],
                  p.placementCounts[1], p.placementCounts[2], p.revalidationCounts[0],
                  p.revalidationCounts[1], p.revalidationCounts[2]);
    return Result<std::vector<resource::IrradianceVolumeData>>::Ok(std::move(data));
}

void IrradianceBakeProcessor::Cancel() noexcept {
    impl_->cancelled = true;
}
void IrradianceBakeProcessor::NotifyUntrackableSubmission() noexcept {
    impl_->untrackable = true;
    Cancel();
}
auto IrradianceBakeProcessor::Shutdown() -> Result<void> {
    auto& p = *impl_;
    Cancel();
    if (!p.device.IsDeviceLost()) {
        if (p.untrackable) {
            p.device.WaitIdle();
            p.untrackable = false;
        }
        if (p.pending && !p.device.IsGpuProgressRetired(p.token->progress))
            DUCT_TRY(p.device.WaitForFrameCompletion(p.frame));
        DUCT_TRY(FinishFrame(std::nullopt));
        DUCT_TRY(Poll());
        if (p.group.IsValid() || p.work.IsValid() || p.staging.IsValid() || p.readback.IsValid()) {
            auto token = p.token;
            if (!token) {
                DUCT_TRY_ASSIGN(token, p.device.IssueCompletedRetirementToken(
                                           GpuQueueClass::Graphics, "irradiance_unused"));
            }
            if (p.group.IsValid()) {
                DUCT_TRY(p.gpu.RetireBindGroup(p.group, *token));
                p.group.Reset();
            }
            for (auto* buffer : {&p.work, &p.staging, &p.readback}) {
                if (buffer->IsValid()) {
                    DUCT_TRY(p.gpu.RetireBuffer(*buffer, *token));
                    buffer->Reset();
                }
            }
        }
    } else if (p.ticket.IsValid()) {
        DUCT_TRY(p.gpu.AbortReadback(p.ticket));
        p.ticket = {};
    }
    if (p.timer.IsValid())
        p.device.DestroyTimestampQueryPool(std::exchange(p.timer, {}));
    if (p.pipeline.IsValid())
        p.device.DestroyComputePipeline(std::exchange(p.pipeline, {}));
    if (p.layout.IsValid())
        p.device.DestroyPipelineLayout(std::exchange(p.layout, {}));
    if (p.bindings.IsValid())
        p.device.DestroyBindGroupLayout(std::exchange(p.bindings, {}));
    if (p.shader.IsValid())
        p.device.DestroyShaderModule(std::exchange(p.shader, {}));
    return Result<void>::Ok();
}
} // namespace duct::editor
