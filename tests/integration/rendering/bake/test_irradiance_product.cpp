#include "irradiance_product_frame.h"

#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "engine/camera/camera_system.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/math/constants.h"
#include "engine/core/math/packing.h"
#include "engine/core/math/projection.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/camera_view.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_serializer.h"
#include "shaders/src/common/irradiance_bake_parameters.inc"
#include "tests/shared/rendering/forward_gpu_scene.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"
#include "tests/shared/rendering/rhi_resource_test_context.h"
#include "tests/shared/temp_dir.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace {
using namespace duct;
using namespace duct::math;
using namespace duct::rhi;
using namespace duct::tests::rendering;
namespace fg = duct::frame_graph;
using Preference = editor::RayBakeBackendPreference;
using Phase = editor::LightingBakePhase;
constexpr auto kRendering = ErrorSubsystem::Rendering;
constexpr std::uint32_t kExtent = 64;

struct Panel {
    float3 p, u, v; // Center and two half-edges; their cross product points into the room.
    std::uint32_t material = 0;
};

struct Material {
    float3 rho, emission;
};

auto Box(float radius) -> std::array<Panel, 6> {
    const auto r = radius;
    return {{{{-r, 0, 0}, {0, r, 0}, {0, 0, r}},
             {{r, 0, 0}, {0, 0, r}, {0, r, 0}},
             {{0, -r, 0}, {0, 0, r}, {r, 0, 0}},
             {{0, r, 0}, {r, 0, 0}, {0, 0, r}},
             {{0, 0, -r}, {r, 0, 0}, {0, r, 0}},
             {{0, 0, r}, {0, r, 0}, {r, 0, 0}}}};
}

class IrradianceProduct : public testing::Test {
  protected:
    void SetUp() override {
        setup = CreateGpuWindowTestContext({.windowTitle = "Irradiance product regression",
                                            .width = kExtent,
                                            .height = kExtent,
                                            .validationPolicy = ValidationPolicy::Required,
                                            .preferredBackend = kResourceBackend,
                                            .surfaceIntent = kResourceSurface});
        ASSERT_EQ(setup.status, GpuWindowSetupStatus::Ready) << setup.message;
        validation.Arm(*setup.context.device, kResourceBackend);
        ASSERT_TRUE(world.scene.InitializeSnapshotCodecs().IsOk());
        const auto started =
            world.Start(setup.context, DUCT_SHADER_PACKAGE_ROOT,
                        {.output = render_runtime::ViewportOutput::ViewportTexture}, {11});
        ASSERT_TRUE(started.IsOk()) << FormatError(started.GetError());
        auto directory = tests::TempDir::Create("irradiance_product");
        ASSERT_TRUE(directory.IsOk());
        files.emplace(std::move(directory).Unwrap());
        ASSERT_TRUE(
            world.vfs.Mount({.virtualRoot = "/irr-test", .physicalRoot = files->Path()}).IsOk());
        ASSERT_TRUE(world.assets
                        .RegisterAsset(scene_renderer::kBrdfLutAssetId, "/irr-test/brdf",
                                       resource::Traits<resource::TextureResource>::GetTypeHash())
                        .IsOk());
        ASSERT_TRUE(
            world.resources
                .RegisterLoaded("/irr-test/brdf",
                                resource::TextureResource{
                                    1,
                                    1,
                                    resource::TextureFormat::R16G16_SFloat,
                                    {std::byte{0}, std::byte{60}, std::byte{0}, std::byte{0}},
                                    1})
                .IsOk());
        auto opened =
            editor::SceneDocument::Create({}, world.scene, serializer, commands, {}, 1, true);
        ASSERT_TRUE(opened.IsOk()) << FormatError(opened.GetError());
        document = std::move(opened).Unwrap();
        bake = std::make_unique<editor::LightingBake>(
            world.resources, world.assets, *setup.context.gpuRuntime, *world.runtime, world.Jobs());
        const auto shaders = bake->InitializeShaders(*world.shaderLibrary);
        ASSERT_TRUE(shaders.IsOk()) << FormatError(shaders.GetError());
        request = {.world = &world.scene,
                   .document = document.get(),
                   .documentGeneration = [] { return 1U; },
                   .mode = editor::LightingBakeMode::IrradianceOnly};
        camera.hasActiveCamera = true;
        camera.viewMatrix = float4x4::TryLookAt({}, {0, 0, -1}, {0, 1, 0}).Unwrap();
        camera.projectionMatrix = float4x4::TryPerspective(kPi / 3, 1, .05F, 32).Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    }

