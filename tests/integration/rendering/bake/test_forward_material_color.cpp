#include "engine/camera/camera_system.h"
#include "engine/rendering/render_core/frame_context.h"
#include "engine/scene/components/mesh_renderer.h"
#include "tests/integration/rendering/forward/forward_surface_fixture.h"

#include <array>
#include <string>

namespace duct::tests::rendering::forward_fixture {
namespace {

class ForwardMaterialQueues : public ForwardGtao {};

TEST_F(ForwardMaterialQueues, ColorKeepsOpaqueMaskAndSortedBlendCoverageWithOneTablePerPass) {
    ASSERT_TRUE(Prepare(255, false, {}, std::nullopt, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    struct Tile {
        float x;
        float z;
        float alpha;
        resource::MaterialAlphaMode mode;
        float3 emission;
    };
    using Mode = resource::MaterialAlphaMode;
    constexpr std::array tiles{
        Tile{-.9F, 0, .25F, Mode::Opaque, {1, 0, 0}},
        Tile{-.45F, 0, .5F, Mode::Mask, {0, 1, 0}},
        Tile{0, 0, .49F, Mode::Mask, {1, 1, 1}},
        Tile{.65F, .1F, .25F, Mode::Blend, {0, 0, 1}},
        Tile{.65F, -.1F, .25F, Mode::Blend, {1, 0, 0}},
    };
    std::array<ecs::EntityHandle, tiles.size()> surfaces;
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        const auto& tile = tiles[i];
        const AssetId mesh{0x3f0c, 1 + i}, material{0x3f0d, 1 + i};
        const auto name = "/material-queues/" + std::to_string(i);
        surfaces[i] = Surface(mesh, (name + ".mesh").c_str(), MakeQuadMesh(-.16F, .16F, -.4F, .4F),
                              {.position = {tile.x, 0, tile.z}});
        const auto surface = name + ".material";
        ASSERT_TRUE(
            scene_->assets
                .RegisterAsset(material, surface, resource::Traits<MaterialResource>::GetTypeHash())
                .IsOk());
        ASSERT_TRUE(scene_->resources
                        .RegisterLoaded(surface, MaterialResource{{0, 0, 0, tile.alpha},
                                                                  0.F,
                                                                  1.F,
                                                                  1.F,
                                                                  tile.emission,
                                                                  {},
                                                                  tile.mode,
                                                                  .5F,
                                                                  false})
                        .IsOk());
        scene_->world.TryGetComponent<scene::MeshRenderer>(surfaces[i])->materials = {{material}};
    }
    const auto capture = [&](bool prepass) {
        constexpr render::Extent2D extent{120, 48};
        auto view = View(Camera(false, extent), extent);
        view.clearColor = {0, 0, 0, 1};
        view.indirectLightingView = render::IndirectLightingView::Normal;
        view.enableDepthNormalPrepass = prepass;
        return Read({view}, false, "SceneColor");
    };
    constexpr unsigned kSamplesWidth = 120;
    const auto expectColor = [](const ForwardDepthNormal::Capture& frame, unsigned x,
                                std::array<float, 3> expected) {
        const auto actual = frame.pixels[24 * kSamplesWidth + x].Color();
        for (std::size_t channel = 0; channel < expected.size(); ++channel)
            EXPECT_NEAR(actual[channel], expected[channel], 1.F / 1024.F);
    };
    for (const bool prepass : {false, true}) {
        const auto image = capture(prepass);
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        expectColor(image.Unwrap(), 15, {1, 0, 0});
        expectColor(image.Unwrap(), 37, {0, 1, 0});
        expectColor(image.Unwrap(), 60, {});
        expectColor(image.Unwrap(), 92, {.1875F, 0, .25F});
        const auto diagnostics = scene_->runtime->GetFrameDiagnostics();
        ASSERT_EQ(diagnostics.submittedColorMaterials.views.size(), 2U);
        for (const auto& pass : diagnostics.submittedColorMaterials.views) {
            EXPECT_EQ(pass.commands.materialGroupBinds, 1U);
            EXPECT_EQ(pass.commands.selectorVbBinds, pass.commands.colorDraws);
        }
        EXPECT_EQ(diagnostics.materialBindings.livePerMaterialUbos, 0U);
        EXPECT_EQ(diagnostics.materialBindings.livePerMaterialBindGroups, 0U);
    }
    for (const bool blend : {false, true}) {
        for (std::size_t i = 0; i < surfaces.size(); ++i) {
            auto* surface = scene_->world.TryGetComponent<scene::MeshRenderer>(surfaces[i]);
            surface->visible = blend ? tiles[i].mode == Mode::Blend : i == 0;
        }
        const auto image = capture(false);
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        if (blend)
            expectColor(image.Unwrap(), 92, {.1875F, 0, .25F});
        else
            expectColor(image.Unwrap(), 15, {1, 0, 0});
        const auto diagnostics = scene_->runtime->GetFrameDiagnostics();
        ASSERT_EQ(diagnostics.submittedColorMaterials.views.size(), 1U);
        EXPECT_EQ(diagnostics.submittedColorMaterials.views.front().commands.materialGroupBinds,
                  1U);
    }
}

} // namespace
} // namespace duct::tests::rendering::forward_fixture
