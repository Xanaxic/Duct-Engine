#include "engine/camera/camera_system.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/pipelines/forward/environment/ocean_draw_constants.h"
#include "engine/rendering/pipelines/forward/environment/ocean_pass.h"
#include "engine/rendering/pipelines/forward/environment/ocean_view_boundary.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/scene/components/ocean.h"
#include "forward_surface_fixture.h"
#include "tests/shared/rendering/gpu_failure_evidence.h"
#include <fstream>
#include <numbers>

namespace duct::tests::rendering::forward_fixture {
namespace {
void SaveBoundaryReadback(std::string_view name, std::span<const unsigned char> pixels) {
    // Optional paired-backend evidence. Ordinary test runs require no shared directory.
    const auto dir =
        duct::tests::rendering::detail::ReadEnvironmentVariable("DUCT_OCEAN_BOUNDARY_READBACK");
    ASSERT_TRUE(dir.IsOk()) << FormatError(dir.GetError());
    if (!dir.Unwrap())
        return;
    std::ofstream out(std::filesystem::path(*dir.Unwrap()) / std::string(name), std::ios::binary);
    out.write(reinterpret_cast<const char*>(pixels.data()),
              static_cast<std::streamsize>(pixels.size()));
    ASSERT_TRUE(out.good());
}
} // namespace
class ForwardOceanBoundary : public ForwardGtao {
  protected:
    auto OceanScene() -> Result<void> {
        DUCT_TRY(Prepare(255, false, {}, 0, true));
        DUCT_TRY(SetupReadback());
        // The fixture supplies a resident neutral foam tile; geometry samples the real FFT.
        DUCT_TRY_ASSIGN([[maybe_unused]] auto tile,
                        scene_->resources.RegisterLoaded<resource::TextureResource>(
                            "/engine/textures/ocean/foam_detail.ducttex",
                            resource::TextureResource(1, 1, resource::TextureFormat::R8G8B8A8_UNorm,
                                                      std::vector<std::byte>(4), 1)));
        HideSeedMesh();
        return Result<void>::Ok();
    }
    auto Ocean() -> Result<void> {
        DUCT_TRY_ASSIGN(auto id, scene_->scene.CreateEntity());
        DUCT_TRY_ASSIGN(auto ocean, scene_->world.AddComponent<scene::OceanComponent>(id));
        scene::ApplyOceanPreset(ocean.get(), scene::OceanPreset::Storm);
        ocean.get().timeScale = 0;
        ocean.get().ssrStrength = 0;
        ocean.get().quality = scene::OceanQuality::Low;
        ocean.get().debugView = scene::OceanDebugView::MediumTopology;
        return Result<void>::Ok();
    }
    auto ViewAt(math::float3 eye, math::float3 target, render::Extent2D extent, std::string name) {
        auto view = View(Camera(true, extent, eye, target), extent);
        view.indirectLightingView = render::IndirectLightingView::Normal;
        view.outputId = {std::move(name)};
        return view;
    }
};

TEST_F(ForwardOceanBoundary, DryMixedWetPerViewSurviveAbortAndOddResize) {
    const auto setup = OceanScene();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    const auto air = ViewAt({0, 120, 4}, {0, 0, 0}, {129, 97}, "air");
    auto split = ViewAt({0, 0, 4}, {0, 0, 0}, {129, 97}, "split");
    auto inspect = [&](unsigned nearPasses, unsigned first) {
        return [=](const frame_graph::Builder& b) {
            unsigned n = 0, f = 0;
            for (const auto& pass : b.GetDeclarations()) {
                n += pass.name.starts_with("ocean_near_waterline/");
                f += pass.name.starts_with("ocean_first_interface/");
                EXPECT_NE(pass.name, "ocean_near_waterline/air");
                EXPECT_NE(pass.name, "ocean_first_interface/air");
            }
            EXPECT_EQ(n, nearPasses);
            EXPECT_EQ(f, first);
            if (!first)
                for (const auto& r : b.GetResourceDeclarations())
                    EXPECT_FALSE(r.name.starts_with("ocean_near_") ||
                                 r.name.starts_with("ocean_interface_"))
                        << r.name;
        };
    };
    auto capture = Read({air}, false, {}, 0, {}, {}, inspect(0, 0));
    ASSERT_TRUE(capture.IsOk()) << FormatError(capture.GetError());
    const auto added = Ocean();
    ASSERT_TRUE(added.IsOk()) << FormatError(added.GetError());
    capture = Read({air}, false, {}, 0, {}, {}, inspect(0, 0));
    ASSERT_TRUE(capture.IsOk()) << FormatError(capture.GetError());
    capture = Read({split, air}, true, "ocean_near_coverage", 0, {}, {}, inspect(1, 1));
    ASSERT_TRUE(capture.IsErr());
    ASSERT_EQ(capture.GetError().Code(), ErrorCode::OperationCancelled)
        << FormatError(capture.GetError());
    capture = Read({split, air}, false, "ocean_near_coverage", 0, {}, {}, inspect(1, 1));
    ASSERT_TRUE(capture.IsOk()) << FormatError(capture.GetError());
    auto checkTag = [&](const auto& image, unsigned expected, const char* name) {
        std::vector<unsigned char> tag;
        for (auto p : image.pixels)
            tag.push_back(static_cast<unsigned char>(Byte(p)));
        EXPECT_TRUE(std::ranges::all_of(tag, [=](auto t) { return t == expected; }));
        SaveBoundaryReadback(name, tag);
    };
    auto above = ViewAt({0, 4, 4}, {0, -2, 0}, {143, 81}, "split");
    capture = Read({above, air}, false, "ocean_interface_tag", 0, {}, {}, inspect(1, 1));
    ASSERT_TRUE(capture.IsOk()) << FormatError(capture.GetError());
    checkTag(capture.Unwrap(), 1, "front.r8");
    EXPECT_EQ(Byte(capture.Unwrap().pixels[40 * 143 + 71]), 1U) << "front must encode the byte 1";
    auto below = ViewAt({0, -120, 4}, {0, 0, 0}, {143, 81}, "split");
    // Far plane must contain the interface for this readback.
    auto& camera = std::get<render_runtime::ViewExternalCamera>(below.camera).view;
    camera.projectionMatrix =
        math::float4x4::TryPerspective(.8F, 143.F / 81.F, .1F, 500.F).Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    capture = Read({below, air}, false, "ocean_interface_tag", 0, {}, {}, inspect(0, 1));
    ASSERT_TRUE(capture.IsOk()) << FormatError(capture.GetError());
    checkTag(capture.Unwrap(), 2, "back.r8");
    EXPECT_EQ(Byte(capture.Unwrap().pixels[40 * 143 + 71]), 2U) << "back must encode the byte 2";
}
// The forced overturn is a ruled triangle mesh: both triangles of each grid cell are
// coplanar. An independent vertical ray therefore intersects its X/Y polyline exactly;
// no shader inverse, triangle bin or winning-root convention is reused by the oracle.
TEST_F(ForwardOceanBoundary, FoldedThreeMetreCrestAgainstSupersampledParity) {
    using namespace rhi;
    using namespace render_pipeline_forward;
    namespace fg = frame_graph;
    auto setup = Prepare(255);
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    auto& device = *setup_->context.device;
    auto& gpu = *setup_->context.gpuRuntime;
    constexpr unsigned w = 1437, h = 813, sz = 64;
    const auto pitch = (w + 255) / 256 * 256;
    const auto uniformBytes = AlignUniformBindingRange(device, sizeof(DrawConstants));
    const auto usage = TextureUsage::Sampled | TextureUsage::TransferDst;
    auto field = device.CreateTexture({.width = sz,
                                       .height = sz,
                                       .arrayLayers = 4,
                                       .format = Format::R32G32B32A32_SFloat,
                                       .usage = usage});
    auto up = device.CreateBuffer({.size = sz * sz * 16,
                                   .usage = BufferUsage::TransferSrc,
                                   .memoryUsage = MemoryUsage::CpuToGpu});
    auto uniforms = device.CreateBuffer({.size = uniformBytes,
                                         .usage = BufferUsage::Uniform,
                                         .memoryUsage = MemoryUsage::CpuToGpu});
    auto instances = device.CreateBuffer({.size = sizeof(OceanPatchInstance),
                                          .usage = BufferUsage::Storage | BufferUsage::TransferDst,
                                          .memoryUsage = MemoryUsage::GpuOnly});
    auto staging = device.CreateBuffer({.size = pitch * h,
                                        .usage = BufferUsage::TransferDst,
                                        .memoryUsage = MemoryUsage::GpuToCpu});
    auto sampler = device.CreateSampler({.minFilter = FilterMode::Linear,
                                         .magFilter = FilterMode::Linear,
                                         .mipFilter = FilterMode::Linear,
                                         .addressU = AddressMode::Repeat,
                                         .addressV = AddressMode::Repeat});
    ASSERT_TRUE(field.IsOk() && up.IsOk() && uniforms.IsOk() && instances.IsOk() &&
                staging.IsOk() && sampler.IsOk());
    OceanViewBoundary boundary;
    OceanBoundarySlot slot;
    std::vector<math::float4> texels(sz * sz);
    for (unsigned c = 0; c < 4; ++c) {
        if (c == 3)
            for (unsigned i = 0; i < sz * sz; ++i) {
                const double a = (i % sz + .5) * std::numbers::pi / 4;
                texels[i] = {float(-3 * std::sin(a)), float(2 * std::cos(a)), 0, 0};
            }
        ASSERT_TRUE(device.WriteBuffer(up.Unwrap(), 0, std::as_bytes(std::span(texels))).IsOk());
        const auto copy = device.CopyBufferToTexture(
            up.Unwrap(), field.Unwrap(),
            {.bufferRowLength = sz, .subresource = {.arrayLayer = c}, .width = sz, .height = sz});
        ASSERT_TRUE(copy.IsOk()) << FormatError(copy.GetError());
    }
    OceanPatchInstance patch{{-8, -8}, 16, 0, 0};
    ASSERT_TRUE(device.WriteBuffer(up.Unwrap(), 0, std::as_bytes(std::span{&patch, 1})).IsOk());
    std::array<math::float2, 17> section{};
    for (int i = 0; i <= 16; ++i) {
        const double q = i - 8;
        const double a = q * std::numbers::pi / 4, attenuation = std::cos(std::numbers::pi / 8);
        section[i] = {float(q - 3 * attenuation * std::sin(a)),
                      float(2 * attenuation * std::cos(a))};
    }
    const float peakToTrough = section[0].y - section[4].y;
    RecordProperty("peak_to_trough_m", std::to_string(peakToTrough));
    ASSERT_GT(peakToTrough, 3);
    ASSERT_LT(peakToTrough, 5);
    ASSERT_LT(section[9].x, section[8].x);
    auto wet = [&](double x, double y) {
        bool inside = false;
        for (int i = 0; i < 16; ++i) {
            const auto a = section[i], b = section[i + 1];
            if ((a.x <= x) != (b.x <= x) && y < a.y + (x - a.x) / (b.x - a.x) * (b.y - a.y))
                inside = !inside;
        }
        return inside;
    };
    for (unsigned pose = 0; pose < 4; ++pose) {
        SCOPED_TRACE(pose);
        float angle = (pose == 1 ? 85.F : pose == 2 ? -85.F : 0.F) * math::kPi / 180;
        math::float3 direction{0, std::sin(angle), -std::cos(angle)};
        const auto cut = (section[9] + section[10]) * .5F;
        math::float3 center{cut.x, cut.y, 0}, eye = center - direction * .1F;
        auto cam = Camera(pose != 3, {w, h}, eye, center,
                          pose == 0 ? math::float3{.6F, 1, 0} : math::float3{0, 1, 0});
        auto shift = math::float4x4::Identity();
        shift.m[3][0] = .6F / w;
        shift.m[3][1] = -.75F / h;
        const auto inv = (shift * cam.viewProjectionMatrix).TryInverse().Unwrap();
        DrawConstants constants{};
        constants.optics = {0, 1, 0, 0};
        constants.lighting.w = 64;
        constants.projection = {h, 1, 0, 0};
        constants.shading = {0, 0, 1, 1};
        constants.inverseVp = inv;
        constants.ssrExtent = {w, h, w, h};
        ASSERT_TRUE(
            device.WriteBuffer(uniforms.Unwrap(), 0, std::as_bytes(std::span{&constants, 1}))
                .IsOk());
        PreparedOceanView view{.nearPlane = ClassifyView(inv, eye, {2.F / w, 2.F / h}, 0, {2, 3}),
                               .bounds = {2, 3},
                               .patches = {patch},
                               .nearPatchCount = 1};
        OceanBoundaryDraw draw{.instances = instances.Unwrap(),
                               .uniform = uniforms.Unwrap(),
                               .instanceBytes = sizeof(patch),
                               .uniformBytes = uniformBytes,
                               .waves = sampler.Unwrap(),
                               .eye = eye,
                               .width = w,
                               .height = h};
        if (pose == 0) {
            fg::Builder failedGraph;
            auto zeroWidth = draw;
            zeroWidth.width = 0;
            OceanDrawBatch batch;
            auto failed = boundary.AppendNearWaterline(failedGraph, gpu, *scene_->shaderLibrary,
                                                       slot, batch, view, zeroWidth, "partial");
            ASSERT_TRUE(failed.IsErr());
            EXPECT_EQ(failed.GetError().Code(), ErrorCode::InvalidData);
            EXPECT_TRUE(slot.nearUniform.IsValid() && slot.triangles.IsValid() &&
                        slot.coverage.IsValid());
        }
        const auto uniformBefore = slot.nearUniform;
        const auto bindingsBefore = slot.coverage;
        auto frame = ForwardIndirectLighting::Capture(
            render::IndirectLightingView::Normal, [&](fg::Graph& graph) -> Result<void> {
                auto& b = graph.GetBuilder();
                OceanDrawBatch batch{};
                batch.patches = b.ImportBuffer(
                    "fold patches", instances.Unwrap(),
                    {.sizeBytes = sizeof(patch),
                     .usage = BufferUsage::Storage | BufferUsage::TransferDst,
                     .memoryUsage = MemoryUsage::GpuOnly,
                     .initialState = ResourceState::Common,
                     .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                     .finalState = ResourceState::Common});
                auto src = b.ImportBuffer(
                    "fold patch upload", up.Unwrap(),
                    {.sizeBytes = sz * sz * 16,
                     .usage = BufferUsage::TransferSrc,
                     .memoryUsage = MemoryUsage::CpuToGpu,
                     .initialState = ResourceState::CopySrc,
                     .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
                DUCT_TRY(b.BeginPass(
                    "Upload fold patch", fg::PassType::Copy,
                    [src, dst = batch.patches](auto& ctx) -> Result<void> {
                        DUCT_TRY_ASSIGN(auto from,
                                        ctx.ResolveBuffer(src, fg::FrameAccessIntent::Read));
                        DUCT_TRY_ASSIGN(auto to,
                                        ctx.ResolveBuffer(dst, fg::FrameAccessIntent::Write));
                        return ctx.commandList.CopyBufferRegion(from, 0, to, 0,
                                                                sizeof(OceanPatchInstance));
                    }));
                DUCT_TRY(b.Read(src, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                                fg::FrameQueueIntent::Graphics));
                DUCT_TRY(b.Write(batch.patches, ResourceState::CopyDst,
                                 fg::FrameAccessStage::Transfer, fg::FrameQueueIntent::Graphics));
                batch.displacement = b.ImportTexture(
                    "fold waves", field.Unwrap(),
                    {.width = sz,
                     .height = sz,
                     .arrayLayers = 4,
                     .usage = usage,
                     .format = Format::R32G32B32A32_SFloat,
                     .initialState = ResourceState::ShaderRead,
                     .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
                DUCT_TRY(boundary.AppendNearWaterline(b, gpu, *scene_->shaderLibrary, slot, batch,
                                                      view, draw, "fold"));
                auto image = batch.receivers.boundary.coverage;
                const auto dst = b.ImportBuffer(
                    "coverage readback", staging.Unwrap(),
                    {.sizeBytes = pitch * h,
                     .usage = BufferUsage::TransferDst,
                     .memoryUsage = MemoryUsage::GpuToCpu,
                     .initialState = ResourceState::CopyDst,
                     .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
                DUCT_TRY(b.BeginPass(
                    "read coverage", fg::PassType::Copy,
                    [=](auto& ctx) -> Result<void> {
                        DUCT_TRY_ASSIGN(auto src,
                                        ctx.ResolveTexture(image, fg::FrameAccessIntent::Read));
                        DUCT_TRY_ASSIGN(auto target,
                                        ctx.ResolveBuffer(dst, fg::FrameAccessIntent::Write));
                        return ctx.commandList.CopyTextureToBuffer(src, target, pitch);
                    },
                    {.hasSideEffects = true}));
                DUCT_TRY(b.Read(image, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                                fg::FrameQueueIntent::Graphics));
                return b.Write(dst, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                               fg::FrameQueueIntent::Graphics);
            });
        EXPECT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        if (frame.IsErr())
            break;
        EXPECT_EQ(slot.coverage, bindingsBefore);
        EXPECT_EQ(slot.nearUniform, uniformBefore);
        std::vector<unsigned char> actual(pitch * h);
        ASSERT_TRUE(
            device.ReadBuffer(staging.Unwrap(), 0, std::as_writable_bytes(std::span(actual)))
                .IsOk());
        SaveBoundaryReadback("coverage-" + std::to_string(pose) + ".r8", actual);
        auto unproject = [&](float x, float y) {
            auto p = inv * math::float4{2 * x / w - 1, 2 * y / h - 1, 0, 1};
            return math::float2{p.x / p.w, p.y / p.w};
        };
        auto p00 = unproject(0, 0), dx = (unproject(w, 0) - p00) * (1.F / w),
             dy = (unproject(0, h) - p00) * (1.F / h);
        unsigned rejected = 0, edgePixels = 0, wetCount = 0;
        for (unsigned y = 0; y < h; ++y)
            for (unsigned x = 0; x < w; ++x) {
                auto p = p00 + dx * (x + .5F) + dy * (y + .5F);
                auto sample = [&](float a, float b) {
                    return wet(p.x + a * dx.x + b * dy.x, p.y + a * dx.y + b * dy.y);
                };
                auto value = actual[y * pitch + x];
                wetCount += value >= 128;
                bool centre = sample(0, 0);
                if (value == 255 * unsigned(centre) && sample(-.5F, -.5F) == centre &&
                    sample(.5F, -.5F) == centre && sample(-.5F, .5F) == centre &&
                    sample(.5F, .5F) == centre)
                    continue;
                // An 8x8 independent reference only needs integration at contour candidates.
                unsigned votes = 0;
                for (unsigned j = 0; j < 8; ++j)
                    for (unsigned i = 0; i < 8; ++i)
                        votes += sample((i + .5F) / 8 - .5F, (j + .5F) / 8 - .5F);
                ++edgePixels;
                rejected += std::abs(double(value) / 255. - votes / 64.) > .27;
            }
        EXPECT_GT(edgePixels, 0U);
        EXPECT_GT(wetCount, 0U);
        EXPECT_LT(wetCount, w * h);
        EXPECT_EQ(rejected, 0U);
    }
    EXPECT_TRUE(slot.Retire(gpu, device.LastSubmittedRetirementToken()).IsOk());
    boundary.Destroy(device);
    gpu.CollectRetired();
    const auto remaining = gpu.CaptureLeakReport();
    for (const auto& list : {&remaining.poolAllocations, &remaining.descriptorAllocations})
        for (const auto& record : *list)
            EXPECT_FALSE(record.debugName.starts_with("ocean_boundary")) << record.debugName;
    device.DestroySampler(sampler.Unwrap());
    device.DestroyBuffer(staging.Unwrap());
    device.DestroyBuffer(uniforms.Unwrap());
    device.DestroyBuffer(instances.Unwrap());
    device.DestroyBuffer(up.Unwrap());
    device.DestroyTexture(field.Unwrap());
}
// Read back every vertex of every drawn instance, not the near-pass candidate bins.
// The CPU then intersects this mesh in double precision at 8x8 samples per pixel.
TEST_F(ForwardOceanBoundary, FrozenStormDrawStreamMatchesIndependentVerticalSections) {
    using namespace render_pipeline_forward;
    using namespace rhi;
    namespace fg = frame_graph;
    auto setup = OceanScene();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    ASSERT_TRUE(Ocean().IsOk());
    scene_renderer::RenderOceanData ocean{.hasOcean = true};
    scene_->world.ForEachEntityWith<scene::OceanComponent>(
        [&](auto, auto& o) { ocean.settings = o; });
    constexpr render::Extent2D extent{1437, 813};
    const auto& o = ocean.settings;
    const auto n = scene::OceanResolution(o.quality);
    const auto bounds = BoundOceanDisplacement(SpectrumParameters(o, n, 0), o.waveScale);
    auto& device = *setup_->context.device;
    ForwardComputeProgram capture;
    auto made = capture.Ensure(device, *scene_->shaderLibrary, "test.ocean_patch_vertices");
    ASSERT_TRUE(made.IsOk()) << FormatError(made.GetError());
    auto group = device.AllocateBindGroup(capture.bindings).Unwrap();
    auto sampler =
        device
            .CreateSampler(
                {.minFilter = FilterMode::Linear,
                 .magFilter = FilterMode::Linear,
                 .mipFilter = FilterMode::Linear,
                 .addressU = AddressMode::Repeat,
                 .addressV = AddressMode::Repeat,
                 .maxLod = 10,
                 .maxAnisotropy =
                     (std::min)(8.F, device.GetFeatureProfile().limits.maxSamplerAnisotropy)})
            .Unwrap();
    const auto uSize = AlignUniformBindingRange(device, sizeof(DrawConstants)),
               vSize = AlignUniformBindingRange(device, 48);
    auto ub = device
                  .CreateBuffer({.size = uSize,
                                 .usage = BufferUsage::Uniform,
                                 .memoryUsage = MemoryUsage::CpuToGpu})
                  .Unwrap();
    auto vb = device
                  .CreateBuffer({.size = vSize,
                                 .usage = BufferUsage::Uniform,
                                 .memoryUsage = MemoryUsage::CpuToGpu})
                  .Unwrap();
    for (bool high : {false, true}) {
        const math::float3 eye{.31F, high ? 120.F : 0.F, 5.F};
        auto camera = Camera(false, extent, eye, eye + math::float3{0, high ? -.9F : 0.F, -1});
        camera.projectionMatrix = math::float4x4::Ortho(-16, 16, -4, 4, 1.5F, 512.F);
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        auto v = View(camera, extent);
        v.indirectLightingView = render::IndirectLightingView::Normal;
        const auto inv = camera.viewProjectionMatrix.TryInverse().Unwrap();
        scene_renderer::RenderViewData renderedCamera{
            true, camera.viewMatrix, camera.projectionMatrix, camera.viewProjectionMatrix, eye};
        auto prepared = PrepareOceanView(ocean, renderedCamera, inv, {}, bounds);
        ASSERT_EQ(prepared.nearPlane.medium,
                  high ? OceanViewSubmersion::Dry : OceanViewSubmersion::Mixed);
        const auto rows = static_cast<unsigned>(prepared.patches.size());
        ASSERT_GT(rows, 0U);
        const auto pitch = (289U * 16 + 255) / 256 * 256;
        const auto bytes = static_cast<std::uint64_t>(pitch) * rows;
        auto staging = device
                           .CreateBuffer({.size = bytes,
                                          .usage = BufferUsage::TransferDst,
                                          .memoryUsage = MemoryUsage::GpuToCpu})
                           .Unwrap();
        DrawConstants draw{};
        draw.optics = {0, o.waveScale, 0, 0};
        draw.lighting.w = float(n);
        draw.projection = {float(extent.height), 1 / std::abs(camera.projectionMatrix.m[1][1]), 0,
                           0};
        draw.shading = {0, 0, o.fadeDistanceScale, o.lodAltitudeBlend};
        const std::array local{math::float4{eye.x, eye.y, eye.z, float(rows)}, math::float4{},
                               math::float4{}};
        ASSERT_TRUE(device.WriteBuffer(ub, 0, std::as_bytes(std::span{&draw, 1})).IsOk());
        ASSERT_TRUE(device.WriteBuffer(vb, 0, std::as_bytes(std::span(local))).IsOk());
        auto rendered = Read(
            {v}, false, high ? "SceneDepth" : "ocean_near_coverage", 0, {}, {}, {},
            [&](fg::Graph& graph) -> Result<void> {
                auto& b = graph.GetBuilder();
                const auto surface =
                    std::ranges::find(b.GetDeclarations(), "ocean_surface/" + v.outputId.value,
                                      &fg::Builder::PassDeclaration::name);
                if (surface == b.GetDeclarations().end())
                    return Result<void>::Err(ErrorCode::InvalidState, "Missing ocean draw",
                                             ErrorSubsystem::Rendering);
                fg::ResourceHandle patch = fg::kInvalidResourceHandle,
                                   disp = fg::kInvalidResourceHandle;
                std::uint64_t capacity = 0;
                for (auto use : surface->uses)
                    for (const auto& r : b.GetResourceDeclarations()) {
                        if (r.handle != use.resource)
                            continue;
                        if (r.name == "ocean_patch_instances") {
                            patch = r.handle;
                            capacity = r.bufferDesc.sizeBytes;
                        }
                        if (r.name == "ocean_fft_image" &&
                            use.stage == fg::FrameAccessStage::VertexAndFragmentShader)
                            disp = r.handle;
                    }
                if (!capacity || disp == fg::kInvalidResourceHandle)
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Missing drawn patches/displacement",
                                             ErrorSubsystem::Rendering);
                DUCT_TRY_ASSIGN(auto image, b.CreateTexture({.width = 289,
                                                             .height = rows,
                                                             .usage = TextureUsage::Storage |
                                                                      TextureUsage::TransferSrc,
                                                             .format = Format::R32G32B32A32_SFloat,
                                                             .debugName = "Drawn ocean vertices"}));
                DUCT_TRY(b.BeginPass(
                    "Capture drawn ocean vertices", fg::PassType::Compute,
                    [&, image, disp, patch, capacity](auto& ctx) -> Result<void> {
                        using enum fg::FrameAccessIntent;
                        DUCT_TRY_ASSIGN(auto field, ctx.ResolveTexture(disp, Read));
                        DUCT_TRY_ASSIGN(auto instances, ctx.ResolveBuffer(patch, Read));
                        DUCT_TRY_ASSIGN(auto out, ctx.ResolveTexture(image, Write));
                        const std::array writes{
                            BindGroupWrite{.bindGroup = group,
                                           .binding = 0,
                                           .type = BindingType::UniformBuffer,
                                           .buffer = {.buffer = ub, .range = uSize}},
                            BindGroupWrite{.bindGroup = group,
                                           .binding = 1,
                                           .type = BindingType::CombinedImageSampler,
                                           .image = {field, sampler}},
                            BindGroupWrite{.bindGroup = group,
                                           .binding = 2,
                                           .type = BindingType::UniformBuffer,
                                           .buffer = {.buffer = vb, .range = vSize}},
                            BindGroupWrite{.bindGroup = group,
                                           .binding = 3,
                                           .type = BindingType::ReadOnlyStorageBuffer,
                                           .buffer = {.buffer = instances,
                                                      .range = capacity,
                                                      .stride = sizeof(OceanPatchInstance)}},
                            BindGroupWrite{.bindGroup = group,
                                           .binding = 4,
                                           .type = BindingType::StorageTexture,
                                           .storageTexture = {.texture = out}}};
                        DUCT_TRY(device.UpdateBindGroup(writes));
                        DUCT_TRY(ctx.commandList.SetComputePipeline(capture.pipeline));
                        DUCT_TRY(ctx.commandList.SetComputeBindGroup(0, capture.layout, group));
                        return ctx.commandList.Dispatch(rows, 1, 1);
                    }));
                DUCT_TRY(b.Read(disp, ResourceState::ShaderRead,
                                fg::FrameAccessStage::ComputeShader,
                                fg::FrameQueueIntent::Graphics));
                DUCT_TRY(b.Read(patch, ResourceState::ShaderRead,
                                fg::FrameAccessStage::ComputeShader,
                                fg::FrameQueueIntent::Graphics));
                DUCT_TRY(b.Write(image, ResourceState::ShaderWrite,
                                 fg::FrameAccessStage::ComputeShader,
                                 fg::FrameQueueIntent::Graphics));
                auto dst = b.ImportBuffer(
                    "Draw stream readback", staging,
                    {.sizeBytes = bytes,
                     .usage = BufferUsage::TransferDst,
                     .memoryUsage = MemoryUsage::GpuToCpu,
                     .initialState = ResourceState::CopyDst,
                     .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
                DUCT_TRY(b.BeginPass(
                    "Copy draw stream", fg::PassType::Copy,
                    [=](auto& ctx) -> Result<void> {
                        DUCT_TRY_ASSIGN(auto from,
                                        ctx.ResolveTexture(image, fg::FrameAccessIntent::Read));
                        DUCT_TRY_ASSIGN(auto to,
                                        ctx.ResolveBuffer(dst, fg::FrameAccessIntent::Write));
                        return ctx.commandList.CopyTextureToBuffer(from, to, pitch);
                    },
                    {.hasSideEffects = true}));
                DUCT_TRY(b.Read(image, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                                fg::FrameQueueIntent::Graphics));
                return b.Write(dst, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                               fg::FrameQueueIntent::Graphics);
            });
        EXPECT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
        if (rendered.IsErr()) {
            device.DestroyBuffer(staging);
            break;
        }
        std::vector<math::float4> vertices(bytes / 16);
        ASSERT_TRUE(
            device.ReadBuffer(staging, 0, std::as_writable_bytes(std::span(vertices))).IsOk());
        device.DestroyBuffer(staging);
        auto point = [&](double x, double y) {
            auto p = inv * math::float4{float(2 * x / extent.width - 1),
                                        float(2 * y / extent.height - 1), 0, 1};
            return math::float3{p.x / p.w, p.y / p.w, p.z / p.w};
        };
        auto p0 = point(0, 0), p1 = point(extent.width, extent.height);
        struct Interval {
            double x0, y0, x1, y1;
        };
        std::vector<Interval> edges;
        auto slice = [&](math::float4 a, math::float4 b, math::float4 c) {
            std::array<math::float4, 3> t{a, b, c};
            std::array<math::float2, 2> hits{};
            unsigned count = 0;
            for (unsigned i = 0; i < 3; ++i) {
                auto l = t[i], r = t[(i + 1) % 3];
                if ((l.z <= p0.z) == (r.z <= p0.z))
                    continue;
                double f = (double(p0.z) - l.z) / (double(r.z) - l.z);
                hits[count++] = {float(std::lerp(double(l.x), double(r.x), f)),
                                 float(std::lerp(double(l.y), double(r.y), f))};
            }
            if (count != 2)
                return;
            if (hits[1].x < hits[0].x)
                std::swap(hits[0], hits[1]);
            if (hits[1].x >= p0.x && hits[0].x <= p1.x)
                edges.push_back({hits[0].x, hits[0].y, hits[1].x, hits[1].y});
        };
        float measuredWave = 0.F;
        float lo = 1e10F, hi = -1e10F;
        for (unsigned k = 0; k < rows; ++k) {
            const auto* base = vertices.data() + k * (pitch / 16);
            // Adjacent extrema along one continuous displaced mesh row, not a statistical Hs
            // or an arbitrary subtraction from the whole visible field's maximum and minimum.
            for (unsigned z = 0; !measuredWave && z < 17; ++z) {
                const auto* row = base + z * 17;
                std::optional<float> previous;
                for (unsigned x = 1; x < 16; ++x) {
                    if ((row[x].y > row[x - 1].y) == (row[x + 1].y > row[x].y))
                        continue;
                    if (previous) {
                        float wave = std::abs(row[x].y - *previous);
                        if (wave >= 3 && wave <= 5) {
                            measuredWave = wave;
                            break;
                        }
                    }
                    previous = row[x].y;
                }
            }
            for (unsigned i = 0; i < 289; ++i) {
                lo = (std::min)(lo, base[i].y);
                hi = (std::max)(hi, base[i].y);
            }
            for (unsigned z = 0; z < 16; ++z)
                for (unsigned x = 0; x < 16; ++x) {
                    auto* a = base + z * 17 + x;
                    slice(a[0], a[17], a[1]);
                    slice(a[1], a[17], a[18]);
                }
        }
        EXPECT_LE((std::max)(std::abs(hi), std::abs(lo)), bounds.certifiedHeightBound);
        if (high) {
            EXPECT_GT((std::min)(p0.y, p1.y), hi);
            continue;
        }
        EXPECT_GE(measuredWave, 3.F);
        EXPECT_LE(measuredWave, 5.F);
        RecordProperty("storm_adjacent_crest_trough_m", std::to_string(measuredWave));
        RecordProperty("storm_draw_height_range_m", std::to_string(hi - lo));
        EXPECT_FALSE(edges.empty());
        unsigned rejected = 0, wetPixels = 0, cutPixels = 0;
        for (unsigned x = 0; x < extent.width; ++x) {
            std::array<std::vector<double>, 8> levels;
            for (unsigned i = 0; i < 8; ++i) {
                double px = p0.x + (x + (i + .5) / 8) * (p1.x - p0.x) / extent.width;
                for (auto edge : edges)
                    if (px >= edge.x0 && px < edge.x1)
                        levels[i].push_back(
                            std::lerp(edge.y0, edge.y1, (px - edge.x0) / (edge.x1 - edge.x0)));
            }
            for (unsigned y = 0; y < extent.height; ++y) {
                // Count the 8 uniformly spaced Y subsamples above/below each crossing.
                unsigned votes = 0;
                for (auto& column : levels) {
                    std::array<bool, 8> wet{};
                    for (double height : column)
                        for (unsigned j = 0; j < 8; ++j)
                            wet[j] ^=
                                p0.y + (y + (j + .5) / 8) * (p1.y - p0.y) / extent.height < height;
                    votes += static_cast<unsigned>(std::ranges::count(wet, true));
                }
                const auto actual = Byte(rendered.Unwrap().pixels[y * extent.width + x]);
                rejected += std::abs(actual / 255. - votes / 64.) > .27;
                wetPixels += votes == 64;
                cutPixels += votes > 0 && votes < 64;
            }
        }
        EXPECT_GT(wetPixels, 0U);
        EXPECT_GT(cutPixels, 0U);
        EXPECT_EQ(rejected, 0U);
    }
    device.DestroyBuffer(ub);
    device.DestroyBuffer(vb);
    device.FreeBindGroup(group);
    device.DestroySampler(sampler);
    capture.Destroy(device);
}
} // namespace duct::tests::rendering::forward_fixture