    void TearDown() override {
        if (bake) {
            EXPECT_TRUE(bake->Shutdown().IsOk());
            bake.reset();
        }
        EXPECT_TRUE(world.Shutdown().IsOk());
        if (setup.context.gpuRuntime) {
            setup.context.device->WaitIdle();
            setup.context.gpuRuntime->CollectRetired();
            EXPECT_FALSE(setup.context.gpuRuntime->CaptureLeakReport().HasLeaks());
            setup.context.gpuRuntime.reset();
        }
        setup.context.device.reset();
        validation.VerifyFinalized();
    }

    auto Draw(const std::function<Result<void>(fg::Graph&)>& inspect = {}) -> Result<void> {
        return DrawIrradianceProductFrame(setup.context, world, camera, *bake, inspect);
    }

    auto AddVolume(float size, float3 position = {}) -> Result<void> {
        DUCT_TRY_ASSIGN(const auto entity, world.scene.CreateEntityWithId({0x4793, 1}));
        DUCT_TRY(
            world.scene.SetTransform(entity, {.position = position, .scale = {size, size, size}}));
        DUCT_TRY_ASSIGN([[maybe_unused]] const auto volume,
                        world.world.AddComponent<scene::IrradianceVolume>(
                            entity, scene::IrradianceVolume{.spacing = size}));
        return Result<void>::Ok();
    }

    auto AddSky(float level, bool fog = false) -> Result<void> {
        constexpr core::AssetId sky{0x4794, 1};
        resource::EnvironmentResourceDesc desc{.envCubemapSize = 1,
                                               .envCubemapMipLevels = 1,
                                               .irradianceSize = 1,
                                               .prefilterSize = 1,
                                               .prefilterMipLevels = 1};
        for (unsigned i = 0; i < 6; ++i) {
            const std::array pixel{FloatToHalfBits(level), FloatToHalfBits(level),
                                   FloatToHalfBits(level), FloatToHalfBits(1)};
            const auto bytes = std::as_bytes(std::span{pixel});
            desc.envCubemapPixels.insert(desc.envCubemapPixels.end(), bytes.begin(), bytes.end());
        }
        // Black global IBL distinguishes consumption of the generated volume from fallback.
        desc.irradiancePixels.resize(48);
        desc.prefilterPixels.resize(48);
        DUCT_TRY_ASSIGN(auto env, resource::CreateEnvironmentResource(std::move(desc)));
        DUCT_TRY(world.assets.RegisterAsset(
            sky, "/irr-test/sky", resource::Traits<resource::EnvironmentResource>::GetTypeHash()));
        DUCT_TRY_ASSIGN([[maybe_unused]] const auto registered,
                        world.resources.RegisterLoaded("/irr-test/sky", std::move(env)));
        DUCT_TRY_ASSIGN(const auto entity, world.scene.CreateEntity());
        DUCT_TRY_ASSIGN([[maybe_unused]] const auto added,
                        world.world.AddComponent<scene::EnvironmentComponent>(
                            entity, scene::EnvironmentComponent{.environment = {.assetId = sky},
                                                                .fogEnabled = fog,
                                                                .fogDensity = .25F,
                                                                .fogHeightFalloff = 0,
                                                                .fogColor = {1, 1, 1},
                                                                .fogSunInscattering = 0,
                                                                .fogVolumetric = fog,
                                                                .fogVolumetricDistance = 8}));
        return Result<void>::Ok();
    }

