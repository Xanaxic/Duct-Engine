#pragma once
#include "engine/camera/camera_system.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/scene/components/ocean.h"
#include "forward_surface_fixture.h"
namespace duct::tests::rendering::forward_fixture {
class ForwardOceanScene : public ForwardGtao {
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

} // namespace duct::tests::rendering::forward_fixture
