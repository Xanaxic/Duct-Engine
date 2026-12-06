#include "engine/rendering/pipelines/forward/environment/ocean_draw_constants.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/postprocess/taa_pass.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "forward_ocean_fixture.h"
#include <cmath>

namespace duct::tests::rendering::forward_fixture {

class ForwardOceanMedium : public ForwardOceanScene {
  protected:
    auto DirectionSky(bool magenta = false) -> Result<void> {
        resource::EnvironmentResourceDesc d;
        d.envCubemapSize = d.irradianceSize = d.prefilterSize = 1;
        d.envCubemapMipLevels = d.prefilterMipLevels = 1;
        d.prefilterPixels.resize(48);
        d.irradiancePixels.resize(48);
        for (unsigned face = 0; face < 6; ++face)
            for (unsigned ch = 0; ch < 4; ++ch) {
                bool lit = ch == 3 ||
                           (magenta ? ch != 1
                                    : ch == 1 || (ch == 0 && face == 0) || (ch == 2 && face == 4));
                d.envCubemapPixels.push_back(std::byte{0});
                d.envCubemapPixels.push_back(lit ? std::byte{0x3c} : std::byte{0});
            }
        DUCT_TRY_ASSIGN(auto e, resource::CreateEnvironmentResource(std::move(d)));
        DUCT_TRY_ASSIGN([[maybe_unused]] auto h,
                        scene_->resources.RegisterLoaded("/water/sky.ductenv", std::move(e)));
        const AssetId id{0xe519, 1};
        DUCT_TRY(scene_->assets.RegisterAsset(
            id, "/water/sky.ductenv",
            resource::Traits<resource::EnvironmentResource>::GetTypeHash()));
        Environment().skyMode = scene::SkyMode::Hdri;
        Environment().environment.assetId = id;
        return Result<void>::Ok();
    }
    // Set the incident wave spectrum to zero after initialization. The next frame still runs
    // the production FFT, patch rasterizer, classification, optics and postprocess.
    auto FlatSpectrum() -> Result<void> {
        namespace fg = frame_graph;
        auto& d = setup_->context.gpuRuntime->GetDevice();
        render_pipeline_forward::ForwardComputeProgram clear;
        DUCT_TRY(clear.Ensure(d, *scene_->shaderLibrary, "test.flat_wave_spectrum"));
        DUCT_TRY_ASSIGN(auto group, d.AllocateBindGroup(clear.bindings));
        auto v = ViewAt({0, -120, 0}, {0, -121, -1}, {33, 33}, "spectrum");
        auto warm = Read(
            {v}, false, "OceanMediumColor", 0, {}, {}, {}, [&](fg::Graph& graph) -> Result<void> {
                auto& b = graph.GetBuilder();
                auto init = std::ranges::find_if(b.GetDeclarations(), [](const auto& p) {
                    return p.name.starts_with("ocean_spectrum_init");
                });
                if (init == b.GetDeclarations().end() || init->uses.size() != 1)
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Cannot seed initial ocean spectrum",
                                             ErrorSubsystem::Rendering);
                auto target = init->uses.front().resource;
                DUCT_TRY(b.BeginPass(
                    "Set flat water incident spectrum", fg::PassType::Compute,
                    [&, target](auto& ctx) -> Result<void> {
                        DUCT_TRY_ASSIGN(auto image,
                                        ctx.ResolveTexture(target, fg::FrameAccessIntent::Write));
                        DUCT_TRY(d.UpdateBindGroup(
                            std::array{rhi::BindGroupWrite{.bindGroup = group,
                                                           .binding = 0,
                                                           .type = rhi::BindingType::StorageTexture,
                                                           .storageTexture = {.texture = image}}}));
                        DUCT_TRY(ctx.commandList.SetComputePipeline(clear.pipeline));
                        DUCT_TRY(ctx.commandList.SetComputeBindGroup(0, clear.layout, group));
                        unsigned width = scene::OceanResolution(scene::OceanQuality::Low);
                        return ctx.commandList.Dispatch(width / 8, width / 8, 4);
                    },
                    {.hasSideEffects = true}));
                return b.Write(target, rhi::ResourceState::ShaderWrite,
                               fg::FrameAccessStage::ComputeShader, fg::FrameQueueIntent::Graphics);
            });
        d.FreeBindGroup(group);
        clear.Destroy(d);
        if (warm.IsErr())
            return Result<void>::Err(std::move(warm).TakeError());
        return Result<void>::Ok();
    }
};