    auto AddPanels(std::span<const Panel> panels, std::span<const Material> materials)
        -> Result<ecs::EntityHandle> {
        const auto id = ++meshCount;
        const auto name = "panels-" + std::to_string(id) + ".ductmesh";
        scene::MeshRenderer renderer;
        renderer.meshRef.assetId = {0x4795, id};
        renderer.mobility = scene::MeshMobility::Movable;
        for (std::size_t i = 0; i < materials.size(); ++i) {
            const auto& m = materials[i];
            const core::AssetId mat{0x4796 + id, i + 1};
            const auto path = "/irr-test/material-" + std::to_string(id) + '-' + std::to_string(i);
            DUCT_TRY(world.assets.RegisterAsset(
                mat, path, resource::Traits<resource::MaterialResource>::GetTypeHash()));
            DUCT_TRY_ASSIGN(
                [[maybe_unused]] const auto registered,
                world.resources.RegisterLoaded(
                    path, resource::MaterialResource{{m.rho.x, m.rho.y, m.rho.z, 1},
                                                     0,
                                                     1,
                                                     1,
                                                     m.emission,
                                                     {},
                                                     resource::MaterialAlphaMode::Opaque,
                                                     .5F,
                                                     false}));
            renderer.materials.push_back({.assetId = mat});
        }
        std::vector<resource::StaticMeshVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::vector<resource::MeshResource::SubMesh> groups;
        for (const auto& p : panels) {
            const auto n = Normalize(Cross(p.u, p.v));
            const auto base = static_cast<std::uint32_t>(vertices.size());
            for (const auto point :
                 {p.p - p.u - p.v, p.p + p.u - p.v, p.p + p.u + p.v, p.p - p.u + p.v})
                vertices.push_back({.position = point, .normal = n});
            groups.push_back({static_cast<std::uint32_t>(indices.size()), 6, p.material});
            for (const auto index : {0U, 1U, 2U, 0U, 2U, 3U})
                indices.push_back(base + index);
        }
        DUCT_TRY_ASSIGN(const auto bytes,
                        resource::WriteMeshToBytes(resource::MeshResource{
                            std::move(vertices), std::move(indices), std::move(groups)}));
        DUCT_TRY(io::WriteBinaryFileAtomic(files->Subpath(name), bytes));
        const auto path = "/irr-test/" + name;
        DUCT_TRY(world.assets.RegisterAsset(renderer.meshRef.assetId, path,
                                            resource::Traits<resource::MeshResource>::GetTypeHash(),
                                            {0x4797, id}));
        DUCT_TRY_ASSIGN([[maybe_unused]] const auto viewportMesh,
                        world.resources.Load<resource::MeshResource>(path));
        DUCT_TRY_ASSIGN(const auto entity, world.scene.CreateEntityWithId({0x4798, id}));
        DUCT_TRY_ASSIGN([[maybe_unused]] const auto added,
                        world.world.AddComponent<scene::MeshRenderer>(entity, std::move(renderer)));
        return Result<ecs::EntityHandle>::Ok(entity);
    }

    auto Drain(const std::function<Result<void>(fg::Graph&)>& inspect = {}) -> Result<void> {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(35);
        while (bake->HasWork() && std::chrono::steady_clock::now() < until) {
            DUCT_TRY(bake->Poll());
            if (bake->HasWork())
                DUCT_TRY(Draw(inspect));
        }
        if (bake->HasWork())
            return Result<void>::Err(ErrorCode::InvalidState, "Probe request did not retire",
                                     kRendering);
        return Result<void>::Ok();
    }

    auto Bake(Preference backend) -> Result<resource::IrradianceVolumeResourceDesc> {
        request.rayBakeBackend = backend;
        DUCT_TRY(bake->Request(request));
        DUCT_TRY(Drain());
        const auto offered = bake->IrradianceForFrame();
        const auto* handle =
            offered
                ? std::get_if<resource::Handle<resource::IrradianceVolumeResource>>(offered.get())
                : nullptr;
        if (bake->Status().phase != Phase::Complete || !handle)
            return Result<resource::IrradianceVolumeResourceDesc>::Err(
                ErrorCode::InvalidState, "Final DIRV not offered: " + bake->Status().diagnostic,
                kRendering);
        DUCT_TRY_ASSIGN(const auto resource, world.resources.Get(*handle));
        return Result<resource::IrradianceVolumeResourceDesc>::Ok(resource.get().GetDesc());
    }

    auto ReadAtmosphere() -> Result<std::array<float, 3>> {
        auto& device = *setup.context.device;
        constexpr auto pitch = 8 * kExtent;
        constexpr auto bytes = pitch * kExtent;
        DUCT_TRY_ASSIGN(const auto readback,
                        device.CreateBuffer({.size = bytes,
                                             .usage = BufferUsage::TransferDst,
                                             .memoryUsage = MemoryUsage::GpuToCpu}));
        auto captured = Draw([readback](fg::Graph& graph) -> Result<void> {
            auto& b = graph.GetBuilder();
            const auto& resources = b.GetResourceDeclarations();
            const auto hdr = std::ranges::find(resources, "AtmosphereColor",
                                               &fg::Builder::ResourceDeclaration::name);
            const auto froxel = std::ranges::find(resources, "Froxel source",
                                                  &fg::Builder::ResourceDeclaration::name);
            const auto atlas = std::ranges::count(resources, "Forward irradiance atlas",
                                                  &fg::Builder::ResourceDeclaration::name);
            if (hdr == resources.end() || froxel == resources.end() || atlas != 3)
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Froxel did not bind the baked volume", kRendering);
            const auto src = hdr->handle;
            const auto dst =
                b.ImportBuffer("Fog measurement", readback,
                               {.sizeBytes = bytes,
                                .usage = BufferUsage::TransferDst,
                                .initialState = ResourceState::CopyDst,
                                .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner});
            DUCT_TRY(b.BeginPass(
                "Read linear fog", fg::PassType::Copy,
                [=](fg::ExecuteContext& ctx) -> Result<void> {
                    DUCT_TRY_ASSIGN(const auto texture,
                                    ctx.ResolveTexture(src, fg::FrameAccessIntent::Read));
                    return ctx.commandList.CopyTextureToBuffer(texture, readback, pitch);
                },
                {.hasSideEffects = true}));
            DUCT_TRY(b.Read(src, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                            fg::FrameQueueIntent::Graphics));
            return b.Write(dst, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                           fg::FrameQueueIntent::Graphics);
        });
        std::array<std::uint16_t, 4> pixel{};
        const auto read =
            captured.IsOk() ? device.ReadBuffer(readback, pitch * (kExtent / 2) + 8 * (kExtent / 2),
                                                std::as_writable_bytes(std::span{pixel}))
                            : Result<void>::Err(std::move(captured).TakeError());
        device.DestroyBuffer(readback);
        DUCT_TRY(read);
        return Result<std::array<float, 3>>::Ok(
            {HalfBitsToFloat(pixel[0]), HalfBitsToFloat(pixel[1]), HalfBitsToFloat(pixel[2])});
    }

    static auto Energy(const resource::IrradianceVolumeResourceDesc& desc, unsigned x, unsigned y)
        -> float3 {
        std::array<std::uint16_t, 4> pixel{};
        std::memcpy(pixel.data(), desc.irradiance.data() + 8 * (x + 1 + 8 * (y + 1)), 8);
        return {HalfBitsToFloat(pixel[0]), HalfBitsToFloat(pixel[1]), HalfBitsToFloat(pixel[2])};
    }