TEST_F(ForwardOceanMedium, FlatInterfaceAnglesAndSegmentPhotometry) {
    using namespace rhi;
    using namespace render_pipeline_forward;
    namespace fg = frame_graph;
    auto ready = Prepare(255);
    ASSERT_TRUE(ready.IsOk()) << FormatError(ready.GetError());
    auto& gpu = *setup_->context.gpuRuntime;
    auto& device = gpu.GetDevice();
    ForwardComputeProgram p;
    auto created = p.Ensure(device, *scene_->shaderLibrary, "test.ocean_optics");
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto group = device.AllocateBindGroup(p.bindings).Unwrap();
    constexpr unsigned w = 901, h = 5, pitch = (w * 16 + 255) / 256 * 256;
    auto range = AlignUniformBindingRange(device, sizeof(DrawConstants));
    auto uniform = device
                       .CreateBuffer({.size = range,
                                      .usage = BufferUsage::Uniform,
                                      .memoryUsage = MemoryUsage::CpuToGpu})
                       .Unwrap();
    auto staging = device
                       .CreateBuffer({.size = pitch * h,
                                      .usage = BufferUsage::TransferDst,
                                      .memoryUsage = MemoryUsage::GpuToCpu})
                       .Unwrap();
    DrawConstants u{};
    u.absorption = {.12F, .04F, .02F, 1};
    u.water = {.08F, .06F, .03F, 1};
    ASSERT_TRUE(device.WriteBuffer(uniform, 0, std::as_bytes(std::span{&u, 1})).IsOk());
    auto tested = ForwardIndirectLighting::Capture(
        render::IndirectLightingView::Normal, [&](fg::Graph& graph) -> Result<void> {
            auto& b = graph.GetBuilder();
            DUCT_TRY_ASSIGN(auto id, b.CreateTexture({.width = w,
                                                      .height = h,
                                                      .usage = TextureUsage::Storage |
                                                               TextureUsage::TransferSrc,
                                                      .format = Format::R32G32B32A32_SFloat,
                                                      .debugName = "Ocean optic measurements"}));
            const auto dst =
                b.ImportBuffer("photometer", staging,
                               {.sizeBytes = pitch * h,
                                .usage = BufferUsage::TransferDst,
                                .memoryUsage = MemoryUsage::GpuToCpu,
                                .initialState = ResourceState::CopyDst,
                                .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                                .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
            DUCT_TRY(b.BeginPass(
                "Measure ocean optics", fg::PassType::Compute, [&, id](auto& ctx) -> Result<void> {
                    DUCT_TRY_ASSIGN(auto out, ctx.ResolveTexture(id, fg::FrameAccessIntent::Write));
                    DUCT_TRY(device.UpdateBindGroup(
                        std::array{BindGroupWrite{.bindGroup = group,
                                                  .binding = 0,
                                                  .type = BindingType::UniformBuffer,
                                                  .buffer = {.buffer = uniform, .range = range}},
                                   BindGroupWrite{.bindGroup = group,
                                                  .binding = 1,
                                                  .type = BindingType::StorageTexture,
                                                  .storageTexture = {.texture = out}}}));
                    DUCT_TRY(ctx.commandList.SetComputePipeline(p.pipeline));
                    DUCT_TRY(ctx.commandList.SetComputeBindGroup(0, p.layout, group));
                    return ctx.commandList.Dispatch((w + 7) / 8, 1, 1);
                }));
            DUCT_TRY(b.Write(id, ResourceState::ShaderWrite, fg::FrameAccessStage::ComputeShader,
                             fg::FrameQueueIntent::Graphics));
            DUCT_TRY(b.BeginPass(
                "Read photometer", fg::PassType::Copy,
                [=](auto& ctx) -> Result<void> {
                    DUCT_TRY_ASSIGN(auto from, ctx.ResolveTexture(id, fg::FrameAccessIntent::Read));
                    DUCT_TRY_ASSIGN(auto to, ctx.ResolveBuffer(dst, fg::FrameAccessIntent::Write));
                    return ctx.commandList.CopyTextureToBuffer(from, to, pitch);
                },
                {.hasSideEffects = true}));
            DUCT_TRY(b.Read(id, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                            fg::FrameQueueIntent::Graphics));
            return b.Write(dst, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                           fg::FrameQueueIntent::Graphics);
        });
    EXPECT_TRUE(tested.IsOk()) << FormatError(tested.GetError());
    if (tested.IsOk()) {
        std::vector<math::float4> data(pitch * h / 16);
        ASSERT_TRUE(device.ReadBuffer(staging, 0, std::as_writable_bytes(std::span(data))).IsOk());
        for (unsigned row : {0U, 1U}) {
            const auto* angles = data.data() + row * pitch / 16;
            unsigned first = 0;
            while (first < w && angles[first].x < 1)
                ++first;
            EXPECT_NEAR(first * .1 - .05, 48.6066, .1);
            EXPECT_NEAR(angles[0].x, .020373, .001);
            EXPECT_FLOAT_EQ(angles[500].y, 0);
            EXPECT_FLOAT_EQ(angles[500].z, 0);
            EXPECT_FLOAT_EQ(angles[500].w, 0);
        }
        const auto* tr = data.data() + 2 * pitch / 16;
        EXPECT_FLOAT_EQ(tr[0].x, 1);
        EXPECT_FLOAT_EQ(tr[0].w, 0);
        for (unsigned x : {1U, 100U, 400U, 900U}) {
            const float d = x * .1F;
            EXPECT_NEAR(tr[x].x / std::exp(-.2F * d), 1, .01);
            EXPECT_NEAR(tr[x].z / std::exp(-.05F * d), 1, .01);
            EXPECT_LT(tr[x].w, .0001F);
        }
        const auto* foam = data.data() + 4 * pitch / 16;
        EXPECT_FLOAT_EQ(foam[0].x, 1); // uncovered incident radiance
        EXPECT_LT(foam[1].x, 1.e-6F);  // opaque foam cannot emit into an unlit water volume
        EXPECT_NEAR(foam[2].x, .32F / math::kPi, .0001F);
        EXPECT_NEAR(foam[3].x, .7F * foam[2].x, .0001F);
        EXPECT_NEAR(foam[4].x, .40F / math::kPi, .0001F);
        const auto* crossing = data.data() + 3 * pitch / 16;
        for (unsigned x = 0; x <= 40; ++x)
            EXPECT_NEAR(crossing[x].x, 1., .003);
    }
    device.FreeBindGroup(group);
    device.DestroyBuffer(staging);
    device.DestroyBuffer(uniform);
    p.Destroy(device);
}

TEST_F(ForwardOceanMedium, WetMissDoesNotExposeSkyFogOrAirPasses) {
    auto ready = OceanScene();
    ASSERT_TRUE(ready.IsOk()) << FormatError(ready.GetError());
    ASSERT_TRUE(Ocean().IsOk());
    auto sky = DirectionSky(true);
    ASSERT_TRUE(sky.IsOk()) << FormatError(sky.GetError());

    auto& env = Environment();
    env.aoEnabled = false;
    env.bloomEnabled = false;
    scene_->world.ForEachEntityWith<scene::OceanComponent>([](auto, auto& o) {
        o.debugView = scene::OceanDebugView::Final;
        o.waterScatterColor = {0, 0, 0};
        o.causticsStrength = 0;
    });
    constexpr render::Extent2D extent{143, 81};
    auto v = ViewAt({0, -120, 0}, {1, -121, -1}, extent, "underwater");
    v.clearColor = {1, 0, 1, 1};
    for (bool fog : {false, true}) {
        env.fogEnabled = fog;
        env.fogDensity = .1F;
        const auto r =
            Read({v}, false, "OceanMediumColor", 0, {}, {}, [](const frame_graph::Builder& b) {
                bool hiz = false;
                for (const auto& p : b.GetDeclarations()) {
                    hiz |= p.name.starts_with("forward_hiz/");
                    EXPECT_FALSE(p.name.starts_with("atmosphere_composite/") ||
                                 p.name.starts_with("light_shaft_") ||
                                 p.name.starts_with("ocean_ssr_") ||
                                 p.name.starts_with("ocean_near_waterline/") ||
                                 p.name.starts_with("ocean_opaque_color/"))
                        << p.name;
                }
                EXPECT_TRUE(hiz);
            });
        ASSERT_TRUE(r.IsOk()) << FormatError(r.GetError());
        unsigned nonzero = 0;
        for (auto& pixel : r.Unwrap().pixels)
            nonzero += pixel.Color() != std::array<float, 3>{0, 0, 0};
        EXPECT_EQ(nonzero, 0U);
    }

    // The average-plane exit lies beyond the 8 km mesh. The same empty depth must
    // transmit the sky inside the window and reject it on a horizontal deep ray.
    scene_->world.ForEachEntityWith<scene::OceanComponent>(
        [](auto, auto& o) { o.absorption = {}; });
    env.fogEnabled = false;
    for (bool exit : {false, true}) {
        math::float3 eye{0, -20000, 0},
            ray = exit ? math::float3{.6F, .8F, 0} : math::float3{0, 0, -1};
        auto cam = Camera(true, extent, eye, eye + ray);
        cam.projectionMatrix =
            math::float4x4::TryPerspective(.1F, float(extent.width) / extent.height, 10, 80000)
                .Unwrap();
        cam.viewProjectionMatrix = cam.projectionMatrix * cam.viewMatrix;
        auto farView = View(cam, extent);
        farView.indirectLightingView = render::IndirectLightingView::Normal;
        auto r = Read({farView}, false, "OceanMediumColor");
        ASSERT_TRUE(r.IsOk()) << FormatError(r.GetError());
        auto c = r.Unwrap().pixels[40 * 143 + 71].Color();
        if (exit) {
            EXPECT_GT(c[0], .85F);
            EXPECT_GT(c[2], .85F);
            EXPECT_EQ(c[1], 0);
        } else
            EXPECT_EQ(c, (std::array<float, 3>{0, 0, 0}));
    }
}

TEST_F(ForwardOceanMedium, EmissiveOpaqueAndGlassUseOwnWorldSegments) {
    ASSERT_TRUE(OceanScene().IsOk());
    ASSERT_TRUE(Ocean().IsOk());
    auto& env = Environment();
    env.aoEnabled = false;
    env.bloomEnabled = false;
    scene::OceanComponent* sea = nullptr;
    scene_->world.ForEachEntityWith<scene::OceanComponent>([&](auto, auto& o) { sea = &o; });
    sea->debugView = scene::OceanDebugView::Final;
    sea->waterScatterColor = {};
    sea->foamEnabled = false;
    constexpr float depth = -120;
    auto panel = [&](AssetId id, const char* path, MaterialAlphaMode mode, float z) {
        auto mat = scene_->resources.RegisterLoaded(
            path, MaterialResource({0, 0, 0, mode == MaterialAlphaMode::Blend ? .5F : 1.F}, 0, 1, 1,
                                   {1, 1, 1}, {}, mode));
        EXPECT_TRUE(mat.IsOk());
        EXPECT_TRUE(scene_->assets
                        .RegisterAsset(id, path, resource::Traits<MaterialResource>::GetTypeHash())
                        .IsOk());
        const bool glass = mode == MaterialAlphaMode::Blend;
        auto e = Surface(glass ? AssetId{0xe513, 2} : AssetId{0xe513, 1},
                         glass ? "/water/glass.mesh" : "/water/wall.mesh",
                         MakeQuadMesh(-5, 5, -5, 5), {.position = {0, depth, z}});
        scene_->world.TryGetComponent<scene::MeshRenderer>(e)->materials = {{id}};
        return e;
    };
    panel({0xe512, 1}, "/water/wall.mat", MaterialAlphaMode::Opaque, -8);
    auto layer = panel({0xe512, 2}, "/water/glass.mat", MaterialAlphaMode::Blend, -2);
    auto* glass = scene_->world.TryGetComponent<scene::MeshRenderer>(layer);
    auto camera = ViewAt({0, depth, 0}, {0, depth, -1}, {65, 65}, "photometer");
    unsigned mode = 0;
    for (auto sigma : {0.F, .12F}) {
        sea->absorption = {sigma, sigma, sigma};
        for (bool fog : {false, true})
            for (bool visible : {false, true}) {
                SCOPED_TRACE(++mode);
                env.fogEnabled = fog;
                env.fogDensity = .5F;
                env.fogColor = {1, 0, 1};
                glass->visible = visible;
                sea->causticsStrength = fog ? 1.F : 0.F;
                const auto r = Read({camera}, false, "OceanMediumColor");
                ASSERT_TRUE(r.IsOk()) << FormatError(r.GetError());
                const float wall = std::exp(-sigma * 7.9F), pane = std::exp(-sigma * 1.9F);
                for (float channel : r.Unwrap().pixels[32 * 65 + 32].Color())
                    EXPECT_NEAR(channel, visible ? (pane + wall) * .5F : wall,
                                .009F * (visible ? (pane + wall) * .5F : wall));
            }
    }
}

TEST_F(ForwardOceanMedium, PerViewBoundaryHistoryCommitsOnlySubmittedFrames) {
    ASSERT_TRUE(OceanScene().IsOk());
    ASSERT_TRUE(Ocean().IsOk());
    scene_->world.ForEachEntityWith<scene::OceanComponent>(
        [](auto, auto& o) { o.debugView = scene::OceanDebugView::Final; });
    scene_->runtime->SetTemporalAntiAliasing({config::AntiAliasingMode::TAA, 0.F, 0.F});

    auto wet = ViewAt({0, -120, 0}, {0, -121, -1}, {65, 65}, "optics");
    auto dry = ViewAt({0, 120, 0}, {0, 119, -1}, {65, 65}, "air");
    auto inspect = [](const frame_graph::Builder& b) {
        unsigned classifications = 0;
        for (const auto& p : b.GetDeclarations())
            if (p.name.starts_with("ocean_medium_class/")) {
                EXPECT_EQ(p.name, "ocean_medium_class/optics");
                ++classifications;
            }
        EXPECT_EQ(classifications, 1U);
    };
    auto a = Read({wet, dry}, false, "OceanMediumHistory", 0, {}, {}, inspect);
    ASSERT_TRUE(a.IsOk()) << FormatError(a.GetError());
    EXPECT_EQ(Byte(a.Unwrap().pixels[32 * 65 + 32]),
              47U); // underwater, no interface, full coverage
    auto aborted = Read({wet, dry}, true, "OceanMediumHistory", 0, {}, {}, inspect);
    ASSERT_TRUE(aborted.IsErr());
    EXPECT_EQ(aborted.GetError().Code(), ErrorCode::OperationCancelled);
    auto b = Read({wet, dry}, false, "OceanMediumHistory", 0, {}, {}, inspect);
    ASSERT_TRUE(b.IsOk()) << FormatError(b.GetError());
    EXPECT_NE(b.Unwrap().sampledTexture, a.Unwrap().sampledTexture);
    EXPECT_EQ(Byte(b.Unwrap().pixels[32 * 65 + 32]), 47U);
    auto c = Read({wet, dry}, false, "OceanMediumHistory", 0, {}, {}, inspect);
    ASSERT_TRUE(c.IsOk()) << FormatError(c.GetError());
    EXPECT_EQ(c.Unwrap().sampledTexture, a.Unwrap().sampledTexture);
}

TEST_F(ForwardOceanMedium, RolledOffAxisWindowAndVerticalReceiver) {
    ASSERT_TRUE(OceanScene().IsOk());
    ASSERT_TRUE(Ocean().IsOk());
    auto sky = DirectionSky(false);
    ASSERT_TRUE(sky.IsOk()) << FormatError(sky.GetError());

    scene_->world.ForEachEntityWith<scene::OceanComponent>([](auto, auto& o) {
        o.debugView = scene::OceanDebugView::Final;
        o.capillaryStrength = 0;
        o.foamEnabled = false;
        o.causticsStrength = 0;
        o.waterScatterColor = {};
        o.absorption = {};
    });
    auto flat = FlatSpectrum();
    ASSERT_TRUE(flat.IsOk()) << FormatError(flat.GetError());

    auto& env = Environment();
    env.bloomEnabled = false;
    env.fogEnabled = false;
    env.aoEnabled = false;
    constexpr render::Extent2D extent{97, 65};
    const math::float3 eye{0, -4, 0};
    // A narrow, rolled field straddles the critical circle; the measurement is not at its optical
    // axis.
    auto measure = [&](float angle, bool roll) {
        float theta = angle * math::kPi / 180;
        const auto dir = math::float3{std::sin(theta), std::cos(theta), 0};
        auto cam = Camera(true, extent, eye, eye + dir,
                          roll ? math::float3{.5F, 0, 1} : math::float3{0, 0, 1});
        cam.projectionMatrix =
            math::float4x4::TryPerspective(.035F, float(extent.width) / extent.height, .1F, 200)
                .Unwrap();
        cam.viewProjectionMatrix = cam.projectionMatrix * cam.viewMatrix;
        auto v = View(cam, extent);
        v.indirectLightingView = render::IndirectLightingView::Normal;
        v.clearColor = {1, 1, 0, 1};
        const auto read = Read({v}, false, "WaterComposite");
        ASSERT_TRUE(read.IsOk()) << FormatError(read.GetError());
        const auto inv = cam.viewProjectionMatrix.TryInverse().Unwrap();
        double lastLit = 0, firstDark = 90;
        for (unsigned y = 2; y < extent.height - 2; ++y)
            for (unsigned x = 2; x < extent.width - 2; ++x) {
                const float u = 2 * (x + .5F) / extent.width - 1,
                            vv = 2 * (y + .5F) / extent.height - 1;
                auto p = inv * math::float4{u, vv, .5F, 1};
                auto r = math::float3{p.x / p.w, p.y / p.w, p.z / p.w} - eye;
                double a = std::acos(std::clamp(double(r.y) / std::sqrt(double(r.x) * r.x +
                                                                        double(r.y) * r.y +
                                                                        double(r.z) * r.z),
                                                -1., 1.)) *
                           180. / math::kPi;
                auto c = read.Unwrap().pixels[y * extent.width + x].Color();
                if (c[1] > .001)
                    lastLit = (std::max)(lastLit, a);
                else
                    firstDark = (std::min)(firstDark, a);
                if (a >= 50)
                    EXPECT_EQ(c[0] + c[1] + c[2], 0.F);
            }
        if (angle < 1)
            EXPECT_NEAR(1 - read.Unwrap().pixels[32 * 97 + 48].Color()[1], .020373, .001);
        if (angle > 48 && angle < 49) {
            EXPECT_NEAR(lastLit, 48.6066, .1);
            EXPECT_NEAR(firstDark, 48.6066, .1);
        }
    };
    measure(0, false);
    measure(48.6F, true);
    measure(51, true);
}

TEST_F(ForwardOceanMedium, SameReceiverCausticsAcrossBothEyePaths) {
    ASSERT_TRUE(OceanScene().IsOk());
    ASSERT_TRUE(Ocean().IsOk());
    scene::OceanComponent* sea = nullptr;
    scene_->world.ForEachEntityWith<scene::OceanComponent>([&](auto, auto& o) {
        sea = &o;
        o.capillaryStrength = 0;
        o.debugView = scene::OceanDebugView::Final;
        o.foamEnabled = false;
        o.ssrStrength = 0;
        o.absorption = {.06F, .06F, .06F};
        o.waterScatterColor = {};
    });
    auto flat = FlatSpectrum();
    ASSERT_TRUE(flat.IsOk()) << FormatError(flat.GetError());

    scene_->world.ForEachEntityWith<scene::DirectionalLight>([&](auto id, auto& light) {
        light.intensity = 3;
        light.castsShadow = false;
        EXPECT_TRUE(
            scene_->scene
                .SetTransform(
                    id, {.rotation = math::TryFromToRotation({0, 0, -1}, {.6F, .8F, 0}).Unwrap()})
                .IsOk());
    });
    Environment().fogEnabled = false;
    Environment().aoEnabled = false;
    Environment().bloomEnabled = false;
    Surface({0xe514, 1}, "/water/floor.mesh", MakeQuadMesh(-10, 10, -10, 10),
            {.position = {0, -4, 0},
             .rotation = math::TryFromToRotation({0, 0, 1}, {0, 1, 0}).Unwrap()});
    std::array<double, 2> correction{};
    double removedSun = 0;
    for (unsigned side = 0; side < 2; ++side) {
        float y = side ? -2.F : 4.F;
        auto cam = Camera(false, {65, 65}, {0, y, 0}, {0, y - 1, 0}, {0, 0, 1});
        auto view = View(cam, {65, 65});
        view.indirectLightingView = render::IndirectLightingView::Normal;
        double sample[2]{};
        for (unsigned enabled = 0; enabled < 2; ++enabled) {
            sea->causticsStrength = float(enabled);
            const auto r = Read({view}, false, side ? "WaterComposite" : "SceneColor");
            ASSERT_TRUE(r.IsOk()) << FormatError(r.GetError());
            sample[enabled] = r.Unwrap().pixels[32 * 65 + 32].Color()[1];
        }
        // Difference cancels the nominal direct light, surface glint and specular lobes.
        double eyeT = std::exp(-.06 * (side ? 1.9 : 4.0)) * (side ? 1.0 : 1.0 - .02037);
        correction[side] = (sample[1] - sample[0]) / eyeT;
        // White dielectric rounds to 15/15 in the packed green channel. Use the wet
        // baseline for the independent min(hdr, airDiffuse) bound: no surface glint.
        if (side)
            removedSun = (std::min)(sample[0] / eyeT, 3.0 * .8 / math::kPi);
    }
    EXPECT_GT(std::abs(correction[1]), .015);
    const auto airDirect = removedSun + correction[0], wetDirect = removedSun + correction[1];
    EXPECT_GT(wetDirect, 0);
    EXPECT_NEAR(airDirect, wetDirect, .02 * wetDirect);
    RecordProperty("relative_direct_error", std::abs(airDirect - wetDirect) / wetDirect);
}

TEST_F(ForwardOceanMedium, BridgeExitRejectsOffscreenAndSubmergedReceivers) {
    ASSERT_TRUE(OceanScene().IsOk());
    ASSERT_TRUE(Ocean().IsOk());
    auto sky = DirectionSky(false);
    ASSERT_TRUE(sky.IsOk()) << FormatError(sky.GetError());

    scene_->world.ForEachEntityWith<scene::OceanComponent>([](auto, auto& o) {
        o.capillaryStrength = 0;
        o.debugView = scene::OceanDebugView::Final;
        o.foamEnabled = false;
        o.ssrStrength = 0;
        o.causticsStrength = 0;
        o.absorption = {};
        o.waterScatterColor = {};
    });
    auto flat = FlatSpectrum();
    ASSERT_TRUE(flat.IsOk()) << FormatError(flat.GetError());

    Environment().fogEnabled = false;
    Environment().aoEnabled = false;
    const AssetId blue{0xe516, 1};
    ASSERT_TRUE(
        scene_->resources
            .RegisterLoaded("/water/blue.mat", MaterialResource({0, 0, 0, 1}, 0, 1, 1, {0, 0, 2}))
            .IsOk());
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(blue, "/water/blue.mat",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    auto rotation = math::TryFromToRotation({0, 0, 1}, {0, -1, 0}).Unwrap();
    auto slab = Surface({0xe516, 2}, "/water/bridge.mesh", MakeQuadMesh(-2, 2, -2, 2),
                        {.position = {0, 3, 0}, .rotation = rotation});
    scene_->world.TryGetComponent<scene::MeshRenderer>(slab)->materials = {{blue}};
    auto view = View(Camera(true, {65, 65}, {0, -2, 0}, {0, 0, 0}, {0, 0, 1}), {65, 65});
    view.indirectLightingView = render::IndirectLightingView::Normal;
    view.clearColor = {0, 1, 0, 1};
    for (float x : {0.F, 200.F}) {
        ASSERT_TRUE(
            scene_->scene.SetTransform(slab, {.position = {x, 3, 0}, .rotation = rotation}).IsOk());
        const auto r = Read({view}, false, "WaterComposite");
        ASSERT_TRUE(r.IsOk()) << FormatError(r.GetError());
        auto c = r.Unwrap().pixels[32 * 65 + 32].Color();
        EXPECT_NEAR(c[1], x == 0 ? 0. : .97963, .002);
        EXPECT_NEAR(c[2], x == 0 ? 1.95926 : 0., .004);
    }

    // Finite air segment behind the interface and finite water segment before it.
    ASSERT_TRUE(
        scene_->scene.SetTransform(slab, {.position = {0, 3, 0}, .rotation = rotation}).IsOk());
    Environment().fogHeightFalloff = 0;
    Environment().fogStartDistance = 0;
    Environment().fogSunInscattering = 0;
    Environment().fogColor = {0, 0, 0};
    Environment().fogMaxOpacity = 1;
    Environment().fogDensity = .1F;
    for (bool fog : {false, true})
        for (bool water : {false, true}) {
            Environment().fogEnabled = fog;
            scene_->world.ForEachEntityWith<scene::OceanComponent>([&](auto, auto& o) {
                o.absorption = water ? math::float3{.12F, .12F, .12F} : math::float3{};
            });
            auto r = Read({view}, false, "WaterComposite");
            ASSERT_TRUE(r.IsOk()) << FormatError(r.GetError());
            double expected =
                2 * (1 - .020373) * std::exp(-(water ? .12 * 1.9 : 0) - (fog ? .1 * 3. : 0));
            EXPECT_NEAR(r.Unwrap().pixels[32 * 65 + 32].Color()[2], expected, .01 * expected)
                << fog << water;
        }
}

TEST_F(ForwardOceanMedium, SlowCrossingPreservesUniformRadianceAtEveryPixel) {
    ASSERT_TRUE(OceanScene().IsOk());
    ASSERT_TRUE(Ocean().IsOk());
    scene_->world.ForEachEntityWith<scene::OceanComponent>([](auto, auto& o) {
        o.debugView = scene::OceanDebugView::Final;
        o.foamEnabled = false;
        o.capillaryStrength = 0;
        o.causticsStrength = 0;
        o.absorption = {};
        o.waterScatterColor = {};
    });
    Environment().fogEnabled = false;
    Environment().aoEnabled = false;
    Environment().bloomEnabled = false;
    auto flat = FlatSpectrum();
    ASSERT_TRUE(flat.IsOk()) << FormatError(flat.GetError());
    const AssetId emission{0xe518, 1};
    ASSERT_TRUE(
        scene_->resources
            .RegisterLoaded("/water/unit.mat", MaterialResource({0, 0, 0, 1}, 0, 1, 1, {1, 1, 1}))
            .IsOk());
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(emission, "/water/unit.mat",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    auto plate = Surface({0xe518, 2}, "/water/field.mesh", MakeQuadMesh(-1, 1, -1, 1),
                         {.position = {0, 0, -2}});
    scene_->world.TryGetComponent<scene::MeshRenderer>(plate)->materials = {{emission}};
    constexpr render::Extent2D size{33, 33};
    // Parallel rays move the waterline across a uniform emitter without changing incidence,
    // introducing a new reflected object, or conflating exposure with perspective parallax.
    for (int step = -20; step <= 20; ++step) {
        float y = -step * .0005F;
        auto camera = Camera(false, size, {0, y, 0}, {0, y, -1});
        camera.projectionMatrix = math::float4x4::Ortho(-.01F, .01F, -.01F, .01F, .1F, 10.F);
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        auto view = View(camera, size);
        view.indirectLightingView = render::IndirectLightingView::Normal;
        const auto r = Read({view}, false, "WaterComposite");
        ASSERT_TRUE(r.IsOk()) << FormatError(r.GetError());
        float worst = 0;
        for (auto p : r.Unwrap().pixels)
            for (auto c : p.Color())
                worst = (std::max)(worst, std::abs(c - 1.F));
        ASSERT_LT(worst, .01F) << "height in metres " << y;
    }
}

TEST_F(ForwardOceanMedium, MovingBoundaryRejectsOldColorOnlyAtTheSeam) {
    namespace fg = frame_graph;
    using namespace rhi;
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    constexpr unsigned W = 33, H = 17;
    constexpr auto usage = TextureUsage::Sampled | TextureUsage::TransferDst;
    auto v = ViewAt({0, 0, 3}, {0, 0, 0}, {W, H}, "seam");
    v.requestSceneMotionReadback = true;
    auto& gpu = *setup_->context.gpuRuntime;
    auto& d = gpu.GetDevice();
    postprocess::TaaPass pass;
    const std::array formats{Format::R16G16B16A16_SFloat, Format::R8_UNorm, Format::R8_UNorm};
    std::array<TextureHandle, 3> images{};
    auto measured = [&]() -> Result<void> {
        for (unsigned i = 0; i < 3; ++i) {
            DUCT_TRY_ASSIGN(
                images[i],
                gpu.CreateTexture({.width = W, .height = H, .format = formats[i], .usage = usage}));
        }
        auto put = [&](unsigned i, std::span<const std::byte> bytes) -> Result<void> {
            DUCT_TRY_ASSIGN(auto ticket, gpu.UploadTexture2D({.dst = images[i],
                                                              .width = W,
                                                              .height = H,
                                                              .format = formats[i],
                                                              .data = bytes}));
            return gpu.ConsumeUpload(ticket);
        };
        for (unsigned frame = 0; frame < 3; ++frame) {
            std::array<std::array<uint16_t, 4>, W * H> color{};
            std::array<std::array<std::uint8_t, W * H>, 2> masks{};
            for (unsigned y = 0; y < H; ++y)
                for (unsigned x = 0; x < W; ++x) {
                    // Stable and crossing probes have identical radiance neighborhoods; only the
                    // boundary classification differs. Clipping alone cannot pass both assertions.
                    auto k = y * W + x;
                    uint16_t val = ((x + y + frame) & 1) ? 0x3c00 : 0x3400;
                    color[k] = {val, val, val, 0x3c00};
                    masks[0][k] = x >= 16 + (frame % 2) ? 47 : 0;
                    masks[1][k] = x >= 16 + ((frame + 1) % 2) ? 47 : 0;
                }
            DUCT_TRY(put(0, std::as_bytes(std::span{color})));
            for (unsigned i = 0; i < 2; ++i)
                DUCT_TRY(put(i + 1, std::as_bytes(std::span{masks[i]})));
            auto append = [&](fg::Graph& g) -> Result<void> {
                auto& b = g.GetBuilder();
                std::array<fg::ResourceHandle, 3> ids{};
                for (unsigned i = 0; i < 3; ++i)
                    ids[i] = b.ImportTexture(
                        "Optical seam input", images[i],
                        {.width = W,
                         .height = H,
                         .usage = usage,
                         .format = formats[i],
                         .initialState = ResourceState::ShaderRead,
                         .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                         .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                         .outputKind = fg::FrameOutputKind::Offscreen,
                         .outputPolicy = fg::FrameOutputPolicy::SameFrame});
                auto base = *scene_->runtime->GetPublishedSceneColor(v.outputId);
                base.texture.resource = ids[0];
                const auto& resources = b.GetResourceDeclarations();
                auto motion = std::ranges::find(resources, "SceneMotion",
                                                &fg::Builder::ResourceDeclaration::name);
                if (motion == resources.end())
                    return Result<void>::Err(ErrorCode::InvalidState, "Missing scene motion",
                                             ErrorSubsystem::Rendering);
                DUCT_TRY_ASSIGN(auto ctx, d.GetFrameResourceContext());
                DUCT_TRY_ASSIGN([[maybe_unused]] auto resolved,
                                pass.Append(gpu, *scene_->shaderLibrary, g, base,
                                            *scene_->runtime->GetPublishedSceneDepth(v.outputId),
                                            motion->handle, ctx, v.exposureContext,
                                            {ids[1], frame ? ids[2] : fg::kInvalidResourceHandle}));
                return Result<void>::Ok();
            };
            DUCT_TRY_ASSIGN(auto r, Read({v}, false, "ResolvedSceneColor", 0, {}, {}, {}, append));
            DUCT_TRY(pass.EndFrame(gpu, true,
                                   d.GraphicsRetirementToken(d.GetLastSubmittedGpuProgress())));
            if (frame) {
                float current = frame % 2 ? 1.F : .25F;
                EXPECT_NEAR(r.pixels[8 * W + 16].Color()[0], current, .0001F);
                EXPECT_GT(std::abs(r.pixels[8 * W + 14].Color()[0] - current), .025F);
            }
        }
        return Result<void>::Ok();
    }();
    d.WaitIdle();
    auto token =
        d.IssueCompletedRetirementToken(GpuQueueClass::Graphics, "optical seam test").Unwrap();
    EXPECT_TRUE(pass.Destroy(gpu, token).IsOk());
    for (auto t : images)
        if (t.IsValid())
            EXPECT_TRUE(gpu.RetireTexture(t, token).IsOk());
    gpu.CollectRetired();
    ASSERT_TRUE(measured.IsOk()) << FormatError(measured.GetError());
}

TEST_F(ForwardOceanMedium, FullHdSubmersionWorkingSet) {
    ASSERT_TRUE(OceanScene().IsOk());
    ASSERT_TRUE(Ocean().IsOk());
    Environment().fogEnabled = true;
    Environment().fogDensity = .02F;
    scene_->runtime->SetTemporalAntiAliasing({config::AntiAliasingMode::TAA, 0, 0});
    scene_->world.ForEachEntityWith<scene::OceanComponent>([](auto, auto& o) {
        scene::ApplyOceanPreset(o, scene::OceanPreset::Breeze);
        o.ssrStrength = 1;
        o.quality = scene::OceanQuality::Ultra;
        o.debugView = scene::OceanDebugView::Final;
        o.timeScale = 0;
    });
    constexpr render::Extent2D size{1920, 1080};
    auto& d = setup_->context.gpuRuntime->GetDevice();
    for (auto [name, y, limit] :
         {std::tuple{"dry", 120.F, 0U}, {"mixed", 0.F, 36U}, {"wet", -120.F, 32U}}) {
        auto v = ViewAt({0, y, 0}, {0, y, -1}, size, name);
        auto r =
            Read({v}, false, "ResolvedSceneColor", 0, {}, {}, [&](const frame_graph::Builder& b) {
                uint64_t bytes = 0, hiz = 0;
                unsigned history = 0, interfaces = 0, copies = 0;
                for (const auto& p : b.GetDeclarations())
                    copies += p.name.starts_with("ocean_opaque_color/");
                EXPECT_EQ(copies, 0U)
                    << "pre-atmosphere and composed HDR already have distinct owners";
                for (const auto& image : b.GetResourceDeclarations()) {
                    const auto& n = image.name;
                    bool classification = n == "OceanMediumHistory", shared = n == "ForwardHiZ";
                    bool optical = n == "ocean_interface_tag" || n == "ocean_interface_depth" ||
                                   n == "ocean_near_coverage" || n == "ocean_near_triangles" ||
                                   n == "OceanMediumColor";
                    if (!classification && !shared && !optical)
                        continue;
                    interfaces += n == "ocean_interface_tag";
                    history += classification;
                    if (classification && history > 1)
                        continue; // reserve both R8 pages even on first frame
                    const auto& a = image.desc;
                    auto req = d.GetPlacedTextureRequirements({.width = a.width,
                                                               .height = a.height,
                                                               .depth = a.depth,
                                                               .mipLevels = a.mipLevels,
                                                               .arrayLayers = a.arrayLayers,
                                                               .format = a.format,
                                                               .dimension = a.dimension,
                                                               .usage = a.usage},
                                                              rhi::GpuMemoryDomain::DeviceLocal);
                    ASSERT_TRUE(req.IsOk()) << FormatError(req.GetError());
                    const auto count = req.Unwrap().requiredAllocationSize;
                    if (shared)
                        hiz = count;
                    else
                        bytes += count * (classification ? 2 : 1);
                }
                EXPECT_EQ(interfaces, limit ? 1U : 0U);
                EXPECT_EQ(history != 0, limit != 0);
                EXPECT_LE(bytes, uint64_t(limit) << 20) << name;
                RecordProperty(std::string(name) + "_optics_bytes", std::to_string(bytes));
                RecordProperty(std::string(name) + "_shared_hiz_bytes", std::to_string(hiz));
            });
        ASSERT_TRUE(r.IsOk()) << FormatError(r.GetError());
    }
}
} // namespace duct::tests::rendering::forward_fixture