    GpuWindowSetupResult setup;
    RequiredValidationDiagnosticsGuard validation;
    ForwardGpuScene world;
    core::TypeRegistry types;
    scene::Serializer serializer{types};
    editor_framework::CommandStack commands;
    std::optional<tests::TempDir> files;
    std::unique_ptr<editor::SceneDocument> document;
    std::unique_ptr<editor::LightingBake> bake;
    editor::LightingBakeRequest request;
    scene::CameraView camera;
    std::uint64_t meshCount = 0;
};

TEST_F(IrradianceProduct, NewDirvRecoversUniformAirAndExtinguishesClosedRoomAmbient) {
    constexpr float l = .25F;
    ASSERT_TRUE(AddVolume(8).IsOk());
    ASSERT_TRUE(AddSky(l, true).IsOk());
    constexpr std::array black{Material{}};
    constexpr std::array meter{Panel{{0, 0, -2}, {1, 0, 0}, {0, 1, 0}}};
    const auto enclosing = Box(4.5F);
    for (const bool closed : {false, true}) {
        if (closed)
            ASSERT_TRUE(AddPanels(enclosing, black).IsOk());
        for (const auto backend : {Preference::Software, Preference::Hardware}) {
            SCOPED_TRACE(int(backend));
            const auto desc = Bake(backend);
            ASSERT_TRUE(desc.IsOk()) << FormatError(desc.GetError());
            ASSERT_EQ(desc.Unwrap().grid.counts, (std::array<std::uint32_t, 3>{1, 1, 1}));
            std::uint16_t valid = 0;
            std::memcpy(&valid, desc.Unwrap().probeData.data() + 13 * 8 + 6, 2);
            EXPECT_EQ(valid, FloatToHalfBits(1));
            const auto target = AddPanels(meter, black);
            ASSERT_TRUE(target.IsOk()) << FormatError(target.GetError());
            const auto color = ReadAtmosphere();
            ASSERT_TRUE(color.IsOk()) << FormatError(color.GetError());
            const auto scatter = 1 - std::exp(-.25F * 2);
            for (const auto value : color.Unwrap()) {
                if (closed)
                    EXPECT_EQ(value, 0);
                else
                    EXPECT_NEAR(value / scatter, l, .004F);
            }
            std::printf("[Froxel from DIRV] trace=%d closed=%d recovered=%.7f\n", int(backend),
                        closed, color.Unwrap()[0] / scatter);
            ASSERT_TRUE(world.scene.DestroyEntity(target.Unwrap()).IsOk());
        }
    }
}

TEST_F(IrradianceProduct, RedPanelBouncesLightWithoutDirectProbeLightOrBakedFlagDependency) {
    ASSERT_TRUE(AddVolume(1).IsOk());
    ASSERT_TRUE(AddSky(0).IsOk());
    const auto light = world.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(world.scene.SetTransform(light, {.position = {0, .5F, 1}}).IsOk());
    ASSERT_TRUE(
        world.world
            .AddComponent<scene::PointLight>(light, scene::PointLight{.intensity = 30, .range = 10})
            .IsOk());
    constexpr std::array red{Material{{.7F, 0, 0}, {}}};
    constexpr std::array panel{Panel{{0, 0, -1.5F}, {1.5F, 0, 0}, {0, 1.5F, 0}}};
    for (const auto backend : {Preference::Software, Preference::Hardware}) {
        SCOPED_TRACE(int(backend));
        const auto direct = Bake(backend);
        ASSERT_TRUE(direct.IsOk()) << FormatError(direct.GetError());
        EXPECT_EQ(Energy(direct.Unwrap(), 5, 5), float3{});
        const auto surface = AddPanels(panel, red);
        ASSERT_TRUE(surface.IsOk()) << FormatError(surface.GetError());
        const auto bounce = Bake(backend);
        ASSERT_TRUE(bounce.IsOk()) << FormatError(bounce.GetError());
        const auto color = Energy(bounce.Unwrap(), 5, 5);
        EXPECT_GT(color.x, .08F);
        EXPECT_EQ(color.y, 0);
        EXPECT_EQ(color.z, 0);
        world.world.TryGetComponent<scene::PointLight>(light)->baked = true;
        const auto flagged = Bake(backend);
        ASSERT_TRUE(flagged.IsOk()) << FormatError(flagged.GetError());
        EXPECT_EQ(flagged.Unwrap().irradiance, bounce.Unwrap().irradiance);
        world.world.TryGetComponent<scene::PointLight>(light)->baked = false;
        ASSERT_TRUE(world.scene.DestroyEntity(surface.Unwrap()).IsOk());
    }
}

auto OctNormal(unsigned x, unsigned y) -> float3 {
    float3 n{(x + .5F) / 3 - 1, (y + .5F) / 3 - 1, 0};
    n.z = 1 - std::abs(n.x) - std::abs(n.y);
    const auto fold = [](float a, float b) { return std::copysign(1 - std::abs(b), a); };
    if (n.z < 0)
        n = {fold(n.x, n.y), fold(n.y, n.x), n.z};
    return Normalize(n);
}

// Independent CPU estimator: intersects mathematical rectangles, uses independent random
// directions, and evaluates every bounce without Russian roulette or the GPU BVH/stratification.
auto ReferenceLRoom(std::span<const Panel> panels, std::span<const Material> mats, float3 origin)
    -> std::array<std::array<double, 36>, 2> {
    std::array<std::array<double, 36>, 2> radiance{};
    std::array<double, 36> weight{};
    std::array<float3, 36> normals{};
    for (unsigned i = 0; i < normals.size(); ++i)
        normals[i] = OctNormal(i % 6, i / 6);
    struct Rectangle {
        Panel face;
        float3 normal, toU, toV;
    };
    std::vector<Rectangle> rectangles;
    for (const auto& p : panels)
        rectangles.push_back(
            {p, Normalize(Cross(p.u, p.v)), p.u / Dot(p.u, p.u), p.v / Dot(p.v, p.v)});
    std::uint32_t rng = 0xc7ec951d;
    const auto sample = [&] {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return static_cast<float>(rng >> 8) / 16777216.F;
    };
    const auto ring = [&](float z) {
        const auto phi = 2 * kPi * sample();
        const auto r = std::sqrt((std::max)(0.F, 1 - z * z));
        return float3{r * std::cos(phi), r * std::sin(phi), z};
    };
    for (unsigned i = 0; i < 131072; ++i) {
        const auto w = ring(2 * sample() - 1);
        auto p = origin, d = w;
        double beta = 1, energy = 0, oneScatter = 0;
        for (unsigned b = 0; b < 4; ++b) {
            const Rectangle* hit = nullptr;
            float closest = 100;
            for (const auto& r : rectangles) {
                const auto dot = Dot(r.normal, d);
                if (dot == 0)
                    continue;
                const auto t = Dot(r.normal, r.face.p - p) / dot;
                if (!(t > .00001F && t < closest))
                    continue;
                const auto v = p + t * d - r.face.p;
                if (std::abs(Dot(v, r.toU)) <= 1 && std::abs(Dot(v, r.toV)) <= 1) {
                    closest = t;
                    hit = &r;
                }
            }
            if (!hit || Dot(hit->normal, d) >= 0)
                break;
            const auto& m = mats[hit->face.material];
            energy += beta * m.emission.x;
            if (b <= 1)
                oneScatter += beta * m.emission.x;
            // The authored colors are dielectric base color; 4% is reserved for specular.
            beta *= .96 * m.rho.x;
            if (beta == 0)
                break;
            const auto h = ring(std::sqrt(sample()));
            const auto n = hit->normal;
            const auto u =
                Normalize(Cross(std::abs(n.z) < .9F ? float3{0, 0, 1} : float3{1, 0, 0}, n));
            p += d * closest;
            d = u * h.x + Cross(n, u) * h.y + n * h.z;
        }
        for (unsigned j = 0; j < normals.size(); ++j) {
            const double c = (std::max)(0.F, Dot(w, normals[j]));
            weight[j] += c;
            radiance[0][j] += oneScatter * c;
            radiance[1][j] += energy * c;
        }
    }
    for (auto& layer : radiance)
        for (unsigned j = 0; j < layer.size(); ++j)
            layer[j] *= kPi / weight[j];
    return radiance;
}

TEST_F(IrradianceProduct, ClosedLRoomAgreesWithIndependentThreeScatterReference) {
    constexpr float3 origin{0, 0, .4F};
    ASSERT_TRUE(AddVolume(.5F, origin).IsOk());
    ASSERT_TRUE(AddSky(0).IsOk());
    constexpr std::array mats{Material{{.8F, .8F, .8F}, {}}, Material{{}, {1, 1, 1}}};
    constexpr std::array panels{
        Panel{{-1, 0, 0}, {0, 1, 0}, {0, 0, 1}},
        Panel{{0, 0, -1}, {1, 0, 0}, {0, 1, 0}},
        Panel{{0, 0, 1}, {0, 1, 0}, {1, 0, 0}},
        Panel{{1, 0, .5F}, {0, 0, .5F}, {0, 1, 0}},
        Panel{{3, 0, -.5F}, {0, 0, .5F}, {0, 1, 0}, 1},
        Panel{{2, 0, -1}, {1, 0, 0}, {0, 1, 0}},
        // The return wall faces away from the probe; its light reaches it through the bend.
        Panel{{2, 0, 0}, {0, 1, 0}, {1, 0, 0}, 1},
        Panel{{0, 1, 0}, {1, 0, 0}, {0, 0, 1}},
        Panel{{0, -1, 0}, {0, 0, 1}, {1, 0, 0}},
        Panel{{2, 1, -.5F}, {1, 0, 0}, {0, 0, .5F}},
        Panel{{2, -1, -.5F}, {0, 0, .5F}, {1, 0, 0}},
    };
    ASSERT_TRUE(AddPanels(panels, mats).IsOk());
    const auto reference = ReferenceLRoom(panels, mats, origin);
    const auto& expected = reference[1];
    const auto peak = *std::ranges::max_element(expected);
    ASSERT_GT(peak, .05);
    for (const auto backend : {Preference::Software, Preference::Hardware}) {
        const auto desc = Bake(backend);
        ASSERT_TRUE(desc.IsOk()) << FormatError(desc.GetError());
        double squaredError = 0, oneScatterError = 0, power = 0, measuredSum = 0, referenceSum = 0;
        unsigned roi = 0;
        for (unsigned i = 0; i < expected.size(); ++i) {
            if (expected[i] < .5 * peak)
                continue;
            ++roi;
            const auto measured = Energy(desc.Unwrap(), i % 6, i / 6);
            for (const auto c : {measured.x, measured.y, measured.z}) {
                squaredError += std::pow(c - expected[i], 2);
                measuredSum += c;
            }
            referenceSum += 3 * expected[i];
            oneScatterError += 3 * std::pow(reference[0][i] - expected[i], 2);
            power += 3 * expected[i] * expected[i];
        }
        ASSERT_GT(roi, 0U);
        const auto rmse = std::sqrt(squaredError / power);
        std::printf("[L-room] trace=%d roi=%u rmse=%.6f one_scatter_rmse=%.6f mean_ratio=%.6f\n",
                    int(backend), roi, rmse, std::sqrt(oneScatterError / power),
                    measuredSum / referenceSum);
        EXPECT_GT(std::sqrt(oneScatterError / power), .10);
        EXPECT_LE(rmse, .10);
    }
}

TEST_F(IrradianceProduct, CancelRetiresPreparationAsRevalidationReadbackAndUnadoptedFinal) {
    ASSERT_TRUE(AddVolume(1).IsOk());
    ASSERT_TRUE(AddSky(.25F).IsOk());
    constexpr std::array black{Material{}};
    constexpr std::array closeWall{Panel{{0, 0, -.12F}, {2, 0, 0}, {0, 2, 0}}};
    ASSERT_TRUE(AddPanels(closeWall, black).IsOk());
    const auto initial = Bake(Preference::Hardware);
    ASSERT_TRUE(initial.IsOk()) << FormatError(initial.GetError());
    auto old = bake->IrradianceForFrame();
    ASSERT_TRUE(old);
    const auto* previous =
        std::get_if<resource::Handle<resource::IrradianceVolumeResource>>(old.get());
    ASSERT_NE(previous, nullptr);
    auto& gpu = *setup.context.gpuRuntime;
    const auto revalidate = "Probe bake/" + std::to_string(DUCT_PROBE_REVALIDATE) + '/';
    const std::array<std::string_view, 5> boundaries{"prepare", "Ray bake BLAS build", revalidate,
                                                     "Probe readback", "upload"};
    for (const std::string_view boundary : boundaries) {
        SCOPED_TRACE(boundary);
        ASSERT_TRUE(bake->Request(request).IsOk());
        bool hit = false;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(35);
        if (boundary == "prepare") {
            ASSERT_EQ(bake->Status().worldClones, 1U);
            ASSERT_EQ(bake->Status().raySceneBuilds, 0U);
            hit = true;
        }
        while (!hit && bake->HasWork() && std::chrono::steady_clock::now() < deadline) {
            ASSERT_TRUE(bake->Poll().IsOk()) << bake->Status().diagnostic;
            if (boundary == "upload" && bake->Status().phase == Phase::Uploading) {
                EXPECT_NE(bake->IrradianceForFrame(), old);
                hit = true;
                break;
            }
            ASSERT_TRUE(Draw([&](fg::Graph& graph) -> Result<void> {
                            for (const auto& pass : graph.GetBuilder().GetDeclarations())
                                hit |= boundary == revalidate ? pass.name.starts_with(boundary)
                                                              : pass.name == boundary;
                            return Result<void>::Ok();
                        }).IsOk());
        }
        ASSERT_TRUE(hit) << bake->Status().diagnostic;
        if (boundary == "Probe readback")
            EXPECT_GT(gpu.CaptureLedgerSnapshot().readbackTicketCount, 0U);
        const auto began = std::chrono::steady_clock::now();
        bake->Cancel();
        EXPECT_EQ(bake->Status().phase, Phase::Cancelled);
        EXPECT_LT(std::chrono::steady_clock::now() - began, std::chrono::milliseconds(250));
        EXPECT_EQ(bake->IrradianceForFrame(), old);
        const auto drained = Drain([](fg::Graph& graph) -> Result<void> {
            for (const auto& pass : graph.GetBuilder().GetDeclarations()) {
                EXPECT_FALSE(pass.name.starts_with("Probe bake/"));
                EXPECT_FALSE(pass.name.starts_with("Ray bake "));
                EXPECT_NE(pass.name, "Probe readback");
            }
            return Result<void>::Ok();
        });
        ASSERT_TRUE(drained.IsOk()) << FormatError(drained.GetError());
        gpu.CollectRetired();
        EXPECT_EQ(gpu.CaptureLedgerSnapshot().readbackTicketCount, 0U);
        EXPECT_EQ(bake->IrradianceForFrame(), old);
        const auto loaded = world.resources.Get(*previous);
        ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
        EXPECT_EQ(loaded.Unwrap().get().GetDesc().irradiance, initial.Unwrap().irradiance);
    }
    const auto retry = Bake(Preference::Hardware);
    ASSERT_TRUE(retry.IsOk()) << FormatError(retry.GetError());
    EXPECT_EQ(retry.Unwrap().irradiance, initial.Unwrap().irradiance);
}

} // namespace
